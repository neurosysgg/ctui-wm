/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/menuview.h"

#include "look/drawn.h"
#include "look/icon.h"
#include "widgets/lookbits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

CTUI_WM_MENUVIEW ctui_wm_menuview_make(void) {
  return (CTUI_WM_MENUVIEW){.fg = CTUI_COLOR_DEFAULT,
                            .bg = CTUI_COLOR_DEFAULT,
                            .sel_fg = CTUI_COLOR_BLACK,
                            .sel_bg = CTUI_COLOR_CYAN,
                            .dim_fg = CTUI_COLOR_BLUE,
                            .sel = -1,
                            .conn = {.fd = -1}};
}

/* --- the tree, copied out of the hub's JSON --- */

static void item_free(CTUI_WM_MENUVIEW_ITEM *item) {
  for (int i = 0; i < item->count; i++) {
    item_free(&item->items[i]);
  }
  free(item->items);
  free(item->label);
  free(item->icon);
  *item = (CTUI_WM_MENUVIEW_ITEM){0};
}

static void items_load(CTUI_WM_MENUVIEW_ITEM *parent, const CTUI_JSON *list) {
  if (!list || list->type != CTUI_JSON_ARRAY) {
    return;
  }
  parent->submenu = 1;
  parent->items =
      calloc((size_t)(list->count ? list->count : 1), sizeof *parent->items);
  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *j = &list->items[i];
    CTUI_WM_MENUVIEW_ITEM *item = &parent->items[parent->count++];
    item->id = ctui_json_int(ctui_json_get(j, "id"), 0);
    item->label = strdup(ctui_json_str(ctui_json_get(j, "label"), ""));
    item->icon = strdup(ctui_json_str(ctui_json_get(j, "icon"), ""));
    item->enabled = ctui_json_bool(ctui_json_get(j, "enabled"), 1);
    item->separator = ctui_json_bool(ctui_json_get(j, "separator"), 0);
    const char *toggle = ctui_json_str(ctui_json_get(j, "toggle"), "");
    item->toggle = strcmp(toggle, "check") == 0   ? 1
                   : strcmp(toggle, "radio") == 0 ? 2
                                                  : 0;
    item->state = ctui_json_int(ctui_json_get(j, "state"), -1);
    items_load(item, ctui_json_get(j, "items"));
  }
}

void ctui_wm_menuview_clear(CTUI_WM_MENUVIEW *mv) {
  item_free(&mv->root);
  mv->open = 0;
}

static CTUI_WM_MENUVIEW_ITEM *child(const CTUI_WM_MENUVIEW_ITEM *parent,
                                    int id) {
  for (int i = 0; i < parent->count; i++) {
    if (parent->items[i].id == id) {
      return &parent->items[i];
    }
  }
  return NULL;
}

const CTUI_WM_MENUVIEW_ITEM *
ctui_wm_menuview_level(const CTUI_WM_MENUVIEW *mv) {
  const CTUI_WM_MENUVIEW_ITEM *level = &mv->root;
  for (int d = 0; d < mv->depth; d++) {
    level = child(level, mv->path[d]);
  }
  return level;
}

int ctui_wm_menuview_rows(const CTUI_WM_MENUVIEW *mv) {
  return ctui_wm_menuview_level(mv)->count + (mv->depth > 0);
}

/* the item on row, or NULL for the back row / nothing */
static const CTUI_WM_MENUVIEW_ITEM *row_item(const CTUI_WM_MENUVIEW *mv,
                                             int row) {
  const CTUI_WM_MENUVIEW_ITEM *level = ctui_wm_menuview_level(mv);
  int i = row - (mv->depth > 0);
  return i >= 0 && i < level->count ? &level->items[i] : NULL;
}

static int selectable(const CTUI_WM_MENUVIEW *mv, int row) {
  if (mv->depth > 0 && row == 0) {
    return 1;
  }
  const CTUI_WM_MENUVIEW_ITEM *item = row_item(mv, row);
  return item && !item->separator && item->enabled;
}

/* the first selectable row from row on, going by step (+1/-1); -1 if none */
static int find_selectable(const CTUI_WM_MENUVIEW *mv, int row, int step) {
  int rows = ctui_wm_menuview_rows(mv);
  for (; row >= 0 && row < rows; row += step) {
    if (selectable(mv, row)) {
      return row;
    }
  }
  return -1;
}

int ctui_wm_menuview_load(CTUI_WM_MENUVIEW *mv, const CTUI_JSON *msg) {
  const CTUI_JSON *m = ctui_json_get(msg, "menu");
  if (!m || m->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  unsigned gen = ctui_json_uint(ctui_json_get(m, "gen"), 0);
  item_free(&mv->root);
  mv->open = ctui_json_bool(ctui_json_get(m, "open"), 0);
  if (mv->have_gen && gen != mv->gen) {
    mv->open = 0; /* someone else's menu now */
  }
  mv->gen = gen;
  mv->have_gen = 1;
  mv->up = ctui_json_bool(ctui_json_get(m, "up"), 0);
  mv->anchor_y = ctui_json_int(ctui_json_get(m, "anchor_y"), 0);
  mv->cell_h = ctui_json_int(ctui_json_get(m, "cell_h"), 0);
  items_load(&mv->root, ctui_json_get(m, "items"));

  /* an update may have taken our submenu away: stay as deep as still
   * exists, and keep the selection on something selectable */
  const CTUI_WM_MENUVIEW_ITEM *level = &mv->root;
  int d = 0;
  for (; d < mv->depth; d++) {
    const CTUI_WM_MENUVIEW_ITEM *next = child(level, mv->path[d]);
    if (!next || !next->submenu) {
      break;
    }
    level = next;
  }
  mv->depth = d;
  int rows = ctui_wm_menuview_rows(mv);
  if (mv->sel >= rows || (mv->sel >= 0 && !selectable(mv, mv->sel))) {
    mv->sel = -1;
  }
  return 1;
}

/* --- navigation --- */

/* the selection lands on the first real item of a level, not its back row
 * (a keyboard user entering a submenu wants its items) */
static void select_first(CTUI_WM_MENUVIEW *mv) {
  mv->sel = find_selectable(mv, mv->depth > 0, 1);
  if (mv->sel < 0) {
    mv->sel = find_selectable(mv, 0, 1);
  }
}

int ctui_wm_menuview_back(CTUI_WM_MENUVIEW *mv) {
  if (mv->depth == 0) {
    return 0;
  }
  int from = mv->path[--mv->depth];
  /* land on the submenu we came out of */
  const CTUI_WM_MENUVIEW_ITEM *level = ctui_wm_menuview_level(mv);
  mv->sel = -1;
  for (int i = 0; i < level->count; i++) {
    if (level->items[i].id == from) {
      mv->sel = i + (mv->depth > 0);
    }
  }
  if (mv->sel < 0) {
    select_first(mv);
  }
  return 1;
}

int ctui_wm_menuview_activate(CTUI_WM_MENUVIEW *mv, int row, char *out,
                              size_t cap) {
  if (mv->depth > 0 && row == 0) {
    ctui_wm_menuview_back(mv);
    return 0;
  }
  const CTUI_WM_MENUVIEW_ITEM *item = row_item(mv, row);
  if (!item || item->separator || !item->enabled) {
    return 0;
  }
  if (item->submenu) {
    if (mv->depth == CTUI_WM_MENUVIEW_DEPTH) {
      return 0;
    }
    mv->path[mv->depth++] = item->id;
    int id = item->id; /* item lives in the tree; don't touch it after */
    select_first(mv);
    snprintf(out, cap,
             "{\"cmd\":\"menu\",\"action\":\"show\",\"gen\":%u,"
             "\"id\":%d}",
             mv->gen, id);
    return 1;
  }
  snprintf(out, cap,
           "{\"cmd\":\"menu\",\"action\":\"click\",\"gen\":%u,\"id\":%d}",
           mv->gen, item->id);
  return 1;
}

void ctui_wm_menuview_move(CTUI_WM_MENUVIEW *mv, int delta) {
  int step = delta < 0 ? -1 : 1;
  int rows = ctui_wm_menuview_rows(mv);
  int from = mv->sel < 0 ? (step > 0 ? -1 : rows) : mv->sel;
  int next = find_selectable(mv, from + step, step);
  if (next >= 0) {
    mv->sel = next;
  }
}

/* --- drawing --- */

static void fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                 unsigned char bg) {
  for (int c = 0; c < self->w; c++) {
    ctui_widget_puts(self, comp, row, c, " ", CTUI_COLOR_DEFAULT, bg);
  }
}

/* the selected row's text on the look's accent bar (NULL: none) */
static const unsigned char *g_sel_rgb;

/* columns of the look's ▶ / ◀ (its glyph in the middle one: where the
 * text's › / ‹ goes) */
#define ARROW_COLS 3

/* the look's ▶ (a submenu; ◀: the way back) over ARROW_COLS from col, on
 * the accent in accent_text when sel; 1 if drawn */
static int arrow(CTUI_WM_MENUVIEW *mv, const CTUI_WIDGET *self, int row,
                 int col, CTUI_LOOK_GLYPH g, int sel, int off) {
  const CTUI_LOOK *l = ctui_drawn_look();
  if (!l || !ctui_drawn_on() || col < 0) {
    return 0;
  }
  CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_CHIP,
                         .glyph = g,
                         .flags = off ? CTUI_LOOK_CTL_OFF : 0};
  if (sel) {
    const unsigned char *t = l->color[CTUI_LOOK_ACCENT_TEXT],
                        *a = l->color[CTUI_LOOK_ACCENT];
    c.tint =
        CTUI_LOOK_CTL_TINT | (uint32_t)t[0] << 16 | (uint32_t)t[1] << 8 | t[2];
    c.under =
        CTUI_LOOK_CTL_TINT | (uint32_t)a[0] << 16 | (uint32_t)a[1] << 8 | a[2];
  }
  return ctui_drawn_under(&mv->under, self, row, col, &c, ARROW_COLS);
}

/* s at row/col, cut ("…") to end before column `end`; on the look's
 * accent bar in its accent_text */
static void put_cut(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                    int end, const char *s, unsigned char fg,
                    unsigned char bg) {
  ctui_wm_look_puts_cut(self, comp, row, col, s, end - col, fg, bg, g_sel_rgb);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_MENUVIEW *mv);

void ctui_wm_menuview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_MENUVIEW *mv = self->widget_data;
  ctui_drawn_under_begin(&mv->under);
  if (mv->open && self->w >= 4) {
    render(self, comp, mv);
  }
  g_sel_rgb = NULL;
  ctui_drawn_under_end(&mv->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_MENUVIEW *mv) {
  const CTUI_WM_MENUVIEW_ITEM *level = ctui_wm_menuview_level(mv);
  int toggles = 0, icons = 0;
  for (int i = 0; i < level->count; i++) {
    toggles |= level->items[i].toggle != 0;
    icons |= ctui_icon_id(level->items[i].icon) != 0;
  }
  int rows = ctui_wm_menuview_rows(mv);
  for (int row = 0; row < rows && row < self->h; row++) {
    int sel = row == mv->sel;
    unsigned char fg = sel ? mv->sel_fg : mv->fg;
    unsigned char bg = sel ? mv->sel_bg : mv->bg;
    int back = mv->depth > 0 && row == 0;
    /* the look's arrow: the way back's at the left, a submenu's at the
     * right, the bar beside it */
    int drawn_arrow = 0;
    if (back) {
      drawn_arrow = arrow(mv, self, row, 0, CTUI_LOOK_GLYPH_BACK, sel, 0);
    } else if (row_item(mv, row)->submenu) {
      drawn_arrow =
          arrow(mv, self, row, self->w - ARROW_COLS, CTUI_LOOK_GLYPH_PLAY, sel,
                !row_item(mv, row)->enabled);
    }
    int bar_col = drawn_arrow && back ? ARROW_COLS : 0;
    g_sel_rgb = NULL;
    if (sel && (g_sel_rgb = ctui_wm_look_accent_bar(
                    &mv->under, self, row, bar_col,
                    self->w - (drawn_arrow ? ARROW_COLS : 0)))) {
      bg = mv->bg; /* the bar under the text says it */
    } else if (sel) {
      fill(self, comp, row, bg);
    }
    if (back) {
      const CTUI_WM_MENUVIEW_ITEM *up = &mv->root;
      for (int d = 0; d < mv->depth - 1; d++) {
        up = child(up, mv->path[d]);
      }
      const CTUI_WM_MENUVIEW_ITEM *here = child(up, mv->path[mv->depth - 1]);
      char way[256];
      snprintf(way, sizeof way, "%s%s", drawn_arrow ? "" : "\xe2\x80\xb9 ",
               here && here->label ? here->label : "");
      put_cut(self, comp, row, drawn_arrow ? ARROW_COLS : 1, self->w - 1, way,
              fg, bg);
      continue;
    }
    const CTUI_WM_MENUVIEW_ITEM *item = row_item(mv, row);
    if (item->separator) {
      if (ctui_wm_look_groove(&mv->under, self, row, 1, self->w - 2)) {
        continue;
      }
      for (int c = 1; c < self->w - 1; c++) {
        ctui_widget_puts(self, comp, row, c, "\xe2\x94\x80", mv->dim_fg,
                         mv->bg);
      }
      continue;
    }
    if (!item->enabled) {
      fg = mv->dim_fg; /* never selected, so never on sel_bg */
    }
    int col = 1;
    if (toggles) {
      const char *mark = "    ";
      if (item->toggle == 1) {
        mark = item->state == 1 ? "[x] " : "[ ] ";
      } else if (item->toggle == 2) {
        mark = item->state == 1 ? "(\xe2\x80\xa2) " : "( ) ";
      }
      /* in a look: a check box / radio button over the brackets */
      CTUI_LOOK_CONTROL box = {
          .kind = item->toggle == 2 ? CTUI_LOOK_CTL_RADIO : CTUI_LOOK_CTL_CHECK,
          .flags = (item->state == 1 ? CTUI_LOOK_CTL_CHECKED : 0) |
                   (item->enabled ? 0 : CTUI_LOOK_CTL_OFF)};
      if (!item->toggle ||
          !ctui_drawn_or_text(self, comp, row, col, &box, CTUI_DRAWN_PICTO_COLS,
                              NULL, self->w - 1 - col, fg, bg)) {
        put_cut(self, comp, row, col, self->w - 1, mark, fg, bg);
      }
      col += 4;
    }
    if (icons) {
      /* one column for all: labels line up whether or not they have one */
      ctui_icon_put(self, comp, row, col, ctui_icon_id(item->icon), bg);
      col += CTUI_ICON_COLS + 1;
    }
    int end = item->submenu ? self->w - 3 : self->w - 1;
    put_cut(self, comp, row, col, end, item->label, fg, bg);
    if (item->submenu && !drawn_arrow) {
      put_cut(self, comp, row, self->w - 2, self->w, "\xe2\x80\xba", fg, bg);
    }
  }
}

/* --- the popup --- */

static void send(CTUI_WM_MENUVIEW *mv, const char *cmd) {
  ctui_wm_hubconn_send(&mv->conn, cmd);
}

/* tells the supervisor we're done (on a key: the focus is still ours to
 * give back), and goes */
static void close_menu(CTUI_WM_MENUVIEW *mv, const char *why, int key) {
  ctui_logf(E_INF, "[CTUI_WM:MENU] - closing (%s) @ tick %d\n", why,
            ctui_tick_advance());
  char cmd[128];
  snprintf(cmd, sizeof cmd,
           "{\"cmd\":\"menu\",\"action\":\"close\",\"gen\":%u%s}", mv->gen,
           key ? ",\"key\":true" : "");
  send(mv, cmd);
  ctui_app_quit();
}

/* fits the panel to the level shown; growing upwards (a bar at the bottom)
 * moves its top edge too, so it stays on the bar */
static void fit(CTUI_WM_MENUVIEW *mv) {
  int lines = ctui_wm_menuview_rows(mv);
  if (lines < 1) {
    lines = 1;
  }
  lines += mv->frame_lines;
  if (lines == mv->panel_lines || !mv->kitty.self_id) {
    return;
  }
  char nlines[32], top[32];
  snprintf(nlines, sizeof nlines, "lines=%d", lines);
  int y = mv->anchor_y - lines * mv->cell_h;
  snprintf(top, sizeof top, "margin-top=%d", y > 0 ? y : 0);
  const char *settings[] = {nlines, mv->up && mv->cell_h ? top : NULL, NULL};
  if (ctui_wm_kitty_panel_set(&mv->kitty, mv->kitty.self_id, settings) == 0) {
    mv->panel_lines = lines;
  }
}

static void activate(CTUI_WM_MENUVIEW *mv, int row) {
  char cmd[128];
  if (ctui_wm_menuview_activate(mv, row, cmd, sizeof cmd)) {
    send(mv, cmd);
  }
  fit(mv);
}

static int back(CTUI_WM_MENUVIEW *mv) {
  if (!ctui_wm_menuview_back(mv)) {
    close_menu(mv, "esc", 1);
    return 0;
  }
  fit(mv);
  return 1;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_MENUVIEW *mv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int row = m->row - self->y;
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    ctui_wm_menuview_move(mv, m->action == CTUI_MOUSE_SCROLL_UP ? -1 : 1);
    return 1;
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_MOTION) {
    int sel = selectable(mv, row) ? row : -1;
    if (sel == mv->sel) {
      return 0;
    }
    mv->sel = sel;
    return 1;
  }
  if (m->action == CTUI_MOUSE_PRESS && (m->button == 0 || m->button == 2)) {
    activate(mv, row);
    return 1;
  }
  return 0;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_MENUVIEW *mv = self->widget_data;
  CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  switch (kp->type) {
  case CTUI_KEY_UP:
    ctui_wm_menuview_move(mv, -1);
    return 1;
  case CTUI_KEY_DOWN:
  case CTUI_KEY_TAB:
    ctui_wm_menuview_move(mv, 1);
    return 1;
  case CTUI_KEY_HOME:
    mv->sel = -1;
    ctui_wm_menuview_move(mv, 1);
    return 1;
  case CTUI_KEY_END:
    mv->sel = -1;
    ctui_wm_menuview_move(mv, -1);
    return 1;
  case CTUI_KEY_ENTER:
  case CTUI_KEY_RIGHT:
    if (mv->sel >= 0) {
      activate(mv, mv->sel);
    }
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_ESC:
    return back(mv);
  case CTUI_KEY_CHAR:
    if (kp->ch == ' ' && mv->sel >= 0) {
      activate(mv, mv->sel);
      return 1;
    }
    if (kp->ch == 0x7f || kp->ch == 0x08) {
      return back(mv);
    }
    if (kp->ch == 0x03) {
      close_menu(mv, "ctrl+c", 1);
    }
    return 0;
  default:
    return 0;
  }
}

static int handle_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_MENUVIEW *mv = self->widget_data;
  CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  if (!f->focused) {
    close_menu(mv, "focus lost", 0);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_MENUVIEW *mv = conn->widget->widget_data;
  if (!msg) {
    ctui_app_quit(); /* the supervisor's gone: nobody to click for */
    return 0;
  }
  if (!ctui_wm_menuview_load(mv, msg)) {
    return 0;
  }
  if (!mv->open) {
    ctui_logf(E_INF, "[CTUI_WM:MENU] - menu closed @ tick %d\n",
              ctui_tick_advance());
    ctui_app_quit();
    return 0;
  }
  fit(mv);
  return 1;
}

void ctui_wm_menuview_setup(CTUI_WIDGET *self) {
  CTUI_WM_MENUVIEW *mv = self->widget_data;
  mv->conn = (CTUI_WM_HUBCONN){
      .role = "menu", .widget = self, .on_message = on_message};
  ctui_mouse_enable(1);
  ctui_focus_enable();
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_event_register("input", CTUI_FOCUS_EVENT, self, handle_focus);
  ctui_wm_hubconn_start(&mv->conn);
  if (!ctui_wm_hubconn_connected(&mv->conn)) {
    ctui_app_quit();
    return;
  }
  /* launched with keep_focus (kitty doesn't hand focus to a new os-panel
   * anyway): take it, so the keyboard works and a click elsewhere is a
   * focus-out */
  if (ctui_wm_kitty_from_env(&mv->kitty) == 0 && mv->kitty.self_id) {
    ctui_wm_kitty_match(&mv->kitty, "focus-window", "id", mv->kitty.self_id, 0);
  }
}
