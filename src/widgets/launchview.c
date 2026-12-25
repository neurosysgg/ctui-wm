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
  CTUI_WM_LAUNCHVIEW view = {.fg = CTUI_COLOR_DEFAULT,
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
  ctui_wm_launcher_init(&view.l);
  return view;
}

void ctui_wm_launchview_free(CTUI_WM_LAUNCHVIEW *view) {
  for (int i = 0; i < view->icon_count; i++) {
    free(view->icons[i].name);
    free(view->icons[i].path);
  }

  free(view->icons);
  ctui_wm_zcomp_stop(&view->zsh);
  ctui_wm_launcher_free(&view->l);
}

/* offer the pinned apps and the ones launched before even if they're
 * NoDisplay: KDE's "open with" entries often are, and they may be the
 * only entry an app has */
static void unhide(CTUI_WM_LAUNCHVIEW *view) {
  CTUI_WM_APPS *apps = &view->l.apps;
  for (int i = 0; view->pinned && view->pinned[i]; i++) {
    const CTUI_WM_APP *app = ctui_wm_apps_find(apps, view->pinned[i]);
    if (app) {
      apps->apps[app - apps->apps].hidden = 0;
    }
  }

  for (int i = 0; i < view->l.hist_count; i++) {
    const CTUI_WM_APP *app = view->l.hist[i].app
                                 ? ctui_wm_apps_find(apps, view->l.hist[i].key)
                                 : NULL;
    if (app) {
      apps->apps[app - apps->apps].hidden = 0;
    }
  }
}

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

/* the cursor as a byte offset (kept as the bytes after it, so 0 is the
 * end whatever the input) */
static size_t cursor(const CTUI_WM_LAUNCHVIEW *view) {
  size_t len = strlen(view->input);
  return view->after < len ? len - view->after : 0;
}

/* the input up to the cursor: what completes */
static void head(const CTUI_WM_LAUNCHVIEW *view, char *out) {
  size_t len = cursor(view);
  memcpy(out, view->input, len);
  out[len] = '\0';
}

/* the list for the input as it is, zsh's answer or not */
static void list_now(CTUI_WM_LAUNCHVIEW *view) {
  char h[sizeof view->input];
  head(view, h);
  ctui_wm_launcher_complete(&view->l, h);
  view->sel = view->after || view->l.cand_count == 0 ? -1
              : view->l.arg_mode                     ? view->l.presel
                                                     : 0;
  view->top = 0;
}

static void stop_waiting(CTUI_WM_LAUNCHVIEW *view) {
  view->zsh_pending = view->zsh_late = 0;
  if (view->zsh_timer) {
    ctui_timer_cancel(view->zsh_timer);
    view->zsh_timer = NULL;
  }
}

/* no more zsh for this popup: Tier 1's paths again */
static void zsh_drop(CTUI_WM_LAUNCHVIEW *view, const char *why) {
  ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - zsh completion off (%s) @ tick %d\n",
            why, ctui_tick_advance());
  stop_waiting(view);

  if (view->zsh_watch) {
    ctui_io_unwatch(view->zsh_watch);
    view->zsh_watch = NULL;
  }

  ctui_wm_zcomp_stop(&view->zsh);
  view->l.zsh = 0;
}

/* zsh is slow: the list goes on without it until it answers */
static int handle_zsh_timer(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_LAUNCHVIEW *view = self->widget_data;

  ctui_timer_cancel(view->zsh_timer);
  view->zsh_timer = NULL;

  if (!view->zsh_pending || view->zsh_late) {
    return 0;
  }

  view->zsh_late = 1;
  list_now(view);
  return 1;
}

void ctui_wm_launchview_refresh(CTUI_WM_LAUNCHVIEW *view) {
  view->l.now = (long)time(NULL);
  char h[sizeof view->input];
  head(view, h);
  char url[4096];
  char canon[2200];

  if (view->l.zsh && ctui_wm_launcher_arg_start(h) >= 0 &&
      ctui_wm_launcher_search(&view->l, h, NULL, url, sizeof url, canon,
                              sizeof canon) != 2) {
    CTUI_WM_ZCOMP *z = &view->zsh;
    if (z->answered && strcmp(z->line, h) == 0) {
      stop_waiting(view);
      list_now(view);
      ctui_wm_launcher_add_zsh(&view->l, h, z->rows);

      return;
    }

    /* not yet ready: the rc's end asks again */
    if (!z->busy || strcmp(z->line, h) != 0) {
      ctui_wm_zcomp_ask(z, h);
    }

    if (!view->zsh_pending) {
      view->zsh_pending = 1;
      if (!view->zsh_timer && view->conn.widget) {
        view->zsh_timer = ctui_timer_register(
            CTUI_WM_LAUNCHVIEW_ZSH_MS, view->conn.widget, handle_zsh_timer);
      }
    }

    return;
  }

  stop_waiting(view);
  list_now(view);
}

/* waits (a little) for zsh to answer the input: Tab acts on the list */
static void zsh_settle(CTUI_WM_LAUNCHVIEW *view) {
  long end = now_ms() + 500;
  while (view->zsh_pending && view->l.zsh) {
    long left = end - now_ms();
    int rc = left > 0 ? ctui_wm_zcomp_wait(&view->zsh, (int)left) : 0;

    if (rc < 0) {
      zsh_drop(view, "gone");
    }

    else if (rc == 0) {
      break;
    }

    ctui_wm_launchview_refresh(view);
  }

  if (view->zsh_pending && !view->zsh_late) {
    view->zsh_late = 1;
    list_now(view);
  }
}

static int handle_zsh(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_LAUNCHVIEW *view = self->widget_data;
  int rc = ctui_wm_zcomp_read(&view->zsh);

  if (rc < 0) {
    zsh_drop(view, "gone");
    ctui_wm_launchview_refresh(view);
    return 1;
  }

  if (rc == 0 || !view->zsh_pending) {
    return 0;
  }

  ctui_wm_launchview_refresh(view); /* takes it (or, when ready, asks) */
  return !view->zsh_pending;
}

/* the icon slot for an Icon= name, added if it's new (NULL: no name) */
static int icon_slot(CTUI_WM_LAUNCHVIEW *view, const char *name) {
  if (!name || !*name) {
    return -1;
  }

  for (int i = 0; i < view->icon_count; i++) {
    if (strcmp(view->icons[i].name, name) == 0) {
      return i;
    }
  }

  view->icons = realloc(view->icons,
                        (size_t)(view->icon_count + 1) * sizeof *view->icons);
  view->icons[view->icon_count].name = strdup(name);
  view->icons[view->icon_count].path = NULL;

  return view->icon_count++;
}

int ctui_wm_launchview_load(CTUI_WM_LAUNCHVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *icons = ctui_json_get(msg, "launcher_icons");
  if (icons && icons->type == CTUI_JSON_OBJECT) {
    for (int i = 0; i < icons->count; i++) {
      int slot = icon_slot(view, icons->keys[i]);
      if (slot >= 0) {
        free(view->icons[slot].path);
        view->icons[slot].path = strdup(ctui_json_str(&icons->items[i], ""));
      }
    }

    return 1;
  }

  const CTUI_JSON *h = ctui_json_get(msg, "launcher");
  if (!h || !ctui_wm_launcher_hist_load(&view->l, h)) {
    return 0;
  }

  unhide(view);
  int sel = view->sel;

  ctui_wm_launchview_refresh(view);
  /* the user may have moved already; keep that if it still exists */
  if (sel >= 0 && sel < view->l.cand_count) {
    view->sel = sel;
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
                   int end, const char *text, unsigned char fg,
                   unsigned char bg) {
  if (end <= col) {
    return col;
  }

  return col + ctui_wm_look_puts_cut(
                   self, comp, row, col, text, end - col, fg, bg,
                   ((const CTUI_WM_LAUNCHVIEW *)self->widget_data)->sel_rgb);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_LAUNCHVIEW *view);

void ctui_wm_launchview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_LAUNCHVIEW *view = self->widget_data;
  ctui_drawn_under_begin(&view->under);
  render(self, comp, view);
  view->sel_rgb = NULL;
  ctui_drawn_under_end(&view->under);
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_LAUNCHVIEW *view) {
  view->list_row = view->list_rows = 0;
  if (self->w < 8 || self->h < 1) {
    return;
  }

  /* the line: its tail stays visible while it's longer than the row */
  char count[32] = "";
  if (view->l.cand_count) {
    snprintf(count, sizeof count, " %d", view->l.cand_count);
  }

  int end = self->w - (int)strlen(count) - 1;
  /* in a look the line is a sunken field (its count beside it) */
  ctui_wm_look_field(&view->under, self, 0, 0, end + 1);
  ctui_widget_puts(self, comp, 0, 0, "\xe2\x80\xba ", view->prompt_fg,
                   view->bg); /* › */
  /* scrolled so the cursor (a column of its own) stays visible */
  char h[sizeof view->input];
  head(view, h);
  const char *shown = h;

  while (*shown && ctui_utf8_width(shown) > end - 3) {
    shown++;
    while ((*shown & 0xc0) == 0x80) {
      shown++;
    }
  }

  int col = put_cut(self, comp, 0, 2, end, shown, view->fg, view->bg);
  ctui_widget_puts(self, comp, 0, col, "\xe2\x96\x8f", view->prompt_fg,
                   view->bg); /* ▏ the cursor */
  put_cut(self, comp, 0, col + 1, end, view->input + cursor(view), view->fg,
          view->bg);
  put_cut(self, comp, 0, end, self->w, count, view->dim_fg, view->bg);

  int hint_row = view->hints && self->h >= 5 ? self->h - 1 : -1;
  if (hint_row >= 0) {
    put_cut(self, comp, hint_row, 0, self->w,
            "\xe2\x8f\x8e run  \xe2\x87\xa7\xe2\x8f\x8e in a tab  "
            "ctrl+\xe2\x8f\x8e into the zone  tab complete  esc close",
            view->dim_fg, view->bg); /* ⏎ ⇧⏎ */
  }

  view->bar_col = -1;
  view->list_row = 1;
  view->list_rows = (hint_row >= 0 ? hint_row : self->h) - 1;

  if (view->list_rows <= 0) {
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
      ctui_drawn_under_z(&view->under, self, view->list_row, 0, &box, self->w,
                         view->list_rows, CTUI_DRAWN_UNDER_Z - 1);

  if (view->l.cand_count == 0) {
    if (view->input[0]) {
      put_cut(self, comp, 1, 2, self->w, "\xe2\x8f\x8e runs it as a command",
              view->dim_fg, view->bg);
    }

    return;
  }

  if (view->sel >= 0 && view->sel < view->top) {
    view->top = view->sel;
  }

  if (view->sel >= view->top + view->list_rows) {
    view->top = view->sel - view->list_rows + 1;
  }

  if (view->top > view->l.cand_count - view->list_rows) {
    view->top = view->l.cand_count - view->list_rows;
  }

  if (view->top < 0) {
    view->top = 0;
  }

  /* apps get their icon; the labels line up behind an icon column once a
   * visible one has one */
  unsigned int ids[view->list_rows > 0 ? view->list_rows : 1];
  memset(ids, 0, sizeof ids);
  int text_col = 2;

  for (int r = 0; r < view->list_rows && view->top + r < view->l.cand_count;
       r++) {
    const CTUI_WM_CAND *cand = &view->l.cands[view->top + r];
    int slot = cand->kind == CTUI_WM_CAND_APP
                   ? icon_slot(view, view->l.apps.apps[cand->app].icon)
                   : -1;

    ids[r] = slot >= 0 && view->icons[slot].path
                 ? ctui_icon_id(view->icons[slot].path)
                 : 0;
    if (ids[r]) {
      text_col = 2 + CTUI_ICON_COLS + 1;
    }
  }

  /* more than fit: a scrollbar inside the box's right edge */
  view->bar_col = view->l.cand_count > view->list_rows && self->w > 12
                      ? self->w - 1 - boxed
                      : -1;
  int right = view->bar_col >= 0 ? view->bar_col : self->w - boxed;

  for (int r = 0; r < view->list_rows && view->top + r < view->l.cand_count;
       r++) {
    int i = view->top + r;
    int row = view->list_row + r;
    const CTUI_WM_CAND *cand = &view->l.cands[i];
    int selected = i == view->sel;
    unsigned char fg = selected ? view->sel_fg : view->fg;
    unsigned char bg = selected ? view->sel_bg : view->bg;

    view->sel_rgb = selected ? ctui_wm_look_accent_bar(&view->under, self, row,
                                                       boxed, right - boxed)
                             : NULL;
    if (view->sel_rgb) {
      bg = view->bg; /* the bar under the text says it */
    }

    else if (selected) {
      fill(self, comp, row, bg);
    }

    ctui_icon_put(self, comp, row, 2, ids[r], bg);
    int after =
        put_cut(self, comp, row, text_col, right - 1, cand->label, fg, bg);

    put_cut(self, comp, row, after + 2, right - 1, cand->detail,
            selected ? fg : view->dim_fg, bg);
  }

  view->sel_rgb = NULL;
  if (view->bar_col >= 0) {
    ctui_wm_look_scrollbar(self, comp, view->list_row, view->bar_col,
                           view->list_rows, view->l.cand_count, view->top,
                           view->fg, view->dim_fg, view->bg);
  }

  if (ctui_icon_enabled() && ctui_wm_hubconn_connected(&view->conn)) {
    char *req = ctui_wm_launchview_icon_request(view);
    if (req) {
      ctui_wm_hubconn_send(&view->conn, req);
      free(req);
    }
  }
}

char *ctui_wm_launchview_icon_request(CTUI_WM_LAUNCHVIEW *view) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "%s",
                  "{\"cmd\":\"launcher\",\"action\":\"icons\",\"names\":[");
  int count = 0;

  for (int i = 0; i < view->icon_count; i++) {
    if (!view->icons[i].path) {
      if (count++) {
        ctui_buf_add(&buf, ",", 1);
      }

      ctui_json_quote(&buf, view->icons[i].name);
      view->icons[i].path = strdup(""); /* asked; the answer replaces it */
    }
  }

  ctui_buf_add(&buf, "]}", 2);
  if (!count) {
    free(buf.s);
    return NULL;
  }

  return buf.s;
}

/* --- input --- */

static const char *const RUN_KINDS[] = {"", "app", "line", "open", "search"};

/* Enter with modifiers mods on candidate sel (-1: the line) */
static int accept(CTUI_WM_LAUNCHVIEW *view, int sel, unsigned mods, char *out,
                  size_t cap) {
  char arg[4096];
  CTUI_WM_RUN_KIND kind;

  if (sel >= 0 && sel < view->l.cand_count && view->after &&
      view->l.cands[sel].kind != CTUI_WM_CAND_APP) {
    /* text after the cursor: the candidate completes what's before it */
    char line[sizeof view->input * 2];
    snprintf(line, sizeof line, "%s%s", view->l.cands[sel].insert,
             view->input + cursor(view));
    kind = ctui_wm_launcher_accept(&view->l, line, -1, arg, sizeof arg);
  }

  else {
    kind = ctui_wm_launcher_accept(&view->l, view->input, sel, arg, sizeof arg);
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
      !ctui_wm_launcher_search(&view->l, arg, NULL, url, sizeof url, NULL, 0)) {
    return 0;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf,
                  "{\"cmd\":\"launcher\",\"action\":\"run\","
                  "\"kind\":\"%s\",\"mode\":\"%s\",\"arg\":",
                  RUN_KINDS[kind], mode);
  ctui_json_quote(&buf, kind == CTUI_WM_RUN_SEARCH ? url : arg);

  if (kind == CTUI_WM_RUN_SEARCH) {
    ctui_buf_add(&buf, ",\"line\":", 8);
    ctui_json_quote(&buf, arg);
  }

  ctui_buf_add(&buf, "}", 1);
  int fits = buf.len < cap;

  if (fits) {
    memcpy(out, buf.s, buf.len + 1);
  }

  free(buf.s);
  return fits ? CTUI_WM_LAUNCHVIEW_SEND | CTUI_WM_LAUNCHVIEW_CLOSE : 0;
}

static void move(CTUI_WM_LAUNCHVIEW *view, int delta) {
  int count = view->l.cand_count;
  if (count == 0) {
    view->sel = -1;
    return;
  }

  int sel = view->sel < 0 ? (delta > 0 ? delta - 1 : count + delta)
                          : view->sel + delta;
  view->sel = sel < 0 ? 0 : sel >= count ? count - 1 : sel;
}

/* the start of the UTF-8 character before / the end of the one at at */
static size_t prev_char(const char *text, size_t at) {
  while (at > 0 && ((unsigned char)text[--at] & 0xc0) == 0x80) {
  }

  return at;
}

static size_t next_char(const char *text, size_t at) {
  if (text[at]) {
    at++;
  }

  while (((unsigned char)text[at] & 0xc0) == 0x80) {
    at++;
  }

  return at;
}

/* a word back / forward: blanks and '/' separate words */
static int word_sep(char ch) { return ch == ' ' || ch == '/'; }

static size_t prev_word(const char *text, size_t at) {
  while (at > 0 && word_sep(text[at - 1])) {
    at--;
  }

  while (at > 0 && !word_sep(text[at - 1])) {
    at--;
  }

  return at;
}

static size_t next_word(const char *text, size_t at) {
  while (text[at] && word_sep(text[at])) {
    at++;
  }

  while (text[at] && !word_sep(text[at])) {
    at++;
  }

  return at;
}

/* ctrl+w: the word before at, or the last part of a path ("~/a/b/" ->
 * "~/a/"); returns where it started */
static size_t word_back(const char *text, size_t at) {
  while (at > 0 && text[at - 1] == ' ') {
    at--;
  }

  while (at > 0 && text[at - 1] == '/') {
    at--;
  }

  while (at > 0 && text[at - 1] != ' ' && text[at - 1] != '/') {
    at--;
  }

  return at;
}

/* removes input[from, to); the cursor stays where it is relative to the
 * text after it */
static void cut(CTUI_WM_LAUNCHVIEW *view, size_t from, size_t to) {
  size_t len = strlen(view->input);
  memmove(view->input + from, view->input + to, len - to + 1);

  if (view->after > len - to) {
    /* the cursor was inside what went */
    view->after = len - to;
  }
}

static void set_cursor(CTUI_WM_LAUNCHVIEW *view, size_t at) {
  view->after = strlen(view->input) - at;
}

int ctui_wm_launchview_key(CTUI_WM_LAUNCHVIEW *view,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress, char *out,
                           size_t cap) {
  int page = view->list_rows > 1 ? view->list_rows - 1 : 1;
  switch (keypress->type) {
  case CTUI_KEY_UP:
  case CTUI_KEY_BACKTAB:
    move(view, -1);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  case CTUI_KEY_DOWN:
    move(view, 1);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  case CTUI_KEY_PGUP:
    move(view, -page);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  case CTUI_KEY_PGDN:
    move(view, page);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT:
  case CTUI_KEY_HOME:
  case CTUI_KEY_END: {
    size_t at = cursor(view);
    int ctrl = keypress->mods & CTUI_MOD_CTRL;

    at = keypress->type == CTUI_KEY_HOME  ? 0
         : keypress->type == CTUI_KEY_END ? strlen(view->input)
         : keypress->type == CTUI_KEY_LEFT
             ? (ctrl ? prev_word(view->input, at) : prev_char(view->input, at))
             : (ctrl ? next_word(view->input, at) : next_char(view->input, at));
    if (at == cursor(view)) {
      return 0;
    }

    set_cursor(view, at);
    ctui_wm_launchview_refresh(view);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }

  case CTUI_KEY_DELETE: {
    size_t at = cursor(view);
    if (!view->input[at]) {
      return 0;
    }

    cut(view, at, next_char(view->input, at));
    ctui_wm_launchview_refresh(view);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }

  case CTUI_KEY_TAB: {
    zsh_settle(view);
    char h[sizeof view->input];
    char next[sizeof view->input];
    head(view, h);
    const char *tail = view->input + cursor(view);

    if (ctui_wm_launcher_tab(&view->l, h, view->sel, next, sizeof next) &&
        strlen(next) + strlen(tail) < sizeof view->input) {
      memmove(view->input + strlen(next), tail, strlen(tail) + 1);
      memcpy(view->input, next, strlen(next));
      ctui_wm_launchview_refresh(view);
    }

    else if (view->sel < 0) {
      move(view,
           1); /* nothing more in common: pick the first, then Tab again */
    }

    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }

  case CTUI_KEY_ENTER:
    return accept(view, view->sel, keypress->mods, out, cap);
  case CTUI_KEY_ESC:
    return CTUI_WM_LAUNCHVIEW_CLOSE;
  case CTUI_KEY_CHAR: {
    uint32_t ch = keypress->ch;
    if (ch == 0x03) {
      /* ctrl+c */
      return CTUI_WM_LAUNCHVIEW_CLOSE;
    }

    size_t at = cursor(view);
    if (ch == 0x7f || ch == 0x08) {
      cut(view, prev_char(view->input, at), at);
    }

    else if (ch == 0x15) {
      /* ctrl+u: everything before the cursor */
      cut(view, 0, at);
    }

    else if (ch == 0x0b) {
      /* ctrl+k: everything after it */
      cut(view, at, strlen(view->input));
    }

    else if (ch == 0x17) {
      /* ctrl+w */
      cut(view, word_back(view->input, at), at);
    }

    else if (ch == 0x01) {
      /* ctrl+a */
      set_cursor(view, 0);
    }

    else if (ch == 0x05) {
      /* ctrl+e */
      view->after = 0;
    }

    else if (ch >= 0x20 && !(keypress->mods & CTUI_MOD_ALT)) {
      char enc[8];
      int char_len = ctui_utf8_encode(ch, enc);
      size_t len = strlen(view->input);

      if (char_len <= 0 || len + (size_t)char_len + 1 > sizeof view->input) {
        return 0;
      }

      memmove(view->input + at + char_len, view->input + at, len - at + 1);
      memcpy(view->input + at, enc, (size_t)char_len);
    }

    else {
      return 0;
    }

    ctui_wm_launchview_refresh(view);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }

  default:
    return 0;
  }
}

int ctui_wm_launchview_mouse(CTUI_WM_LAUNCHVIEW *view, int row, int col,
                             int wheel, int motion, char *out, size_t cap) {
  (void)col;
  if (wheel) {
    move(view, -wheel);
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }

  int i = view->top + row - view->list_row;
  if (row < view->list_row || row >= view->list_row + view->list_rows ||
      i < 0 || i >= view->l.cand_count) {
    return 0;
  }

  if (motion) {
    if (i == view->sel) {
      return 0;
    }

    view->sel = i;
    return CTUI_WM_LAUNCHVIEW_REDRAW;
  }

  view->sel = i;
  return accept(view, i, 0, out, cap);
}

/* --- running it --- */

static void act(CTUI_WM_LAUNCHVIEW *view, int what, const char *cmd,
                const char *why) {
  if (what & CTUI_WM_LAUNCHVIEW_SEND) {
    ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - %s @ tick %d\n", cmd,
              ctui_tick_advance());
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  if (what & CTUI_WM_LAUNCHVIEW_CLOSE) {
    ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - popup closing (%s) @ tick %d\n", why,
              ctui_tick_advance());
    ctui_wm_hubconn_send(&view->conn,
                         "{\"cmd\":\"launcher\",\"action\":\"close\"}");
    ctui_app_quit();
  }
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_LAUNCHVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (view->bar_col >= 0 &&
      (ctui_scrollbar_held(mouse) ||
       ctui_widget_contains(self, mouse->row, mouse->col))) {
    int to = ctui_scrollbar_mouse(
        &view->bar, self, view->list_row, view->bar_col, view->list_rows,
        view->l.cand_count, view->list_rows, view->top, mouse);
    if (to >= 0) {
      /* the selection keeps its line of the view */
      int sel = view->sel + to - view->top;
      if (view->sel >= 0) {
        view->sel = sel < 0                     ? 0
                    : sel >= view->l.cand_count ? view->l.cand_count - 1
                                                : sel;
      }

      view->top = to;
      return 1;
    }
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  if (mouse->row == self->y) {
    ctui_pointer_shape("text"); /* the query */
  }

  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP     ? 1
              : mouse->action == CTUI_MOUSE_SCROLL_DOWN ? -1
                                                        : 0;
  int motion = mouse->action == CTUI_MOUSE_MOTION;

  if (!wheel && !motion &&
      (mouse->action != CTUI_MOUSE_PRESS || mouse->button)) {
    return 0;
  }

  char cmd[4200];
  int what =
      ctui_wm_launchview_mouse(view, mouse->row - self->y, mouse->col - self->x,
                               wheel, motion, cmd, sizeof cmd);

  act(view, what, cmd, "click");
  return what != 0;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_LAUNCHVIEW *view = self->widget_data;
  char cmd[4200];
  int what = ctui_wm_launchview_key(view, event->event_data, cmd, sizeof cmd);

  act(view, what, cmd, "key");
  return what != 0;
}

static int handle_focus(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_LAUNCHVIEW *view = self->widget_data;
  CTUI_FOCUS_EVENT_DATA *data = event->event_data;

  if (!data->focused) {
    act(view, CTUI_WM_LAUNCHVIEW_CLOSE, NULL, "focus lost");
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_LAUNCHVIEW *view = conn->widget->widget_data;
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

  return ctui_wm_launchview_load(view, msg);
}

/* what the list offers, read after the first frame: the apps' .desktop
 * files and $PATH take ~11 ms, a frame of the popup's opening, and the
 * empty prompt it opens with needs neither. A key typed meanwhile waits
 * behind this (the run loop fires timers first) */
static int handle_scan(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_LAUNCHVIEW *view = self->widget_data;

  ctui_timer_cancel(view->scan);
  view->scan = NULL;
  ctui_wm_apps_scan(&view->l.apps, NULL);
  ctui_wm_launcher_scan_path(&view->l, NULL);
  ctui_wm_sites_load(&view->l.sites);
  /* the recent folders (notes/dial.md): the dial's and ctui-term's file */
  char dirs[4096];

  ctui_wm_dirs_path(dirs, sizeof dirs);
  ctui_wm_dirs_read(&view->l.dirs, dirs);
  ctui_wm_dirs_prune(&view->l.dirs, NULL);
  ctui_wm_dirs_rank(&view->l.dirs, (long)time(NULL));
  unhide(view);
  int sel = view->sel;

  ctui_wm_launchview_refresh(view);
  if (sel >= 0 && sel < view->l.cand_count) {
    view->sel = sel;
  }

  ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - %d apps, %d commands @ tick %d\n",
            view->l.apps.count, view->l.exec_count, ctui_tick_advance());
  return 1;
}

void ctui_wm_launchview_setup(CTUI_WIDGET *self) {
  CTUI_WM_LAUNCHVIEW *view = self->widget_data;
  view->scan = ctui_timer_register(1, self, handle_scan);

  if (!view->scan) {
    handle_scan(self, NULL);
  }

  view->conn = (CTUI_WM_HUBCONN){
      .role = "launcher", .widget = self, .on_message = on_message};
  if (view->use_zsh) {
    /* next to the hub's socket: $XDG_RUNTIME_DIR/ctui-wm/zsh */
    char dir[4096];
    snprintf(dir, sizeof dir, "%s", ctui_wm_hub_socket());
    char *slash = strrchr(dir, '/');

    snprintf(slash + 1, sizeof dir - (size_t)(slash + 1 - dir), "zsh");
    if (ctui_wm_zcomp_start(&view->zsh, dir, view->l.home) == 0) {
      view->l.zsh = 1;
      view->zsh_watch =
          ctui_io_watch(view->zsh.fd, CTUI_IO_READ, self, handle_zsh);
    }
  }

  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  ctui_focus_enable();
  /* shift/ctrl+Enter only differ from Enter under kitty's protocol */
  ctui_kitty_keys_enable();
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_event_register("input", CTUI_FOCUS_EVENT, self, handle_focus);
  ctui_wm_hubconn_start(&view->conn);

  if (!ctui_wm_hubconn_connected(&view->conn)) {
    ctui_app_quit();
  }
}
