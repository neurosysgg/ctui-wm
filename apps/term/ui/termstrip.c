/* ctui-term's tab strip: widgets/tabstrip.c's drawing over a view of the
 * mux (ctui_wm_term_mux_view()), its clicks acted on here -- no kitty, no
 * strip windows. The same clicks as the terminal zone's strip
 * (docs/terminal.md): left on a tab or a pane goes there, middle closes
 * it, "+" opens a tab, the wheel steps through the tabs; on a header (a
 * group's, a split tab's) left goes there and, once there, folds or
 * unfolds it, middle closes all of it. A right click opens a menu (a
 * tab's, a split tab's header's, a group's), drawn here over the grid
 * with ctui's popmenu; "Rename..." asks on the last row. */
#include "term_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* what a menu item does (CTUI_POPMENU_ITEM.act) */
enum {
  ACT_ARRANGE = 1, /* arg: the preset */
  ACT_RENAME,
  ACT_NEW_TAB,
  ACT_CLOSE_TAB,
  ACT_GROUP_LEFT,
  ACT_LEAVE,
  ACT_FOLD,
  ACT_MOVE, /* arg: -1 left, 1 right */
  ACT_UNSPLIT,
  ACT_DISSOLVE,
  ACT_CLOSE_GROUP,
};

static const char *const PRESETS[] = {"halves", "stack", "55/27.5", "quad"};

void term_strip_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TERM_UI *ui = self->widget_data;
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = ui->strip_rows < comp->rows ? ui->strip_rows : 0;
}

void term_strip_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TERM_UI *ui = self->widget_data;
  if (self->h <= 0) {
    return;
  }
  /* tabstrip.c draws from its own CTUI_WM_MUX: ours, as of now */
  ctui_wm_mux_free(&ui->strip.mux);
  ctui_wm_term_mux_view(&ui->mux, &ui->strip.mux);
  ui->strip.mux.focused = ui->focused;
  self->widget_data = &ui->strip;
  ctui_wm_tabstrip_render(self, comp);
  self->widget_data = ui;
}

/* the hit under (row, col) of the strip, -1 if none */
static int hit_at(const CTUI_WM_TABSTRIP *ts, int row, int col) {
  for (int i = 0; i < ts->hit_count; i++) {
    if (row == ts->hits[i].row && col >= ts->hits[i].col0 &&
        col < ts->hits[i].col1) {
      return i;
    }
  }
  return -1;
}

static int in_group(const CTUI_WM_TERM_TAB *t, int group) {
  for (int d = 0; t && d < t->depth; d++) {
    if (t->groups[d].id == group) {
      return 1;
    }
  }
  return 0;
}

/* every tab in group closed */
static void close_group(TERM_UI *ui, int group) {
  int n = 0, *ids = malloc((size_t)(ui->mux.tab_count + 1) * sizeof *ids);
  for (int i = 0; i < ui->mux.tab_count; i++) {
    if (in_group(ui->mux.tabs[i], group)) {
      ids[n++] = ui->mux.tabs[i]->id;
    }
  }
  for (int i = 0; i < n; i++) {
    ctui_wm_term_mux_close_tab(&ui->mux, ids[i]);
  }
  free(ids);
}

/* a header's click: left goes there, there already folds / unfolds;
 * middle closes all of it */
static void header_click(TERM_UI *ui, int button, int tab_id, int group) {
  CTUI_WM_TERM_TAB *active = ctui_wm_term_mux_active(&ui->mux);
  if (group) {
    if (button == 0 && !in_group(active, group)) {
      ctui_wm_term_mux_goto_group(&ui->mux, group);
    } else if (button == 0) {
      ctui_wm_term_mux_fold(&ui->mux, group, -1);
    } else if (button == 1) {
      close_group(ui, group);
    }
    return;
  }
  if (button == 0 && (!active || active->id != tab_id)) {
    ctui_wm_term_mux_focus_tab(&ui->mux, tab_id);
  } else if (button == 0) {
    ctui_wm_term_mux_set_panes(active, NULL, -1, NULL);
  } else if (button == 1) {
    ctui_wm_term_mux_close_tab(&ui->mux, tab_id);
  }
}

static void open_menu(TERM_UI *ui, int i);
static void term_strip_act(TERM_UI *ui, int act, int arg);

static void click(TERM_UI *ui, const CTUI_MOUSE_EVENT_DATA *m, int i) {
  const CTUI_WM_TABSTRIP *ts = &ui->strip;
  int id = ts->hits[i].tab_id, window = ts->hits[i].window;
  if (m->button == 2 && (id || ts->hits[i].group)) {
    /* the menu's Arrange as starts from the pane clicked */
    if (window) {
      ctui_wm_term_mux_focus(&ui->mux, window);
    } else if (id) {
      ctui_wm_term_mux_focus_tab(&ui->mux, id);
    }
    open_menu(ui, i);
  } else if (ts->hits[i].group || ts->hits[i].panes) {
    header_click(ui, m->button, id, ts->hits[i].group);
  } else if (window) {
    if (m->button == 0) {
      ctui_wm_term_mux_focus(&ui->mux, window);
    } else if (m->button == 1) {
      ctui_wm_term_mux_close(&ui->mux, window);
    }
  } else if (!id) {
    if (m->button == 0) {
      CTUI_WM_TERM_PANE *f = ctui_wm_term_mux_focused(&ui->mux);
      term_ui_spawn(ui, ctui_wm_term_mux_new_tab(&ui->mux, f ? f->cwd : NULL));
    }
  } else if (m->button == 0) {
    ctui_wm_term_mux_focus_tab(&ui->mux, id);
  } else if (m->button == 1) {
    ctui_wm_term_mux_close_tab(&ui->mux, id);
  }
}

int term_strip_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TERM_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  CTUI_WM_TABSTRIP *ts = &ui->strip;
  if (ctui_popmenu_is_open(&ui->menu)) {
    int r = ctui_popmenu_mouse(&ui->menu, m);
    if (r == CTUI_POPMENU_CHOSEN) {
      const CTUI_POPMENU_ITEM *it = ui->menu.chosen;
      if (it) {
        term_strip_act(ui, it->act, it->arg);
      }
      term_ui_changed(ui);
    }
    return r != CTUI_POPMENU_NONE;
  }
  int inside = self->h > 0 && ctui_widget_contains(self, m->row, m->col);
  int row = m->row - self->y, col = m->col - self->x;
  if (ctui_wm_hover_motion(m)) {
    int i = inside ? hit_at(ts, row, col) : -1;
    int was = ui->over_strip;
    ui->over_strip = inside;
    if (inside) {
      term_ui_pointer(ui, i >= 0 ? "pointer" : "default");
    }
    /* off the strip: the grid's next frame says the pane's shape */
    unsigned long key = i >= 0 ? (unsigned long)i + 1 : 0;
    int lit =
        ctui_wm_hover_follow(&ts->hover, inside ? row : -1, col, key, NULL);
    return lit || (was && !inside);
  }
  if (!inside || ui->grab) {
    return 0;
  }
  int n = ui->mux.tab_count;
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int by = m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1;
    ctui_wm_term_mux_focus_tab(&ui->mux,
                               ui->mux.tabs[(ui->mux.active + by + n) % n]->id);
    term_ui_changed(ui);
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS) {
    return 0;
  }
  int i = hit_at(ts, row, col);
  if (i < 0) {
    return 0;
  }
  click(ui, m, i);
  term_ui_changed(ui);
  return 1;
}

/* --- the menus --- */

static void item(TERM_UI *ui, int *n, const char *label, int act, int arg,
                 unsigned flags) {
  ui->items[(*n)++] = (CTUI_POPMENU_ITEM){
      .label = label, .act = act, .arg = arg, .flags = flags};
}

static void sep(TERM_UI *ui, int *n) {
  ui->items[(*n)++] =
      (CTUI_POPMENU_ITEM){.label = "", .flags = CTUI_POPMENU_SEP};
}

/* the hit i's menu, under the strip at its column */
static void open_menu(TERM_UI *ui, int i) {
  static const char *const NAMES[] = {"&Halves", "&Stack",
                                      "&Two thirds | one third", "&Quarters"};
  const CTUI_WM_TABSTRIP *ts = &ui->strip;
  int n = 0, group = ts->hits[i].group;
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_tab(&ui->mux, ts->hits[i].tab_id);
  ui->menu_tab = t ? t->id : 0;
  ui->menu_group = group;
  for (int k = 0; k < 4; k++) {
    ui->arrange[k] =
        (CTUI_POPMENU_ITEM){.label = NAMES[k], .act = ACT_ARRANGE, .arg = k};
  }
  CTUI_POPMENU_ITEM arrange = {
      .label = "&Arrange as", .sub = ui->arrange, .sub_count = 4};
  int folded = 0;
  if (group) {
    for (int k = 0; k < ui->mux.tab_count && !folded; k++) {
      const CTUI_WM_TERM_TAB *g = ui->mux.tabs[k];
      for (int d = 0; d < g->depth; d++) {
        folded |= g->groups[d].id == group && g->groups[d].folded;
      }
    }
    item(ui, &n, folded ? "&Unfold" : "&Fold", ACT_FOLD, 0, 0);
    item(ui, &n, "&Rename...", ACT_RENAME, 0, 0);
    item(ui, &n, "Move &left", ACT_MOVE, -1, 0);
    item(ui, &n, "Move ri&ght", ACT_MOVE, 1, 0);
    item(ui, &n, "&Ungroup (keep the tabs)", ACT_DISSOLVE, 0, 0);
    sep(ui, &n);
    item(ui, &n, "&Close its tabs", ACT_CLOSE_GROUP, 0, 0);
  } else if (ts->hits[i].panes && t) {
    int panes = ctui_wm_term_mux_panes(t, NULL, 0);
    item(ui, &n, t->panes_folded ? "&Unfold" : "&Fold", ACT_FOLD, 0, 0);
    item(ui, &n, "&Rename...", ACT_RENAME, 0, 0);
    item(ui, &n, "Move &left", ACT_MOVE, -1, 0);
    item(ui, &n, "Move ri&ght", ACT_MOVE, 1, 0);
    ui->items[n++] = arrange;
    item(ui, &n, "U&nsplit (panes to tabs)", ACT_UNSPLIT, 0, 0);
    sep(ui, &n);
    snprintf(ui->labels[0], sizeof ui->labels[0], "&Close its %d panes", panes);
    item(ui, &n, ui->labels[0], ACT_CLOSE_TAB, 0, 0);
  } else if (t) {
    ui->items[n++] = arrange;
    item(ui, &n, "&Rename...", ACT_RENAME, 0, 0);
    sep(ui, &n);
    item(ui, &n, "&New tab", ACT_NEW_TAB, 0, 0);
    item(ui, &n, "&Close tab", ACT_CLOSE_TAB, 0, 0);
    sep(ui, &n);
    item(ui, &n, "&Group with the tab on the left", ACT_GROUP_LEFT, 0,
         ui->mux.active > 0 ? 0 : CTUI_POPMENU_OFF);
    if (t->depth) {
      const char *g = t->groups[t->depth - 1].name;
      snprintf(ui->labels[1], sizeof ui->labels[1], "&Leave %s",
               g && *g ? g : "the group");
      item(ui, &n, ui->labels[1], ACT_LEAVE, 0, 0);
    }
  }
  if (!n) {
    return;
  }
  int rows = ui->rows + (ui->grid_w.y > 0 ? ui->grid_w.y : 0);
  ctui_popmenu_open(&ui->menu, ui->items, n,
                    ui->strip_w.y + ts->hits[i].row + 1, ts->hits[i].col0, rows,
                    ui->cols);
}

static void term_strip_act(TERM_UI *ui, int act, int arg) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_tab(&ui->mux, ui->menu_tab);
  int group = ui->menu_group;
  switch (act) {
  case ACT_ARRANGE: {
    CTUI_WM_TERM_PANE *made[TERM_MAX_PLACES];
    int n =
        ctui_wm_term_mux_arrange(&ui->mux, PRESETS[arg], made, TERM_MAX_PLACES);
    for (int i = 0; i < n && i < TERM_MAX_PLACES; i++) {
      term_ui_spawn(ui, made[i]);
    }
    break;
  }
  case ACT_RENAME: {
    ui->renaming = group ? 1 : 2;
    ui->rename_id = group ? group : ui->menu_tab;
    const char *was = "";
    for (int k = 0; group && k < ui->mux.tab_count; k++) {
      const CTUI_WM_TERM_TAB *g = ui->mux.tabs[k];
      for (int d = 0; d < g->depth; d++) {
        was = g->groups[d].id == group && g->groups[d].name ? g->groups[d].name
                                                            : was;
      }
    }
    if (!group && t) {
      was = t->root->split
                ? t->panes_name
                : (t->name ? t->name : ctui_wm_term_mux_tab_label(t));
    }
    snprintf(ui->rename, sizeof ui->rename, "%s", was);
    break;
  }
  case ACT_NEW_TAB: {
    CTUI_WM_TERM_PANE *f = ctui_wm_term_mux_focused(&ui->mux);
    term_ui_spawn(ui, ctui_wm_term_mux_new_tab(&ui->mux, f ? f->cwd : NULL));
    break;
  }
  case ACT_CLOSE_TAB:
    if (t) {
      ctui_wm_term_mux_close_tab(&ui->mux, t->id);
    }
    break;
  case ACT_GROUP_LEFT:
    ctui_wm_term_mux_group_left(&ui->mux);
    break;
  case ACT_LEAVE:
    ctui_wm_term_mux_ungroup(&ui->mux);
    break;
  case ACT_FOLD:
    if (group) {
      ctui_wm_term_mux_fold(&ui->mux, group, -1);
    } else if (t) {
      ctui_wm_term_mux_set_panes(t, NULL, -1, NULL);
    }
    break;
  case ACT_MOVE:
    if (group) {
      ctui_wm_term_mux_move_group(&ui->mux, group, arg);
    } else if (t) {
      ctui_wm_term_mux_move_tab(&ui->mux, t->id, arg);
    }
    break;
  case ACT_UNSPLIT:
    if (t) {
      ctui_wm_term_mux_unsplit(&ui->mux, t->id);
    }
    break;
  case ACT_DISSOLVE:
    ctui_wm_term_mux_dissolve(&ui->mux, group);
    break;
  case ACT_CLOSE_GROUP:
    close_group(ui, group);
    break;
  default:
    break;
  }
}

/* --- the rename prompt --- */

static void rename_apply(TERM_UI *ui) {
  if (ui->renaming == 1) {
    ctui_wm_term_mux_rename_group(&ui->mux, ui->rename_id, ui->rename);
  } else {
    CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_tab(&ui->mux, ui->rename_id);
    if (t) {
      ctui_wm_term_mux_rename_tab(t, ui->rename);
    }
  }
}

int term_strip_modal(const TERM_UI *ui) {
  return ctui_popmenu_is_open(&ui->menu) || ui->renaming;
}

int term_strip_key(TERM_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *k) {
  if (ctui_popmenu_is_open(&ui->menu)) {
    if (ctui_popmenu_key(&ui->menu, k) == CTUI_POPMENU_CHOSEN &&
        ui->menu.chosen) {
      term_strip_act(ui, ui->menu.chosen->act, ui->menu.chosen->arg);
      term_ui_changed(ui);
    }
    return 1;
  }
  if (!ui->renaming) {
    return 0;
  }
  size_t n = strlen(ui->rename);
  if (k->type == CTUI_KEY_ESC) {
    ui->renaming = 0;
  } else if (k->type == CTUI_KEY_ENTER) {
    rename_apply(ui);
    ui->renaming = 0;
  } else if (k->type == CTUI_KEY_CHAR && (k->ch == 0x7f || k->ch == 0x08)) {
    while (n > 0 && (ui->rename[n - 1] & 0xc0) == 0x80) {
      n--;
    }
    ui->rename[n ? n - 1 : 0] = '\0';
  } else if (k->type == CTUI_KEY_CHAR && k->ch == 0x15) { /* ctrl+u */
    ui->rename[0] = '\0';
  } else if (k->type == CTUI_KEY_CHAR && k->ch >= 0x20 &&
             n + 5 < sizeof ui->rename) {
    n += (size_t)ctui_utf8_encode(k->ch, ui->rename + n);
    ui->rename[n] = '\0';
  }
  return 1;
}

/* --- drawn over everything --- */

void term_overlay_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

void term_overlay_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TERM_UI *ui = self->widget_data;
  if (ui->renaming && self->h > 0) {
    CTUI_CELL st;
    memset(&st, 0, sizeof st);
    st.color_mode = CTUI_COLOR_MODE_RGB;
    st.fg_r = st.fg_g = st.fg_b = 0x10;
    st.bg_r = st.bg_g = st.bg_b = 0xd0;
    int y = self->h - 1;
    for (int x = 0; x < self->w; x++) {
      ctui_widget_putc_cell(self, comp, y, x, ' ', &st);
    }
    char line[200];
    snprintf(line, sizeof line,
             " %s: %s\xe2\x96\x8f  Enter renames, Esc cancels",
             ui->renaming == 1 ? "Group name" : "Tab name", ui->rename);
    ctui_widget_puts_cut_cell(self, comp, y, 0, line, self->w, &st);
  }
  if (ctui_popmenu_is_open(&ui->menu)) {
    self->widget_data = &ui->menu;
    ctui_popmenu_render(self, comp);
    self->widget_data = ui;
  }
}

int term_strip_ask(TERM_UI *ui, const char *what) {
  CTUI_WM_TERM_TAB *t = ctui_wm_term_mux_active(&ui->mux);
  if (!t || term_strip_modal(ui)) {
    return -1;
  }
  ui->menu_tab = t->id;
  ui->menu_group = 0;
  if (strcmp(what, "rename") == 0) {
    term_strip_act(ui, ACT_RENAME, 0);
    return 0;
  }
  if (strcmp(what, "rename-group") == 0) {
    /* the tab's own name when it's in no group (the zone's way) */
    ui->menu_group = t->depth ? t->groups[t->depth - 1].id : 0;
    term_strip_act(ui, ACT_RENAME, 0);
    return 0;
  }
  if (strcmp(what, "arrange-menu") != 0) {
    return -1;
  }
  static const char *const NAMES[] = {"&Halves", "&Stack",
                                      "&Two thirds | one third", "&Quarters"};
  for (int k = 0; k < 4; k++) {
    ui->arrange[k] =
        (CTUI_POPMENU_ITEM){.label = NAMES[k], .act = ACT_ARRANGE, .arg = k};
  }
  /* centered, as the zone's arrange-menu is on the screen */
  int rows = ui->rows + ui->grid_w.y;
  ctui_popmenu_open(&ui->menu, ui->arrange, 4, rows / 2 - 3, ui->cols / 2 - 14,
                    rows, ui->cols);
  return 0;
}
