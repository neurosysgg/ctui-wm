/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/launchview.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

CTUI_WM_LAUNCHVIEW ctui_wm_launchview_make(void) {
  CTUI_WM_LAUNCHVIEW lv = {.fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .sel_fg = CTUI_COLOR_BLACK,
                           .sel_bg = CTUI_COLOR_CYAN,
                           .prompt_fg = CTUI_COLOR_GREEN,
                           .hints = 1,
                           .sel = -1,
                           .conn = {.fd = -1}};
  ctui_wm_launcher_init(&lv.l);
  return lv;
}

void ctui_wm_launchview_free(CTUI_WM_LAUNCHVIEW *lv) {
  ctui_wm_launcher_free(&lv->l);
}

/* offer the pinned apps and the ones launched before even if they're
 * NoDisplay: KDE's "open with" entries often are, and they may be the
 * only entry an app has */
static void unhide(CTUI_WM_LAUNCHVIEW *lv) {
  CTUI_WM_APPS *a = &lv->l.apps;
  for (int i = 0; lv->pinned && lv->pinned[i]; i++) {
    const CTUI_WM_APP *app = ctui_wm_apps_find(a, lv->pinned[i]);
    if (app) {
      a->apps[app - a->apps].hidden = 0;
    }
  }
  for (int i = 0; i < lv->l.hist_count; i++) {
    const CTUI_WM_APP *app = lv->l.hist[i].app
                                 ? ctui_wm_apps_find(a, lv->l.hist[i].key)
                                 : NULL;
    if (app) {
      a->apps[app - a->apps].hidden = 0;
    }
  }
}

void ctui_wm_launchview_refresh(CTUI_WM_LAUNCHVIEW *lv) {
  lv->l.now = (long)time(NULL);
  ctui_wm_launcher_complete(&lv->l, lv->input);
  lv->sel = lv->l.arg_mode || lv->l.cand_count == 0 ? -1 : 0;
  lv->top = 0;
}

int ctui_wm_launchview_load(CTUI_WM_LAUNCHVIEW *lv, const CTUI_WM_JSON *msg) {
  const CTUI_WM_JSON *h = ctui_wm_json_get(msg, "launcher");
  if (!h || !ctui_wm_launcher_hist_load(&lv->l, h)) {
    return 0;
  }
  unhide(lv);
  int sel = lv->sel;
  ctui_wm_launchview_refresh(lv);
  /* the user may have moved already; keep that if it still exists */
  if (sel >= 0 && sel < lv->l.cand_count) {
    lv->sel = sel;
  }
  return 1;
}

/* --- drawing --- */

static void fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                 unsigned char bg) {
  for (int c = 0; c < self->w; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', CTUI_COLOR_DEFAULT, bg);
  }
}

/* s at row/col, cut before column end; returns the column after it */
static int put_cut(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                   int end, const char *s, unsigned char fg,
                   unsigned char bg) {
  if (end <= col) {
    return col;
  }
  int width;
  size_t n = ctui_utf8_prefix(s, end - col, &width);
  char buf[n + 1];
  memcpy(buf, s, n);
  buf[n] = '\0';
  ctui_widget_puts(self, comp, row, col, buf, fg, bg);
  return col + width;
}

void ctui_wm_launchview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  lv->list_row = lv->list_rows = 0;
  if (self->w < 8 || self->h < 1) {
    return;
  }
  /* the line: its tail stays visible while it's longer than the row */
  char count[32] = "";
  if (lv->l.cand_count) {
    snprintf(count, sizeof count, " %d", lv->l.cand_count);
  }
  int end = self->w - (int)strlen(count) - 1;
  ctui_widget_puts(self, comp, 0, 0, "\xe2\x80\xba ", lv->prompt_fg,
                   lv->bg); /* › */
  const char *shown = lv->input;
  while (*shown && ctui_utf8_width(shown) > end - 2) {
    shown++;
    while ((*shown & 0xc0) == 0x80) {
      shown++;
    }
  }
  int col = put_cut(self, comp, 0, 2, end, shown, lv->fg, lv->bg);
  ctui_widget_puts(self, comp, 0, col, "\xe2\x96\x8f", lv->prompt_fg,
                   lv->bg); /* ▏ the cursor */
  put_cut(self, comp, 0, end, self->w, count, lv->dim_fg, lv->bg);

  int hint_row = lv->hints && self->h >= 5 ? self->h - 1 : -1;
  if (hint_row >= 0) {
    put_cut(self, comp, hint_row, 0, self->w,
            "\xe2\x8f\x8e run  \xe2\x87\xa7\xe2\x8f\x8e in a tab  "
            "ctrl+\xe2\x8f\x8e into the zone  tab complete  esc close",
            lv->dim_fg, lv->bg); /* ⏎ ⇧⏎ */
  }
  lv->list_row = 1;
  lv->list_rows = (hint_row >= 0 ? hint_row : self->h) - 1;
  if (lv->list_rows <= 0) {
    return;
  }
  if (lv->l.cand_count == 0) {
    if (lv->input[0]) {
      put_cut(self, comp, 1, 2, self->w,
              "\xe2\x8f\x8e runs it as a command", lv->dim_fg, lv->bg);
    }
    return;
  }
  if (lv->sel >= 0 && lv->sel < lv->top) {
    lv->top = lv->sel;
  }
  if (lv->sel >= lv->top + lv->list_rows) {
    lv->top = lv->sel - lv->list_rows + 1;
  }
  if (lv->top > lv->l.cand_count - lv->list_rows) {
    lv->top = lv->l.cand_count - lv->list_rows;
  }
  if (lv->top < 0) {
    lv->top = 0;
  }
  for (int r = 0; r < lv->list_rows && lv->top + r < lv->l.cand_count; r++) {
    int i = lv->top + r, row = lv->list_row + r;
    const CTUI_WM_CAND *c = &lv->l.cands[i];
    int selected = i == lv->sel;
    unsigned char fg = selected ? lv->sel_fg : lv->fg;
    unsigned char bg = selected ? lv->sel_bg : lv->bg;
    if (selected) {
      fill(self, comp, row, bg);
    }
    int after = put_cut(self, comp, row, 2, self->w - 1, c->label, fg, bg);
    put_cut(self, comp, row, after + 2, self->w - 1, c->detail,
            selected ? fg : lv->dim_fg, bg);
  }
}

/* --- input --- */

static const char *const RUN_KINDS[] = {"", "app", "line", "open"};

/* Enter with modifiers mods on candidate sel (-1: the line) */
static int accept(CTUI_WM_LAUNCHVIEW *lv, int sel, unsigned mods, char *out,
                  size_t cap) {
  char arg[4096];
  CTUI_WM_RUN_KIND kind =
      ctui_wm_launcher_accept(&lv->l, lv->input, sel, arg, sizeof arg);
  if (kind == CTUI_WM_RUN_NONE) {
    return 0;
  }
  const char *mode = mods & CTUI_MOD_CTRL    ? "place"
                     : mods & CTUI_MOD_SHIFT ? "tab"
                                             : "";
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"cmd\":\"launcher\",\"action\":\"run\","
                         "\"kind\":\"%s\",\"mode\":\"%s\",\"arg\":",
                     RUN_KINDS[kind], mode);
  ctui_wm_json_quote(&b, arg);
  ctui_wm_buf_add(&b, "}", 1);
  int fits = b.len < cap;
  if (fits) {
    memcpy(out, b.s, b.len + 1);
  }
  free(b.s);
  return fits ? CTUI_WM_LAUNCHVIEW_SEND | CTUI_WM_LAUNCHVIEW_CLOSE : 0;
}

static void move(CTUI_WM_LAUNCHVIEW *lv, int delta) {
  int n = lv->l.cand_count;
  if (n == 0) {
    lv->sel = -1;
    return;
  }
  int sel = lv->sel < 0 ? (delta > 0 ? delta - 1 : n + delta) : lv->sel + delta;
  lv->sel = sel < 0 ? 0 : sel >= n ? n - 1 : sel;
}

static void backspace(char *s) {
  size_t n = strlen(s);
  while (n > 0 && ((unsigned char)s[n - 1] & 0xc0) == 0x80) {
    n--;
  }
  s[n > 0 ? n - 1 : 0] = '\0';
}

/* ctrl+w: the last word, or the last part of a path ("~/a/b/" -> "~/a/") */
static void delete_word(char *s) {
  size_t n = strlen(s);
  while (n > 0 && s[n - 1] == ' ') {
    n--;
  }
  while (n > 0 && s[n - 1] == '/') {
    n--;
  }
  while (n > 0 && s[n - 1] != ' ' && s[n - 1] != '/') {
    n--;
  }
  s[n] = '\0';
}

int ctui_wm_launchview_key(CTUI_WM_LAUNCHVIEW *lv,
                           const CTUI_KEYPRESS_EVENT_DATA *kp, char *out,
                           size_t cap) {
  int page = lv->list_rows > 1 ? lv->list_rows - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
  case CTUI_KEY_BACKTAB:
    move(lv, -1);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  case CTUI_KEY_DOWN:
    move(lv, 1);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  case CTUI_KEY_PGUP:
    move(lv, -page);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  case CTUI_KEY_PGDN:
    move(lv, page);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  case CTUI_KEY_TAB: {
    char next[sizeof lv->input];
    if (ctui_wm_launcher_tab(&lv->l, lv->input, lv->sel, next, sizeof next)) {
      snprintf(lv->input, sizeof lv->input, "%s", next);
      ctui_wm_launchview_refresh(lv);
    } else if (lv->sel < 0) {
      move(lv, 1); /* nothing more in common: pick the first, then Tab again */
    }
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }
  case CTUI_KEY_ENTER:
    return accept(lv, lv->sel, kp->mods, out, cap);
  case CTUI_KEY_ESC:
    return CTUI_WM_LAUNCHVIEW_CLOSE;
  case CTUI_KEY_CHAR: {
    uint32_t ch = kp->ch;
    if (ch == 0x03) { /* ctrl+c */
      return CTUI_WM_LAUNCHVIEW_CLOSE;
    }
    if (ch == 0x7f || ch == 0x08) {
      backspace(lv->input);
    } else if (ch == 0x15) { /* ctrl+u */
      lv->input[0] = '\0';
    } else if (ch == 0x17) { /* ctrl+w */
      delete_word(lv->input);
    } else if (ch >= 0x20 && !(kp->mods & CTUI_MOD_ALT)) {
      char enc[8];
      int n = ctui_utf8_encode(ch, enc);
      size_t len = strlen(lv->input);
      if (n <= 0 || len + (size_t)n + 1 > sizeof lv->input) {
        return 0;
      }
      memcpy(lv->input + len, enc, (size_t)n);
      lv->input[len + (size_t)n] = '\0';
    } else {
      return 0;
    }
    ctui_wm_launchview_refresh(lv);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }
  default:
    return 0;
  }
}

int ctui_wm_launchview_mouse(CTUI_WM_LAUNCHVIEW *lv, int row, int col,
                             int wheel, int motion, char *out, size_t cap) {
  (void)col;
  if (wheel) {
    move(lv, -wheel);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }
  int i = lv->top + row - lv->list_row;
  if (row < lv->list_row || row >= lv->list_row + lv->list_rows || i < 0 ||
      i >= lv->l.cand_count) {
    return 0;
  }
  if (motion) {
    if (i == lv->sel) {
      return 0;
    }
    lv->sel = i;
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }
  lv->sel = i;
  return accept(lv, i, 0, out, cap);
}

/* --- running it --- */

static void act(CTUI_WM_LAUNCHVIEW *lv, int what, const char *cmd,
                const char *why) {
  if (what & CTUI_WM_LAUNCHVIEW_SEND) {
    ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - %s @ tick %d\n", cmd,
              ctui_tick_advance());
    ctui_wm_hubconn_send(&lv->conn, cmd);
  }
  if (what & CTUI_WM_LAUNCHVIEW_CLOSE) {
    ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - popup closing (%s) @ tick %d\n",
              why, ctui_tick_advance());
    ctui_wm_hubconn_send(&lv->conn,
                         "{\"cmd\":\"launcher\",\"action\":\"close\"}");
    ctui_app_quit();
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                    : 0;
  int motion = m->action == CTUI_MOUSE_MOTION;
  if (!wheel && !motion && (m->action != CTUI_MOUSE_PRESS || m->button)) {
    return 0;
  }
  char cmd[4200];
  int what = ctui_wm_launchview_mouse(lv, m->row - self->y, m->col - self->x,
                                      wheel, motion, cmd, sizeof cmd);
  act(lv, what, cmd, "click");
  return what != 0;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  char cmd[4200];
  int what = ctui_wm_launchview_key(lv, ev->event_data, cmd, sizeof cmd);
  act(lv, what, cmd, "key");
  return what != 0;
}

static int handle_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  if (!f->focused) {
    act(lv, CTUI_WM_LAUNCHVIEW_CLOSE, NULL, "focus lost");
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  CTUI_WM_LAUNCHVIEW *lv = conn->widget->widget_data;
  if (!msg) {
    ctui_app_quit(); /* the supervisor's gone: nothing would run it */
    return 0;
  }
  if (ctui_wm_json_get(msg, "launcher_close")) {
    ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - popup closed by the supervisor @ "
              "tick %d\n", ctui_tick_advance());
    ctui_app_quit();
    return 0;
  }
  return ctui_wm_launchview_load(lv, msg);
}

void ctui_wm_launchview_setup(CTUI_WIDGET *self) {
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  ctui_wm_apps_scan(&lv->l.apps, NULL);
  ctui_wm_launcher_scan_path(&lv->l, NULL);
  unhide(lv);
  ctui_wm_launchview_refresh(lv);

  lv->conn = (CTUI_WM_HUBCONN){
      .role = "launcher", .widget = self, .on_message = on_message};
  ctui_mouse_enable(1);
  ctui_focus_enable();
  /* shift/ctrl+Enter only differ from Enter under kitty's protocol */
  ctui_kitty_keys_enable();
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_event_register("input", CTUI_FOCUS_EVENT, self, handle_focus);
  ctui_wm_hubconn_start(&lv->conn);
  if (!ctui_wm_hubconn_connected(&lv->conn)) {
    ctui_app_quit();
  }
}
