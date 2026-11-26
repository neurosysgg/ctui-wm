/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/launchview.h"

#include "widgets/lookbits.h"

#include "base/config.h"
#include "look/icon.h"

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
                           .use_zsh = 1,
                           .sel = -1,
                           .bar_col = -1,
                           .conn = {.fd = -1}};
  ctui_wm_launcher_init(&lv.l);
  return lv;
}

void ctui_wm_launchview_free(CTUI_WM_LAUNCHVIEW *lv) {
  for (int i = 0; i < lv->icon_count; i++) {
    free(lv->icons[i].name);
    free(lv->icons[i].path);
  }
  free(lv->icons);
  ctui_wm_zcomp_stop(&lv->zsh);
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
    const CTUI_WM_APP *app =
        lv->l.hist[i].app ? ctui_wm_apps_find(a, lv->l.hist[i].key) : NULL;
    if (app) {
      a->apps[app - a->apps].hidden = 0;
    }
  }
}

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* the cursor as a byte offset (kept as the bytes after it, so 0 is the
 * end whatever the input) */
static size_t cursor(const CTUI_WM_LAUNCHVIEW *lv) {
  size_t len = strlen(lv->input);
  return lv->after < len ? len - lv->after : 0;
}

/* the input up to the cursor: what completes */
static void head(const CTUI_WM_LAUNCHVIEW *lv, char *out) {
  size_t n = cursor(lv);
  memcpy(out, lv->input, n);
  out[n] = '\0';
}

/* the list for the input as it is, zsh's answer or not */
static void list_now(CTUI_WM_LAUNCHVIEW *lv) {
  char h[sizeof lv->input];
  head(lv, h);
  ctui_wm_launcher_complete(&lv->l, h);
  lv->sel = lv->after || lv->l.cand_count == 0 ? -1
            : lv->l.arg_mode                   ? lv->l.presel
                                               : 0;
  lv->top = 0;
}

static void stop_waiting(CTUI_WM_LAUNCHVIEW *lv) {
  lv->zsh_pending = lv->zsh_late = 0;
  if (lv->zsh_timer) {
    ctui_timer_cancel(lv->zsh_timer);
    lv->zsh_timer = NULL;
  }
}

/* no more zsh for this popup: Tier 1's paths again */
static void zsh_drop(CTUI_WM_LAUNCHVIEW *lv, const char *why) {
  ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - zsh completion off (%s) @ tick %d\n",
            why, ctui_tick_advance());
  stop_waiting(lv);
  if (lv->zsh_watch) {
    ctui_io_unwatch(lv->zsh_watch);
    lv->zsh_watch = NULL;
  }
  ctui_wm_zcomp_stop(&lv->zsh);
  lv->l.zsh = 0;
}

/* zsh is slow: the list goes on without it until it answers */
static int handle_zsh_timer(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  ctui_timer_cancel(lv->zsh_timer);
  lv->zsh_timer = NULL;
  if (!lv->zsh_pending || lv->zsh_late) {
    return 0;
  }
  lv->zsh_late = 1;
  list_now(lv);
  return 1;
}

void ctui_wm_launchview_refresh(CTUI_WM_LAUNCHVIEW *lv) {
  lv->l.now = (long)time(NULL);
  char h[sizeof lv->input];
  head(lv, h);
  char url[4096], canon[2200];
  if (lv->l.zsh && ctui_wm_launcher_arg_start(h) >= 0 &&
      ctui_wm_launcher_search(&lv->l, h, NULL, url, sizeof url, canon,
                              sizeof canon) != 2) {
    CTUI_WM_ZCOMP *z = &lv->zsh;
    if (z->answered && strcmp(z->line, h) == 0) {
      stop_waiting(lv);
      list_now(lv);
      ctui_wm_launcher_add_zsh(&lv->l, h, z->rows);
      return;
    }
    /* not yet ready: the rc's end asks again */
    if (!z->busy || strcmp(z->line, h) != 0) {
      ctui_wm_zcomp_ask(z, h);
    }
    if (!lv->zsh_pending) {
      lv->zsh_pending = 1;
      if (!lv->zsh_timer && lv->conn.widget) {
        lv->zsh_timer = ctui_timer_register(CTUI_WM_LAUNCHVIEW_ZSH_MS,
                                            lv->conn.widget, handle_zsh_timer);
      }
    }
    return;
  }
  stop_waiting(lv);
  list_now(lv);
}

/* waits (a little) for zsh to answer the input: Tab acts on the list */
static void zsh_settle(CTUI_WM_LAUNCHVIEW *lv) {
  long end = now_ms() + 500;
  while (lv->zsh_pending && lv->l.zsh) {
    long left = end - now_ms();
    int r = left > 0 ? ctui_wm_zcomp_wait(&lv->zsh, (int)left) : 0;
    if (r < 0) {
      zsh_drop(lv, "gone");
    } else if (r == 0) {
      break;
    }
    ctui_wm_launchview_refresh(lv);
  }
  if (lv->zsh_pending && !lv->zsh_late) {
    lv->zsh_late = 1;
    list_now(lv);
  }
}

static int handle_zsh(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  int r = ctui_wm_zcomp_read(&lv->zsh);
  if (r < 0) {
    zsh_drop(lv, "gone");
    ctui_wm_launchview_refresh(lv);
    return 1;
  }
  if (r == 0 || !lv->zsh_pending) {
    return 0;
  }
  ctui_wm_launchview_refresh(lv); /* takes it (or, when ready, asks) */
  return !lv->zsh_pending;
}

/* the icon slot for an Icon= name, added if it's new (NULL: no name) */
static int icon_slot(CTUI_WM_LAUNCHVIEW *lv, const char *name) {
  if (!name || !*name) {
    return -1;
  }
  for (int i = 0; i < lv->icon_count; i++) {
    if (strcmp(lv->icons[i].name, name) == 0) {
      return i;
    }
  }
  lv->icons =
      realloc(lv->icons, (size_t)(lv->icon_count + 1) * sizeof *lv->icons);
  lv->icons[lv->icon_count].name = strdup(name);
  lv->icons[lv->icon_count].path = NULL;
  return lv->icon_count++;
}

int ctui_wm_launchview_load(CTUI_WM_LAUNCHVIEW *lv, const CTUI_JSON *msg) {
  const CTUI_JSON *icons = ctui_json_get(msg, "launcher_icons");
  if (icons && icons->type == CTUI_JSON_OBJECT) {
    for (int i = 0; i < icons->count; i++) {
      int k = icon_slot(lv, icons->keys[i]);
      if (k >= 0) {
        free(lv->icons[k].path);
        lv->icons[k].path = strdup(ctui_json_str(&icons->items[i], ""));
      }
    }
    return 1;
  }
  const CTUI_JSON *h = ctui_json_get(msg, "launcher");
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
/* the selected row's text on the look's accent bar (NULL: none) */
static int put_cut(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                   int end, const char *s, unsigned char fg, unsigned char bg) {
  if (end <= col) {
    return col;
  }
  return col + ctui_wm_look_puts_cut(
                   self, comp, row, col, s, end - col, fg, bg,
                   ((const CTUI_WM_LAUNCHVIEW *)self->widget_data)->sel_rgb);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_LAUNCHVIEW *lv);

void ctui_wm_launchview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  ctui_drawn_under_begin(&lv->under);
  render(self, comp, lv);
  lv->sel_rgb = NULL;
  ctui_drawn_under_end(&lv->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_LAUNCHVIEW *lv) {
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
  /* in a look the line is a sunken field (its count beside it) */
  ctui_wm_look_field(&lv->under, self, 0, 0, end + 1);
  ctui_widget_puts(self, comp, 0, 0, "\xe2\x80\xba ", lv->prompt_fg,
                   lv->bg); /* › */
  /* scrolled so the cursor (a column of its own) stays visible */
  char h[sizeof lv->input];
  head(lv, h);
  const char *shown = h;
  while (*shown && ctui_utf8_width(shown) > end - 3) {
    shown++;
    while ((*shown & 0xc0) == 0x80) {
      shown++;
    }
  }
  int col = put_cut(self, comp, 0, 2, end, shown, lv->fg, lv->bg);
  ctui_widget_puts(self, comp, 0, col, "\xe2\x96\x8f", lv->prompt_fg,
                   lv->bg); /* ▏ the cursor */
  put_cut(self, comp, 0, col + 1, end, lv->input + cursor(lv), lv->fg, lv->bg);
  put_cut(self, comp, 0, end, self->w, count, lv->dim_fg, lv->bg);

  int hint_row = lv->hints && self->h >= 5 ? self->h - 1 : -1;
  if (hint_row >= 0) {
    put_cut(self, comp, hint_row, 0, self->w,
            "\xe2\x8f\x8e run  \xe2\x87\xa7\xe2\x8f\x8e in a tab  "
            "ctrl+\xe2\x8f\x8e into the zone  tab complete  esc close",
            lv->dim_fg, lv->bg); /* ⏎ ⇧⏎ */
  }
  lv->bar_col = -1;
  lv->list_row = 1;
  lv->list_rows = (hint_row >= 0 ? hint_row : self->h) - 1;
  if (lv->list_rows <= 0) {
    return;
  }
  /* in a look the list is a list box: sunken, the groove inside, the
   * selection's bar within its edges */
  CTUI_LOOK_CONTROL box = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_FIELD,
                           .sides = 0xf,
                           .span = self->w,
                           .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                    CTUI_LOOK_BOX_FLUSH |
                                    CTUI_LOOK_BOX_FLUSH_X};
  int boxed =
      ctui_drawn_on() &&
      ctui_drawn_under_z(&lv->under, self, lv->list_row, 0, &box, self->w,
                         lv->list_rows, CTUI_DRAWN_UNDER_Z - 1);
  if (lv->l.cand_count == 0) {
    if (lv->input[0]) {
      put_cut(self, comp, 1, 2, self->w, "\xe2\x8f\x8e runs it as a command",
              lv->dim_fg, lv->bg);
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
  /* apps get their icon; the labels line up behind an icon column once a
   * visible one has one */
  unsigned int ids[lv->list_rows > 0 ? lv->list_rows : 1];
  memset(ids, 0, sizeof ids);
  int text_col = 2;
  for (int r = 0; r < lv->list_rows && lv->top + r < lv->l.cand_count; r++) {
    const CTUI_WM_CAND *c = &lv->l.cands[lv->top + r];
    int k = c->kind == CTUI_WM_CAND_APP
                ? icon_slot(lv, lv->l.apps.apps[c->app].icon)
                : -1;
    ids[r] = k >= 0 && lv->icons[k].path ? ctui_icon_id(lv->icons[k].path) : 0;
    if (ids[r]) {
      text_col = 2 + CTUI_ICON_COLS + 1;
    }
  }
  /* more than fit: a scrollbar inside the box's right edge */
  lv->bar_col = lv->l.cand_count > lv->list_rows && self->w > 12
                    ? self->w - 1 - boxed
                    : -1;
  int right = lv->bar_col >= 0 ? lv->bar_col : self->w - boxed;
  for (int r = 0; r < lv->list_rows && lv->top + r < lv->l.cand_count; r++) {
    int i = lv->top + r, row = lv->list_row + r;
    const CTUI_WM_CAND *c = &lv->l.cands[i];
    int selected = i == lv->sel;
    unsigned char fg = selected ? lv->sel_fg : lv->fg;
    unsigned char bg = selected ? lv->sel_bg : lv->bg;
    lv->sel_rgb = selected ? ctui_wm_look_accent_bar(&lv->under, self, row,
                                                     boxed, right - boxed)
                           : NULL;
    if (lv->sel_rgb) {
      bg = lv->bg; /* the bar under the text says it */
    } else if (selected) {
      fill(self, comp, row, bg);
    }
    ctui_icon_put(self, comp, row, 2, ids[r], bg);
    int after = put_cut(self, comp, row, text_col, right - 1, c->label, fg, bg);
    put_cut(self, comp, row, after + 2, right - 1, c->detail,
            selected ? fg : lv->dim_fg, bg);
  }
  lv->sel_rgb = NULL;
  if (lv->bar_col >= 0) {
    ctui_wm_look_scrollbar(self, comp, lv->list_row, lv->bar_col, lv->list_rows,
                           lv->l.cand_count, lv->top, lv->fg, lv->dim_fg,
                           lv->bg);
  }
  if (ctui_icon_enabled() && ctui_wm_hubconn_connected(&lv->conn)) {
    char *req = ctui_wm_launchview_icon_request(lv);
    if (req) {
      ctui_wm_hubconn_send(&lv->conn, req);
      free(req);
    }
  }
}

char *ctui_wm_launchview_icon_request(CTUI_WM_LAUNCHVIEW *lv) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "%s",
                  "{\"cmd\":\"launcher\",\"action\":\"icons\",\"names\":[");
  int n = 0;
  for (int i = 0; i < lv->icon_count; i++) {
    if (!lv->icons[i].path) {
      if (n++) {
        ctui_buf_add(&b, ",", 1);
      }
      ctui_json_quote(&b, lv->icons[i].name);
      lv->icons[i].path = strdup(""); /* asked; the answer replaces it */
    }
  }
  ctui_buf_add(&b, "]}", 2);
  if (!n) {
    free(b.s);
    return NULL;
  }
  return b.s;
}

/* --- input --- */

static const char *const RUN_KINDS[] = {"", "app", "line", "open", "search"};

/* Enter with modifiers mods on candidate sel (-1: the line) */
static int accept(CTUI_WM_LAUNCHVIEW *lv, int sel, unsigned mods, char *out,
                  size_t cap) {
  char arg[4096];
  CTUI_WM_RUN_KIND kind;
  if (sel >= 0 && sel < lv->l.cand_count && lv->after &&
      lv->l.cands[sel].kind != CTUI_WM_CAND_APP) {
    /* text after the cursor: the candidate completes what's before it */
    char line[sizeof lv->input * 2];
    snprintf(line, sizeof line, "%s%s", lv->l.cands[sel].insert,
             lv->input + cursor(lv));
    kind = ctui_wm_launcher_accept(&lv->l, line, -1, arg, sizeof arg);
  } else {
    kind = ctui_wm_launcher_accept(&lv->l, lv->input, sel, arg, sizeof arg);
  }
  if (kind == CTUI_WM_RUN_NONE) {
    return 0;
  }
  const char *mode = mods & CTUI_MOD_CTRL    ? "place"
                     : mods & CTUI_MOD_SHIFT ? "tab"
                                             : "";
  /* a search: the supervisor opens its URL, the history keeps its line */
  char url[4096] = "";
  if (kind == CTUI_WM_RUN_SEARCH &&
      !ctui_wm_launcher_search(&lv->l, arg, NULL, url, sizeof url, NULL, 0)) {
    return 0;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b,
                  "{\"cmd\":\"launcher\",\"action\":\"run\","
                  "\"kind\":\"%s\",\"mode\":\"%s\",\"arg\":",
                  RUN_KINDS[kind], mode);
  ctui_json_quote(&b, kind == CTUI_WM_RUN_SEARCH ? url : arg);
  if (kind == CTUI_WM_RUN_SEARCH) {
    ctui_buf_add(&b, ",\"line\":", 8);
    ctui_json_quote(&b, arg);
  }
  ctui_buf_add(&b, "}", 1);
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

/* the start of the UTF-8 character before / the end of the one at at */
static size_t prev_char(const char *s, size_t at) {
  while (at > 0 && ((unsigned char)s[--at] & 0xc0) == 0x80) {
  }
  return at;
}

static size_t next_char(const char *s, size_t at) {
  if (s[at]) {
    at++;
  }
  while (((unsigned char)s[at] & 0xc0) == 0x80) {
    at++;
  }
  return at;
}

/* a word back / forward: blanks and '/' separate words */
static int word_sep(char c) { return c == ' ' || c == '/'; }

static size_t prev_word(const char *s, size_t at) {
  while (at > 0 && word_sep(s[at - 1])) {
    at--;
  }
  while (at > 0 && !word_sep(s[at - 1])) {
    at--;
  }
  return at;
}

static size_t next_word(const char *s, size_t at) {
  while (s[at] && word_sep(s[at])) {
    at++;
  }
  while (s[at] && !word_sep(s[at])) {
    at++;
  }
  return at;
}

/* ctrl+w: the word before at, or the last part of a path ("~/a/b/" ->
 * "~/a/"); returns where it started */
static size_t word_back(const char *s, size_t at) {
  while (at > 0 && s[at - 1] == ' ') {
    at--;
  }
  while (at > 0 && s[at - 1] == '/') {
    at--;
  }
  while (at > 0 && s[at - 1] != ' ' && s[at - 1] != '/') {
    at--;
  }
  return at;
}

/* removes input[from, to); the cursor stays where it is relative to the
 * text after it */
static void cut(CTUI_WM_LAUNCHVIEW *lv, size_t from, size_t to) {
  size_t len = strlen(lv->input);
  memmove(lv->input + from, lv->input + to, len - to + 1);
  if (lv->after > len - to) { /* the cursor was inside what went */
    lv->after = len - to;
  }
}

static void set_cursor(CTUI_WM_LAUNCHVIEW *lv, size_t at) {
  lv->after = strlen(lv->input) - at;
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
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT:
  case CTUI_KEY_HOME:
  case CTUI_KEY_END: {
    size_t at = cursor(lv);
    int ctrl = kp->mods & CTUI_MOD_CTRL;
    at = kp->type == CTUI_KEY_HOME  ? 0
         : kp->type == CTUI_KEY_END ? strlen(lv->input)
         : kp->type == CTUI_KEY_LEFT
             ? (ctrl ? prev_word(lv->input, at) : prev_char(lv->input, at))
             : (ctrl ? next_word(lv->input, at) : next_char(lv->input, at));
    if (at == cursor(lv)) {
      return 0;
    }
    set_cursor(lv, at);
    ctui_wm_launchview_refresh(lv);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }
  case CTUI_KEY_DELETE: {
    size_t at = cursor(lv);
    if (!lv->input[at]) {
      return 0;
    }
    cut(lv, at, next_char(lv->input, at));
    ctui_wm_launchview_refresh(lv);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }
  case CTUI_KEY_TAB: {
    zsh_settle(lv);
    char h[sizeof lv->input], next[sizeof lv->input];
    head(lv, h);
    const char *tail = lv->input + cursor(lv);
    if (ctui_wm_launcher_tab(&lv->l, h, lv->sel, next, sizeof next) &&
        strlen(next) + strlen(tail) < sizeof lv->input) {
      memmove(lv->input + strlen(next), tail, strlen(tail) + 1);
      memcpy(lv->input, next, strlen(next));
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
    size_t at = cursor(lv);
    if (ch == 0x7f || ch == 0x08) {
      cut(lv, prev_char(lv->input, at), at);
    } else if (ch == 0x15) { /* ctrl+u: everything before the cursor */
      cut(lv, 0, at);
    } else if (ch == 0x0b) { /* ctrl+k: everything after it */
      cut(lv, at, strlen(lv->input));
    } else if (ch == 0x17) { /* ctrl+w */
      cut(lv, word_back(lv->input, at), at);
    } else if (ch == 0x01) { /* ctrl+a */
      set_cursor(lv, 0);
    } else if (ch == 0x05) { /* ctrl+e */
      lv->after = 0;
    } else if (ch >= 0x20 && !(kp->mods & CTUI_MOD_ALT)) {
      char enc[8];
      int n = ctui_utf8_encode(ch, enc);
      size_t len = strlen(lv->input);
      if (n <= 0 || len + (size_t)n + 1 > sizeof lv->input) {
        return 0;
      }
      memmove(lv->input + at + n, lv->input + at, len - at + 1);
      memcpy(lv->input + at, enc, (size_t)n);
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
    ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - popup closing (%s) @ tick %d\n", why,
              ctui_tick_advance());
    ctui_wm_hubconn_send(&lv->conn,
                         "{\"cmd\":\"launcher\",\"action\":\"close\"}");
    ctui_app_quit();
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (lv->bar_col >= 0 &&
      (ctui_scrollbar_held(m) || ctui_widget_contains(self, m->row, m->col))) {
    int to = ctui_scrollbar_mouse(&lv->bar, self, lv->list_row, lv->bar_col,
                                  lv->list_rows, lv->l.cand_count,
                                  lv->list_rows, lv->top, m);
    if (to >= 0) { /* the selection keeps its line of the view */
      int sel = lv->sel + to - lv->top;
      if (lv->sel >= 0) {
        lv->sel = sel < 0                   ? 0
                  : sel >= lv->l.cand_count ? lv->l.cand_count - 1
                                            : sel;
      }
      lv->top = to;
      return 1;
    }
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->row == self->y) {
    ctui_pointer_shape("text"); /* the query */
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

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_LAUNCHVIEW *lv = conn->widget->widget_data;
  if (!msg) {
    ctui_app_quit(); /* the supervisor's gone: nothing would run it */
    return 0;
  }
  if (ctui_json_get(msg, "launcher_close")) {
    ctui_logf(E_INF,
              "[CTUI_WM:LAUNCHER] - popup closed by the supervisor @ "
              "tick %d\n",
              ctui_tick_advance());
    ctui_app_quit();
    return 0;
  }
  return ctui_wm_launchview_load(lv, msg);
}

/* what the list offers, read after the first frame: the apps' .desktop
 * files and $PATH take ~11 ms, a frame of the popup's opening, and the
 * empty prompt it opens with needs neither. A key typed meanwhile waits
 * behind this (the run loop fires timers first) */
static int handle_scan(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  ctui_timer_cancel(lv->scan);
  lv->scan = NULL;
  ctui_wm_apps_scan(&lv->l.apps, NULL);
  ctui_wm_launcher_scan_path(&lv->l, NULL);
  ctui_wm_sites_load(&lv->l.sites);
  /* the recent folders (notes/dial.md): the dial's and ctui-term's file */
  char dirs[4096];
  ctui_wm_dirs_path(dirs, sizeof dirs);
  ctui_wm_dirs_read(&lv->l.dirs, dirs);
  ctui_wm_dirs_prune(&lv->l.dirs, NULL);
  ctui_wm_dirs_rank(&lv->l.dirs, (long)time(NULL));
  unhide(lv);
  int sel = lv->sel;
  ctui_wm_launchview_refresh(lv);
  if (sel >= 0 && sel < lv->l.cand_count) {
    lv->sel = sel;
  }
  ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - %d apps, %d commands @ tick %d\n",
            lv->l.apps.count, lv->l.exec_count, ctui_tick_advance());
  return 1;
}

void ctui_wm_launchview_setup(CTUI_WIDGET *self) {
  CTUI_WM_LAUNCHVIEW *lv = self->widget_data;
  lv->scan = ctui_timer_register(1, self, handle_scan);
  if (!lv->scan) {
    handle_scan(self, NULL);
  }

  lv->conn = (CTUI_WM_HUBCONN){
      .role = "launcher", .widget = self, .on_message = on_message};
  if (lv->use_zsh) {
    /* next to the hub's socket: $XDG_RUNTIME_DIR/ctui-wm/zsh */
    char dir[4096];
    snprintf(dir, sizeof dir, "%s", ctui_wm_hub_socket());
    char *slash = strrchr(dir, '/');
    snprintf(slash + 1, sizeof dir - (size_t)(slash + 1 - dir), "zsh");
    if (ctui_wm_zcomp_start(&lv->zsh, dir, lv->l.home) == 0) {
      lv->l.zsh = 1;
      lv->zsh_watch = ctui_io_watch(lv->zsh.fd, CTUI_IO_READ, self, handle_zsh);
    }
  }
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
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
