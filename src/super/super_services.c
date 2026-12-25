/* the plain services: a store kept up to date, mirrored to its widgets
 * over the hub, and their commands (KWin, MPRIS, volume, NetworkManager,
 * Mullvad, UPower, bluez) */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include <errno.h>
#include <pwd.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* window list snapshots go out at most this often: a window retitling
 * itself several times a second (a spinner) would otherwise redraw every
 * window list as often */
#define CTUI_WM_WINDOWS_MIN_MS 150
/* ... and network ones: a scan changes every access point at once */
#define CTUI_WM_NETWORK_MIN_MS 200

/* --- the window list --- */

void ctui_wm_super_windows_icons(SUPER *super) {
  for (int i = 0; i < super->windows.count; i++) {
    CTUI_WM_WINDOW *w = &super->windows.windows[i];
    CTUI_WM_ICONS *icons = ctui_wm_super_icons(super);

    ctui_wm_super_set_path(
        &w->icon_path,
        ctui_wm_icons_filtered(icons, ctui_wm_icons_app(icons, w->app, w->cls),
                               w->app && w->app[0] ? w->app : w->cls));
  }

  if (super->windows.term_zone) {
    CTUI_WM_ICONS *icons = ctui_wm_super_icons(super);
    ctui_wm_super_set_path(
        &super->windows.term_icon,
        ctui_wm_icons_filtered(
            icons, ctui_wm_icons_app(icons, "kitty", "kitty"), "kitty"));
  }
}

void ctui_wm_super_windows_send(SUPER *super, int client) {
  ctui_wm_super_windows_icons(super);
  ctui_wm_super_wm_icons(super);
  CTUI_BUF buf = {0};

  ctui_wm_windows_json(&super->windows, &buf);
  ctui_wm_super_pinned_json(super, &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "windows", buf.s);
    ctui_wm_super_switcher_send(super, -1); /* titles, icons, closed ones */
    ctui_wm_super_nodes_changed(super, CTUI_WM_SUPER_NODES_WINDOWS);
    super->windows_dirty = 0;
    super->windows_sent_ms = ctui_wm_super_now_ms();
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void windows_changed(CTUI_WM_WINDOWS *windows, void *userdata) {
  (void)windows;
  SUPER *super = userdata;

  super->windows_dirty = 1;
  ctui_wm_super_place_check(super);
  ctui_wm_super_terminal_wm(super, 0);
}

/* --- the terminal zone in the window list --- */

/* the terminal zone if it's running and named zone ("SCREEN/ZONE") */
static const CHILD *terminal_named(const SUPER *super, const char *zone) {
  const CHILD *child = ctui_wm_super_terminal_any(super);
  char name[130];

  if (!child || child->pid <= 0) {
    return NULL;
  }

  snprintf(name, sizeof name, "%s/%s", child->screen, child->zone);
  return strcmp(name, zone) == 0 ? child : NULL;
}

void ctui_wm_super_terminal_state(SUPER *super, const CTUI_JSON *msg) {
  const char *zone = ctui_json_str(ctui_json_get(msg, "zone"), "");
  const CTUI_JSON *tabs = ctui_json_get(msg, "tabs");

  if (!super->windows_on || !terminal_named(super, zone) || !tabs ||
      tabs->type != CTUI_JSON_ARRAY) {
    return;
  }

  const char *title = "";
  for (int i = 0; i < tabs->count; i++) {
    if (ctui_json_bool(ctui_json_get(&tabs->items[i], "active"), 0)) {
      title = ctui_json_str(ctui_json_get(&tabs->items[i], "title"), "");
    }
  }

  /* written out again: the store keeps it as text, valid by construction */
  CTUI_BUF buf = {0};
  ctui_json_write(&buf, tabs);
  ctui_wm_windows_set_terminal(
      &super->windows, zone, title, buf.s,
      ctui_json_bool(ctui_json_get(msg, "focused"), 0));
  free(buf.s);
}

void ctui_wm_super_terminal_focused(SUPER *super) {
  CTUI_WM_WINDOWS *windows = &super->windows;
  if (super->windows_on && windows->term_zone) {
    ctui_wm_windows_set_terminal(windows, windows->term_zone,
                                 windows->term_title, windows->term_tabs, 1);
  }
}

void ctui_wm_super_terminal_focus(SUPER *super, int tab_id, int window_id,
                                  int group_id) {
  const CHILD *child = ctui_wm_super_terminal_any(super);
  if (!child || child->pid <= 0) {
    ctui_log(E_WRN, "[CTUI_WM:SUPER] - no running terminal zone to focus\n");
    return;
  }

  if (child->cfg->ctui) {
    /* ctui-term: its own verbs (docs/term.md), then the keyboard */
    char line[48];
    line[0] = '\0';

    if (window_id > 0) {
      snprintf(line, sizeof line, "pane-id %d", window_id);
    }

    else if (group_id > 0) {
      snprintf(line, sizeof line, "group-id %d", group_id);
    }

    else if (tab_id > 0) {
      snprintf(line, sizeof line, "tab-id %d", tab_id);
    }

    if (line[0]) {
      ctui_wm_super_term_send(child, line);
    }

    if (ctui_wm_super_focus_zone(super, child) == 0) {
      ctui_wm_super_terminal_focused(super);
    }

    return;
  }

  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s",
           ctui_wm_zone_socket(child->screen, child->zone));

  if (window_id > 0) {
    /* a pane: kitty switches to its tab too */
    ctui_wm_kitty_match(&kitty, "focus-window", "id", window_id, 0);
  }

  else if (tab_id > 0 || group_id > 0) {
    CTUI_WM_MUX mux;
    if (ctui_wm_mux_load(&mux, &kitty) == 0) {
      /* a group: its tab used last, as a click on its header does */
      const CTUI_WM_MUX_TAB *to =
          group_id > 0 ? ctui_wm_mux_group_target(&mux, group_id) : NULL;
      ctui_wm_mux_focus_tab(&kitty, &mux, to ? to->id : tab_id);
      ctui_wm_mux_free(&mux);
    }
  }

  if (ctui_wm_super_focus_zone(super, child) == 0) {
    ctui_wm_super_terminal_focused(super);
  }
}

void ctui_wm_super_terminal_wm(SUPER *super, int force) {
  if (!super->windows_on || ctui_wm_hub_count(super->hub, "wm") == 0) {
    return;
  }

  const char *zone = super->windows.term_zone ? super->windows.term_zone : "";
  if (*zone && !terminal_named(super, zone)) {
    zone = "";
  }

  int focused = *zone && super->windows.term_focused;
  char now[sizeof super->wm_term_sent];

  snprintf(now, sizeof now, "%s|%d", zone, focused);
  if (!force && strcmp(now, super->wm_term_sent) == 0) {
    return;
  }

  snprintf(super->wm_term_sent, sizeof super->wm_term_sent, "%s", now);
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"wm\":\"terminal\",\"id\":");
  ctui_json_quote(&buf, zone);
  ctui_buf_printf(&buf, ",\"x\":%d}", focused);
  ctui_wm_hub_broadcast(super->hub, "wm", buf.s);
  free(buf.s);
}

/* --- a ctui-term zone (t2e) --- */

const CHILD *ctui_wm_super_term_keys(const SUPER *super) {
  if (!super->term_keys[0]) {
    return NULL;
  }

  for (int i = 0; i < super->child_count; i++) {
    const CHILD *child = &super->children[i];
    char name[130];

    snprintf(name, sizeof name, "%s/%s", child->screen, child->zone);
    if (child->pid > 0 && child->cfg->terminal && child->cfg->ctui &&
        strcmp(name, super->term_keys) == 0) {
      return child;
    }
  }

  return NULL;
}

void ctui_wm_super_term_focus(SUPER *super, const CTUI_JSON *msg) {
  const char *zone = ctui_json_str(ctui_json_get(msg, "zone"), "");
  int focused = ctui_json_bool(ctui_json_get(msg, "focused"), 0);

  if (focused) {
    snprintf(super->term_keys, sizeof super->term_keys, "%s", zone);
  }

  else if (strcmp(super->term_keys, zone) == 0) {
    /* only its own: a focus-in elsewhere may have come first */
    super->term_keys[0] = '\0';
  }

  ctui_logf(E_DBG, "[CTUI_WM:SUPER] - %s %s the keyboard\n", zone,
            focused ? "has" : "lost");
  ctui_wm_super_panes_wm(super, 0);
}

void ctui_wm_super_panes_wm(SUPER *super, int force) {
  if (ctui_wm_hub_count(super->hub, "wm") == 0) {
    return;
  }

  int on = ctui_wm_super_term_keys(super) != NULL;
  if (!force && on == super->wm_panes_sent) {
    return;
  }

  super->wm_panes_sent = on;
  ctui_wm_hub_broadcast(super->hub, "wm",
                        on ? "{\"wm\":\"panes\",\"x\":1}"
                           : "{\"wm\":\"panes\",\"x\":0}");
}

int ctui_wm_super_term_send(const CHILD *child, const char *line) {
  const char *path = ctui_wm_zone_socket(child->screen, child->zone);
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  size_t len = strlen(path);
  size_t text_len = strlen(line);

  if (len >= sizeof addr.sun_path) {
    return -1;
  }

  memcpy(addr.sun_path, path, len + 1);
  /* never waits: a listening unix socket connects at once, or says
   * EAGAIN with its backlog full; the line fits the socket's buffer */
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  int ok = fd >= 0 && connect(fd, (struct sockaddr *)&addr, sizeof addr) == 0 &&
           send(fd, line, text_len, MSG_NOSIGNAL | MSG_DONTWAIT) ==
               (ssize_t)text_len &&
           send(fd, "\n", 1, MSG_NOSIGNAL | MSG_DONTWAIT) == 1;

  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s/%s didn't take \"%s\": %s\n",
              child->screen, child->zone, line, strerror(errno));
  }

  if (fd >= 0) {
    close(fd);
  }

  return ok ? 0 : -1;
}

/* ms until an owed snapshot may go out (-1: none owed) */
long ctui_wm_super_windows_due(const SUPER *super, long now) {
  if (!super->windows_dirty) {
    return -1;
  }

  long at = super->windows_sent_ms + CTUI_WM_WINDOWS_MIN_MS;
  return at > now ? at - now : 0;
}

/* starts/stops the window list to match the config: a changed "backend"
 * starts it over */
void ctui_wm_super_windows_apply(SUPER *super) {
  const char *want = super->cfg->windows ? super->cfg->windows_backend : NULL;
  if (super->windows_on &&
      (!want || (strcmp(want, "auto") != 0 &&
                 strcmp(want, super->windows.backend->name) != 0))) {
    ctui_wm_windows_free(&super->windows);
    super->windows_on = 0;
    ctui_wm_super_windows_send(super, -1);
  }

  if (super->wm_wanted &&
      (!super->windows_on ||
       strcmp(super->windows.backend->name, "river") != 0)) {
    ctui_wm_super_wm_stop(super);
  }

  if (!want || super->windows_on) {
    return;
  }

  ctui_wm_windows_init(&super->windows);
  super->windows.changed = windows_changed;
  super->windows.userdata = super;

  /* river first: it offers foreign-toplevel too, but only its WM can act
   * on windows */
  if (strcmp(want, "river") == 0 ||
      (strcmp(want, "auto") == 0 && ctui_wm_super_wm_river())) {
    super->windows_on = ctui_wm_super_wm_open(super) == 0;
  }

  else if (strcmp(want, "kwin") != 0 &&
           ctui_wm_wltop_open(&super->windows) == 0) {
    super->windows_on = 1;
  }

  else if (strcmp(want, "wlr") != 0) {
    if (!super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    ctui_wm_kwin_attach(&super->kwin, &super->windows);
    super->windows_on = super->bus && ctui_wm_kwin_bus(&super->kwin, super->bus,
                                                       super->runtime_dir) == 0;
  }

  if (!super->windows_on) {
    ctui_wm_windows_free(&super->windows);
  }

  ctui_logf(E_INF, "[CTUI_WM:SUPER] - window list: %s @ tick %d\n",
            super->windows_on ? super->windows.backend->name : "off",
            ctui_tick_advance());
}

/* {"cmd":"window","action","id"}; "menu" opens the app menu */
void ctui_wm_super_window_command(SUPER *super, int client,
                                  const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");

  if (strcmp(action, "menu") == 0) {
    ctui_wm_super_task_menu(super, msg);
  }

  else if (strcmp(action, "do") == 0) {
    ctui_wm_super_window_do(super, msg);
  }

  else if (strcmp(ctui_json_str(ctui_json_get(msg, "id"), ""),
                  CTUI_WM_WINDOWS_TERMINAL) == 0) {
    /* the terminal zone's entry (Alt+Tab, a window list): any action
     * but close means go there */
    if (strcmp(action, "close") != 0) {
      ctui_wm_super_terminal_focus(
          super, ctui_json_int(ctui_json_get(msg, "tab"), 0),
          ctui_json_int(ctui_json_get(msg, "window"), 0),
          ctui_json_int(ctui_json_get(msg, "group"), 0));
    }
  }

  else if (super->windows_on) {
    ctui_wm_windows_command(&super->windows,
                            ctui_json_str(ctui_json_get(msg, "action"), ""),
                            ctui_json_str(ctui_json_get(msg, "id"), ""));
  }
}

/* --- media players (MPRIS) --- */

void ctui_wm_super_media_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_wm_media_json(&super->media, ctui_wm_super_now_ms(), &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "media", buf.s);
    ctui_wm_super_nodes_changed(super, CTUI_WM_SUPER_NODES_MEDIA);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void media_changed(CTUI_WM_MEDIA *media, void *userdata) {
  (void)media;
  ctui_wm_super_media_send(userdata, -1);
}

/* starts/stops following the players to match the config */
void ctui_wm_super_media_apply(SUPER *super) {
  if (super->cfg->media && !super->media_on) {
    if (!super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    ctui_wm_media_init(&super->media);
    super->media.changed = media_changed;
    super->media.userdata = super;
    super->media_on =
        super->bus && ctui_wm_media_bus(&super->media, super->bus) == 0;
  }

  else if (!super->cfg->media && super->media_on) {
    ctui_wm_media_free(&super->media);
    super->media_on = 0;
    ctui_wm_super_media_send(super, -1);
  }
}

/* {"cmd":"media","name","action"} */
void ctui_wm_super_media_command(SUPER *super, int client,
                                 const CTUI_JSON *msg) {
  (void)client;
  if (super->media_on) {
    ctui_wm_media_action(&super->media,
                         ctui_json_str(ctui_json_get(msg, "name"), ""),
                         ctui_json_str(ctui_json_get(msg, "action"), ""));
  }
}

/* --- volume (pactl) --- */

void ctui_wm_super_volume_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_wm_volume_json(&super->volume, &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "volume", buf.s);
    ctui_wm_super_nodes_changed(super, CTUI_WM_SUPER_NODES_VOLUME);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void volume_changed(CTUI_WM_VOLUME *volume, void *userdata) {
  ctui_wm_super_osd_volume(userdata);
  (void)volume;
  ctui_wm_super_volume_send(userdata, -1);
}

/* starts/stops following the audio state to match the config */
void ctui_wm_super_volume_apply(SUPER *super) {
  if (super->cfg->volume && !super->volume_on) {
    ctui_wm_volume_init(&super->volume);
    super->volume.changed = volume_changed;
    super->volume.userdata = super;

    if (ctui_wm_volume_start(&super->volume) != 0) {
      ctui_log(E_WRN, "[CTUI_WM:SUPER] - can't run pactl; retrying\n");
    }

    super->volume_on = 1;
  }

  else if (!super->cfg->volume && super->volume_on) {
    ctui_wm_volume_free(&super->volume);
    super->volume_on = 0;
    ctui_wm_super_volume_send(super, -1);
  }
}

/* a pick from the device list: menu ids are the devices' pulse index + 1
 * (0 is the root), looked up again since the list may have changed */
static void volume_menu_clicked(CTUI_WM_MENU *menu, int id, void *userdata) {
  (void)menu;
  SUPER *super = userdata;

  for (int i = 0; super->volume_on && i < super->volume.count; i++) {
    const CTUI_WM_AUDIO *item = &super->volume.items[i];
    if ((int)item->kind == super->volume_menu_kind &&
        (int)item->index + 1 == id) {
      ctui_wm_volume_command(&super->volume, "default",
                             item->kind == CTUI_WM_AUDIO_SINK ? "sink"
                                                              : "source",
                             item->name, 0, 0);
      return;
    }
  }
}

/* {"cmd":"volume","action":"menu","kind":"sink"|"source", + the click}:
 * that kind's devices to pick the default from, where the click was */
static void volume_menu(SUPER *super, const CTUI_JSON *msg) {
  const char *kind = ctui_json_str(ctui_json_get(msg, "kind"), "");
  int audio_kind = strcmp(kind, "sink") == 0     ? CTUI_WM_AUDIO_SINK
                   : strcmp(kind, "source") == 0 ? CTUI_WM_AUDIO_SOURCE
                                                 : -1;
  char key[32];

  snprintf(key, sizeof key, "volume:%s", kind);
  ctui_wm_super_menu_click_from(super, msg);

  if (audio_kind < 0 || ctui_wm_super_menu_anchor(super, key) != 0) {
    return;
  }

  super->volume_menu_kind = audio_kind;
  super->menu.clicked = volume_menu_clicked;
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(
      &super->menu, key, audio_kind == CTUI_WM_AUDIO_SINK ? "Output" : "Input");

  for (int i = 0; i < super->volume.count; i++) {
    const CTUI_WM_AUDIO *item = &super->volume.items[i];
    if ((int)item->kind == audio_kind) {
      CTUI_WM_MENU_NODE *node =
          ctui_wm_menu_node_add(root, (int)item->index + 1);
      node->label = strdup(item->label);
      node->toggle = CTUI_WM_MENU_TOGGLE_RADIO;
      node->state = item->is_default;
    }
  }

  ctui_wm_menu_loaded(&super->menu);
}

/* {"cmd":"volume","action","kind","key","value","max"} */
void ctui_wm_super_volume_command(SUPER *super, int client,
                                  const CTUI_JSON *msg) {
  (void)client;
  if (super->volume_on &&
      strcmp(ctui_json_str(ctui_json_get(msg, "action"), ""), "menu") == 0) {
    volume_menu(super, msg);
  }

  else if (super->volume_on) {
    super->volume_cmd_at = ctui_wm_super_now_ms();
    ctui_wm_volume_command(&super->volume,
                           ctui_json_str(ctui_json_get(msg, "action"), ""),
                           ctui_json_str(ctui_json_get(msg, "kind"), ""),
                           ctui_json_str(ctui_json_get(msg, "key"), ""),
                           ctui_json_int(ctui_json_get(msg, "value"), 0),
                           ctui_json_int(ctui_json_get(msg, "max"), 0));
  }
}

/* --- network (NetworkManager) --- */

void ctui_wm_super_network_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_wm_network_json(&super->network, &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "network", buf.s);
    super->network_dirty = 0;
    super->network_sent_ms = ctui_wm_super_now_ms();

    if (super->vpn_on) {
      ctui_wm_super_vpn_send(super, -2); /* only if its tunnels moved */
    }
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void network_changed(CTUI_WM_NETWORK *network, void *userdata) {
  (void)network;
  SUPER *super = userdata;

  super->network_dirty = 1;
}

/* ms until an owed snapshot may go out (-1: none owed) */
long ctui_wm_super_network_due(const SUPER *super, long now) {
  if (!super->network_dirty) {
    return -1;
  }

  long at = super->network_sent_ms + CTUI_WM_NETWORK_MIN_MS;
  return at > now ? at - now : 0;
}

/* starts/stops following NetworkManager to match the config */
void ctui_wm_super_network_apply(SUPER *super) {
  int want = super->cfg->network || super->cfg->vpn;
  if (want && !super->network_on) {
    if (!super->sysbus) {
      super->sysbus = ctui_wm_bus_open_system();
    }

    ctui_wm_network_init(&super->network);
    super->network.changed = network_changed;
    super->network.userdata = super;
    super->network_on =
        super->sysbus &&
        ctui_wm_network_bus(&super->network, super->sysbus) == 0;
  }

  else if (!want && super->network_on) {
    ctui_wm_network_free(&super->network);
    super->network_on = 0;
    ctui_wm_super_network_send(super, -1);
  }
}

/* {"cmd":"network","action","ssid","device","value"} */
void ctui_wm_super_network_command(SUPER *super, int client,
                                   const CTUI_JSON *msg) {
  (void)client;
  if (super->network_on) {
    ctui_wm_network_command(&super->network,
                            ctui_json_str(ctui_json_get(msg, "action"), ""),
                            ctui_json_str(ctui_json_get(msg, "ssid"), ""),
                            ctui_json_str(ctui_json_get(msg, "device"), ""),
                            ctui_json_int(ctui_json_get(msg, "value"), 0));
  }
}

/* --- the VPN (Mullvad) --- */

/* client: one hub client, -1 everyone, -2 everyone if the WireGuard
 * tunnels changed since the last snapshot */
void ctui_wm_super_vpn_send(SUPER *super, int client) {
  CTUI_BUF wg_buf = {0};
  if (super->network_on) {
    ctui_buf_add(&wg_buf, "\"wireguard\":", 12);
    ctui_wm_network_wireguard_json(&super->network, &wg_buf);
  }

  int moved = strcmp(wg_buf.s ? wg_buf.s : "",
                     super->wg_sent ? super->wg_sent : "") != 0;
  if (client == -2 && !moved) {
    free(wg_buf.s);
    return;
  }

  if (client < 0) {
    free(super->wg_sent);
    super->wg_sent = wg_buf.s ? strdup(wg_buf.s) : NULL;
  }

  CTUI_BUF buf = {0};
  ctui_wm_vpn_json_with(&super->vpn, wg_buf.s, &buf);
  free(wg_buf.s);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "vpn", buf.s);
    ctui_wm_super_nodes_changed(super, CTUI_WM_SUPER_NODES_VPN);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void vpn_changed(CTUI_WM_VPN *vpn, void *userdata) {
  (void)vpn;
  ctui_wm_super_vpn_send(userdata, -1);
}

/* starts/stops following Mullvad to match the config */
void ctui_wm_super_vpn_apply(SUPER *super) {
  if (super->cfg->vpn && !super->vpn_on) {
    ctui_wm_vpn_init(&super->vpn);
    super->vpn.changed = vpn_changed;
    super->vpn.userdata = super;
    super->vpn_on = 1;

    if (ctui_wm_vpn_start(&super->vpn) == 0) {
      if (!super->sysbus) {
        super->sysbus = ctui_wm_bus_open_system();
      }

      if (!super->sysbus || ctui_wm_vpn_bus(&super->vpn, super->sysbus) != 0) {
        ctui_wm_vpn_daemon(&super->vpn, "missing", ctui_wm_super_now_ms());
      }
    }
  }

  else if (!super->cfg->vpn && super->vpn_on) {
    ctui_wm_vpn_free(&super->vpn);
    super->vpn_on = 0;
    ctui_wm_super_vpn_send(super, -1);
    free(super->wg_sent);
    super->wg_sent = NULL;
  }
}

/* a .conf named by the popup: "~/" is home; at most 64 KiB */
static char *read_conf(const char *path, size_t *len) {
  char full[4096];
  const char *home = getenv("HOME");

  if (path[0] == '~' && path[1] == '/' && home) {
    snprintf(full, sizeof full, "%s/%s", home, path + 2);
  }

  else {
    snprintf(full, sizeof full, "%s", path);
  }

  FILE *file = full[0] == '/' ? fopen(full, "rb") : NULL;
  if (!file) {
    return NULL;
  }

  size_t cap = 64 * 1024;
  char *text = malloc(cap + 1);

  *len = text ? fread(text, 1, cap + 1, file) : 0;
  fclose(file);

  if (text && *len > cap) {
    free(text);
    return NULL;
  }

  if (text) {
    text[*len] = '\0';
  }

  return text;
}

/* the name a .conf at path gets by default: its file name, ".conf" off */
static void conf_name(const char *path, char *out, size_t cap) {
  const char *slash = strrchr(path, '/');
  snprintf(out, cap, "%s", slash ? slash + 1 : path);
  size_t len = strlen(out);

  if (len > 5 && strcmp(out + len - 5, ".conf") == 0) {
    out[len - 5] = '\0';
  }
}

/* {"cmd":"vpn","action":"wg-up"|"wg-down"|"wg-delete","name"} (a name or
 * a uuid), {"cmd":"vpn","action":"wg-import","name","conf"|"path"}: NM's
 * WireGuard tunnels, apart from Mullvad */
static void wireguard_command(SUPER *super, const char *action,
                              const CTUI_JSON *msg) {
  if (!super->network_on) {
    return;
  }

  const char *name = ctui_json_str(ctui_json_get(msg, "name"), "");
  if (strcmp(action, "wg-import") != 0) {
    ctui_wm_network_wireguard(&super->network, action, name, NULL, 0, NULL);
    return;
  }

  const struct passwd *user_entry = getpwuid(getuid());
  const char *user = user_entry ? user_entry->pw_name : "";
  const CTUI_JSON *conf = ctui_json_get(msg, "conf");

  if (conf && conf->type == CTUI_JSON_STRING) {
    const char *text = ctui_json_str(conf, "");
    ctui_wm_network_wireguard(&super->network, action, name, text, strlen(text),
                              user);
    return;
  }

  const char *path = ctui_json_str(ctui_json_get(msg, "path"), "");
  char fallback[256];
  conf_name(path, fallback, sizeof fallback);
  size_t len = 0;
  char *text = path[0] ? read_conf(path, &len) : NULL;

  if (!text) {
    char why[320];
    snprintf(why, sizeof why, "can't read %.200s", path[0] ? path : "(none)");
    ctui_wm_network_set(&super->network.wg_message, why);
    ctui_wm_super_vpn_send(super, -1);

    return;
  }

  ctui_wm_network_wireguard(&super->network, action, name[0] ? name : fallback,
                            text, len, user);
  /* the private key: not left in freed memory */
  explicit_bzero(text, len);
  free(text);
}

/* {"cmd":"vpn","action","country","city","hostname"} */
void ctui_wm_super_vpn_command(SUPER *super, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");

  if (super->vpn_on && strncmp(action, "wg-", 3) == 0) {
    wireguard_command(super, action, msg);
    return;
  }

  if (super->vpn_on) {
    ctui_wm_vpn_command(&super->vpn,
                        ctui_json_str(ctui_json_get(msg, "action"), ""),
                        ctui_json_str(ctui_json_get(msg, "country"), ""),
                        ctui_json_str(ctui_json_get(msg, "city"), ""),
                        ctui_json_str(ctui_json_get(msg, "hostname"), ""));
  }
}

/* --- batteries and the power profile (UPower) --- */

void ctui_wm_super_battery_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_wm_battery_json(&super->battery, &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "battery", buf.s);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

/* the kernel's id for this boot ("" if unreadable) */
static void boot_id(char *out, size_t cap) {
  out[0] = '\0';
  FILE *file = fopen("/proc/sys/kernel/random/boot_id", "r");

  if (file) {
    if (fgets(out, (int)cap, file)) {
      out[strcspn(out, "\n")] = '\0';
    }

    fclose(file);
  }
}

static void block_path(const SUPER *super, char *out, size_t cap) {
  snprintf(out, cap, "%s/block.json", super->state_dir);
}

static void battery_changed(CTUI_WM_BATTERY *battery, void *userdata) {
  SUPER *super = userdata;
  if (battery->block != super->block_saved) {
    char path[4200];
    char boot[64];

    block_path(super, path, sizeof path);
    boot_id(boot, sizeof boot);

    if (ctui_wm_battery_block_save(path, battery->block, boot) == 0) {
      super->block_saved = battery->block;
    }
  }

  ctui_wm_super_battery_send(super, -1);
}

/* starts/stops following UPower to match the config */
void ctui_wm_super_battery_apply(SUPER *super) {
  if (super->cfg->battery && !super->battery_on) {
    if (!super->sysbus) {
      super->sysbus = ctui_wm_bus_open_system();
    }

    ctui_wm_battery_init(&super->battery);
    super->battery.changed = battery_changed;
    super->battery.userdata = super;
    super->battery_on =
        super->sysbus &&
        ctui_wm_battery_bus(&super->battery, super->sysbus) == 0;

    /* the sleep/lock block is powerdevil's, on the session bus */
    if (super->battery_on && !super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    if (super->battery_on && super->bus) {
      ctui_wm_battery_session(&super->battery, super->bus);
    }

    /* switched on before a restart or re-exec (this boot): take it back */
    char path[4200];
    char boot[64];

    block_path(super, path, sizeof path);
    boot_id(boot, sizeof boot);
    super->block_saved = ctui_wm_battery_block_load(path, boot);

    if (super->battery_on && super->block_saved) {
      ctui_wm_battery_want_block(&super->battery);
    }
  }

  else if (!super->cfg->battery && super->battery_on) {
    ctui_wm_battery_free(&super->battery);
    super->battery_on = 0;
    ctui_wm_super_battery_send(super, -1);
  }
}

/* --- idle handling --- */

static int idle_blocked(void *userdata) {
  SUPER *super = userdata;
  return super->battery_on && super->battery.block;
}

/* starts/stops idle handling to match the config; a changed "idle" starts
 * it over (its timers too) */
void ctui_wm_super_idle_apply(SUPER *super) {
  const CTUI_WM_IDLE_CFG *config = &super->cfg->idle;
  CTUI_BUF now = {0};

  if (config->enabled) {
    ctui_json_write(&now, config->settings);
  }

  if (super->idle_on &&
      (!config->enabled || strcmp(now.s, super->idle_settings) != 0)) {
    ctui_wm_idle_close(&super->idle);
    super->idle_on = 0;
    free(super->idle_settings);
    super->idle_settings = NULL;
  }

  if (config->enabled && !super->idle_on) {
    if (!super->sysbus) {
      super->sysbus = ctui_wm_bus_open_system();
    }

    const char *desktop = getenv("XDG_CURRENT_DESKTOP");
    if (desktop && strstr(desktop, "KDE")) {
      ctui_log(E_WRN, "[CTUI_WM:IDLE] - on KDE, powerdevil handles idleness "
                      "too: both will act\n");
    }

    super->idle.blocked = idle_blocked;
    super->idle.userdata = super;
    super->idle.self_exe = super->self_exe;
    super->idle.config_path = super->config_path;
    super->idle_on =
        ctui_wm_idle_open(&super->idle, config, super->sysbus) == 0;

    if (super->idle_on) {
      super->idle_settings = now.s;
      now.s = NULL;
    }
  }

  free(now.s);
}

/* {"cmd":"battery","action":"profile"|"brightness"|"block",...} */
void ctui_wm_super_battery_command(SUPER *super, int client,
                                   const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");

  if (super->battery_on && strcmp(action, "profile") == 0) {
    ctui_wm_battery_set_profile(&super->battery,
                                ctui_json_str(ctui_json_get(msg, "value"), ""));
  }

  else if (super->battery_on && strcmp(action, "brightness") == 0 &&
           super->psvc[0] && super->psvc[0]->command &&
           super->psvc[0]->command(super->psvc[0], msg)) {
    /* one of the lights' rows */
  }

  else if (super->battery_on && strcmp(action, "brightness") == 0) {
    /* "delta": a wheel step, from wherever the last one left it */
    const char *display = ctui_json_str(ctui_json_get(msg, "display"), "");
    const CTUI_JSON *delta = ctui_json_get(msg, "delta");

    if (delta) {
      ctui_wm_brightness_step(&super->battery.brightness, display,
                              ctui_json_int(delta, 0));
    }

    else {
      ctui_wm_brightness_set(&super->battery.brightness, display,
                             ctui_json_int(ctui_json_get(msg, "value"), 0));
    }
  }

  else if (super->battery_on && strcmp(action, "block") == 0) {
    ctui_wm_battery_set_block(&super->battery,
                              ctui_json_int(ctui_json_get(msg, "value"), 0));
  }
}

/* --- plugins' services: smart lights (wiz), mice (hidpp), the keyboard
 * (apex) --- */

/* a top-level config object -> the plugin running it, and the hub command
 * its widgets send */
static const struct {
  const char *key, *plugin, *cmd;
} PSERVICES[CTUI_WM_SUPER_PSVC] = {
    {"lights", "wiz", "lights"},
    {"mouse", "hidpp", "mouse"},
    {"keyboard", "apex", "keyboard"},
};

static const CTUI_JSON *psvc_config(const SUPER *super, int i) {
  return i == 0   ? super->cfg->lights
         : i == 1 ? super->cfg->mouse
                  : super->cfg->keyboard;
}

/* the lights' brightness rows */
static void psvc_rows(CTUI_BUF *out, int *count, void *userdata) {
  SUPER *super = userdata;
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (super->psvc[i] && super->psvc[i]->displays) {
      super->psvc[i]->displays(super->psvc[i], out, count);
    }
  }
}

/* the mice's extras by their batteries */
static void psvc_extras(CTUI_BUF *out, int *count, void *userdata) {
  SUPER *super = userdata;
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (super->psvc[i] && super->psvc[i]->extras) {
      super->psvc[i]->extras(super->psvc[i], out, count);
    }
  }
}

static void psvc_changed(CTUI_WM_SERVICE *service, void *userdata) {
  (void)service;
  SUPER *super = userdata;

  if (super->battery_on) {
    ctui_wm_super_battery_send(super, -1);
  }
}

/* the battery snapshot's hooks, while it's followed */
static void psvc_hook(SUPER *super) {
  int any = 0;
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    any |= super->psvc[i] != NULL;
  }

  super->battery.brightness.more = super->battery_on && any ? psvc_rows : NULL;
  super->battery.brightness.more_data = super;
  super->battery.extras = super->battery_on && any ? psvc_extras : NULL;
  super->battery.extras_data = super;
}

static void psvc_stop_one(SUPER *super, int i) {
  if (super->psvc[i]) {
    super->psvc[i]->free(super->psvc[i]);
    super->psvc[i] = NULL;
  }

  free(super->psvc_settings[i]);
  super->psvc_settings[i] = NULL;
}

void ctui_wm_super_psvc_stop(SUPER *super) {
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    psvc_stop_one(super, i);
  }

  super->battery.brightness.more = NULL;
  super->battery.extras = NULL;
}

/* starts a service when its object is there, stops it when it's gone, and
 * starts it over when it changed */
static void psvc_apply_one(SUPER *super, int i) {
  const CTUI_JSON *cfg = psvc_config(super, i);
  CTUI_BUF now = {0};

  if (cfg) {
    ctui_json_write(&now, cfg);
  }

  if (super->psvc_settings[i] && now.s &&
      strcmp(super->psvc_settings[i], now.s) == 0) {
    free(now.s);
    return;
  }

  int had = super->psvc[i] != NULL;
  psvc_stop_one(super, i);

  if (!cfg) {
    if (had) {
      psvc_hook(super);
      psvc_changed(NULL, super);
    }

    return;
  }

  super->psvc_settings[i] = now.s;
  char err[512];
  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load(PSERVICES[i].plugin, super->cfg, err, sizeof err);

  if (!plugin || !plugin->service) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s: %s\n", PSERVICES[i].key,
              plugin ? "the plugin has no service" : err);
    return;
  }

  super->psvc[i] =
      plugin->service(super->cfg, ctui_wm_super_now_ms(), err, sizeof err);
  if (!super->psvc[i]) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s\n", err);
    return;
  }

  super->psvc[i]->changed = psvc_changed;
  super->psvc[i]->userdata = super;
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - %s: on%s @ tick %d\n", PSERVICES[i].key,
            super->battery_on ? "" : " (no \"battery\": nothing shows it)",
            ctui_tick_advance());
}

void ctui_wm_super_psvc_apply(SUPER *super) {
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    psvc_apply_one(super, i);
  }

  psvc_hook(super);
}

/* {"cmd":"lights"|"mouse"|"keyboard",...} */
void ctui_wm_super_psvc_command(SUPER *super, int client,
                                const CTUI_JSON *msg) {
  (void)client;
  const char *cmd = ctui_json_str(ctui_json_get(msg, "cmd"), "");

  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (strcmp(cmd, PSERVICES[i].cmd) == 0 && super->psvc[i] &&
        super->psvc[i]->command) {
      super->psvc[i]->command(super->psvc[i], msg);
    }
  }
}

/* --- bluetooth (bluez) --- */

void ctui_wm_super_bluetooth_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_wm_bluetooth_json(&super->bluetooth, &buf);

  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "bluetooth", buf.s);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void bluetooth_changed(CTUI_WM_BLUETOOTH *bluetooth, void *userdata) {
  (void)bluetooth;
  ctui_wm_super_bluetooth_send(userdata, -1);
}

/* starts/stops following bluez to match the config */
void ctui_wm_super_bluetooth_apply(SUPER *super) {
  if (super->cfg->bluetooth && !super->bluetooth_on) {
    if (!super->sysbus) {
      super->sysbus = ctui_wm_bus_open_system();
    }

    ctui_wm_bluetooth_init(&super->bluetooth);
    super->bluetooth.changed = bluetooth_changed;
    super->bluetooth.userdata = super;
    super->bluetooth_on =
        super->sysbus &&
        ctui_wm_bluetooth_bus(&super->bluetooth, super->sysbus) == 0;
  }

  else if (!super->cfg->bluetooth && super->bluetooth_on) {
    ctui_wm_bluetooth_free(&super->bluetooth);
    super->bluetooth_on = 0;
    ctui_wm_super_bluetooth_send(super, -1);
  }
}

/* {"cmd":"bluetooth","action","address","value"} */
void ctui_wm_super_bluetooth_command(SUPER *super, int client,
                                     const CTUI_JSON *msg) {
  (void)client;
  if (super->bluetooth_on) {
    ctui_wm_bluetooth_command(
        &super->bluetooth, ctui_json_str(ctui_json_get(msg, "action"), ""),
        ctui_json_str(ctui_json_get(msg, "address"), ""),
        ctui_json_int(ctui_json_get(msg, "value"), 0), ctui_wm_super_now_ms());
  }
}
