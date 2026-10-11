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

static void items_free(CTUI_WM_CLIPVIEW *cv) {
  for (int i = 0; i < cv->count; i++) {
    free(cv->items[i].text);
  }
  free(cv->items);
  cv->items = NULL;
  cv->count = 0;
}

void ctui_wm_clipview_clear(CTUI_WM_CLIPVIEW *cv) {
  items_free(cv);
  free(cv->shown);
  cv->shown = NULL;
  cv->nshown = 0;
  cv->loaded = 0;
}

/* ASCII-case-insensitive substring */
static int matches(const char *text, const char *needle) {
  size_t n = strlen(needle);
  for (const char *p = text; n && *p; p++) {
    size_t k = 0;
    while (k < n && p[k]) {
      char a = p[k], b = needle[k];
      a = a >= 'A' && a <= 'Z' ? a + 32 : a;
      b = b >= 'A' && b <= 'Z' ? b + 32 : b;
      if (a != b) {
        break;
      }
      k++;
    }
    if (k == n) {
      return 1;
    }
  }
  return n == 0;
}

/* the item id is shown at, -1 if it isn't */
static int shown_index(const CTUI_WM_CLIPVIEW *cv, unsigned id) {
  for (int i = 0; i < cv->nshown; i++) {
    if (cv->items[cv->shown[i]].id == id) {
      return i;
    }
  }
  return -1;
}

/* recomputes shown from the filter, keeping the selection on the same
 * entry if it's still there (else on the first) */
static void refilter(CTUI_WM_CLIPVIEW *cv, unsigned keep_id) {
  free(cv->shown);
  cv->shown = malloc((size_t)(cv->count ? cv->count : 1) * sizeof *cv->shown);
  cv->nshown = 0;
  for (int i = 0; i < cv->count; i++) {
    if (matches(cv->items[i].text, cv->filter)) {
      cv->shown[cv->nshown++] = i;
    }
  }
  if (cv->popup) {
    int at = keep_id ? shown_index(cv, keep_id) : -1;
    cv->sel = at >= 0 ? at : cv->nshown > 0 ? 0 : -1;
  }
  if (cv->top > cv->nshown - 1) {
    cv->top = cv->nshown > 0 ? cv->nshown - 1 : 0;
  }
}

static unsigned selected_id(const CTUI_WM_CLIPVIEW *cv) {
  return cv->sel >= 0 && cv->sel < cv->nshown ? cv->items[cv->shown[cv->sel]].id
                                              : 0;
}

int ctui_wm_clipview_load(CTUI_WM_CLIPVIEW *cv, const CTUI_JSON *msg) {
  const CTUI_JSON *c = ctui_json_get(msg, "clipboard");
  if (!c || c->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  unsigned keep = selected_id(cv);
  items_free(cv);
  cv->loaded = 1;
  cv->current = ctui_json_uint(ctui_json_get(c, "current"), 0);
  const CTUI_JSON *items = ctui_json_get(c, "items");
  if (items && items->type == CTUI_JSON_ARRAY) {
    cv->items =
        calloc((size_t)(items->count ? items->count : 1), sizeof *cv->items);
    for (int i = 0; i < items->count; i++) {
      const CTUI_JSON *j = &items->items[i];
      cv->items[cv->count++] = (CTUI_WM_CLIPVIEW_ITEM){
          .id = ctui_json_uint(ctui_json_get(j, "id"), 0),
          .text = strdup(ctui_json_str(ctui_json_get(j, "text"), "")),
          .lines = ctui_json_int(ctui_json_get(j, "lines"), 1),
      };
    }
  }
  refilter(cv, keep);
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
                   int end, const char *s, unsigned char fg, unsigned char bg) {
  if (end <= col) {
    return col;
  }
  return col + ctui_wm_look_puts_cut(
                   self, comp, row, col, s, end - col, fg, bg,
                   ((const CTUI_WM_CLIPVIEW *)self->widget_data)->sel_rgb);
}

/* an entry's one-line form: its first non-blank line, tabs and control
 * characters as spaces, runs of spaces collapsed */
static void one_line(const char *text, char *out, size_t cap) {
  const char *p = text;
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
    p++;
  }
  size_t n = 0;
  int space = 0;
  for (; *p && *p != '\n' && n + 1 < cap; p++) {
    unsigned char ch = (unsigned char)*p;
    if (ch < 0x20 || ch == 0x7f) {
      ch = ' ';
    }
    if (ch == ' ' && space) {
      continue;
    }
    space = ch == ' ';
    out[n++] = (char)ch;
  }
  while (n > 0 && out[n - 1] == ' ') {
    n--;
  }
  out[n] = '\0';
}

static void draw_entry(CTUI_WM_CLIPVIEW *cv, CTUI_WIDGET *self,
                       CTUI_COMPOSITOR *comp, int row, int i, int selected) {
  const CTUI_WM_CLIPVIEW_ITEM *item = &cv->items[cv->shown[i]];
  unsigned char fg = selected ? cv->sel_fg : cv->fg;
  unsigned char bg = selected ? cv->sel_bg : cv->bg;
  cv->sel_rgb = selected
                    ? ctui_wm_look_accent_bar(&cv->under, self, row, 0, self->w)
                    : NULL;
  if (cv->sel_rgb) {
    bg = cv->bg; /* the bar under the text says it */
  } else if (selected) {
    fill(self, comp, row, bg);
  }
  if (item->id == cv->current) {
    ctui_widget_puts(self, comp, row, 0, "\xe2\x97\x8f", /* ● */
                     selected ? fg : cv->cur_fg, bg);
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
    put_cut(self, comp, row, col, self->w, more, selected ? fg : cv->dim_fg,
            bg);
  }
  cv->sel_rgb = NULL;
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_CLIPVIEW *cv);

void ctui_wm_clipview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_CLIPVIEW *cv = self->widget_data;
  ctui_drawn_under_begin(&cv->under);
  render(self, comp, cv);
  ctui_drawn_under_end(&cv->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_CLIPVIEW *cv) {
  cv->list_row = 0;
  cv->list_rows = 0;
  cv->bar = 0;
  cv->clear_col = cv->clear_end = -1;
  if (self->w < 4 || self->h < 1) {
    return;
  }
  int row = 0;
  if (cv->popup) {
    char prompt[sizeof cv->filter + 8];
    snprintf(prompt, sizeof prompt, "\xe2\x80\xba %s", cv->filter); /* › */
    char count[32];
    snprintf(count, sizeof count, " %d/%d", cv->nshown, cv->count);
    int end = self->w - (int)strlen(count);
    /* in a look the filter is a sunken field (its count beside it) */
    ctui_wm_look_field(&cv->under, self, 0, 0, end);
    int col = put_cut(self, comp, 0, 0, end, prompt, cv->fg, cv->bg);
    if (col < end) {
      ctui_widget_puts(self, comp, 0, col, "\xe2\x96\x8f", cv->cur_fg,
                       cv->bg); /* ▏ the cursor */
    }
    put_cut(self, comp, 0, end, self->w, count, cv->dim_fg, cv->bg);
    row = 1;
  } else if (cv->title[0] && self->h >= 3) {
    char head[128];
    snprintf(head, sizeof head, "%s (%d)", cv->title, cv->count);
    put_cut(self, comp, 0, 0, self->w - 6, head, cv->fg, cv->bg);
    if (cv->count > 0) {
      cv->clear_col = self->w - 5;
      cv->clear_end = self->w;
      ctui_widget_puts(self, comp, 0, cv->clear_col, "clear", cv->dim_fg,
                       cv->bg);
    }
    row = 1;
  }
  cv->list_row = row;
  cv->list_rows = self->h - row;
  if (cv->nshown == 0) {
    const char *text = cv->count > 0 ? "no match" : cv->empty;
    put_cut(self, comp, row, cv->popup ? 2 : 0, self->w, text, cv->dim_fg,
            cv->bg);
    return;
  }
  /* keep the selection on screen, and no empty rows below the last entry
   * while there's more above */
  if (cv->sel >= 0 && cv->sel < cv->top) {
    cv->top = cv->sel;
  }
  if (cv->sel >= cv->top + cv->list_rows) {
    cv->top = cv->sel - cv->list_rows + 1;
  }
  if (cv->top > cv->nshown - cv->list_rows) {
    cv->top = cv->nshown - cv->list_rows;
  }
  if (cv->top < 0) {
    cv->top = 0;
  }
  /* more than fit: a scrollbar in the last column, the entries beside it */
  cv->bar = cv->nshown > cv->list_rows && self->w > 12;
  self->w -= cv->bar;
  for (int i = cv->top; i < cv->nshown && row < self->h; i++, row++) {
    draw_entry(cv, self, comp, row, i, cv->popup && i == cv->sel);
  }
  self->w += cv->bar;
  if (cv->bar) {
    ctui_wm_look_scrollbar(self, comp, cv->list_row, self->w - 1, cv->list_rows,
                           cv->nshown, cv->top, cv->fg, cv->dim_fg, cv->bg);
  }
}

/* --- input --- */

static int command(char *out, size_t cap, const char *action, unsigned id) {
  if (id) {
    snprintf(out, cap, "{\"cmd\":\"clipboard\",\"action\":\"%s\",\"id\":%u}",
             action, id);
  } else {
    snprintf(out, cap, "{\"cmd\":\"clipboard\",\"action\":\"%s\"}", action);
  }
  return CTUI_WM_CLIPVIEW_SEND;
}

/* the shown entry at widget row, -1 if none */
static int entry_at(const CTUI_WM_CLIPVIEW *cv, int row) {
  int i = cv->top + row - cv->list_row;
  return row >= cv->list_row && row < cv->list_row + cv->list_rows && i >= 0 &&
                 i < cv->nshown
             ? i
             : -1;
}

static void move(CTUI_WM_CLIPVIEW *cv, int delta) {
  if (cv->nshown == 0) {
    cv->sel = -1;
    return;
  }
  int sel = (cv->sel < 0 ? 0 : cv->sel) + delta;
  cv->sel = sel < 0 ? 0 : sel >= cv->nshown ? cv->nshown - 1 : sel;
}

int ctui_wm_clipview_mouse(CTUI_WM_CLIPVIEW *cv, int row, int col, int button,
                           int wheel, int motion, char *out, size_t cap) {
  if (wheel) {
    if (cv->popup) {
      move(cv, -wheel);
    } else {
      cv->top -= wheel;
      int max = cv->nshown - cv->list_rows;
      cv->top = cv->top > max ? max : cv->top;
      cv->top = cv->top < 0 ? 0 : cv->top;
    }
    return CTUI_WM_CLIPVIEW_REDRAW;
  }
  int i = entry_at(cv, row);
  if (motion) {
    if (!cv->popup || i < 0 || i == cv->sel) {
      return 0;
    }
    cv->sel = i;
    return CTUI_WM_CLIPVIEW_REDRAW;
  }
  if (!cv->popup && row == 0 && cv->clear_col >= 0 && col >= cv->clear_col &&
      col < cv->clear_end && button == 0) {
    return command(out, cap, "clear", 0);
  }
  if (i < 0) {
    return 0;
  }
  unsigned id = cv->items[cv->shown[i]].id;
  if (button == 1) {
    return command(out, cap, "remove", id);
  }
  if (button == 0) {
    return command(out, cap, "select", id) |
           (cv->popup ? CTUI_WM_CLIPVIEW_CLOSE : 0);
  }
  return 0;
}

/* drops the filter's last UTF-8 character */
static void filter_backspace(CTUI_WM_CLIPVIEW *cv) {
  size_t n = strlen(cv->filter);
  while (n > 0 && ((unsigned char)cv->filter[n - 1] & 0xc0) == 0x80) {
    n--;
  }
  cv->filter[n > 0 ? n - 1 : 0] = '\0';
}

int ctui_wm_clipview_key(CTUI_WM_CLIPVIEW *cv,
                         const CTUI_KEYPRESS_EVENT_DATA *kp, char *out,
                         size_t cap) {
  int page = cv->list_rows > 1 ? cv->list_rows - 1 : 1;
  unsigned keep = selected_id(cv);
  switch (kp->type) {
  case CTUI_KEY_UP:
  case CTUI_KEY_BACKTAB:
    move(cv, -1);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_DOWN:
  case CTUI_KEY_TAB:
    move(cv, 1);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_PGUP:
    move(cv, -page);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_PGDN:
    move(cv, page);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_HOME:
    move(cv, -cv->nshown);
    return CTUI_WM_CLIPVIEW_REDRAW;
  case CTUI_KEY_END:
    move(cv, cv->nshown);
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
    if (kp->ch == 0x03) { /* ctrl+c */
      return CTUI_WM_CLIPVIEW_CLOSE;
    }
    if (kp->ch == 0x7f || kp->ch == 0x08) {
      filter_backspace(cv);
    } else if (kp->ch == 0x15) { /* ctrl+u */
      cv->filter[0] = '\0';
    } else if (kp->ch >= 0x20 && !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
      char enc[8];
      int n = ctui_utf8_encode(kp->ch, enc);
      size_t len = strlen(cv->filter);
      if (n <= 0 || len + (size_t)n + 1 > sizeof cv->filter) {
        return 0;
      }
      memcpy(cv->filter + len, enc, (size_t)n);
      cv->filter[len + (size_t)n] = '\0';
    } else {
      return 0;
    }
    cv->top = 0;
    refilter(cv, 0);
    return CTUI_WM_CLIPVIEW_REDRAW;
  default:
    return 0;
  }
}

/* --- running it --- */

static void act(CTUI_WM_CLIPVIEW *cv, int what, const char *cmd,
                const char *why) {
  if (what & CTUI_WM_CLIPVIEW_SEND) {
    ctui_wm_hubconn_send(&cv->conn, cmd);
  }
  if (what & CTUI_WM_CLIPVIEW_CLOSE) {
    ctui_logf(E_INF, "[CTUI_WM:CLIP] - popup closing (%s) @ tick %d\n", why,
              ctui_tick_advance());
    char close[64];
    command(close, sizeof close, "close", 0);
    ctui_wm_hubconn_send(&cv->conn, close);
    ctui_app_quit();
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_CLIPVIEW *cv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (cv->bar &&
      (ctui_scrollbar_held(m) || ctui_widget_contains(self, m->row, m->col))) {
    int to = ctui_scrollbar_mouse(&cv->scroll, self, cv->list_row, self->w - 1,
                                  cv->list_rows, cv->nshown, cv->list_rows,
                                  cv->top, m);
    if (to >= 0) { /* the selection keeps its line of the view */
      if (cv->sel >= 0) {
        int sel = cv->sel + to - cv->top;
        cv->sel = sel < 0 ? 0 : sel >= cv->nshown ? cv->nshown - 1 : sel;
      }
      cv->top = to;
      return 1;
    }
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                    : 0;
  int motion = m->action == CTUI_MOUSE_MOTION;
  if (!wheel && !motion && m->action != CTUI_MOUSE_PRESS) {
    return 0;
  }
  char cmd[128];
  int what = ctui_wm_clipview_mouse(cv, m->row - self->y, m->col - self->x,
                                    m->button, wheel, motion, cmd, sizeof cmd);
  act(cv, what, cmd, "click");
  return what != 0;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_CLIPVIEW *cv = self->widget_data;
  char cmd[128];
  int what = ctui_wm_clipview_key(cv, ev->event_data, cmd, sizeof cmd);
  act(cv, what, cmd, "key");
  return what != 0;
}

static int handle_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_CLIPVIEW *cv = self->widget_data;
  CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  if (!f->focused) {
    act(cv, CTUI_WM_CLIPVIEW_CLOSE, NULL, "focus lost");
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_CLIPVIEW *cv = conn->widget->widget_data;
  if (!msg) {
    if (cv->popup) {
      ctui_app_quit(); /* the supervisor's gone: nothing to pick for */
      return 0;
    }
    ctui_wm_clipview_clear(cv);
    return 1;
  }
  if (cv->popup && ctui_json_get(msg, "clipboard_close")) {
    ctui_logf(E_INF,
              "[CTUI_WM:CLIP] - popup closed by the supervisor @ "
              "tick %d\n",
              ctui_tick_advance());
    ctui_app_quit();
    return 0;
  }
  return ctui_wm_clipview_load(cv, msg);
}

void ctui_wm_clipview_setup(CTUI_WIDGET *self) {
  CTUI_WM_CLIPVIEW *cv = self->widget_data;
  cv->conn = (CTUI_WM_HUBCONN){.role = cv->popup ? "clippopup" : "clipboard",
                               .widget = self,
                               .on_message = on_message};
  ctui_mouse_enable(cv->popup ? CTUI_MOUSE_TRACK_ANY : CTUI_MOUSE_TRACK_CLICKS);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  if (cv->popup) {
    ctui_focus_enable();
    ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
    ctui_event_register("input", CTUI_FOCUS_EVENT, self, handle_focus);
  }
  ctui_wm_hubconn_start(&cv->conn);
  /* the popup lives for the supervisor's commands; without it, nothing */
  if (cv->popup && !ctui_wm_hubconn_connected(&cv->conn)) {
    ctui_app_quit();
  }
}
