/* the window menu (river: a right click on a window's title bar) and
 * window actions from elsewhere (`ctui-wm window ACTION`): both hand a key
 * action ("fullscreen", "zone main", ...) to the WM, which runs it as if
 * its key was pressed on that window. Also the terminal zone's tab menu
 * (a right click on its tab strip), run against the zone's kitty */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "mux.h"

#include <stdlib.h>
#include <string.h>

/* zones smaller than this share of the screen either way aren't offered
 * to fill (bars, docks, a backdrop's borders) */
#define WINMENU_ZONE_MIN_PCT 25

enum {
  WINMENU_MINIMIZE = 1,
  WINMENU_MAXIMIZE,
  WINMENU_FULLSCREEN,
  WINMENU_OUTPUT,
  WINMENU_CLOSE,
  WINMENU_SEP,
  WINMENU_ZONES,      /* the "Fill zone" submenu */
  WINMENU_ZONE = 100, /* + the zone's index on its screen */
};

static const char *const ACTIONS[] = {
    [WINMENU_MINIMIZE] = "minimize", [WINMENU_MAXIMIZE] = "maximize",
    [WINMENU_FULLSCREEN] = "fullscreen", [WINMENU_OUTPUT] = "output",
    [WINMENU_CLOSE] = "close",
};

/* {"wm":"do","id","do"} to the WM; id "" = its focused window */
static void wm_do(SUPER *sv, const char *id, const char *action) {
  if (ctui_wm_hub_count(sv->hub, "wm") == 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WINMENU] - no window manager for \"%s\"\n",
              action);
    return;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"wm\":\"do\",\"id\":");
  ctui_wm_json_quote(&b, id);
  ctui_wm_buf_printf(&b, ",\"do\":");
  ctui_wm_json_quote(&b, action);
  ctui_wm_buf_add(&b, "}", 1);
  ctui_wm_hub_broadcast(sv->hub, "wm", b.s);
  free(b.s);
}

static const CTUI_WM_SCREEN *find_screen(const SUPER *sv, const char *name) {
  for (int i = 0; i < sv->cfg->screen_count; i++) {
    if (strcmp(sv->cfg->screens[i].name, name) == 0) {
      return &sv->cfg->screens[i];
    }
  }
  return NULL;
}

/* zone i of screen is big enough to fill with a window */
static int zone_fillable(const SUPER *sv, const CTUI_WM_SCREEN *s, int i) {
  int w = 0, h = 0;
  for (int k = 0; k < sv->known_count; k++) {
    if (strcmp(sv->known[k].name, s->name) == 0) {
      w = sv->known[k].width, h = sv->known[k].height;
    }
  }
  if (w <= 0 || h <= 0) {
    return 0;
  }
  CTUI_WM_RECT r = ctui_wm_zone_rect(&s->zones[i], w, h);
  return r.w * 100 >= w * WINMENU_ZONE_MIN_PCT &&
         r.h * 100 >= h * WINMENU_ZONE_MIN_PCT;
}

static void clicked(CTUI_WM_MENU *m, int id, void *userdata) {
  (void)m;
  SUPER *sv = userdata;
  if (id >= WINMENU_ZONE) {
    const CTUI_WM_SCREEN *s = find_screen(sv, sv->menu_screen);
    if (s && id - WINMENU_ZONE < s->zone_count) {
      char action[96];
      snprintf(action, sizeof action, "zone %s",
               s->zones[id - WINMENU_ZONE].name);
      wm_do(sv, sv->winmenu_id, action);
    }
  } else if (id > 0 && id <= WINMENU_CLOSE) {
    wm_do(sv, sv->winmenu_id, ACTIONS[id]);
  }
}

static CTUI_WM_MENU_NODE *item(CTUI_WM_MENU_NODE *parent, int id,
                               const char *label, const char *icon) {
  CTUI_WM_MENU_NODE *n = ctui_wm_menu_node_add(parent, id);
  n->label = strdup(label);
  n->icon_name = icon ? strdup(icon) : NULL;
  return n;
}

/* {"cmd":"window-menu","id","output","x","y","fullscreen","floating"}
 * from the WM: the menu at x/y (logical px) on output */
void ctui_wm_super_window_menu(SUPER *sv, int client, const CTUI_WM_JSON *msg) {
  (void)client;
  static const char KEY[] = "window";
  const char *id = ctui_wm_json_str(ctui_wm_json_get(msg, "id"), "");
  const char *output = ctui_wm_json_str(ctui_wm_json_get(msg, "output"), "");
  if (sv->menu.open && strcmp(sv->menu.key, KEY) == 0) {
    ctui_wm_menu_close(&sv->menu);
    return;
  }
  snprintf(sv->winmenu_id, sizeof sv->winmenu_id, "%s", id);
  sv->menu.changed = ctui_wm_super_menu_changed;
  sv->menu.userdata = sv;
  sv->menu_center = 2;
  sv->menu_x = ctui_wm_json_int(ctui_wm_json_get(msg, "x"), 0);
  sv->menu_y = ctui_wm_json_int(ctui_wm_json_get(msg, "y"), 0);
  snprintf(sv->menu_screen, sizeof sv->menu_screen, "%s", output);
  sv->menu_not_before = 0;
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&sv->menu, KEY, "Window");
  sv->menu.clicked = clicked;
  sv->menu.up = 0;
  sv->menu.anchor_y = 0;
  sv->menu.cell_h = 0;
  int fullscreen = ctui_wm_json_bool(ctui_wm_json_get(msg, "fullscreen"), 0);
  int floating = ctui_wm_json_bool(ctui_wm_json_get(msg, "floating"), 0);
  item(root, WINMENU_MINIMIZE, "Minimize", "window-minimize");
  item(root, WINMENU_MAXIMIZE, floating ? "Maximize" : "Float",
       floating ? "window-maximize" : "window-restore");
  item(root, WINMENU_FULLSCREEN, fullscreen ? "Leave fullscreen" : "Fullscreen",
       fullscreen ? "view-restore" : "view-fullscreen");
  const CTUI_WM_SCREEN *s = find_screen(sv, output);
  CTUI_WM_MENU_NODE *zones = NULL;
  for (int i = 0; s && i < s->zone_count; i++) {
    if (!zone_fillable(sv, s, i)) {
      continue;
    }
    if (!zones) {
      zones = item(root, WINMENU_ZONES, "Fill zone", "view-split-left-right");
      zones->submenu = 1;
    }
    item(zones, WINMENU_ZONE + i, s->zones[i].name, NULL);
  }
  if (sv->known_count > 1) {
    item(root, WINMENU_OUTPUT, "To the next monitor", "go-next");
  }
  ctui_wm_menu_node_add(root, WINMENU_SEP)->separator = 1;
  item(root, WINMENU_CLOSE, "Close", "window-close");
  ctui_wm_menu_loaded(&sv->menu);
}

/* {"cmd":"window","action":"do","do","id"?}: a key action on a window (the
 * focused one without an id) */
void ctui_wm_super_window_do(SUPER *sv, const CTUI_WM_JSON *msg) {
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "do"), "");
  if (*action) {
    wm_do(sv, ctui_wm_json_str(ctui_wm_json_get(msg, "id"), ""), action);
  }
}

/* --- a terminal zone's tab menu --- */

enum {
  TABMENU_NEW = 1,
  TABMENU_CLOSE,
  TABMENU_SEP,
  TABMENU_ARRANGE,        /* the "Arrange as" submenu */
  TABMENU_LAYOUT = 100,   /* + the index in ctui_wm_mux_layouts */
};

static const char *const LAYOUT_LABELS[] = {
    "Halves (left | right)", "Stack (top / bottom)",
    "Two thirds | one third", "Quarters", NULL};

static void tab_clicked(CTUI_WM_MENU *m, int id, void *userdata) {
  (void)m;
  SUPER *sv = userdata;
  char screen[64], zone[64];
  if (sscanf(sv->tabmenu_zone, "%63[^/]/%63s", screen, zone) != 2) {
    return;
  }
  CTUI_WM_KITTY k = {0};
  snprintf(k.path, sizeof k.path, "%s", ctui_wm_zone_socket(screen, zone));
  CTUI_WM_MUX mux;
  if (ctui_wm_mux_load(&mux, &k) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - tab menu: %s isn't answering\n",
              sv->tabmenu_zone);
    return;
  }
  if (id == TABMENU_NEW) {
    ctui_wm_mux_new_tab(&k, &mux, NULL, NULL);
  } else if (id == TABMENU_CLOSE) {
    ctui_wm_kitty_match(&k, "close-tab", "id", sv->tabmenu_tab, 0);
  } else if (id >= TABMENU_LAYOUT) {
    int n = 0;
    while (ctui_wm_mux_layouts[n]) {
      n++;
    }
    /* the strip switched to the tab on the click; still that one? */
    CTUI_WM_MUX_TAB *t = ctui_wm_mux_active_tab(&mux);
    if (id - TABMENU_LAYOUT < n && t && t->id == sv->tabmenu_tab) {
      ctui_wm_mux_arrange(&k, &mux, ctui_wm_mux_layouts[id - TABMENU_LAYOUT]);
    }
  }
  ctui_wm_mux_free(&mux);
}

/* {"cmd":"tab","action":"menu","zone","tab","col","row","cols","rows",
 * "xpixel","ypixel"}: the strip's own cells, the menu goes below them.
 * "repair": see ctui_wm_super_strip_repair() */
void ctui_wm_super_tab_command(SUPER *sv, int client, const CTUI_WM_JSON *msg) {
  (void)client;
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  if (strcmp(action, "repair") == 0) {
    ctui_wm_super_strip_repair(sv, msg);
    return;
  }
  if (strcmp(action, "menu") != 0) {
    return;
  }
  ctui_wm_super_menu_click_from(sv, msg);
  const CTUI_WM_SCREEN *s = find_screen(sv, sv->click.screen);
  const CTUI_WM_ZONE *z = NULL;
  for (int i = 0; s && i < s->zone_count; i++) {
    if (strcmp(s->zones[i].name, sv->click.zone) == 0) {
      z = &s->zones[i];
    }
  }
  if (!z || strcmp(ctui_wm_json_str(ctui_wm_json_get(z->content, "widget"),
                                    ""),
                   "terminal") != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - tab menu: %s/%s is no terminal zone\n",
              sv->click.screen, sv->click.zone);
    return;
  }
  char key[160];
  snprintf(key, sizeof key, "tab:%s/%s", sv->click.screen, sv->click.zone);
  if (ctui_wm_super_menu_anchor(sv, key) != 0) {
    return;
  }
  const CHILD *host =
      ctui_wm_super_find_child(sv, sv->click.screen, sv->click.zone);
  sv->menu.up = 0;
  sv->menu.anchor_y = host->rect.y + (sv->click.row + 1) * sv->menu.cell_h;
  snprintf(sv->tabmenu_zone, sizeof sv->tabmenu_zone, "%s/%s",
           sv->click.screen, sv->click.zone);
  sv->tabmenu_tab = ctui_wm_json_int(ctui_wm_json_get(msg, "tab"), 0);
  sv->menu.clicked = tab_clicked;
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&sv->menu, key, "Tab");
  CTUI_WM_MENU_NODE *arrange =
      item(root, TABMENU_ARRANGE, "Arrange as", "view-split-left-right");
  arrange->submenu = 1;
  for (int i = 0; ctui_wm_mux_layouts[i] && LAYOUT_LABELS[i]; i++) {
    item(arrange, TABMENU_LAYOUT + i, LAYOUT_LABELS[i], NULL);
  }
  item(root, TABMENU_NEW, "New tab", "tab-new");
  ctui_wm_menu_node_add(root, TABMENU_SEP)->separator = 1;
  item(root, TABMENU_CLOSE, "Close tab", "tab-close");
  ctui_wm_menu_loaded(&sv->menu);
}
