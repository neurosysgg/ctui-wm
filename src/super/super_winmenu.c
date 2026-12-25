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
static void wm_do(SUPER *super, const char *id, const char *action) {
  if (ctui_wm_hub_count(super->hub, "wm") == 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WINMENU] - no window manager for \"%s\"\n",
              action);
    return;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"wm\":\"do\",\"id\":");
  ctui_json_quote(&buf, id);
  ctui_buf_printf(&buf, ",\"do\":");
  ctui_json_quote(&buf, action);
  ctui_buf_add(&buf, "}", 1);
  ctui_wm_hub_broadcast(super->hub, "wm", buf.s);
  free(buf.s);
}

static const CTUI_WM_SCREEN *find_screen(const SUPER *super, const char *name) {
  for (int i = 0; i < super->cfg->screen_count; i++) {
    if (strcmp(super->cfg->screens[i].name, name) == 0) {
      return &super->cfg->screens[i];
    }
  }

  return NULL;
}

/* zone i of screen is big enough to fill with a window */
static int zone_fillable(const SUPER *super, const CTUI_WM_SCREEN *screen,
                         int i) {
  int w = 0;
  int h = 0;

  for (int k = 0; k < super->known_count; k++) {
    if (strcmp(super->known[k].name, screen->name) == 0) {
      w = super->known[k].width;
      h = super->known[k].height;
    }
  }

  if (w <= 0 || h <= 0) {
    return 0;
  }

  CTUI_WM_RECT rect = ctui_wm_zone_rect(&screen->zones[i], w, h);
  return rect.w * 100 >= w * WINMENU_ZONE_MIN_PCT &&
         rect.h * 100 >= h * WINMENU_ZONE_MIN_PCT;
}

static void clicked(CTUI_WM_MENU *menu, int id, void *userdata) {
  (void)menu;
  SUPER *super = userdata;

  if (id >= WINMENU_ZONE) {
    const CTUI_WM_SCREEN *screen = find_screen(super, super->menu_screen);
    if (screen && id - WINMENU_ZONE < screen->zone_count) {
      char action[96];
      snprintf(action, sizeof action, "zone %s",
               screen->zones[id - WINMENU_ZONE].name);
      wm_do(super, super->winmenu_id, action);
    }
  }

  else if (id > 0 && id <= WINMENU_CLOSE) {
    wm_do(super, super->winmenu_id, ACTIONS[id]);
  }
}

static CTUI_WM_MENU_NODE *item(CTUI_WM_MENU_NODE *parent, int id,
                               const char *label, const char *icon) {
  CTUI_WM_MENU_NODE *node = ctui_wm_menu_node_add(parent, id);
  node->label = strdup(label);
  node->icon_name = icon ? strdup(icon) : NULL;

  return node;
}

/* {"cmd":"window-menu","id","output","x","y","fullscreen","floating"}
 * from the WM: the menu at x/y (logical px) on output */
void ctui_wm_super_window_menu(SUPER *super, int client, const CTUI_JSON *msg) {
  (void)client;
  static const char KEY[] = "window";
  const char *id = ctui_json_str(ctui_json_get(msg, "id"), "");
  const char *output = ctui_json_str(ctui_json_get(msg, "output"), "");

  if (super->menu.open && strcmp(super->menu.key, KEY) == 0) {
    ctui_wm_menu_close(&super->menu);
    return;
  }

  snprintf(super->winmenu_id, sizeof super->winmenu_id, "%s", id);
  super->menu.changed = ctui_wm_super_menu_changed;
  super->menu.userdata = super;
  super->menu_center = 2;
  super->menu_x = ctui_json_int(ctui_json_get(msg, "x"), 0);
  super->menu_y = ctui_json_int(ctui_json_get(msg, "y"), 0);
  snprintf(super->menu_screen, sizeof super->menu_screen, "%s", output);
  super->menu_not_before = 0;
  CTUI_WM_MENU_NODE *root =
      ctui_wm_menu_open_local(&super->menu, KEY, "Window");

  super->menu.clicked = clicked;
  super->menu.up = 0;
  super->menu.anchor_y = 0;
  super->menu.cell_h = 0;
  int fullscreen = ctui_json_bool(ctui_json_get(msg, "fullscreen"), 0);
  int floating = ctui_json_bool(ctui_json_get(msg, "floating"), 0);

  item(root, WINMENU_MINIMIZE, "Minimize", "window-minimize");
  item(root, WINMENU_MAXIMIZE, floating ? "Maximize" : "Float",
       floating ? "window-maximize" : "window-restore");
  item(root, WINMENU_FULLSCREEN, fullscreen ? "Leave fullscreen" : "Fullscreen",
       fullscreen ? "view-restore" : "view-fullscreen");
  const CTUI_WM_SCREEN *screen = find_screen(super, output);
  CTUI_WM_MENU_NODE *zones = NULL;

  for (int i = 0; screen && i < screen->zone_count; i++) {
    if (!zone_fillable(super, screen, i)) {
      continue;
    }

    if (!zones) {
      zones = item(root, WINMENU_ZONES, "Fill zone", "view-split-left-right");
      zones->submenu = 1;
    }

    item(zones, WINMENU_ZONE + i, screen->zones[i].name, NULL);
  }

  if (super->known_count > 1) {
    item(root, WINMENU_OUTPUT, "To the next monitor", "go-next");
  }

  ctui_wm_menu_node_add(root, WINMENU_SEP)->separator = 1;
  item(root, WINMENU_CLOSE, "Close", "window-close");
  ctui_wm_menu_loaded(&super->menu);
}

/* {"cmd":"window","action":"do","do","id"?}: a key action on a window (the
 * focused one without an id) */
void ctui_wm_super_window_do(SUPER *super, const CTUI_JSON *msg) {
  const char *action = ctui_json_str(ctui_json_get(msg, "do"), "");
  if (*action) {
    wm_do(super, ctui_json_str(ctui_json_get(msg, "id"), ""), action);
  }
}

/* {"cmd":"zone-click","output","x","y"} from the WM: a click gave a zone
 * the keyboard at x/y (logical px on output). In a terminal zone, the
 * pane there gets it (CTUI_WM_CLICK_VAR, the zone's kitty watcher) */
void ctui_wm_super_zone_click(SUPER *super, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *output = ctui_json_str(ctui_json_get(msg, "output"), "");
  int x = ctui_json_int(ctui_json_get(msg, "x"), -1);
  int y = ctui_json_int(ctui_json_get(msg, "y"), -1);

  for (int i = 0; i < super->child_count; i++) {
    const CHILD *child = &super->children[i];
    /* ctui-term focuses the pane under a click itself */
    if (child->parked || child->pid <= 0 ||
        strcmp(child->screen, output) != 0 ||
        !ctui_wm_zone_kitty_terminal(child->cfg) || x < child->rect.x ||
        y < child->rect.y || x >= child->rect.x + child->rect.w ||
        y >= child->rect.y + child->rect.h) {
      continue;
    }

    CTUI_WM_KITTY kitty;
    memset(&kitty, 0, sizeof kitty);
    snprintf(kitty.path, sizeof kitty.path, "%s",
             ctui_wm_zone_socket(child->screen, child->zone));
    char var[64];

    snprintf(var, sizeof var, "%s=%d,%d", CTUI_WM_CLICK_VAR, x - child->rect.x,
             y - child->rect.y);
    ctui_wm_kitty_set_var(&kitty, 0, var);
    ctui_wm_super_terminal_focused(super);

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
static int tab_load(const SUPER *super, CTUI_WM_KITTY *kitty,
                    CTUI_WM_MUX *mux) {
  char screen[64];
  char zone[64];

  if (sscanf(super->tabmenu_zone, "%63[^/]/%63s", screen, zone) != 2) {
    return -1;
  }

  memset(kitty, 0, sizeof *kitty);
  snprintf(kitty->path, sizeof kitty->path, "%s",
           ctui_wm_zone_socket(screen, zone));

  if (ctui_wm_mux_load(mux, kitty) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - tab menu: %s isn't answering\n",
              super->tabmenu_zone);
    return -1;
  }

  return 0;
}

static int in_group(const CTUI_WM_MUX_TAB *tab, int group) {
  for (int depth = 0; depth < tab->depth; depth++) {
    if (tab->groups[depth].id == group) {
      return 1;
    }
  }

  return 0;
}

/* the rename prompt's answer: the new name onto the group (still there,
 * in the zone it was asked for), or onto a split tab's header */
static void group_renamed(CTUI_WM_PROMPTS *prompts, unsigned id,
                          const char *const *values, void *userdata) {
  SUPER *super = userdata;
  char screen[64];
  char zone[64];
  CTUI_WM_KITTY kitty;
  CTUI_WM_MUX mux;

  memset(&kitty, 0, sizeof kitty);
  /* an empty name: a group keeps its old one, a tab gets its shell's */
  if (values && (values[0][0] || !super->group_rename.group) &&
      sscanf(super->group_rename.zone, "%63[^/]/%63s", screen, zone) == 2) {
    snprintf(kitty.path, sizeof kitty.path, "%s",
             ctui_wm_zone_socket(screen, zone));
    if (ctui_wm_mux_load(&mux, &kitty) == 0) {
      const CTUI_WM_MUX_TAB *tab = NULL;
      for (int i = 0; i < mux.tab_count; i++) {
        tab = mux.tabs[i].id == super->group_rename.tab ? &mux.tabs[i] : tab;
      }

      if (super->group_rename.group) {
        ctui_wm_mux_rename(&kitty, &mux, super->group_rename.group, values[0]);
      }

      else if (tab) {
        ctui_wm_mux_rename_tab(&kitty, tab, values[0]);
      }

      ctui_wm_mux_free(&mux);
    }
  }

  if (values) {
    ctui_wm_super_zone_focus_later(super, super->group_rename.zone,
                                   CTUI_WM_SUPER_REFOCUS_MS);
  }

  ctui_wm_prompts_remove(prompts, id);
  super->group_rename.prompt = 0;
}

/* asks for group's new name (a prompt popup, the old name to edit); group
 * 0: tab's (its panes header's if split) */
static void group_rename_ask(SUPER *super, const CTUI_WM_MUX *mux, int group,
                             int tab) {
  const char *name = NULL;
  const char *title = "Rename group";

  for (int i = 0; !group && !name && i < mux->tab_count; i++) {
    if (mux->tabs[i].id == tab) {
      name = ctui_wm_mux_tab_name(&mux->tabs[i]);
      title = mux->tabs[i].panes >= 2 ? "Rename split tab" : "Rename tab";
    }
  }

  for (int i = 0; group && !name && i < mux->tab_count; i++) {
    for (int depth = 0; depth < mux->tabs[i].depth; depth++) {
      if (mux->tabs[i].groups[depth].id == group) {
        name = mux->tabs[i].groups[depth].name;
      }
    }
  }

  if (!name) {
    return;
  }

  if (super->group_rename.prompt) {
    /* one at a time: the one still open gives way */
    ctui_wm_prompts_remove(&super->prompts, super->group_rename.prompt);
  }

  snprintf(super->group_rename.zone, sizeof super->group_rename.zone, "%s",
           super->tabmenu_zone);
  super->group_rename.group = group;
  super->group_rename.tab = tab;
  super->group_rename.prompt = ctui_wm_prompts_add(
      &super->prompts, title, "", "Rename", group_renamed, super);
  ctui_wm_prompts_field(&super->prompts, super->group_rename.prompt, "Name",
                        name, 0);
  ctui_wm_prompts_touch(&super->prompts);
}

static void tab_clicked(CTUI_WM_MENU *menu, int id, void *userdata) {
  (void)menu;
  SUPER *super = userdata;
  CTUI_WM_KITTY kitty;
  CTUI_WM_MUX mux;

  if (tab_load(super, &kitty, &mux) != 0) {
    return;
  }

  /* the strip switched to the tab on the click; still that one? */
  CTUI_WM_MUX_TAB *tab = ctui_wm_mux_active_tab(&mux);
  int same = tab && tab->id == super->tabmenu_tab;
  int count = 0;

  while (ctui_wm_mux_layouts[count]) {
    count++;
  }

  if (id == TABMENU_NEW) {
    ctui_wm_mux_new_tab(&kitty, &mux, NULL, NULL);
  }

  else if (id == TABMENU_CLOSE) {
    ctui_wm_kitty_match(&kitty, "close-tab", "id", super->tabmenu_tab, 0);
  }

  else if (id == TABMENU_GROUP && same) {
    ctui_wm_mux_group_left(&kitty, &mux);
  }

  else if (id == TABMENU_UNGROUP && same) {
    ctui_wm_mux_ungroup(&kitty, &mux);
  }

  else if (id == TABMENU_FOLD) {
    ctui_wm_mux_fold(&kitty, &mux, super->tabmenu_group, -1);
  }

  else if (id == TABMENU_DISSOLVE) {
    ctui_wm_mux_dissolve(&kitty, &mux, super->tabmenu_group);
  }

  else if (id == TABMENU_RENAME) {
    group_rename_ask(super, &mux, super->tabmenu_group, 0);
  }

  else if (id == TABMENU_RENAME_PANES) {
    group_rename_ask(super, &mux, 0, super->tabmenu_tab);
  }

  else if (id == TABMENU_MOVE_LEFT || id == TABMENU_MOVE_RIGHT) {
    ctui_wm_mux_move_group(&kitty, &mux, super->tabmenu_group,
                           id == TABMENU_MOVE_LEFT ? -1 : 1);
  }

  else if (id == TABMENU_FOLD_PANES) {
    for (int i = 0; i < mux.tab_count; i++) {
      if (mux.tabs[i].id == super->tabmenu_tab) {
        ctui_wm_mux_set_panes(&kitty, &mux.tabs[i], NULL, -1, NULL);
      }
    }
  }

  else if (id == TABMENU_UNSPLIT) {
    ctui_wm_mux_unsplit(&kitty, &mux, super->tabmenu_tab);
  }

  else if (id == TABMENU_MOVE_TAB_LEFT || id == TABMENU_MOVE_TAB_RIGHT) {
    ctui_wm_mux_move_tab(&kitty, &mux, super->tabmenu_tab,
                         id == TABMENU_MOVE_TAB_LEFT ? -1 : 1);
  }

  else if (id == TABMENU_CLOSE_GROUP) {
    for (int i = 0; i < mux.tab_count; i++) {
      if (in_group(&mux.tabs[i], super->tabmenu_group)) {
        ctui_wm_kitty_match(&kitty, "close-tab", "id", mux.tabs[i].id, 0);
      }
    }
  }

  else if (id >= TABMENU_LAYOUT && id - TABMENU_LAYOUT < count && same) {
    ctui_wm_mux_arrange(&kitty, &mux, ctui_wm_mux_layouts[id - TABMENU_LAYOUT]);
  }

  ctui_wm_mux_free(&mux);
  /* the popup took the keyboard from the zone; a rename's prompt keeps it
   * until answered */
  if (id != TABMENU_RENAME && id != TABMENU_RENAME_PANES) {
    ctui_wm_super_zone_focus_later(super, super->tabmenu_zone,
                                   CTUI_WM_SUPER_REFOCUS_MS);
  }
}

/* the tab menu's items for tab (the active one) */
static void tab_items(CTUI_WM_MENU_NODE *root, const CTUI_WM_MUX *mux,
                      const CTUI_WM_MUX_TAB *tab) {
  CTUI_WM_MENU_NODE *arrange =
      item(root, TABMENU_ARRANGE, "Arrange as", "view-split-left-right");
  arrange->submenu = 1;

  for (int i = 0; ctui_wm_mux_layouts[i] && LAYOUT_LABELS[i]; i++) {
    item(arrange, TABMENU_LAYOUT + i, LAYOUT_LABELS[i], NULL);
  }

  if (tab && tab->panes >= 2) {
    item(root, TABMENU_RENAME_PANES, "Rename...", "edit-rename");
  }

  item(root, TABMENU_NEW, "New tab", "tab-new");
  if (tab && tab != &mux->tabs[0]) {
    item(root, TABMENU_GROUP, "Group with the tab on the left", "folder-new");
  }

  if (tab && tab->depth) {
    char label[96];
    snprintf(label, sizeof label, "Leave %s", tab->groups[tab->depth - 1].name);
    item(root, TABMENU_UNGROUP, label, "go-up");
  }

  ctui_wm_menu_node_add(root, TABMENU_SEP)->separator = 1;
  item(root, TABMENU_CLOSE, "Close tab", "tab-close");
}

/* a split tab's header menu, shaped like a group's: its panes are its
 * members */
static void split_items(CTUI_WM_MENU_NODE *root, const CTUI_WM_MUX *mux,
                        const CTUI_WM_MUX_TAB *tab) {
  if (!tab || tab->panes < 2) {
    tab_items(root, mux, tab);
    return;
  }

  item(root, TABMENU_FOLD_PANES, tab->panes_folded ? "Unfold" : "Fold",
       tab->panes_folded ? "go-down" : "go-up");
  item(root, TABMENU_RENAME_PANES, "Rename...", "edit-rename");
  int a0;
  int a1;
  int b1;

  if (ctui_wm_mux_plan_move_tab(mux, tab->id, -1, &a0, &a1, &b1) == 0) {
    item(root, TABMENU_MOVE_TAB_LEFT, "Move left", "go-previous");
  }

  if (ctui_wm_mux_plan_move_tab(mux, tab->id, 1, &a0, &a1, &b1) == 0) {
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

  snprintf(label, sizeof label, "Close its %d panes", tab->panes);
  item(root, TABMENU_CLOSE, label, "tab-close");
}

/* the group menu's items for group */
static void group_items(CTUI_WM_MENU_NODE *root, const CTUI_WM_MUX *mux,
                        int group) {
  const CTUI_WM_MUX_GROUP *mux_group = NULL;
  int count = 0;

  for (int i = 0; i < mux->tab_count; i++) {
    for (int depth = 0; depth < mux->tabs[i].depth; depth++) {
      if (mux->tabs[i].groups[depth].id == group) {
        mux_group = &mux->tabs[i].groups[depth];
        count++;
      }
    }
  }

  if (!mux_group) {
    return;
  }

  item(root, TABMENU_FOLD, mux_group->folded ? "Unfold" : "Fold",
       mux_group->folded ? "go-down" : "go-up");
  item(root, TABMENU_RENAME, "Rename...", "edit-rename");
  int a0;
  int a1;
  int b1;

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
static const CHILD *ctl_zone(const SUPER *super, const CTUI_JSON *msg) {
  const char *sock = ctui_json_str(ctui_json_get(msg, "socket"), "");
  for (int i = 0; i < super->child_count; i++) {
    const CHILD *child = &super->children[i];
    if (strcmp(ctui_wm_zone_socket(child->screen, child->zone), sock) == 0) {
      return child;
    }
  }

  ctui_logf(E_WRN, "[CTUI_WM:SUPER] - no terminal zone at %s\n", sock);
  return NULL;
}

/* {"cmd":"tab","action":"rename"|"rename-group","socket"} (`ctui-wm ctl
 * rename[-group]`, a key): the rename prompt for the zone's active tab,
 * or its innermost group (the tab if it's in none) */
static void rename_ask(SUPER *super, const CTUI_JSON *msg, int group) {
  const CHILD *child = ctl_zone(super, msg);
  if (!child) {
    return;
  }

  snprintf(super->tabmenu_zone, sizeof super->tabmenu_zone, "%s/%s",
           child->screen, child->zone);
  CTUI_WM_KITTY kitty;
  CTUI_WM_MUX mux;

  if (tab_load(super, &kitty, &mux) != 0) {
    return;
  }

  const CTUI_WM_MUX_TAB *tab = ctui_wm_mux_active_tab(&mux);
  int group_id = group ? ctui_wm_mux_innermost_group(&mux) : 0;

  if (group_id || tab) {
    group_rename_ask(super, &mux, group_id, group_id ? 0 : tab->id);
  }

  ctui_wm_mux_free(&mux);
}

static void arrange_menu(SUPER *super, const CTUI_JSON *msg) {
  const CHILD *child = ctl_zone(super, msg);
  if (!child) {
    return;
  }

  char key[160];
  snprintf(key, sizeof key, "arrange:%s/%s", child->screen, child->zone);

  /* pressed again: closes it, whether the popup's focus-out got here
   * first or not */
  if (super->menu.open && strcmp(super->menu.key, key) == 0) {
    ctui_wm_menu_close(&super->menu);
    return;
  }

  if (strcmp(super->menu_closed_key, key) == 0 &&
      ctui_wm_super_now_ms() - super->menu_closed_at < 500) {
    return;
  }

  snprintf(super->tabmenu_zone, sizeof super->tabmenu_zone, "%s/%s",
           child->screen, child->zone);
  CTUI_WM_KITTY kitty;
  CTUI_WM_MUX mux;

  if (tab_load(super, &kitty, &mux) != 0) {
    return;
  }

  const CTUI_WM_MUX_TAB *tab = ctui_wm_mux_active_tab(&mux);
  super->tabmenu_tab = tab ? tab->id : 0;
  super->tabmenu_group = 0;
  ctui_wm_mux_free(&mux);
  super->menu.changed = ctui_wm_super_menu_changed;
  super->menu.userdata = super;
  super->menu_center = 1;
  snprintf(super->menu_screen, sizeof super->menu_screen, "%s", child->screen);
  super->menu_not_before = 0;
  CTUI_WM_MENU_NODE *root =
      ctui_wm_menu_open_local(&super->menu, key, "Arrange as");

  super->menu.clicked = tab_clicked;
  super->menu.up = 0;
  super->menu.anchor_y = 0;
  super->menu.cell_h = 0; /* not known: the popup doesn't move itself */

  for (int i = 0; ctui_wm_mux_layouts[i] && LAYOUT_LABELS[i]; i++) {
    item(root, TABMENU_LAYOUT + i, LAYOUT_LABELS[i], NULL);
  }

  ctui_wm_menu_loaded(&super->menu);
}

/* {"cmd":"tab","action":"menu"|"group-menu"|"split-menu","zone","tab",
 * "group","col",
 * "row","cols","rows","xpixel","ypixel"}: the strip's own cells, the menu
 * goes below them. "arrange-menu": arrange_menu(), "rename" and
 * "rename-group": rename_ask(). "repair": see
 * ctui_wm_super_strip_repair(); "state": ctui_wm_super_terminal_state();
 * "move-pane" ("dir"): ctui_wm_mux_move_pane() in the terminal zone */
void ctui_wm_super_tab_command(SUPER *super, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");

  if (strcmp(action, "repair") == 0) {
    ctui_wm_super_strip_repair(super, msg);
    return;
  }

  if (strcmp(action, "state") == 0) {
    ctui_wm_super_terminal_state(super, msg);
    return;
  }

  if (strcmp(action, "focus") == 0) {
    ctui_wm_super_term_focus(super, msg);
    return;
  }

  if (strcmp(action, "move-pane") == 0) {
    /* shift+super+arrow while the terminal has the keyboard (the WM): a
     * ctui-term's said so itself, else kitty's */
    const char *dir = ctui_json_str(ctui_json_get(msg, "dir"), "");
    const CHILD *term_child = ctui_wm_super_term_keys(super);

    if (term_child) {
      char line[64];
      if (strcmp(dir, "left") == 0 || strcmp(dir, "right") == 0 ||
          strcmp(dir, "top") == 0 || strcmp(dir, "bottom") == 0) {
        snprintf(line, sizeof line, "move-pane %s", dir);
        ctui_wm_super_term_send(term_child, line);
      }

      return;
    }

    const CHILD *child = ctui_wm_super_terminal_zone(super);
    if (child && child->pid > 0) {
      CTUI_WM_KITTY kitty;
      memset(&kitty, 0, sizeof kitty);
      snprintf(kitty.path, sizeof kitty.path, "%s",
               ctui_wm_zone_socket(child->screen, child->zone));
      ctui_wm_mux_move_pane(&kitty,
                            ctui_json_str(ctui_json_get(msg, "dir"), ""));
    }

    return;
  }

  if (strcmp(action, "arrange-menu") == 0) {
    arrange_menu(super, msg);
    return;
  }

  if (strcmp(action, "rename") == 0 || strcmp(action, "rename-group") == 0) {
    rename_ask(super, msg, action[6] == '-');
    return;
  }

  int group_menu = strcmp(action, "group-menu") == 0;
  int split_menu = strcmp(action, "split-menu") == 0;

  if (!group_menu && !split_menu && strcmp(action, "menu") != 0) {
    return;
  }

  ctui_wm_super_menu_click_from(super, msg);
  const CTUI_WM_SCREEN *screen = find_screen(super, super->click.screen);
  const CTUI_WM_ZONE *z = NULL;

  for (int i = 0; screen && i < screen->zone_count; i++) {
    if (strcmp(screen->zones[i].name, super->click.zone) == 0) {
      z = &screen->zones[i];
    }
  }

  if (!z || !ctui_wm_zone_kitty_terminal(z)) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - tab menu: %s/%s is no terminal zone\n",
              super->click.screen, super->click.zone);
    return;
  }

  char key[160];
  snprintf(key, sizeof key, "%s:%s/%s",
           group_menu   ? "group"
           : split_menu ? "split"
                        : "tab",
           super->click.screen, super->click.zone);

  if (ctui_wm_super_menu_anchor(super, key) != 0) {
    return;
  }

  const CHILD *host =
      ctui_wm_super_find_child(super, super->click.screen, super->click.zone);
  super->menu.up = 0;
  super->menu.anchor_y =
      host->rect.y + (super->click.row + 1) * super->menu.cell_h;
  snprintf(super->tabmenu_zone, sizeof super->tabmenu_zone, "%s/%s",
           super->click.screen, super->click.zone);
  super->tabmenu_tab = ctui_json_int(ctui_json_get(msg, "tab"), 0);
  super->tabmenu_group = ctui_json_int(ctui_json_get(msg, "group"), 0);
  CTUI_WM_KITTY kitty;
  CTUI_WM_MUX mux;

  if (tab_load(super, &kitty, &mux) != 0) {
    return;
  }

  super->menu.clicked = tab_clicked;
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&super->menu, key,
                                                    group_menu   ? "Group"
                                                    : split_menu ? "Split tab"
                                                                 : "Tab");

  if (group_menu) {
    group_items(root, &mux, super->tabmenu_group);
  }

  else {
    /* the strip switched to the clicked tab; kitty may not have yet */
    const CTUI_WM_MUX_TAB *tab = NULL;
    for (int i = 0; i < mux.tab_count; i++) {
      if (mux.tabs[i].id == super->tabmenu_tab) {
        tab = &mux.tabs[i];
      }
    }

    if (split_menu) {
      split_items(root, &mux, tab);
    }

    else {
      tab_items(root, &mux, tab);
    }
  }

  ctui_wm_mux_free(&mux);
  ctui_wm_menu_loaded(&super->menu);
}
