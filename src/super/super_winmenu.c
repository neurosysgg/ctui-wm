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
    [WINMENU_MINIMIZE] = "minimize",     [WINMENU_MAXIMIZE] = "maximize",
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
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"wm\":\"do\",\"id\":");
  ctui_json_quote(&b, id);
  ctui_buf_printf(&b, ",\"do\":");
  ctui_json_quote(&b, action);
  ctui_buf_add(&b, "}", 1);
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
void ctui_wm_super_window_menu(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  static const char KEY[] = "window";
  const char *id = ctui_json_str(ctui_json_get(msg, "id"), "");
  const char *output = ctui_json_str(ctui_json_get(msg, "output"), "");
  if (sv->menu.open && strcmp(sv->menu.key, KEY) == 0) {
    ctui_wm_menu_close(&sv->menu);
    return;
  }
  snprintf(sv->winmenu_id, sizeof sv->winmenu_id, "%s", id);
  sv->menu.changed = ctui_wm_super_menu_changed;
  sv->menu.userdata = sv;
  sv->menu_center = 2;
  sv->menu_x = ctui_json_int(ctui_json_get(msg, "x"), 0);
  sv->menu_y = ctui_json_int(ctui_json_get(msg, "y"), 0);
  snprintf(sv->menu_screen, sizeof sv->menu_screen, "%s", output);
  sv->menu_not_before = 0;
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&sv->menu, KEY, "Window");
  sv->menu.clicked = clicked;
  sv->menu.up = 0;
  sv->menu.anchor_y = 0;
  sv->menu.cell_h = 0;
  int fullscreen = ctui_json_bool(ctui_json_get(msg, "fullscreen"), 0);
  int floating = ctui_json_bool(ctui_json_get(msg, "floating"), 0);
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
void ctui_wm_super_window_do(SUPER *sv, const CTUI_JSON *msg) {
  const char *action = ctui_json_str(ctui_json_get(msg, "do"), "");
  if (*action) {
    wm_do(sv, ctui_json_str(ctui_json_get(msg, "id"), ""), action);
  }
}

/* {"cmd":"zone-click","output","x","y"} from the WM: a click gave a zone
 * the keyboard at x/y (logical px on output). In a terminal zone, the
 * pane there gets it (CTUI_WM_CLICK_VAR, the zone's kitty watcher) */
void ctui_wm_super_zone_click(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *output = ctui_json_str(ctui_json_get(msg, "output"), "");
  int x = ctui_json_int(ctui_json_get(msg, "x"), -1);
  int y = ctui_json_int(ctui_json_get(msg, "y"), -1);
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    /* ctui-term focuses the pane under a click itself */
    if (c->parked || c->pid <= 0 || strcmp(c->screen, output) != 0 ||
        !ctui_wm_zone_kitty_terminal(c->cfg) || x < c->rect.x ||
        y < c->rect.y || x >= c->rect.x + c->rect.w ||
        y >= c->rect.y + c->rect.h) {
      continue;
    }
    CTUI_WM_KITTY k;
    memset(&k, 0, sizeof k);
    snprintf(k.path, sizeof k.path, "%s",
             ctui_wm_zone_socket(c->screen, c->zone));
    char var[64];
    snprintf(var, sizeof var, "%s=%d,%d", CTUI_WM_CLICK_VAR, x - c->rect.x,
             y - c->rect.y);
    ctui_wm_kitty_set_var(&k, 0, var);
    ctui_wm_super_terminal_focused(sv);
    return;
  }
}

/* --- a terminal zone's tab menu and group menu --- */

enum {
  TABMENU_NEW = 1,
  TABMENU_CLOSE,
  TABMENU_SEP,
  TABMENU_ARRANGE, /* the "Arrange as" submenu */
  TABMENU_GROUP,   /* with the tab on the left */
  TABMENU_UNGROUP,
  TABMENU_FOLD, /* the group menu's */
  TABMENU_DISSOLVE,
  TABMENU_CLOSE_GROUP,
  TABMENU_RENAME,
  TABMENU_MOVE_LEFT,
  TABMENU_MOVE_RIGHT,
  TABMENU_RENAME_PANES, /* a split tab's header */
  TABMENU_FOLD_PANES,   /* the split tab menu's, like the group menu's */
  TABMENU_UNSPLIT,
  TABMENU_MOVE_TAB_LEFT,
  TABMENU_MOVE_TAB_RIGHT,
  TABMENU_LAYOUT = 100, /* + the index in ctui_wm_mux_layouts */
};

static const char *const LAYOUT_LABELS[] = {
    "Halves (left | right)", "Stack (top / bottom)", "Two thirds | one third",
    "Quarters", NULL};

/* the menu's zone kitty and its state; -1 if it isn't answering */
static int tab_load(const SUPER *sv, CTUI_WM_KITTY *k, CTUI_WM_MUX *mux) {
  char screen[64], zone[64];
  if (sscanf(sv->tabmenu_zone, "%63[^/]/%63s", screen, zone) != 2) {
    return -1;
  }
  memset(k, 0, sizeof *k);
  snprintf(k->path, sizeof k->path, "%s", ctui_wm_zone_socket(screen, zone));
  if (ctui_wm_mux_load(mux, k) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - tab menu: %s isn't answering\n",
              sv->tabmenu_zone);
    return -1;
  }
  return 0;
}

static int in_group(const CTUI_WM_MUX_TAB *t, int group) {
  for (int d = 0; d < t->depth; d++) {
    if (t->groups[d].id == group) {
      return 1;
    }
  }
  return 0;
}

/* the rename prompt's answer: the new name onto the group (still there,
 * in the zone it was asked for), or onto a split tab's header */
static void group_renamed(CTUI_WM_PROMPTS *p, unsigned id,
                          const char *const *values, void *userdata) {
  SUPER *sv = userdata;
  char screen[64], zone[64];
  CTUI_WM_KITTY k;
  CTUI_WM_MUX mux;
  memset(&k, 0, sizeof k);
  /* an empty name: a group keeps its old one, a tab gets its shell's */
  if (values && (values[0][0] || !sv->group_rename.group) &&
      sscanf(sv->group_rename.zone, "%63[^/]/%63s", screen, zone) == 2) {
    snprintf(k.path, sizeof k.path, "%s", ctui_wm_zone_socket(screen, zone));
    if (ctui_wm_mux_load(&mux, &k) == 0) {
      const CTUI_WM_MUX_TAB *t = NULL;
      for (int i = 0; i < mux.tab_count; i++) {
        t = mux.tabs[i].id == sv->group_rename.tab ? &mux.tabs[i] : t;
      }
      if (sv->group_rename.group) {
        ctui_wm_mux_rename(&k, &mux, sv->group_rename.group, values[0]);
      } else if (t) {
        ctui_wm_mux_rename_tab(&k, t, values[0]);
      }
      ctui_wm_mux_free(&mux);
    }
  }
  if (values) {
    ctui_wm_super_zone_focus_later(sv, sv->group_rename.zone,
                                   CTUI_WM_SUPER_REFOCUS_MS);
  }
  ctui_wm_prompts_remove(p, id);
  sv->group_rename.prompt = 0;
}

/* asks for group's new name (a prompt popup, the old name to edit); group
 * 0: tab's (its panes header's if split) */
static void group_rename_ask(SUPER *sv, const CTUI_WM_MUX *mux, int group,
                             int tab) {
  const char *name = NULL, *title = "Rename group";
  for (int i = 0; !group && !name && i < mux->tab_count; i++) {
    if (mux->tabs[i].id == tab) {
      name = ctui_wm_mux_tab_name(&mux->tabs[i]);
      title = mux->tabs[i].panes >= 2 ? "Rename split tab" : "Rename tab";
    }
  }
  for (int i = 0; group && !name && i < mux->tab_count; i++) {
    for (int d = 0; d < mux->tabs[i].depth; d++) {
      if (mux->tabs[i].groups[d].id == group) {
        name = mux->tabs[i].groups[d].name;
      }
    }
  }
  if (!name) {
    return;
  }
  if (sv->group_rename.prompt) {
    /* one at a time: the one still open gives way */
    ctui_wm_prompts_remove(&sv->prompts, sv->group_rename.prompt);
  }
  snprintf(sv->group_rename.zone, sizeof sv->group_rename.zone, "%s",
           sv->tabmenu_zone);
  sv->group_rename.group = group;
  sv->group_rename.tab = tab;
  sv->group_rename.prompt =
      ctui_wm_prompts_add(&sv->prompts, title, "", "Rename", group_renamed, sv);
  ctui_wm_prompts_field(&sv->prompts, sv->group_rename.prompt, "Name", name, 0);
  ctui_wm_prompts_touch(&sv->prompts);
}

static void tab_clicked(CTUI_WM_MENU *m, int id, void *userdata) {
  (void)m;
  SUPER *sv = userdata;
  CTUI_WM_KITTY k;
  CTUI_WM_MUX mux;
  if (tab_load(sv, &k, &mux) != 0) {
    return;
  }
  /* the strip switched to the tab on the click; still that one? */
  CTUI_WM_MUX_TAB *t = ctui_wm_mux_active_tab(&mux);
  int same = t && t->id == sv->tabmenu_tab;
  int n = 0;
  while (ctui_wm_mux_layouts[n]) {
    n++;
  }
  if (id == TABMENU_NEW) {
    ctui_wm_mux_new_tab(&k, &mux, NULL, NULL);
  } else if (id == TABMENU_CLOSE) {
    ctui_wm_kitty_match(&k, "close-tab", "id", sv->tabmenu_tab, 0);
  } else if (id == TABMENU_GROUP && same) {
    ctui_wm_mux_group_left(&k, &mux);
  } else if (id == TABMENU_UNGROUP && same) {
    ctui_wm_mux_ungroup(&k, &mux);
  } else if (id == TABMENU_FOLD) {
    ctui_wm_mux_fold(&k, &mux, sv->tabmenu_group, -1);
  } else if (id == TABMENU_DISSOLVE) {
    ctui_wm_mux_dissolve(&k, &mux, sv->tabmenu_group);
  } else if (id == TABMENU_RENAME) {
    group_rename_ask(sv, &mux, sv->tabmenu_group, 0);
  } else if (id == TABMENU_RENAME_PANES) {
    group_rename_ask(sv, &mux, 0, sv->tabmenu_tab);
  } else if (id == TABMENU_MOVE_LEFT || id == TABMENU_MOVE_RIGHT) {
    ctui_wm_mux_move_group(&k, &mux, sv->tabmenu_group,
                           id == TABMENU_MOVE_LEFT ? -1 : 1);
  } else if (id == TABMENU_FOLD_PANES) {
    for (int i = 0; i < mux.tab_count; i++) {
      if (mux.tabs[i].id == sv->tabmenu_tab) {
        ctui_wm_mux_set_panes(&k, &mux.tabs[i], NULL, -1, NULL);
      }
    }
  } else if (id == TABMENU_UNSPLIT) {
    ctui_wm_mux_unsplit(&k, &mux, sv->tabmenu_tab);
  } else if (id == TABMENU_MOVE_TAB_LEFT || id == TABMENU_MOVE_TAB_RIGHT) {
    ctui_wm_mux_move_tab(&k, &mux, sv->tabmenu_tab,
                         id == TABMENU_MOVE_TAB_LEFT ? -1 : 1);
  } else if (id == TABMENU_CLOSE_GROUP) {
    for (int i = 0; i < mux.tab_count; i++) {
      if (in_group(&mux.tabs[i], sv->tabmenu_group)) {
        ctui_wm_kitty_match(&k, "close-tab", "id", mux.tabs[i].id, 0);
      }
    }
  } else if (id >= TABMENU_LAYOUT && id - TABMENU_LAYOUT < n && same) {
    ctui_wm_mux_arrange(&k, &mux, ctui_wm_mux_layouts[id - TABMENU_LAYOUT]);
  }
  ctui_wm_mux_free(&mux);
  /* the popup took the keyboard from the zone; a rename's prompt keeps it
   * until answered */
  if (id != TABMENU_RENAME && id != TABMENU_RENAME_PANES) {
    ctui_wm_super_zone_focus_later(sv, sv->tabmenu_zone,
                                   CTUI_WM_SUPER_REFOCUS_MS);
  }
}

/* the tab menu's items for tab (the active one) */
static void tab_items(CTUI_WM_MENU_NODE *root, const CTUI_WM_MUX *mux,
                      const CTUI_WM_MUX_TAB *t) {
  CTUI_WM_MENU_NODE *arrange =
      item(root, TABMENU_ARRANGE, "Arrange as", "view-split-left-right");
  arrange->submenu = 1;
  for (int i = 0; ctui_wm_mux_layouts[i] && LAYOUT_LABELS[i]; i++) {
    item(arrange, TABMENU_LAYOUT + i, LAYOUT_LABELS[i], NULL);
  }
  if (t && t->panes >= 2) {
    item(root, TABMENU_RENAME_PANES, "Rename...", "edit-rename");
  }
  item(root, TABMENU_NEW, "New tab", "tab-new");
  if (t && t != &mux->tabs[0]) {
    item(root, TABMENU_GROUP, "Group with the tab on the left", "folder-new");
  }
  if (t && t->depth) {
    char label[96];
    snprintf(label, sizeof label, "Leave %s", t->groups[t->depth - 1].name);
    item(root, TABMENU_UNGROUP, label, "go-up");
  }
  ctui_wm_menu_node_add(root, TABMENU_SEP)->separator = 1;
  item(root, TABMENU_CLOSE, "Close tab", "tab-close");
}

/* a split tab's header menu, shaped like a group's: its panes are its
 * members */
static void split_items(CTUI_WM_MENU_NODE *root, const CTUI_WM_MUX *mux,
                        const CTUI_WM_MUX_TAB *t) {
  if (!t || t->panes < 2) {
    tab_items(root, mux, t);
    return;
  }
  item(root, TABMENU_FOLD_PANES, t->panes_folded ? "Unfold" : "Fold",
       t->panes_folded ? "go-down" : "go-up");
  item(root, TABMENU_RENAME_PANES, "Rename...", "edit-rename");
  int a0, a1, b1;
  if (ctui_wm_mux_plan_move_tab(mux, t->id, -1, &a0, &a1, &b1) == 0) {
    item(root, TABMENU_MOVE_TAB_LEFT, "Move left", "go-previous");
  }
  if (ctui_wm_mux_plan_move_tab(mux, t->id, 1, &a0, &a1, &b1) == 0) {
    item(root, TABMENU_MOVE_TAB_RIGHT, "Move right", "go-next");
  }
  CTUI_WM_MENU_NODE *arrange =
      item(root, TABMENU_ARRANGE, "Arrange as", "view-split-left-right");
  arrange->submenu = 1;
  for (int i = 0; ctui_wm_mux_layouts[i] && LAYOUT_LABELS[i]; i++) {
    item(arrange, TABMENU_LAYOUT + i, LAYOUT_LABELS[i], NULL);
  }
  item(root, TABMENU_UNSPLIT, "Unsplit (panes to tabs)", "edit-undo");
  ctui_wm_menu_node_add(root, TABMENU_SEP)->separator = 1;
  char label[64];
  snprintf(label, sizeof label, "Close its %d panes", t->panes);
  item(root, TABMENU_CLOSE, label, "tab-close");
}

/* the group menu's items for group */
static void group_items(CTUI_WM_MENU_NODE *root, const CTUI_WM_MUX *mux,
                        int group) {
  const CTUI_WM_MUX_GROUP *g = NULL;
  int count = 0;
  for (int i = 0; i < mux->tab_count; i++) {
    for (int d = 0; d < mux->tabs[i].depth; d++) {
      if (mux->tabs[i].groups[d].id == group) {
        g = &mux->tabs[i].groups[d];
        count++;
      }
    }
  }
  if (!g) {
    return;
  }
  item(root, TABMENU_FOLD, g->folded ? "Unfold" : "Fold",
       g->folded ? "go-down" : "go-up");
  item(root, TABMENU_RENAME, "Rename...", "edit-rename");
  int a0, a1, b1;
  if (ctui_wm_mux_plan_move_group(mux, group, -1, &a0, &a1, &b1) == 0) {
    item(root, TABMENU_MOVE_LEFT, "Move left", "go-previous");
  }
  if (ctui_wm_mux_plan_move_group(mux, group, 1, &a0, &a1, &b1) == 0) {
    item(root, TABMENU_MOVE_RIGHT, "Move right", "go-next");
  }
  item(root, TABMENU_DISSOLVE, "Ungroup (keep the tabs)", "edit-undo");
  ctui_wm_menu_node_add(root, TABMENU_SEP)->separator = 1;
  char label[64];
  snprintf(label, sizeof label, "Close its %d tab%s", count,
           count == 1 ? "" : "s");
  item(root, TABMENU_CLOSE_GROUP, label, "tab-close");
}

/* {"cmd":"tab","action":"arrange-menu","socket"} (`ctui-wm ctl
 * arrange-menu`, a key): the tab menu's Arrange as on its own, for the
 * zone with that kitty socket, centered like the other menus a key opens */
/* the zone a `ctui-wm ctl` message's "socket" names, NULL if none */
static const CHILD *ctl_zone(const SUPER *sv, const CTUI_JSON *msg) {
  const char *sock = ctui_json_str(ctui_json_get(msg, "socket"), "");
  for (int i = 0; i < sv->child_count; i++) {
    const CHILD *c = &sv->children[i];
    if (strcmp(ctui_wm_zone_socket(c->screen, c->zone), sock) == 0) {
      return c;
    }
  }
  ctui_logf(E_WRN, "[CTUI_WM:SUPER] - no terminal zone at %s\n", sock);
  return NULL;
}

/* {"cmd":"tab","action":"rename"|"rename-group","socket"} (`ctui-wm ctl
 * rename[-group]`, a key): the rename prompt for the zone's active tab,
 * or its innermost group (the tab if it's in none) */
static void rename_ask(SUPER *sv, const CTUI_JSON *msg, int group) {
  const CHILD *c = ctl_zone(sv, msg);
  if (!c) {
    return;
  }
  snprintf(sv->tabmenu_zone, sizeof sv->tabmenu_zone, "%s/%s", c->screen,
           c->zone);
  CTUI_WM_KITTY k;
  CTUI_WM_MUX mux;
  if (tab_load(sv, &k, &mux) != 0) {
    return;
  }
  const CTUI_WM_MUX_TAB *t = ctui_wm_mux_active_tab(&mux);
  int g = group ? ctui_wm_mux_innermost_group(&mux) : 0;
  if (g || t) {
    group_rename_ask(sv, &mux, g, g ? 0 : t->id);
  }
  ctui_wm_mux_free(&mux);
}

static void arrange_menu(SUPER *sv, const CTUI_JSON *msg) {
  const CHILD *c = ctl_zone(sv, msg);
  if (!c) {
    return;
  }
  char key[160];
  snprintf(key, sizeof key, "arrange:%s/%s", c->screen, c->zone);
  /* pressed again: closes it, whether the popup's focus-out got here
   * first or not */
  if (sv->menu.open && strcmp(sv->menu.key, key) == 0) {
    ctui_wm_menu_close(&sv->menu);
    return;
  }
  if (strcmp(sv->menu_closed_key, key) == 0 &&
      ctui_wm_super_now_ms() - sv->menu_closed_at < 500) {
    return;
  }
  snprintf(sv->tabmenu_zone, sizeof sv->tabmenu_zone, "%s/%s", c->screen,
           c->zone);
  CTUI_WM_KITTY k;
  CTUI_WM_MUX mux;
  if (tab_load(sv, &k, &mux) != 0) {
    return;
  }
  const CTUI_WM_MUX_TAB *t = ctui_wm_mux_active_tab(&mux);
  sv->tabmenu_tab = t ? t->id : 0;
  sv->tabmenu_group = 0;
  ctui_wm_mux_free(&mux);
  sv->menu.changed = ctui_wm_super_menu_changed;
  sv->menu.userdata = sv;
  sv->menu_center = 1;
  snprintf(sv->menu_screen, sizeof sv->menu_screen, "%s", c->screen);
  sv->menu_not_before = 0;
  CTUI_WM_MENU_NODE *root =
      ctui_wm_menu_open_local(&sv->menu, key, "Arrange as");
  sv->menu.clicked = tab_clicked;
  sv->menu.up = 0;
  sv->menu.anchor_y = 0;
  sv->menu.cell_h = 0; /* not known: the popup doesn't move itself */
  for (int i = 0; ctui_wm_mux_layouts[i] && LAYOUT_LABELS[i]; i++) {
    item(root, TABMENU_LAYOUT + i, LAYOUT_LABELS[i], NULL);
  }
  ctui_wm_menu_loaded(&sv->menu);
}

/* {"cmd":"tab","action":"menu"|"group-menu"|"split-menu","zone","tab",
 * "group","col",
 * "row","cols","rows","xpixel","ypixel"}: the strip's own cells, the menu
 * goes below them. "arrange-menu": arrange_menu(), "rename" and
 * "rename-group": rename_ask(). "repair": see
 * ctui_wm_super_strip_repair(); "state": ctui_wm_super_terminal_state();
 * "move-pane" ("dir"): ctui_wm_mux_move_pane() in the terminal zone */
void ctui_wm_super_tab_command(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  if (strcmp(action, "repair") == 0) {
    ctui_wm_super_strip_repair(sv, msg);
    return;
  }
  if (strcmp(action, "state") == 0) {
    ctui_wm_super_terminal_state(sv, msg);
    return;
  }
  if (strcmp(action, "focus") == 0) {
    ctui_wm_super_term_focus(sv, msg);
    return;
  }
  if (strcmp(action, "move-pane") == 0) {
    /* shift+super+arrow while the terminal has the keyboard (the WM): a
     * ctui-term's said so itself, else kitty's */
    const char *dir = ctui_json_str(ctui_json_get(msg, "dir"), "");
    const CHILD *t = ctui_wm_super_term_keys(sv);
    if (t) {
      char line[64];
      if (strcmp(dir, "left") == 0 || strcmp(dir, "right") == 0 ||
          strcmp(dir, "top") == 0 || strcmp(dir, "bottom") == 0) {
        snprintf(line, sizeof line, "move-pane %s", dir);
        ctui_wm_super_term_send(t, line);
      }
      return;
    }
    const CHILD *c = ctui_wm_super_terminal_zone(sv);
    if (c && c->pid > 0) {
      CTUI_WM_KITTY k;
      memset(&k, 0, sizeof k);
      snprintf(k.path, sizeof k.path, "%s",
               ctui_wm_zone_socket(c->screen, c->zone));
      ctui_wm_mux_move_pane(&k, ctui_json_str(ctui_json_get(msg, "dir"), ""));
    }
    return;
  }
  if (strcmp(action, "arrange-menu") == 0) {
    arrange_menu(sv, msg);
    return;
  }
  if (strcmp(action, "rename") == 0 || strcmp(action, "rename-group") == 0) {
    rename_ask(sv, msg, action[6] == '-');
    return;
  }
  int group_menu = strcmp(action, "group-menu") == 0;
  int split_menu = strcmp(action, "split-menu") == 0;
  if (!group_menu && !split_menu && strcmp(action, "menu") != 0) {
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
  if (!z || !ctui_wm_zone_kitty_terminal(z)) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - tab menu: %s/%s is no terminal zone\n",
              sv->click.screen, sv->click.zone);
    return;
  }
  char key[160];
  snprintf(key, sizeof key, "%s:%s/%s",
           group_menu   ? "group"
           : split_menu ? "split"
                        : "tab",
           sv->click.screen, sv->click.zone);
  if (ctui_wm_super_menu_anchor(sv, key) != 0) {
    return;
  }
  const CHILD *host =
      ctui_wm_super_find_child(sv, sv->click.screen, sv->click.zone);
  sv->menu.up = 0;
  sv->menu.anchor_y = host->rect.y + (sv->click.row + 1) * sv->menu.cell_h;
  snprintf(sv->tabmenu_zone, sizeof sv->tabmenu_zone, "%s/%s", sv->click.screen,
           sv->click.zone);
  sv->tabmenu_tab = ctui_json_int(ctui_json_get(msg, "tab"), 0);
  sv->tabmenu_group = ctui_json_int(ctui_json_get(msg, "group"), 0);
  CTUI_WM_KITTY k;
  CTUI_WM_MUX mux;
  if (tab_load(sv, &k, &mux) != 0) {
    return;
  }
  sv->menu.clicked = tab_clicked;
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&sv->menu, key,
                                                    group_menu   ? "Group"
                                                    : split_menu ? "Split tab"
                                                                 : "Tab");
  if (group_menu) {
    group_items(root, &mux, sv->tabmenu_group);
  } else {
    /* the strip switched to the clicked tab; kitty may not have yet */
    const CTUI_WM_MUX_TAB *t = NULL;
    for (int i = 0; i < mux.tab_count; i++) {
      if (mux.tabs[i].id == sv->tabmenu_tab) {
        t = &mux.tabs[i];
      }
    }
    if (split_menu) {
      split_items(root, &mux, t);
    } else {
      tab_items(root, &mux, t);
    }
  }
  ctui_wm_mux_free(&mux);
  ctui_wm_menu_loaded(&sv->menu);
}
