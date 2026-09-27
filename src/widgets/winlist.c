/* strdup() and ioctl(TIOCGWINSZ) aren't C11 */
#define _DEFAULT_SOURCE

#include "widgets/winlist.h"

#include "widgets/icon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

CTUI_WM_WINLIST ctui_wm_winlist_make(int row_mode) {
  return (CTUI_WM_WINLIST){.row_mode = row_mode,
                           .icons = 1,
                           .pinned = 1,
                           .max_width = row_mode ? 24 : 0,
                           .title = row_mode ? NULL : "windows",
                           .fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .active_fg = CTUI_COLOR_BLACK,
                           .active_bg = CTUI_COLOR_CYAN,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .title_fg = CTUI_COLOR_BLUE,
                           .idle_fg = CTUI_COLOR_BLACK,
                           .idle_bg = CTUI_COLOR_WHITE,
                           .kitties = !row_mode,
                           .conn = {.fd = -1}};
}

void ctui_wm_winlist_clear(CTUI_WM_WINLIST *wl) {
  for (int i = 0; i < wl->count; i++) {
    free(wl->items[i].id);
    free(wl->items[i].caption);
    free(wl->items[i].cls);
    free(wl->items[i].icon);
  }
  free(wl->items);
  wl->items = NULL;
  wl->count = 0;
  free(wl->active);
  wl->active = NULL;
  for (int i = 0; i < wl->kitty_count; i++) {
    free(wl->kitty[i].text);
  }
  free(wl->kitty);
  wl->kitty = NULL;
  wl->kitty_count = 0;
  wl->term_focused = 0;
}

/* the terminal zone's lines from the snapshot's "terminal" */
static void load_kitties(CTUI_WM_WINLIST *wl, const CTUI_WM_JSON *term) {
  const CTUI_WM_JSON *tabs = ctui_wm_json_get(term, "tabs");
  const char *zone = ctui_wm_json_str(ctui_wm_json_get(term, "zone"), "");
  size_t n = strcspn(zone, "/");
  if (!wl->kitties || !tabs || tabs->type != CTUI_WM_JSON_ARRAY ||
      (wl->screen &&
       (strlen(wl->screen) != n || strncmp(wl->screen, zone, n) != 0))) {
    return;
  }
  wl->term_focused = ctui_wm_json_bool(ctui_wm_json_get(term, "focused"), 0);
  wl->kitty = calloc((size_t)tabs->count + 1, sizeof *wl->kitty);
  int count = 0; /* tabs: not the groups, not a split tab's panes */
  for (int i = 0; i < tabs->count; i++) {
    count += ctui_wm_json_get(&tabs->items[i], "tab") &&
             !ctui_wm_json_get(&tabs->items[i], "window");
  }
  char text[256];
  snprintf(text, sizeof text, "kitties  %d", count);
  wl->kitty[wl->kitty_count++].text = strdup(text);
  for (int i = 0; i < tabs->count; i++) {
    const CTUI_WM_JSON *t = &tabs->items[i];
    CTUI_WM_WINLIST_KITTY *k = &wl->kitty[wl->kitty_count++];
    k->tab = ctui_wm_json_int(ctui_wm_json_get(t, "tab"), 0);
    k->group = ctui_wm_json_int(ctui_wm_json_get(t, "group"), 0);
    k->depth = ctui_wm_json_int(ctui_wm_json_get(t, "depth"), 0);
    k->depth = k->depth < 0 ? 0 : k->depth > 8 ? 8 : k->depth;
    k->window = ctui_wm_json_int(ctui_wm_json_get(t, "window"), 0);
    k->active = ctui_wm_json_bool(ctui_wm_json_get(t, "active"), 0);
    int panes = ctui_wm_json_int(ctui_wm_json_get(t, "panes"), 1);
    int folded = ctui_wm_json_bool(ctui_wm_json_get(t, "folded"), 0);
    /* a header: a group's, or a split tab's over its panes */
    k->header = !k->tab || (!k->window && panes > 1);
    const char *name =
        ctui_wm_json_str(ctui_wm_json_get(t, k->tab ? "title" : "name"), "");
    if (!k->header) {
      snprintf(text, sizeof text, "%s", *name ? name : "?");
    } else if (folded) {
      snprintf(text, sizeof text, "\xe2\x96\xb8 %s (%d)", /* ▸ */
               *name ? name : "group",
               k->tab ? panes
                      : ctui_wm_json_int(ctui_wm_json_get(t, "count"), 0));
    } else {
      snprintf(text, sizeof text, "\xe2\x96\xbe %s", /* ▾ */
               *name ? name : "group");
    }
    /* a header is never the place you're at: its tab or pane is */
    k->active &= !k->header;
    k->text = strdup(text);
  }
}

/* rows the list scrolls through: the windows, then the terminal's part */
static int lines(const CTUI_WM_WINLIST *wl) {
  return wl->count + wl->kitty_count;
}

/* on the current desktop: listed on it, or on all of them (no list) */
static int on_desktop(const CTUI_WM_JSON *w, const char *desktop) {
  const CTUI_WM_JSON *list = ctui_wm_json_get(w, "desktops");
  if (!list || list->type != CTUI_WM_JSON_ARRAY || list->count == 0) {
    return 1;
  }
  for (int i = 0; i < list->count; i++) {
    if (strcmp(ctui_wm_json_str(&list->items[i], ""), desktop) == 0) {
      return 1;
    }
  }
  return 0;
}

static int listed(const CTUI_WM_JSON *ids, const char *id) {
  for (int i = 0; ids && ids->type == CTUI_WM_JSON_ARRAY && i < ids->count;
       i++) {
    if (strcmp(ctui_wm_json_str(&ids->items[i], ""), id) == 0) {
      return 1;
    }
  }
  return 0;
}

/* reorders the items: each pinned app's windows (or, with none shown, a
 * launcher entry for it) in pinned order, then everything else */
static void order_pinned(CTUI_WM_WINLIST *wl, const CTUI_WM_JSON *pinned) {
  int np = pinned && pinned->type == CTUI_WM_JSON_ARRAY ? pinned->count : 0;
  if (!np) {
    return;
  }
  CTUI_WM_WINLIST_ITEM *out = calloc((size_t)(wl->count + np), sizeof *out);
  char *taken = calloc((size_t)(wl->count ? wl->count : 1), 1);
  int n = 0;
  for (int p = 0; p < np; p++) {
    const CTUI_WM_JSON *app = &pinned->items[p];
    const CTUI_WM_JSON *ids = ctui_wm_json_get(app, "windows");
    int had = 0;
    for (int i = 0; i < wl->count; i++) {
      if (!taken[i] && listed(ids, wl->items[i].id)) {
        out[n++] = wl->items[i];
        taken[i] = 1;
        had = 1;
      }
    }
    const char *id = ctui_wm_json_str(ctui_wm_json_get(app, "id"), NULL);
    if (!had && id) {
      const char *name = ctui_wm_json_str(ctui_wm_json_get(app, "name"), id);
      out[n++] = (CTUI_WM_WINLIST_ITEM){
          .id = strdup(id),
          .caption = strdup(name),
          .cls = strdup(name),
          .icon =
              strdup(ctui_wm_json_str(ctui_wm_json_get(app, "icon_path"), "")),
          .launcher = 1};
    }
  }
  for (int i = 0; i < wl->count; i++) {
    if (!taken[i]) {
      out[n++] = wl->items[i];
    }
  }
  free(taken);
  free(wl->items);
  wl->items = out;
  wl->count = n;
}

int ctui_wm_winlist_load(CTUI_WM_WINLIST *wl, const CTUI_WM_JSON *msg) {
  const CTUI_WM_JSON *list = ctui_wm_json_get(msg, "windows");
  if (!list || list->type != CTUI_WM_JSON_ARRAY) {
    return 0;
  }
  ctui_wm_winlist_clear(wl);
  const char *desktop = ctui_wm_json_str(ctui_wm_json_get(msg, "desktop"), "");
  wl->active = strdup(ctui_wm_json_str(ctui_wm_json_get(msg, "active"), ""));
  wl->items =
      calloc((size_t)(list->count ? list->count : 1), sizeof *wl->items);
  for (int i = 0; i < list->count; i++) {
    const CTUI_WM_JSON *w = &list->items[i];
    const char *id = ctui_wm_json_str(ctui_wm_json_get(w, "id"), NULL);
    const char *output = ctui_wm_json_str(ctui_wm_json_get(w, "output"), "");
    if (!id || (wl->screen && strcmp(output, wl->screen) != 0) ||
        (!wl->all_desktops && !on_desktop(w, desktop))) {
      continue;
    }
    const char *caption = ctui_wm_json_str(ctui_wm_json_get(w, "caption"), "");
    const char *cls = ctui_wm_json_str(ctui_wm_json_get(w, "class"), "");
    CTUI_WM_WINLIST_ITEM *item = &wl->items[wl->count++];
    item->id = strdup(id);
    /* each stands in for the other when empty */
    item->caption = strdup(*caption ? caption : *cls ? cls : "?");
    item->cls = strdup(*cls ? cls : item->caption);
    item->icon = strdup(ctui_wm_json_str(ctui_wm_json_get(w, "icon_path"), ""));
    item->minimized = ctui_wm_json_bool(ctui_wm_json_get(w, "minimized"), 0);
  }
  if (wl->pinned) {
    order_pinned(wl, ctui_wm_json_get(msg, "pinned"));
  }
  if (!wl->row_mode) {
    load_kitties(wl, ctui_wm_json_get(msg, "terminal"));
  }
  if (wl->first >= lines(wl)) {
    wl->first = lines(wl) ? lines(wl) - 1 : 0;
  }
  return 1;
}

static void colors(const CTUI_WM_WINLIST *wl, const CTUI_WM_WINLIST_ITEM *item,
                   unsigned char *fg, unsigned char *bg) {
  int active =
      !item->launcher && wl->active && strcmp(item->id, wl->active) == 0;
  *fg = active                              ? wl->active_fg
        : item->minimized || item->launcher ? wl->dim_fg
                                            : wl->fg;
  *bg = active ? wl->active_bg : wl->bg;
}

/* row mode: " label " per window, one column apart, then "+N" for the
 * windows that didn't fit */
static void render_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_WINLIST *wl) {
  int widths[CTUI_WM_WINLIST_MAX_HITS];
  int ends[CTUI_WM_WINLIST_MAX_HITS]; /* column after entry i */
  unsigned int ids[CTUI_WM_WINLIST_MAX_HITS];
  int n = 0, end = 0;
  for (int i = 0; i < wl->count && n < CTUI_WM_WINLIST_MAX_HITS; i++) {
    const CTUI_WM_WINLIST_ITEM *item = &wl->items[i];
    int w = 0;
    ids[n] = wl->icons ? ctui_wm_icon_id(item->icon) : 0;
    /* " [icon ]label ": the icon and its gap in front of the text */
    int icon_w = ids[n] ? CTUI_WM_ICON_COLS + !wl->icon_only : 0;
    if (!ids[n] || !wl->icon_only) {
      w = ctui_utf8_width(wl->use_class || wl->icon_only ? item->cls
                                                         : item->caption);
      w = w < wl->max_width ? w : wl->max_width;
    }
    w += icon_w;
    int e = end + (n ? 1 : 0) + w + 2;
    if (e > self->w) {
      break;
    }
    widths[n] = w;
    ends[n++] = end = e;
  }
  char more[16] = "";
  while (n < wl->count) {
    snprintf(more, sizeof more, "+%d", wl->count - n);
    if (!n || ends[n - 1] + 1 + (int)strlen(more) <= self->w) {
      break;
    }
    n--;
  }
  int row = (self->h - 1) / 2;
  for (int k = 0; k < n; k++) {
    const CTUI_WM_WINLIST_ITEM *item = &wl->items[k];
    int col0 = ends[k] - widths[k] - 2;
    unsigned char fg, bg;
    colors(wl, item, &fg, &bg);
    const char *text =
        wl->use_class || wl->icon_only ? item->cls : item->caption;
    int col = col0 + 1;
    ctui_widget_putc(self, comp, row, col0, ' ', fg, bg);
    if (ids[k]) {
      ctui_wm_icon_put(self, comp, row, col, ids[k], bg);
      col += CTUI_WM_ICON_COLS;
      if (!wl->icon_only) {
        ctui_widget_putc(self, comp, row, col++, ' ', fg, bg);
      }
    }
    col += ctui_widget_puts_cut(self, comp, row, col,
                                ids[k] && wl->icon_only ? "" : text,
                                ends[k] - 1 - col, fg, bg);
    /* a cut can come up short ("zsh…" for "zsh —", a wide glyph at the
     * edge): the colours still span the whole entry */
    while (col < ends[k]) {
      ctui_widget_putc(self, comp, row, col++, ' ', fg, bg);
    }
    wl->hits[wl->hit_count++] =
        (CTUI_WM_WINLIST_HIT){.col0 = col0, .col1 = ends[k], .item = k};
  }
  if (n < wl->count) {
    ctui_widget_puts(self, comp, row, n ? ends[n - 1] + 1 : 0, more, wl->dim_fg,
                     wl->bg);
  }
}

/* a line of the terminal's part: its title, a group header or a tab, the
 * members indented */
static void render_kitty(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         const CTUI_WM_WINLIST *wl, int row,
                         const CTUI_WM_WINLIST_KITTY *k) {
  unsigned char fg = wl->fg, bg = wl->bg;
  int col = 0;
  if (k == wl->kitty) {
    fg = wl->title_fg;
  } else {
    col = 1 + 2 * k->depth;
    if (k->header && !k->active) {
      fg = wl->dim_fg;
    } else if (k->active) {
      fg = wl->term_focused ? wl->active_fg : wl->idle_fg;
      bg = wl->term_focused ? wl->active_bg : wl->idle_bg;
    }
  }
  col = col < self->w ? col : 0;
  /* the highlight spans the row, the indent too */
  for (int c = 0; bg != wl->bg && c < col; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', fg, bg);
  }
  int width = ctui_widget_puts_cut(self, comp, row, col, k->text, self->w - col,
                                   fg, bg);
  for (int c = col + width; bg != wl->bg && c < self->w; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', fg, bg);
  }
}

void ctui_wm_winlist_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WINLIST *wl = self->widget_data;
  wl->top = 0;
  wl->rows = 0;
  wl->hit_count = 0;
  wl->x = self->x;
  wl->y = self->y;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (wl->row_mode) {
    render_row(self, comp, wl);
    return;
  }
  if (wl->title && *wl->title) {
    char head[256];
    snprintf(head, sizeof head, "%s  %d", wl->title, wl->count);
    ctui_widget_puts(self, comp, 0, 0, head, wl->title_fg, wl->bg);
    wl->top = 1;
  }
  wl->rows = self->h - wl->top;
  for (int i = 0; wl->follow && wl->active && i < wl->count; i++) {
    if (strcmp(wl->items[i].id, wl->active) == 0) {
      wl->first = i < wl->first               ? i
                  : i >= wl->first + wl->rows ? i - wl->rows + 1
                                              : wl->first;
    }
  }
  /* captions line up: an icon column once any window has an icon */
  int icon_w = 0;
  for (int i = 0; wl->icons && i < wl->count; i++) {
    if (ctui_wm_icon_id(wl->items[i].icon)) {
      icon_w = CTUI_WM_ICON_COLS + 1;
    }
  }
  if (icon_w >= self->w) {
    icon_w = 0;
  }
  for (int r = 0; r < wl->rows && wl->first + r < lines(wl); r++) {
    if (wl->first + r >= wl->count) {
      render_kitty(self, comp, wl, wl->top + r,
                   &wl->kitty[wl->first + r - wl->count]);
      continue;
    }
    const CTUI_WM_WINLIST_ITEM *item = &wl->items[wl->first + r];
    int active = wl->active && strcmp(item->id, wl->active) == 0;
    unsigned char fg, bg;
    colors(wl, item, &fg, &bg);
    unsigned int id = icon_w ? ctui_wm_icon_id(item->icon) : 0;
    /* "icon": the icon alone, the class where there's none */
    const char *text = wl->icon_only && id              ? ""
                       : wl->use_class || wl->icon_only ? item->cls
                                                        : item->caption;
    int limit = self->w - icon_w;
    if (wl->max_width > 0 && wl->max_width < limit) {
      limit = wl->max_width;
    }
    int row = wl->top + r;
    if (icon_w) {
      ctui_widget_puts(self, comp, row, 0, "   ", fg, bg);
      ctui_wm_icon_put(self, comp, row, 0, id, bg);
    }
    int width =
        ctui_widget_puts_cut(self, comp, row, icon_w, text, limit, fg, bg);
    /* the highlight spans the whole row */
    for (int col = icon_w + width; active && col < self->w; col++) {
      ctui_widget_putc(self, comp, row, col, ' ', fg, bg);
    }
  }
}

static void command(const char *action, const char *id, char *out, size_t cap) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b,
                     "{\"cmd\":\"window\",\"action\":\"%s\",\"id\":", action);
  ctui_wm_json_quote(&b, id);
  ctui_wm_buf_add(&b, "}", 1);
  ctui_wm_buf_move(&b, out, cap);
}

int ctui_wm_winlist_click(const CTUI_WM_WINLIST *wl, int row, int col,
                          int button, char *out, size_t cap) {
  static const char *const actions[] = {"toggle", "close"};
  if (button < 0 || button > 2) {
    return 0;
  }
  int i = -1;
  if (wl->row_mode) {
    for (int h = 0; h < wl->hit_count; h++) {
      if (col >= wl->hits[h].col0 && col < wl->hits[h].col1) {
        i = wl->hits[h].item;
      }
    }
  } else if (row >= wl->top && row - wl->top < wl->rows) {
    i = wl->first + row - wl->top;
  }
  if (i >= wl->count && i < lines(wl)) {
    /* the terminal's part: a left click goes there, on a tab to it */
    if (button != 0) {
      return 0;
    }
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b,
                       "{\"cmd\":\"window\",\"action\":\"activate\","
                       "\"id\":\"terminal\",\"tab\":%d,\"window\":%d,"
                       "\"group\":%d}",
                       wl->kitty[i - wl->count].tab,
                       wl->kitty[i - wl->count].window,
                       wl->kitty[i - wl->count].group);
    return ctui_wm_buf_move(&b, out, cap);
  }
  if (i < 0 || i >= wl->count) {
    return 0;
  }
  if (button == 2) {
    /* the app menu, opened where the click was */
    int col0 = col;
    for (int h = 0; wl->row_mode && h < wl->hit_count; h++) {
      if (wl->hits[h].item == i) {
        col0 = wl->hits[h].col0;
      }
    }
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b,
                       "{\"cmd\":\"window\",\"action\":\"menu\","
                       "\"launcher\":%s,\"id\":",
                       wl->items[i].launcher ? "true" : "false");
    ctui_wm_json_quote(&b, wl->items[i].id);
    if (wl->zone) {
      ctui_wm_buf_add(&b, ",\"zone\":", 8);
      ctui_wm_json_quote(&b, wl->zone);
      ctui_wm_buf_printf(&b,
                         ",\"col\":%d,\"row\":%d,\"cols\":%d,\"rows\":%d,"
                         "\"xpixel\":%d,\"ypixel\":%d",
                         wl->x + col0, wl->y + row, wl->cols, wl->lines,
                         wl->xpixel, wl->ypixel);
    }
    ctui_wm_buf_add(&b, "}", 1);
    return ctui_wm_buf_move(&b, out, cap);
  }
  if (wl->items[i].launcher) {
    if (button != 0) {
      return 0;
    }
    CTUI_WM_BUF b = {0};
    ctui_wm_buf_printf(&b, "{\"cmd\":\"launcher\",\"action\":\"run\","
                           "\"kind\":\"app\",\"mode\":\"\",\"arg\":");
    ctui_wm_json_quote(&b, wl->items[i].id);
    ctui_wm_buf_add(&b, "}", 1);
    return ctui_wm_buf_move(&b, out, cap);
  }
  command(actions[button], wl->items[i].id, out, cap);
  return 1;
}

int ctui_wm_winlist_cycle(const CTUI_WM_WINLIST *wl, int delta, char *out,
                          size_t cap) {
  /* windows only: the pinned launcher entries don't take part */
  int idx[wl->count ? wl->count : 1], n = 0, at = -1;
  for (int i = 0; i < wl->count; i++) {
    if (wl->items[i].launcher) {
      continue;
    }
    if (wl->active && strcmp(wl->items[i].id, wl->active) == 0) {
      at = n;
    }
    idx[n++] = i;
  }
  if (!n) {
    return 0;
  }
  int k = at < 0 ? (delta > 0 ? 0 : n - 1) : ((at + delta) % n + n) % n;
  command("activate", wl->items[idx[k]].id, out, cap);
  return 1;
}

int ctui_wm_winlist_scroll(CTUI_WM_WINLIST *wl, int delta) {
  int first = wl->first + delta;
  /* no scrolling past the point where the last line is at the bottom */
  int max = lines(wl) - wl->rows;
  if (first > max) {
    first = max;
  }
  if (first < 0) {
    first = 0;
  }
  if (first == wl->first) {
    return 0;
  }
  wl->first = first;
  return 1;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_WINLIST *wl = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int delta = m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1;
    if (!wl->row_mode) {
      return ctui_wm_winlist_scroll(wl, delta);
    }
    if (ctui_wm_winlist_cycle(wl, delta, cmd, sizeof cmd)) {
      ctui_wm_hubconn_send(&wl->conn, cmd);
    }
    return 0;
  }
  if (m->action != CTUI_MOUSE_PRESS) {
    return 0;
  }
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
    wl->cols = ws.ws_col;
    wl->lines = ws.ws_row;
    wl->xpixel = ws.ws_xpixel;
    wl->ypixel = ws.ws_ypixel;
  }
  if (ctui_wm_winlist_click(wl, m->row - self->y, m->col - self->x, m->button,
                            cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&wl->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  CTUI_WM_WINLIST *wl = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_winlist_clear(wl);
    return 1;
  }
  return ctui_wm_winlist_load(wl, msg);
}

void ctui_wm_winlist_setup(CTUI_WIDGET *self) {
  CTUI_WM_WINLIST *wl = self->widget_data;
  wl->conn = (CTUI_WM_HUBCONN){
      .role = "windows", .widget = self, .on_message = on_message};
  ctui_mouse_enable(0);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&wl->conn);
}
