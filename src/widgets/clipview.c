/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/clipview.h"

#include "widgets/lookbits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

CTUI_WM_CLIPVIEW ctui_wm_clipview_make(void) {
  return (CTUI_WM_CLIPVIEW){.fg = CTUI_COLOR_DEFAULT,
                            .bg = CTUI_COLOR_DEFAULT,
                            .dim_fg = CTUI_COLOR_BLUE,
                            .cur_fg = CTUI_COLOR_GREEN,
                            .sel_fg = CTUI_COLOR_BLACK,
                            .sel_bg = CTUI_COLOR_CYAN,
                            .title = "Clipboard",
                            .empty = "clipboard empty",
                            .sel = -1,
                            .conn = {.fd = -1}};
}

/* --- the entries --- */

static void items_free(CTUI_WM_CLIPVIEW *view) {
  for (int i = 0; i < view->count; i++) {
    free(view->items[i].text);
  }

  free(view->items);
  view->items = NULL;
  view->count = 0;
}

void ctui_wm_clipview_clear(CTUI_WM_CLIPVIEW *view) {
  items_free(view);
  free(view->shown);
  view->shown = NULL;
  view->nshown = 0;
  view->loaded = 0;
}

/* ASCII-case-insensitive substring */
static int matches(const char *text, const char *needle) {
  size_t len = strlen(needle);
  for (const char *cur = text; len && *cur; cur++) {
    size_t slot = 0;
    while (slot < len && cur[slot]) {
      char a = cur[slot];
      char b = needle[slot];

      a = a >= 'A' && a <= 'Z' ? a + 32 : a;
      b = b >= 'A' && b <= 'Z' ? b + 32 : b;

      if (a != b) {
        break;
      }

      slot++;
    }

    if (slot == len) {
      return 1;
    }
  }

  return len == 0;
}

/* the item id is shown at, -1 if it isn't */
static int shown_index(const CTUI_WM_CLIPVIEW *view, unsigned id) {
  for (int i = 0; i < view->nshown; i++) {
    if (view->items[view->shown[i]].id == id) {
      return i;
    }
  }

  return -1;
}

/* recomputes shown from the filter, keeping the selection on the same
 * entry if it's still there (else on the first) */
static void refilter(CTUI_WM_CLIPVIEW *view, unsigned keep_id) {
  free(view->shown);
  view->shown =
      malloc((size_t)(view->count ? view->count : 1) * sizeof *view->shown);
  view->nshown = 0;

  for (int i = 0; i < view->count; i++) {
    if (matches(view->items[i].text, view->filter)) {
      view->shown[view->nshown++] = i;
    }
  }

  if (view->popup) {
    int at = keep_id ? shown_index(view, keep_id) : -1;
    view->sel = at >= 0 ? at : view->nshown > 0 ? 0 : -1;
  }

  if (view->top > view->nshown - 1) {
    view->top = view->nshown > 0 ? view->nshown - 1 : 0;
  }
}

static unsigned selected_id(const CTUI_WM_CLIPVIEW *view) {
  return view->sel >= 0 && view->sel < view->nshown
             ? view->items[view->shown[view->sel]].id
             : 0;
}

int ctui_wm_clipview_load(CTUI_WM_CLIPVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *child = ctui_json_get(msg, "clipboard");
  if (!child || child->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  unsigned keep = selected_id(view);
  items_free(view);
  view->loaded = 1;
  view->current = ctui_json_uint(ctui_json_get(child, "current"), 0);
  const CTUI_JSON *items = ctui_json_get(child, "items");

  if (items && items->type == CTUI_JSON_ARRAY) {
    view->items =
        calloc((size_t)(items->count ? items->count : 1), sizeof *view->items);
    for (int i = 0; i < items->count; i++) {
      const CTUI_JSON *json = &items->items[i];
      view->items[view->count++] = (CTUI_WM_CLIPVIEW_ITEM){
          .id = ctui_json_uint(ctui_json_get(json, "id"), 0),
          .text = strdup(ctui_json_str(ctui_json_get(json, "text"), "")),
          .lines = ctui_json_int(ctui_json_get(json, "lines"), 1),
      };
    }
  }

  refilter(view, keep);
  return 1;
}

/* --- drawing --- */

static void fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                 unsigned char bg) {
  for (int c = 0; c < self->w; c++) {
    ctui_widget_puts(self, comp, row, c, " ", CTUI_COLOR_DEFAULT, bg);
  }
}

/* s at row/col, cut to end before column `end`; returns the column after */
/* the selected row's text on the look's accent bar (NULL: none) */
static int put_cut(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                   int end, const char *text, unsigned char fg,
                   unsigned char bg) {
  if (end <= col) {
    return col;
  }

  return col + ctui_wm_look_puts_cut(
                   self, comp, row, col, text, end - col, fg, bg,
                   ((const CTUI_WM_CLIPVIEW *)self->widget_data)->sel_rgb);
}

/* an entry's one-line form: its first non-blank line, tabs and control
 * characters as spaces, runs of spaces collapsed */
static void one_line(const char *text, char *out, size_t cap) {
  const char *cur = text;
  while (*cur == ' ' || *cur == '\t' || *cur == '\n' || *cur == '\r') {
    cur++;
  }

  size_t count = 0;
  int space = 0;

  for (; *cur && *cur != '\n' && count + 1 < cap; cur++) {
    unsigned char ch = (unsigned char)*cur;
    if (ch < 0x20 || ch == 0x7f) {
      ch = ' ';
    }

    if (ch == ' ' && space) {
      continue;
    }

    space = ch == ' ';
    out[count++] = (char)ch;
  }

  while (count > 0 && out[count - 1] == ' ') {
    count--;
  }

  out[count] = '\0';
}

static void draw_entry(CTUI_WM_CLIPVIEW *view, CTUI_WIDGET *self,
                       CTUI_COMPOSITOR *comp, int row, int i, int selected) {
  const CTUI_WM_CLIPVIEW_ITEM *item = &view->items[view->shown[i]];
  unsigned char fg = selected ? view->sel_fg : view->fg;
  unsigned char bg = selected ? view->sel_bg : view->bg;

  view->sel_rgb =
      selected ? ctui_wm_look_accent_bar(&view->under, self, row, 0, self->w)
               : NULL;
  if (view->sel_rgb) {
    bg = view->bg; /* the bar under the text says it */
  }

  else if (selected) {
    fill(self, comp, row, bg);
  }

  if (item->id == view->current) {
    ctui_widget_puts(self, comp, row, 0, "\xe2\x97\x8f", /* ● */
                     selected ? fg : view->cur_fg, bg);
  }

  char more[24] = "";
  if (item->lines > 1) {
    snprintf(more, sizeof more, " +%d", item->lines - 1);
  }

  int more_w = (int)strlen(more);
  char line[512];
  one_line(item->text, line, sizeof line);
  int end = self->w - more_w;
  int col = put_cut(self, comp, row, 2, end, line, fg, bg);

  if (ctui_utf8_width(line) > end - 2 && end - 1 > 2) {
    /* cut: an ellipsis in the last column the text had */
    ctui_widget_puts(self, comp, row, end - 1, "\xe2\x80\xa6", fg, bg);
    col = end;
  }

  if (more_w) {
    put_cut(self, comp, row, col, self->w, more, selected ? fg : view->dim_fg,
            bg);
  }

  view->sel_rgb = NULL;
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_CLIPVIEW *view);

void ctui_wm_clipview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_CLIPVIEW *view = self->widget_data;
  ctui_drawn_under_begin(&view->under);
  render(self, comp, view);
  ctui_drawn_under_end(&view->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_CLIPVIEW *view) {
  view->list_row = 0;
  view->list_rows = 0;
  view->bar = 0;
  view->clear_col = view->clear_end = -1;

  if (self->w < 4 || self->h < 1) {
    return;
  }

  int row = 0;
  if (view->popup) {
    char prompt[sizeof view->filter + 8];
    snprintf(prompt, sizeof prompt, "\xe2\x80\xba %s", view->filter); /* › */
    char count[32];
    snprintf(count, sizeof count, " %d/%d", view->nshown, view->count);
    int end = self->w - (int)strlen(count);
    /* in a look the filter is a sunken field (its count beside it) */
    ctui_wm_look_field(&view->under, self, 0, 0, end);
    int col = put_cut(self, comp, 0, 0, end, prompt, view->fg, view->bg);

    if (col < end) {
      ctui_widget_puts(self, comp, 0, col, "\xe2\x96\x8f", view->cur_fg,
                       view->bg); /* ▏ the cursor */
    }

    put_cut(self, comp, 0, end, self->w, count, view->dim_fg, view->bg);
    row = 1;
  }

  else if (view->title[0] && self->h >= 3) {
    char head[128];
    snprintf(head, sizeof head, "%s (%d)", view->title, view->count);
    put_cut(self, comp, 0, 0, self->w - 6, head, view->fg, view->bg);

    if (view->count > 0) {
      view->clear_col = self->w - 5;
      view->clear_end = self->w;
      ctui_widget_puts(self, comp, 0, view->clear_col, "clear", view->dim_fg,
                       view->bg);
    }

    row = 1;
  }

  view->list_row = row;
  view->list_rows = self->h - row;

  if (view->nshown == 0) {
    const char *text = view->count > 0 ? "no match" : view->empty;
    put_cut(self, comp, row, view->popup ? 2 : 0, self->w, text, view->dim_fg,
            view->bg);
    return;
  }

  /* keep the selection on screen, and no empty rows below the last entry
   * while there's more above */
  if (view->sel >= 0 && view->sel < view->top) {
    view->top = view->sel;
  }

  if (view->sel >= view->top + view->list_rows) {
    view->top = view->sel - view->list_rows + 1;
  }

  if (view->top > view->nshown - view->list_rows) {
    view->top = view->nshown - view->list_rows;
  }

  if (view->top < 0) {
    view->top = 0;
  }

  /* more than fit: a scrollbar in the last column, the entries beside it */
  view->bar = view->nshown > view->list_rows && self->w > 12;
  self->w -= view->bar;

  for (int i = view->top; i < view->nshown && row < self->h; i++, row++) {
    draw_entry(view, self, comp, row, i, view->popup && i == view->sel);
  }

  self->w += view->bar;
  if (view->bar) {
    ctui_wm_look_scrollbar(self, comp, view->list_row, self->w - 1,
                           view->list_rows, view->nshown, view->top, view->fg,
                           view->dim_fg, view->bg);
  }
}

/* --- input --- */

static int command(char *out, size_t cap, const char *action, unsigned id) {
  if (id) {
    snprintf(out, cap, "{\"cmd\":\"clipboard\",\"action\":\"%s\",\"id\":%u}",
             action, id);
  }

  else {
    snprintf(out, cap, "{\"cmd\":\"clipboard\",\"action\":\"%s\"}", action);
  }

  return CTUI_WM_CLIPVIEW_SEND;
}

/* the shown entry at widget row, -1 if none */
static int entry_at(const CTUI_WM_CLIPVIEW *view, int row) {
  int i = view->top + row - view->list_row;
  return row >= view->list_row && row < view->list_row + view->list_rows &&
                 i >= 0 && i < view->nshown
             ? i
             : -1;
}

static void move(CTUI_WM_CLIPVIEW *view, int delta) {
  if (view->nshown == 0) {
    view->sel = -1;
    return;
  }

  int sel = (view->sel < 0 ? 0 : view->sel) + delta;
  view->sel = sel < 0 ? 0 : sel >= view->nshown ? view->nshown - 1 : sel;
}

int ctui_wm_clipview_mouse(CTUI_WM_CLIPVIEW *view, int row, int col, int button,
                           int wheel, int motion, char *out, size_t cap) {
  if (wheel) {
    if (view->popup) {
      move(view, -wheel);
    }

    else {
      view->top -= wheel;
      int max = view->nshown - view->list_rows;

      view->top = view->top > max ? max : view->top;
      view->top = view->top < 0 ? 0 : view->top;
    }

    return CTUI_WM_CLIPVIEW_REDRAW;
  }

  int i = entry_at(view, row);
  if (motion) {
    if (!view->popup || i < 0 || i == view->sel) {
      return 0;
    }

    view->sel = i;
    return CTUI_WM_CLIPVIEW_REDRAW;
  }

  if (!view->popup && row == 0 && view->clear_col >= 0 &&
      col >= view->clear_col && col < view->clear_end && button == 0) {
    return command(out, cap, "clear", 0);
  }

  if (i < 0) {
    return 0;
  }

  unsigned id = view->items[view->shown[i]].id;
  if (button == 1) {
    return command(out, cap, "remove", id);
  }

  if (button == 0) {
    return command(out, cap, "select", id) |
           (view->popup ? CTUI_WM_CLIPVIEW_CLOSE : 0);
  }

  return 0;
}

/* drops the filter's last UTF-8 character */
static void filter_backspace(CTUI_WM_CLIPVIEW *view) {
  size_t len = strlen(view->filter);
  while (len > 0 && ((unsigned char)view->filter[len - 1] & 0xc0) == 0x80) {
    len--;
  }

  view->filter[len > 0 ? len - 1 : 0] = '\0';
}

int ctui_wm_clipview_key(CTUI_WM_CLIPVIEW *view,
                         const CTUI_KEYPRESS_EVENT_DATA *keypress, char *out,
                         size_t cap) {
  int page = view->list_rows > 1 ? view->list_rows - 1 : 1;
  unsigned keep = selected_id(view);

  switch (keypress->type) {
  case CTUI_KEY_UP:
  case CTUI_KEY_BACKTAB:
    move(view, -1);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_DOWN:
  case CTUI_KEY_TAB:
    move(view, 1);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_PGUP:
    move(view, -page);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_PGDN:
    move(view, page);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_HOME:
    move(view, -view->nshown);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_END:
    move(view, view->nshown);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_ENTER:
    if (keep) {
      return command(out, cap, "select", keep) | CTUI_WM_CLIPVIEW_CLOSE;
    }

    return 0;
  case CTUI_KEY_DELETE:
    return keep ? command(out, cap, "remove", keep) : 0;
  case CTUI_KEY_ESC:
    return CTUI_WM_CLIPVIEW_CLOSE;
  case CTUI_KEY_CHAR:
    if (keypress->ch == 0x03) {
      /* ctrl+c */
      return CTUI_WM_CLIPVIEW_CLOSE;
    }

    if (keypress->ch == 0x7f || keypress->ch == 0x08) {
      filter_backspace(view);
    }

    else if (keypress->ch == 0x15) {
      /* ctrl+u */
      view->filter[0] = '\0';
    }

    else if (keypress->ch >= 0x20 &&
             !(keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
      char enc[8];
      int char_len = ctui_utf8_encode(keypress->ch, enc);
      size_t len = strlen(view->filter);

      if (char_len <= 0 || len + (size_t)char_len + 1 > sizeof view->filter) {
        return 0;
      }

      memcpy(view->filter + len, enc, (size_t)char_len);
      view->filter[len + (size_t)char_len] = '\0';
    }

    else {
      return 0;
    }

    view->top = 0;
    refilter(view, 0);
    return CTUI_WM_CLIPVIEW_REDRAW;
  default:
    return 0;
  }
}

/* --- running it --- */

static void act(CTUI_WM_CLIPVIEW *view, int what, const char *cmd,
                const char *why) {
  if (what & CTUI_WM_CLIPVIEW_SEND) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  if (what & CTUI_WM_CLIPVIEW_CLOSE) {
    ctui_logf(E_INF, "[CTUI_WM:CLIP] - popup closing (%s) @ tick %d\n", why,
              ctui_tick_advance());
    char close[64];

    command(close, sizeof close, "close", 0);
    ctui_wm_hubconn_send(&view->conn, close);
    ctui_app_quit();
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_CLIPVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (view->bar && (ctui_scrollbar_held(mouse) ||
                    ctui_widget_contains(self, mouse->row, mouse->col))) {
    int to = ctui_scrollbar_mouse(&view->scroll, self, view->list_row,
                                  self->w - 1, view->list_rows, view->nshown,
                                  view->list_rows, view->top, mouse);
    if (to >= 0) {
      /* the selection keeps its line of the view */
      if (view->sel >= 0) {
        int sel = view->sel + to - view->top;
        view->sel = sel < 0 ? 0 : sel >= view->nshown ? view->nshown - 1 : sel;
      }

      view->top = to;
      return 1;
    }
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : mouse->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                        : 0;
  int motion = mouse->action == CTUI_MOUSE_MOTION;

  if (!wheel && !motion && mouse->action != CTUI_MOUSE_PRESS) {
    return 0;
  }

  char cmd[128];
  int what =
      ctui_wm_clipview_mouse(view, mouse->row - self->y, mouse->col - self->x,
                             mouse->button, wheel, motion, cmd, sizeof cmd);

  act(view, what, cmd, "click");
  return what != 0;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_CLIPVIEW *view = self->widget_data;
  char cmd[128];
  int what = ctui_wm_clipview_key(view, event->event_data, cmd, sizeof cmd);

  act(view, what, cmd, "key");
  return what != 0;
}

static int handle_focus(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_CLIPVIEW *view = self->widget_data;
  CTUI_FOCUS_EVENT_DATA *data = event->event_data;

  if (!data->focused) {
    act(view, CTUI_WM_CLIPVIEW_CLOSE, NULL, "focus lost");
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_CLIPVIEW *view = conn->widget->widget_data;
  if (!msg) {
    if (view->popup) {
      ctui_app_quit(); /* the supervisor's gone: nothing to pick for */
      return 0;
    }

    ctui_wm_clipview_clear(view);
    return 1;
  }

  if (view->popup && ctui_json_get(msg, "clipboard_close")) {
    ctui_logf(E_INF,
              "[CTUI_WM:CLIP] - popup closed by the supervisor @ "
              "tick %d\n",
              ctui_tick_advance());
    ctui_app_quit();
    return 0;
  }

  return ctui_wm_clipview_load(view, msg);
}

void ctui_wm_clipview_setup(CTUI_WIDGET *self) {
  CTUI_WM_CLIPVIEW *view = self->widget_data;
  view->conn =
      (CTUI_WM_HUBCONN){.role = view->popup ? "clippopup" : "clipboard",
                        .widget = self,
                        .on_message = on_message};
  ctui_mouse_enable(view->popup ? CTUI_MOUSE_TRACK_ANY
                                : CTUI_MOUSE_TRACK_CLICKS);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);

  if (view->popup) {
    ctui_focus_enable();
    ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
    ctui_event_register("input", CTUI_FOCUS_EVENT, self, handle_focus);
  }

  ctui_wm_hubconn_start(&view->conn);
  /* the popup lives for the supervisor's commands; without it, nothing */
  if (view->popup && !ctui_wm_hubconn_connected(&view->conn)) {
    ctui_app_quit();
  }
}
