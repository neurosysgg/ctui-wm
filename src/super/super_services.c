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

void ctui_wm_super_windows_icons(SUPER *sv) {
  for (int i = 0; i < sv->windows.count; i++) {
    CTUI_WM_WINDOW *w = &sv->windows.windows[i];
    CTUI_WM_ICONS *ic = ctui_wm_super_icons(sv);
    ctui_wm_super_set_path(
        &w->icon_path,
        ctui_wm_icons_filtered(ic, ctui_wm_icons_app(ic, w->app, w->cls),
                               w->app && w->app[0] ? w->app : w->cls));
  }
  if (sv->windows.term_zone) {
    CTUI_WM_ICONS *ic = ctui_wm_super_icons(sv);
    ctui_wm_super_set_path(
        &sv->windows.term_icon,
        ctui_wm_icons_filtered(ic, ctui_wm_icons_app(ic, "kitty", "kitty"),
                               "kitty"));
  }
}

void ctui_wm_super_windows_send(SUPER *sv, int client) {
  ctui_wm_super_windows_icons(sv);
  ctui_wm_super_wm_icons(sv);
  CTUI_BUF b = {0};
  ctui_wm_windows_json(&sv->windows, &b);
  ctui_wm_super_pinned_json(sv, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "windows", b.s);
    ctui_wm_super_switcher_send(sv, -1); /* titles, icons, closed ones */
    ctui_wm_super_nodes_changed(sv, CTUI_WM_SUPER_NODES_WINDOWS);
    sv->windows_dirty = 0;
    sv->windows_sent_ms = ctui_wm_super_now_ms();
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void windows_changed(CTUI_WM_WINDOWS *ws, void *userdata) {
  (void)ws;
  SUPER *sv = userdata;
  sv->windows_dirty = 1;
  ctui_wm_super_place_check(sv);
  ctui_wm_super_terminal_wm(sv, 0);
}

/* --- the terminal zone in the window list --- */

/* the terminal zone the window list shows: the kitty one, else a
 * ctui-term's (which the launcher can't open tabs in) */
static const CHILD *listed_terminal(const SUPER *sv) {
  const CHILD *c = ctui_wm_super_terminal_zone(sv);
  for (int i = 0; !c && i < sv->child_count; i++) {
    const CHILD *t = &sv->children[i];
    if (t->cfg->terminal && t->cfg->ctui && !t->parked) {
      c = t;
    }
  }
  return c;
}

/* the terminal zone if it's running and named zone ("SCREEN/ZONE") */
static const CHILD *terminal_named(const SUPER *sv, const char *zone) {
  const CHILD *c = listed_terminal(sv);
  char name[130];
  if (!c || c->pid <= 0) {
    return NULL;
  }
  snprintf(name, sizeof name, "%s/%s", c->screen, c->zone);
  return strcmp(name, zone) == 0 ? c : NULL;
}

void ctui_wm_super_terminal_state(SUPER *sv, const CTUI_JSON *msg) {
  const char *zone = ctui_json_str(ctui_json_get(msg, "zone"), "");
  const CTUI_JSON *tabs = ctui_json_get(msg, "tabs");
  if (!sv->windows_on || !terminal_named(sv, zone) || !tabs ||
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
  CTUI_BUF b = {0};
  ctui_json_write(&b, tabs);
  ctui_wm_windows_set_terminal(
      &sv->windows, zone, title, b.s,
      ctui_json_bool(ctui_json_get(msg, "focused"), 0));
  free(b.s);
}

void ctui_wm_super_terminal_focused(SUPER *sv) {
  CTUI_WM_WINDOWS *ws = &sv->windows;
  if (sv->windows_on && ws->term_zone) {
    ctui_wm_windows_set_terminal(ws, ws->term_zone, ws->term_title,
                                 ws->term_tabs, 1);
  }
}

void ctui_wm_super_terminal_focus(SUPER *sv, int tab_id, int window_id,
                                  int group_id) {
  const CHILD *c = listed_terminal(sv);
  if (!c || c->pid <= 0) {
    ctui_log(E_WRN, "[CTUI_WM:SUPER] - no running terminal zone to focus\n");
    return;
  }
  if (c->cfg->ctui) {
    /* ctui-term: its own verbs (docs/term.md), then the keyboard */
    char line[48];
    line[0] = '\0';
    if (window_id > 0) {
      snprintf(line, sizeof line, "pane-id %d", window_id);
    } else if (group_id > 0) {
      snprintf(line, sizeof line, "group-id %d", group_id);
    } else if (tab_id > 0) {
      snprintf(line, sizeof line, "tab-id %d", tab_id);
    }
    if (line[0]) {
      ctui_wm_super_term_send(c, line);
    }
    if (ctui_wm_super_focus_zone(sv, c) == 0) {
      ctui_wm_super_terminal_focused(sv);
    }
    return;
  }
  CTUI_WM_KITTY k = {0};
  snprintf(k.path, sizeof k.path, "%s",
           ctui_wm_zone_socket(c->screen, c->zone));
  if (window_id > 0) {
    /* a pane: kitty switches to its tab too */
    ctui_wm_kitty_match(&k, "focus-window", "id", window_id, 0);
  } else if (tab_id > 0 || group_id > 0) {
    CTUI_WM_MUX mux;
    if (ctui_wm_mux_load(&mux, &k) == 0) {
      /* a group: its tab used last, as a click on its header does */
      const CTUI_WM_MUX_TAB *to =
          group_id > 0 ? ctui_wm_mux_group_target(&mux, group_id) : NULL;
      ctui_wm_mux_focus_tab(&k, &mux, to ? to->id : tab_id);
      ctui_wm_mux_free(&mux);
    }
  }
  if (ctui_wm_super_focus_zone(sv, c) == 0) {
    ctui_wm_super_terminal_focused(sv);
  }
}

void ctui_wm_super_terminal_wm(SUPER *sv, int force) {
  if (!sv->windows_on || ctui_wm_hub_count(sv->hub, "wm") == 0) {
    return;
  }
  const char *zone = sv->windows.term_zone ? sv->windows.term_zone : "";
  if (*zone && !terminal_named(sv, zone)) {
    zone = "";
  }
  int focused = *zone && sv->windows.term_focused;
  char now[sizeof sv->wm_term_sent];
  snprintf(now, sizeof now, "%s|%d", zone, focused);
  if (!force && strcmp(now, sv->wm_term_sent) == 0) {
    return;
  }
  snprintf(sv->wm_term_sent, sizeof sv->wm_term_sent, "%s", now);
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"wm\":\"terminal\",\"id\":");
  ctui_json_quote(&b, zone);
  ctui_buf_printf(&b, ",\"x\":%d}", focused);
  ctui_wm_hub_broadcast(sv->hub, "wm", b.s);
  free(b.s);
}

/* --- a ctui-term zone (t2e) --- */

const CHILD *ctui_wm_super_term_keys(const SUPER *sv) {
  if (!sv->term_keys[0]) {
    return NULL;
  }
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    char name[130];
    snprintf(name, sizeof name, "%s/%s", c->screen, c->zone);
    if (c->pid > 0 && c->cfg->terminal && c->cfg->ctui &&
        strcmp(name, sv->term_keys) == 0) {
      return c;
    }
  }
  return NULL;
}

void ctui_wm_super_term_focus(SUPER *sv, const CTUI_JSON *msg) {
  const char *zone = ctui_json_str(ctui_json_get(msg, "zone"), "");
  int focused = ctui_json_bool(ctui_json_get(msg, "focused"), 0);
  if (focused) {
    snprintf(sv->term_keys, sizeof sv->term_keys, "%s", zone);
  } else if (strcmp(sv->term_keys, zone) == 0) {
    /* only its own: a focus-in elsewhere may have come first */
    sv->term_keys[0] = '\0';
  }
  ctui_logf(E_DBG, "[CTUI_WM:SUPER] - %s %s the keyboard\n", zone,
            focused ? "has" : "lost");
  ctui_wm_super_panes_wm(sv, 0);
}

void ctui_wm_super_panes_wm(SUPER *sv, int force) {
  if (ctui_wm_hub_count(sv->hub, "wm") == 0) {
    return;
  }
  int on = ctui_wm_super_term_keys(sv) != NULL;
  if (!force && on == sv->wm_panes_sent) {
    return;
  }
  sv->wm_panes_sent = on;
  ctui_wm_hub_broadcast(sv->hub, "wm",
                        on ? "{\"wm\":\"panes\",\"x\":1}"
                           : "{\"wm\":\"panes\",\"x\":0}");
}

int ctui_wm_super_term_send(const CHILD *c, const char *line) {
  const char *path = ctui_wm_zone_socket(c->screen, c->zone);
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  size_t len = strlen(path), n = strlen(line);
  if (len >= sizeof a.sun_path) {
    return -1;
  }
  memcpy(a.sun_path, path, len + 1);
  /* never waits: a listening unix socket connects at once, or says
   * EAGAIN with its backlog full; the line fits the socket's buffer */
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  int ok = fd >= 0 && connect(fd, (struct sockaddr *)&a, sizeof a) == 0 &&
           send(fd, line, n, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)n &&
           send(fd, "\n", 1, MSG_NOSIGNAL | MSG_DONTWAIT) == 1;
  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s/%s didn't take \"%s\": %s\n",
              c->screen, c->zone, line, strerror(errno));
  }
  if (fd >= 0) {
    close(fd);
  }
  return ok ? 0 : -1;
}

/* ms until an owed snapshot may go out (-1: none owed) */
long ctui_wm_super_windows_due(const SUPER *sv, long now) {
  if (!sv->windows_dirty) {
    return -1;
  }
  long at = sv->windows_sent_ms + CTUI_WM_WINDOWS_MIN_MS;
  return at > now ? at - now : 0;
}

/* starts/stops the window list to match the config: a changed "backend"
 * starts it over */
void ctui_wm_super_windows_apply(SUPER *sv) {
  const char *want = sv->cfg->windows ? sv->cfg->windows_backend : NULL;
  if (sv->windows_on &&
      (!want || (strcmp(want, "auto") != 0 &&
                 strcmp(want, sv->windows.backend->name) != 0))) {
    ctui_wm_windows_free(&sv->windows);
    sv->windows_on = 0;
    ctui_wm_super_windows_send(sv, -1);
  }
  if (sv->wm_wanted &&
      (!sv->windows_on || strcmp(sv->windows.backend->name, "river") != 0)) {
    ctui_wm_super_wm_stop(sv);
  }
  if (!want || sv->windows_on) {
    return;
  }
  ctui_wm_windows_init(&sv->windows);
  sv->windows.changed = windows_changed;
  sv->windows.userdata = sv;
  /* river first: it offers foreign-toplevel too, but only its WM can act
   * on windows */
  if (strcmp(want, "river") == 0 ||
      (strcmp(want, "auto") == 0 && ctui_wm_super_wm_river())) {
    sv->windows_on = ctui_wm_super_wm_open(sv) == 0;
  } else if (strcmp(want, "kwin") != 0 &&
             ctui_wm_wltop_open(&sv->windows) == 0) {
    sv->windows_on = 1;
  } else if (strcmp(want, "wlr") != 0) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_kwin_attach(&sv->kwin, &sv->windows);
    sv->windows_on =
        sv->bus && ctui_wm_kwin_bus(&sv->kwin, sv->bus, sv->runtime_dir) == 0;
  }
  if (!sv->windows_on) {
    ctui_wm_windows_free(&sv->windows);
  }
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - window list: %s @ tick %d\n",
            sv->windows_on ? sv->windows.backend->name : "off",
            ctui_tick_advance());
}

/* {"cmd":"window","action","id"}; "menu" opens the app menu */
void ctui_wm_super_window_command(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  if (strcmp(action, "menu") == 0) {
    ctui_wm_super_task_menu(sv, msg);
  } else if (strcmp(action, "do") == 0) {
    ctui_wm_super_window_do(sv, msg);
  } else if (strcmp(ctui_json_str(ctui_json_get(msg, "id"), ""),
                    CTUI_WM_WINDOWS_TERMINAL) == 0) {
    /* the terminal zone's entry (Alt+Tab, a window list): any action
     * but close means go there */
    if (strcmp(action, "close") != 0) {
      ctui_wm_super_terminal_focus(
          sv, ctui_json_int(ctui_json_get(msg, "tab"), 0),
          ctui_json_int(ctui_json_get(msg, "window"), 0),
          ctui_json_int(ctui_json_get(msg, "group"), 0));
    }
  } else if (sv->windows_on) {
    ctui_wm_windows_command(&sv->windows,
                            ctui_json_str(ctui_json_get(msg, "action"), ""),
                            ctui_json_str(ctui_json_get(msg, "id"), ""));
  }
}

/* --- media players (MPRIS) --- */

void ctui_wm_super_media_send(SUPER *sv, int client) {
  CTUI_BUF b = {0};
  ctui_wm_media_json(&sv->media, ctui_wm_super_now_ms(), &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "media", b.s);
    ctui_wm_super_nodes_changed(sv, CTUI_WM_SUPER_NODES_MEDIA);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void media_changed(CTUI_WM_MEDIA *m, void *userdata) {
  (void)m;
  ctui_wm_super_media_send(userdata, -1);
}

/* starts/stops following the players to match the config */
void ctui_wm_super_media_apply(SUPER *sv) {
  if (sv->cfg->media && !sv->media_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_media_init(&sv->media);
    sv->media.changed = media_changed;
    sv->media.userdata = sv;
    sv->media_on = sv->bus && ctui_wm_media_bus(&sv->media, sv->bus) == 0;
  } else if (!sv->cfg->media && sv->media_on) {
    ctui_wm_media_free(&sv->media);
    sv->media_on = 0;
    ctui_wm_super_media_send(sv, -1);
  }
}

/* {"cmd":"media","name","action"} */
void ctui_wm_super_media_command(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  if (sv->media_on) {
    ctui_wm_media_action(&sv->media,
                         ctui_json_str(ctui_json_get(msg, "name"), ""),
                         ctui_json_str(ctui_json_get(msg, "action"), ""));
  }
}

/* --- volume (pactl) --- */

void ctui_wm_super_volume_send(SUPER *sv, int client) {
  CTUI_BUF b = {0};
  ctui_wm_volume_json(&sv->volume, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "volume", b.s);
    ctui_wm_super_nodes_changed(sv, CTUI_WM_SUPER_NODES_VOLUME);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void volume_changed(CTUI_WM_VOLUME *v, void *userdata) {
  ctui_wm_super_osd_volume(userdata);
  (void)v;
  ctui_wm_super_volume_send(userdata, -1);
}

/* starts/stops following the audio state to match the config */
void ctui_wm_super_volume_apply(SUPER *sv) {
  if (sv->cfg->volume && !sv->volume_on) {
    ctui_wm_volume_init(&sv->volume);
    sv->volume.changed = volume_changed;
    sv->volume.userdata = sv;
    if (ctui_wm_volume_start(&sv->volume) != 0) {
      ctui_log(E_WRN, "[CTUI_WM:SUPER] - can't run pactl; retrying\n");
    }
    sv->volume_on = 1;
  } else if (!sv->cfg->volume && sv->volume_on) {
    ctui_wm_volume_free(&sv->volume);
    sv->volume_on = 0;
    ctui_wm_super_volume_send(sv, -1);
  }
}

/* a pick from the device list: menu ids are the devices' pulse index + 1
 * (0 is the root), looked up again since the list may have changed */
static void volume_menu_clicked(CTUI_WM_MENU *m, int id, void *userdata) {
  (void)m;
  SUPER *sv = userdata;
  for (int i = 0; sv->volume_on && i < sv->volume.count; i++) {
    const CTUI_WM_AUDIO *a = &sv->volume.items[i];
    if ((int)a->kind == sv->volume_menu_kind && (int)a->index + 1 == id) {
      ctui_wm_volume_command(&sv->volume, "default",
                             a->kind == CTUI_WM_AUDIO_SINK ? "sink" : "source",
                             a->name, 0, 0);
      return;
    }
  }
}

/* {"cmd":"volume","action":"menu","kind":"sink"|"source", + the click}:
 * that kind's devices to pick the default from, where the click was */
static void volume_menu(SUPER *sv, const CTUI_JSON *msg) {
  const char *kind = ctui_json_str(ctui_json_get(msg, "kind"), "");
  int k = strcmp(kind, "sink") == 0     ? CTUI_WM_AUDIO_SINK
          : strcmp(kind, "source") == 0 ? CTUI_WM_AUDIO_SOURCE
                                        : -1;
  char key[32];
  snprintf(key, sizeof key, "volume:%s", kind);
  ctui_wm_super_menu_click_from(sv, msg);
  if (k < 0 || ctui_wm_super_menu_anchor(sv, key) != 0) {
    return;
  }
  sv->volume_menu_kind = k;
  sv->menu.clicked = volume_menu_clicked;
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(
      &sv->menu, key, k == CTUI_WM_AUDIO_SINK ? "Output" : "Input");
  for (int i = 0; i < sv->volume.count; i++) {
    const CTUI_WM_AUDIO *a = &sv->volume.items[i];
    if ((int)a->kind == k) {
      CTUI_WM_MENU_NODE *n = ctui_wm_menu_node_add(root, (int)a->index + 1);
      n->label = strdup(a->label);
      n->toggle = CTUI_WM_MENU_TOGGLE_RADIO;
      n->state = a->is_default;
    }
  }
  ctui_wm_menu_loaded(&sv->menu);
}

/* {"cmd":"volume","action","kind","key","value","max"} */
void ctui_wm_super_volume_command(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  if (sv->volume_on &&
      strcmp(ctui_json_str(ctui_json_get(msg, "action"), ""), "menu") == 0) {
    volume_menu(sv, msg);
  } else if (sv->volume_on) {
    sv->volume_cmd_at = ctui_wm_super_now_ms();
    ctui_wm_volume_command(&sv->volume,
                           ctui_json_str(ctui_json_get(msg, "action"), ""),
                           ctui_json_str(ctui_json_get(msg, "kind"), ""),
                           ctui_json_str(ctui_json_get(msg, "key"), ""),
                           ctui_json_int(ctui_json_get(msg, "value"), 0),
                           ctui_json_int(ctui_json_get(msg, "max"), 0));
  }
}

/* --- network (NetworkManager) --- */

void ctui_wm_super_network_send(SUPER *sv, int client) {
  CTUI_BUF b = {0};
  ctui_wm_network_json(&sv->network, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "network", b.s);
    sv->network_dirty = 0;
    sv->network_sent_ms = ctui_wm_super_now_ms();
    if (sv->vpn_on) {
      ctui_wm_super_vpn_send(sv, -2); /* only if its tunnels moved */
    }
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void network_changed(CTUI_WM_NETWORK *n, void *userdata) {
  (void)n;
  SUPER *sv = userdata;
  sv->network_dirty = 1;
}

/* ms until an owed snapshot may go out (-1: none owed) */
long ctui_wm_super_network_due(const SUPER *sv, long now) {
  if (!sv->network_dirty) {
    return -1;
  }
  long at = sv->network_sent_ms + CTUI_WM_NETWORK_MIN_MS;
  return at > now ? at - now : 0;
}

/* starts/stops following NetworkManager to match the config */
void ctui_wm_super_network_apply(SUPER *sv) {
  int want = sv->cfg->network || sv->cfg->vpn;
  if (want && !sv->network_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    ctui_wm_network_init(&sv->network);
    sv->network.changed = network_changed;
    sv->network.userdata = sv;
    sv->network_on =
        sv->sysbus && ctui_wm_network_bus(&sv->network, sv->sysbus) == 0;
  } else if (!want && sv->network_on) {
    ctui_wm_network_free(&sv->network);
    sv->network_on = 0;
    ctui_wm_super_network_send(sv, -1);
  }
}

/* {"cmd":"network","action","ssid","device","value"} */
void ctui_wm_super_network_command(SUPER *sv, int client,
                                   const CTUI_JSON *msg) {
  (void)client;
  if (sv->network_on) {
    ctui_wm_network_command(&sv->network,
                            ctui_json_str(ctui_json_get(msg, "action"), ""),
                            ctui_json_str(ctui_json_get(msg, "ssid"), ""),
                            ctui_json_str(ctui_json_get(msg, "device"), ""),
                            ctui_json_int(ctui_json_get(msg, "value"), 0));
  }
}

/* --- the VPN (Mullvad) --- */

/* client: one hub client, -1 everyone, -2 everyone if the WireGuard
 * tunnels changed since the last snapshot */
void ctui_wm_super_vpn_send(SUPER *sv, int client) {
  CTUI_BUF wg = {0};
  if (sv->network_on) {
    ctui_buf_add(&wg, "\"wireguard\":", 12);
    ctui_wm_network_wireguard_json(&sv->network, &wg);
  }
  int moved = strcmp(wg.s ? wg.s : "", sv->wg_sent ? sv->wg_sent : "") != 0;
  if (client == -2 && !moved) {
    free(wg.s);
    return;
  }
  if (client < 0) {
    free(sv->wg_sent);
    sv->wg_sent = wg.s ? strdup(wg.s) : NULL;
  }
  CTUI_BUF b = {0};
  ctui_wm_vpn_json_with(&sv->vpn, wg.s, &b);
  free(wg.s);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "vpn", b.s);
    ctui_wm_super_nodes_changed(sv, CTUI_WM_SUPER_NODES_VPN);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void vpn_changed(CTUI_WM_VPN *v, void *userdata) {
  (void)v;
  ctui_wm_super_vpn_send(userdata, -1);
}

/* starts/stops following Mullvad to match the config */
void ctui_wm_super_vpn_apply(SUPER *sv) {
  if (sv->cfg->vpn && !sv->vpn_on) {
    ctui_wm_vpn_init(&sv->vpn);
    sv->vpn.changed = vpn_changed;
    sv->vpn.userdata = sv;
    sv->vpn_on = 1;
    if (ctui_wm_vpn_start(&sv->vpn) == 0) {
      if (!sv->sysbus) {
        sv->sysbus = ctui_wm_bus_open_system();
      }
      if (!sv->sysbus || ctui_wm_vpn_bus(&sv->vpn, sv->sysbus) != 0) {
        ctui_wm_vpn_daemon(&sv->vpn, "missing", ctui_wm_super_now_ms());
      }
    }
  } else if (!sv->cfg->vpn && sv->vpn_on) {
    ctui_wm_vpn_free(&sv->vpn);
    sv->vpn_on = 0;
    ctui_wm_super_vpn_send(sv, -1);
    free(sv->wg_sent);
    sv->wg_sent = NULL;
  }
}

/* a .conf named by the popup: "~/" is home; at most 64 KiB */
static char *read_conf(const char *path, size_t *len) {
  char full[4096];
  const char *home = getenv("HOME");
  if (path[0] == '~' && path[1] == '/' && home) {
    snprintf(full, sizeof full, "%s/%s", home, path + 2);
  } else {
    snprintf(full, sizeof full, "%s", path);
  }
  FILE *f = full[0] == '/' ? fopen(full, "rb") : NULL;
  if (!f) {
    return NULL;
  }
  size_t cap = 64 * 1024;
  char *text = malloc(cap + 1);
  *len = text ? fread(text, 1, cap + 1, f) : 0;
  fclose(f);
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
static void wireguard_command(SUPER *sv, const char *action,
                              const CTUI_JSON *msg) {
  if (!sv->network_on) {
    return;
  }
  const char *name = ctui_json_str(ctui_json_get(msg, "name"), "");
  if (strcmp(action, "wg-import") != 0) {
    ctui_wm_network_wireguard(&sv->network, action, name, NULL, 0, NULL);
    return;
  }
  const struct passwd *pw = getpwuid(getuid());
  const char *user = pw ? pw->pw_name : "";
  const CTUI_JSON *conf = ctui_json_get(msg, "conf");
  if (conf && conf->type == CTUI_JSON_STRING) {
    const char *text = ctui_json_str(conf, "");
    ctui_wm_network_wireguard(&sv->network, action, name, text, strlen(text),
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
    ctui_wm_network_set(&sv->network.wg_message, why);
    ctui_wm_super_vpn_send(sv, -1);
    return;
  }
  ctui_wm_network_wireguard(&sv->network, action, name[0] ? name : fallback,
                            text, len, user);
  /* the private key: not left in freed memory */
  explicit_bzero(text, len);
  free(text);
}

/* {"cmd":"vpn","action","country","city","hostname"} */
void ctui_wm_super_vpn_command(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  if (sv->vpn_on && strncmp(action, "wg-", 3) == 0) {
    wireguard_command(sv, action, msg);
    return;
  }
  if (sv->vpn_on) {
    ctui_wm_vpn_command(&sv->vpn,
                        ctui_json_str(ctui_json_get(msg, "action"), ""),
                        ctui_json_str(ctui_json_get(msg, "country"), ""),
                        ctui_json_str(ctui_json_get(msg, "city"), ""),
                        ctui_json_str(ctui_json_get(msg, "hostname"), ""));
  }
}

/* --- batteries and the power profile (UPower) --- */

void ctui_wm_super_battery_send(SUPER *sv, int client) {
  CTUI_BUF b = {0};
  ctui_wm_battery_json(&sv->battery, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "battery", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

/* the kernel's id for this boot ("" if unreadable) */
static void boot_id(char *out, size_t cap) {
  out[0] = '\0';
  FILE *f = fopen("/proc/sys/kernel/random/boot_id", "r");
  if (f) {
    if (fgets(out, (int)cap, f)) {
      out[strcspn(out, "\n")] = '\0';
    }
    fclose(f);
  }
}

static void block_path(const SUPER *sv, char *out, size_t cap) {
  snprintf(out, cap, "%s/block.json", sv->state_dir);
}

static void battery_changed(CTUI_WM_BATTERY *b, void *userdata) {
  SUPER *sv = userdata;
  if (b->block != sv->block_saved) {
    char path[4200], boot[64];
    block_path(sv, path, sizeof path);
    boot_id(boot, sizeof boot);
    if (ctui_wm_battery_block_save(path, b->block, boot) == 0) {
      sv->block_saved = b->block;
    }
  }
  ctui_wm_super_battery_send(sv, -1);
}

/* starts/stops following UPower to match the config */
void ctui_wm_super_battery_apply(SUPER *sv) {
  if (sv->cfg->battery && !sv->battery_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    ctui_wm_battery_init(&sv->battery);
    sv->battery.changed = battery_changed;
    sv->battery.userdata = sv;
    sv->battery_on =
        sv->sysbus && ctui_wm_battery_bus(&sv->battery, sv->sysbus) == 0;
    /* the sleep/lock block is powerdevil's, on the session bus */
    if (sv->battery_on && !sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    if (sv->battery_on && sv->bus) {
      ctui_wm_battery_session(&sv->battery, sv->bus);
    }
    /* switched on before a restart or re-exec (this boot): take it back */
    char path[4200], boot[64];
    block_path(sv, path, sizeof path);
    boot_id(boot, sizeof boot);
    sv->block_saved = ctui_wm_battery_block_load(path, boot);
    if (sv->battery_on && sv->block_saved) {
      ctui_wm_battery_want_block(&sv->battery);
    }
  } else if (!sv->cfg->battery && sv->battery_on) {
    ctui_wm_battery_free(&sv->battery);
    sv->battery_on = 0;
    ctui_wm_super_battery_send(sv, -1);
  }
}

/* --- idle handling --- */

static int idle_blocked(void *userdata) {
  SUPER *sv = userdata;
  return sv->battery_on && sv->battery.block;
}

/* starts/stops idle handling to match the config; a changed "idle" starts
 * it over (its timers too) */
void ctui_wm_super_idle_apply(SUPER *sv) {
  const CTUI_WM_IDLE_CFG *ic = &sv->cfg->idle;
  CTUI_BUF now = {0};
  if (ic->enabled) {
    ctui_json_write(&now, ic->settings);
  }
  if (sv->idle_on && (!ic->enabled || strcmp(now.s, sv->idle_settings) != 0)) {
    ctui_wm_idle_close(&sv->idle);
    sv->idle_on = 0;
    free(sv->idle_settings);
    sv->idle_settings = NULL;
  }
  if (ic->enabled && !sv->idle_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    const char *desktop = getenv("XDG_CURRENT_DESKTOP");
    if (desktop && strstr(desktop, "KDE")) {
      ctui_log(E_WRN, "[CTUI_WM:IDLE] - on KDE, powerdevil handles idleness "
                      "too: both will act\n");
    }
    sv->idle.blocked = idle_blocked;
    sv->idle.userdata = sv;
    sv->idle.self_exe = sv->self_exe;
    sv->idle.config_path = sv->config_path;
    sv->idle_on = ctui_wm_idle_open(&sv->idle, ic, sv->sysbus) == 0;
    if (sv->idle_on) {
      sv->idle_settings = now.s;
      now.s = NULL;
    }
  }
  free(now.s);
}

/* {"cmd":"battery","action":"profile"|"brightness"|"block",...} */
void ctui_wm_super_battery_command(SUPER *sv, int client,
                                   const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  if (sv->battery_on && strcmp(action, "profile") == 0) {
    ctui_wm_battery_set_profile(&sv->battery,
                                ctui_json_str(ctui_json_get(msg, "value"), ""));
  } else if (sv->battery_on && strcmp(action, "brightness") == 0 &&
             sv->psvc[0] && sv->psvc[0]->command &&
             sv->psvc[0]->command(sv->psvc[0], msg)) {
    /* one of the lights' rows */
  } else if (sv->battery_on && strcmp(action, "brightness") == 0) {
    /* "delta": a wheel step, from wherever the last one left it */
    const char *display = ctui_json_str(ctui_json_get(msg, "display"), "");
    const CTUI_JSON *delta = ctui_json_get(msg, "delta");
    if (delta) {
      ctui_wm_brightness_step(&sv->battery.brightness, display,
                              ctui_json_int(delta, 0));
    } else {
      ctui_wm_brightness_set(&sv->battery.brightness, display,
                             ctui_json_int(ctui_json_get(msg, "value"), 0));
    }
  } else if (sv->battery_on && strcmp(action, "block") == 0) {
    ctui_wm_battery_set_block(&sv->battery,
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

static const CTUI_JSON *psvc_config(const SUPER *sv, int i) {
  return i == 0 ? sv->cfg->lights : i == 1 ? sv->cfg->mouse : sv->cfg->keyboard;
}

/* the lights' brightness rows */
static void psvc_rows(CTUI_BUF *out, int *n, void *userdata) {
  SUPER *sv = userdata;
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (sv->psvc[i] && sv->psvc[i]->displays) {
      sv->psvc[i]->displays(sv->psvc[i], out, n);
    }
  }
}

/* the mice's extras by their batteries */
static void psvc_extras(CTUI_BUF *out, int *n, void *userdata) {
  SUPER *sv = userdata;
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (sv->psvc[i] && sv->psvc[i]->extras) {
      sv->psvc[i]->extras(sv->psvc[i], out, n);
    }
  }
}

static void psvc_changed(CTUI_WM_SERVICE *s, void *userdata) {
  (void)s;
  SUPER *sv = userdata;
  if (sv->battery_on) {
    ctui_wm_super_battery_send(sv, -1);
  }
}

/* the battery snapshot's hooks, while it's followed */
static void psvc_hook(SUPER *sv) {
  int any = 0;
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    any |= sv->psvc[i] != NULL;
  }
  sv->battery.brightness.more = sv->battery_on && any ? psvc_rows : NULL;
  sv->battery.brightness.more_data = sv;
  sv->battery.extras = sv->battery_on && any ? psvc_extras : NULL;
  sv->battery.extras_data = sv;
}

static void psvc_stop_one(SUPER *sv, int i) {
  if (sv->psvc[i]) {
    sv->psvc[i]->free(sv->psvc[i]);
    sv->psvc[i] = NULL;
  }
  free(sv->psvc_settings[i]);
  sv->psvc_settings[i] = NULL;
}

void ctui_wm_super_psvc_stop(SUPER *sv) {
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    psvc_stop_one(sv, i);
  }
  sv->battery.brightness.more = NULL;
  sv->battery.extras = NULL;
}

/* starts a service when its object is there, stops it when it's gone, and
 * starts it over when it changed */
static void psvc_apply_one(SUPER *sv, int i) {
  const CTUI_JSON *cfg = psvc_config(sv, i);
  CTUI_BUF now = {0};
  if (cfg) {
    ctui_json_write(&now, cfg);
  }
  if (sv->psvc_settings[i] && now.s &&
      strcmp(sv->psvc_settings[i], now.s) == 0) {
    free(now.s);
    return;
  }
  int had = sv->psvc[i] != NULL;
  psvc_stop_one(sv, i);
  if (!cfg) {
    if (had) {
      psvc_hook(sv);
      psvc_changed(NULL, sv);
    }
    return;
  }
  sv->psvc_settings[i] = now.s;
  char err[512];
  const CTUI_WM_PLUGIN *p =
      ctui_wm_plugin_load(PSERVICES[i].plugin, sv->cfg, err, sizeof err);
  if (!p || !p->service) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s: %s\n", PSERVICES[i].key,
              p ? "the plugin has no service" : err);
    return;
  }
  sv->psvc[i] = p->service(sv->cfg, ctui_wm_super_now_ms(), err, sizeof err);
  if (!sv->psvc[i]) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - %s\n", err);
    return;
  }
  sv->psvc[i]->changed = psvc_changed;
  sv->psvc[i]->userdata = sv;
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - %s: on%s @ tick %d\n", PSERVICES[i].key,
            sv->battery_on ? "" : " (no \"battery\": nothing shows it)",
            ctui_tick_advance());
}

void ctui_wm_super_psvc_apply(SUPER *sv) {
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    psvc_apply_one(sv, i);
  }
  psvc_hook(sv);
}

/* {"cmd":"lights"|"mouse"|"keyboard",...} */
void ctui_wm_super_psvc_command(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *cmd = ctui_json_str(ctui_json_get(msg, "cmd"), "");
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (strcmp(cmd, PSERVICES[i].cmd) == 0 && sv->psvc[i] &&
        sv->psvc[i]->command) {
      sv->psvc[i]->command(sv->psvc[i], msg);
    }
  }
}

/* --- bluetooth (bluez) --- */

void ctui_wm_super_bluetooth_send(SUPER *sv, int client) {
  CTUI_BUF b = {0};
  ctui_wm_bluetooth_json(&sv->bluetooth, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "bluetooth", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void bluetooth_changed(CTUI_WM_BLUETOOTH *bt, void *userdata) {
  (void)bt;
  ctui_wm_super_bluetooth_send(userdata, -1);
}

/* starts/stops following bluez to match the config */
void ctui_wm_super_bluetooth_apply(SUPER *sv) {
  if (sv->cfg->bluetooth && !sv->bluetooth_on) {
    if (!sv->sysbus) {
      sv->sysbus = ctui_wm_bus_open_system();
    }
    ctui_wm_bluetooth_init(&sv->bluetooth);
    sv->bluetooth.changed = bluetooth_changed;
    sv->bluetooth.userdata = sv;
    sv->bluetooth_on =
        sv->sysbus && ctui_wm_bluetooth_bus(&sv->bluetooth, sv->sysbus) == 0;
  } else if (!sv->cfg->bluetooth && sv->bluetooth_on) {
    ctui_wm_bluetooth_free(&sv->bluetooth);
    sv->bluetooth_on = 0;
    ctui_wm_super_bluetooth_send(sv, -1);
  }
}

/* {"cmd":"bluetooth","action","address","value"} */
void ctui_wm_super_bluetooth_command(SUPER *sv, int client,
                                     const CTUI_JSON *msg) {
  (void)client;
  if (sv->bluetooth_on) {
    ctui_wm_bluetooth_command(
        &sv->bluetooth, ctui_json_str(ctui_json_get(msg, "action"), ""),
        ctui_json_str(ctui_json_get(msg, "address"), ""),
        ctui_json_int(ctui_json_get(msg, "value"), 0), ctui_wm_super_now_ms());
  }
}
