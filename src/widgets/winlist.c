/* strdup() and ioctl(TIOCGWINSZ) aren't C11 */
#define _DEFAULT_SOURCE

#include "widgets/winlist.h"

#include "base/winsize.h"

#include "widgets/lookbits.h"

#include "look/icon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

CTUI_WM_WINLIST ctui_wm_winlist_make(int row_mode) {
  return (CTUI_WM_WINLIST){.row_mode = row_mode,
                           .icons = 1,
                           .pinned = 1,
                           .buttons = 1,
                           .list_box = 1,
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
static void load_kitties(CTUI_WM_WINLIST *wl, const CTUI_JSON *term) {
  const CTUI_JSON *tabs = ctui_json_get(term, "tabs");
  const char *zone = ctui_json_str(ctui_json_get(term, "zone"), "");
  size_t n = strcspn(zone, "/");
  if (!wl->kitties || !tabs || tabs->type != CTUI_JSON_ARRAY ||
      (wl->screen &&
       (strlen(wl->screen) != n || strncmp(wl->screen, zone, n) != 0))) {
    return;
  }
  wl->term_focused = ctui_json_bool(ctui_json_get(term, "focused"), 0);
  wl->kitty = calloc((size_t)tabs->count + 1, sizeof *wl->kitty);
  int count = 0; /* tabs: not the groups, not a split tab's panes */
  for (int i = 0; i < tabs->count; i++) {
    count += ctui_json_get(&tabs->items[i], "tab") &&
             !ctui_json_get(&tabs->items[i], "window");
  }
  char text[256];
  snprintf(text, sizeof text, "kitties  %d", count);
  wl->kitty[wl->kitty_count++].text = strdup(text);
  for (int i = 0; i < tabs->count; i++) {
    const CTUI_JSON *t = &tabs->items[i];
    CTUI_WM_WINLIST_KITTY *k = &wl->kitty[wl->kitty_count++];
    k->tab = ctui_json_int(ctui_json_get(t, "tab"), 0);
    k->group = ctui_json_int(ctui_json_get(t, "group"), 0);
    k->depth = ctui_json_int(ctui_json_get(t, "depth"), 0);
    k->depth = k->depth < 0 ? 0 : k->depth > 8 ? 8 : k->depth;
    k->window = ctui_json_int(ctui_json_get(t, "window"), 0);
    k->active = ctui_json_bool(ctui_json_get(t, "active"), 0);
    int panes = ctui_json_int(ctui_json_get(t, "panes"), 1);
    int folded = ctui_json_bool(ctui_json_get(t, "folded"), 0);
    /* a header: a group's, or a split tab's over its panes */
    k->header = !k->tab || (!k->window && panes > 1);
    const char *name =
        ctui_json_str(ctui_json_get(t, k->tab ? "title" : "name"), "");
    if (!k->header) {
      snprintf(text, sizeof text, "%s", *name ? name : "?");
    } else if (folded) {
      snprintf(text, sizeof text, "\xe2\x96\xb8 %s (%d)", /* ▸ */
               *name ? name : "group",
               k->tab ? panes : ctui_json_int(ctui_json_get(t, "count"), 0));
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
static int on_desktop(const CTUI_JSON *w, const char *desktop) {
  const CTUI_JSON *list = ctui_json_get(w, "desktops");
  if (!list || list->type != CTUI_JSON_ARRAY || list->count == 0) {
    return 1;
  }
  for (int i = 0; i < list->count; i++) {
    if (strcmp(ctui_json_str(&list->items[i], ""), desktop) == 0) {
      return 1;
    }
  }
  return 0;
}

static int listed(const CTUI_JSON *ids, const char *id) {
  for (int i = 0; ids && ids->type == CTUI_JSON_ARRAY && i < ids->count; i++) {
    if (strcmp(ctui_json_str(&ids->items[i], ""), id) == 0) {
      return 1;
    }
  }
  return 0;
}

/* reorders the items: each pinned app's windows (or, with none shown, a
 * launcher entry for it) in pinned order, then everything else */
static void order_pinned(CTUI_WM_WINLIST *wl, const CTUI_JSON *pinned) {
  int np = pinned && pinned->type == CTUI_JSON_ARRAY ? pinned->count : 0;
  if (!np) {
    return;
  }
  CTUI_WM_WINLIST_ITEM *out = calloc((size_t)wl->count + np, sizeof *out);
  char *taken = calloc((size_t)(wl->count ? wl->count : 1), 1);
  int n = 0;
  for (int p = 0; p < np; p++) {
    const CTUI_JSON *app = &pinned->items[p];
    const CTUI_JSON *ids = ctui_json_get(app, "windows");
    int had = 0;
    for (int i = 0; i < wl->count; i++) {
      if (!taken[i] && listed(ids, wl->items[i].id)) {
        out[n++] = wl->items[i];
        taken[i] = 1;
        had = 1;
      }
    }
    const char *id = ctui_json_str(ctui_json_get(app, "id"), NULL);
    if (!had && id) {
      const char *name = ctui_json_str(ctui_json_get(app, "name"), id);
      out[n++] = (CTUI_WM_WINLIST_ITEM){
          .id = strdup(id),
          .caption = strdup(name),
          .cls = strdup(name),
          .icon = strdup(ctui_json_str(ctui_json_get(app, "icon_path"), "")),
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

int ctui_wm_winlist_load(CTUI_WM_WINLIST *wl, const CTUI_JSON *msg) {
  const CTUI_JSON *list = ctui_json_get(msg, "windows");
  if (!list || list->type != CTUI_JSON_ARRAY) {
    return 0;
  }
  ctui_wm_winlist_clear(wl);
  const char *desktop = ctui_json_str(ctui_json_get(msg, "desktop"), "");
  wl->active = strdup(ctui_json_str(ctui_json_get(msg, "active"), ""));
  wl->items =
      calloc((size_t)(list->count ? list->count : 1), sizeof *wl->items);
  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *w = &list->items[i];
    const char *id = ctui_json_str(ctui_json_get(w, "id"), NULL);
    const char *output = ctui_json_str(ctui_json_get(w, "output"), "");
    if (!id || (wl->screen && strcmp(output, wl->screen) != 0) ||
        (!wl->all_desktops && !on_desktop(w, desktop))) {
      continue;
    }
    const char *caption = ctui_json_str(ctui_json_get(w, "caption"), "");
    const char *cls = ctui_json_str(ctui_json_get(w, "class"), "");
    CTUI_WM_WINLIST_ITEM *item = &wl->items[wl->count++];
    item->id = strdup(id);
    /* each stands in for the other when empty */
    item->caption = strdup(*caption ? caption : *cls ? cls : "?");
    item->cls = strdup(*cls ? cls : item->caption);
    item->icon = strdup(ctui_json_str(ctui_json_get(w, "icon_path"), ""));
    item->minimized = ctui_json_bool(ctui_json_get(w, "minimized"), 0);
  }
  if (wl->pinned) {
    order_pinned(wl, ctui_json_get(msg, "pinned"));
  }
  if (!wl->row_mode) {
    load_kitties(wl, ctui_json_get(msg, "terminal"));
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

/* row mode: an entry's label */
static const char *label(const CTUI_WM_WINLIST *wl,
                         const CTUI_WM_WINLIST_ITEM *item) {
  return wl->use_class || wl->icon_only ? item->cls : item->caption;
}

/* row mode, in a look: the inside of every window's button (the room
 * between its 1-column margins) -- the widest label would make, or
 * narrower so they all fit beside the pinned apps' icons; never less
 * than an icon and a few letters */
static int button_inner(const CTUI_WIDGET *self, const CTUI_WM_WINLIST *wl,
                        const unsigned int *ids, int n) {
  int windows = 0, room = self->w, widest = 0;
  for (int i = 0; i < n; i++) {
    const CTUI_WM_WINLIST_ITEM *item = &wl->items[i];
    int icon_w = ids[i] ? CTUI_ICON_COLS + !wl->icon_only : 0;
    if (item->launcher && ids[i]) {
      room -= CTUI_ICON_COLS + 2 + 1;
      continue;
    }
    int w = ids[i] && wl->icon_only ? 0 : wl->max_width;
    widest = icon_w + w > widest ? icon_w + w : widest;
    windows++;
  }
  if (!windows) {
    return widest;
  }
  int fit = (room + 1) / windows - 1 - 2;
  int least = wl->icon_only ? CTUI_ICON_COLS : CTUI_ICON_COLS + 1 + 4;
  return fit < widest ? (fit > least ? fit : least) : widest;
}

/* row mode: " label " per window, one column apart, then "+N" for the
 * windows that didn't fit; in a look a button under each window's */
static void render_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_WINLIST *wl) {
  int widths[CTUI_WM_WINLIST_MAX_HITS];
  int ends[CTUI_WM_WINLIST_MAX_HITS]; /* column after entry i */
  unsigned int ids[CTUI_WM_WINLIST_MAX_HITS] = {0};
  int look = wl->buttons && ctui_drawn_on();
  int all = wl->count < CTUI_WM_WINLIST_MAX_HITS ? wl->count
                                                 : CTUI_WM_WINLIST_MAX_HITS;
  for (int i = 0; i < all; i++) {
    ids[i] = wl->icons ? ctui_icon_id(wl->items[i].icon) : 0;
  }
  int inner = look ? button_inner(self, wl, ids, all) : 0;
  int n = 0, end = 0;
  for (int i = 0; i < all; i++) {
    const CTUI_WM_WINLIST_ITEM *item = &wl->items[i];
    int w = 0;
    /* " [icon ]label ": the icon and its gap in front of the text */
    int icon_w = ids[i] ? CTUI_ICON_COLS + !wl->icon_only : 0;
    if (look && item->launcher && ids[i]) {
      w = CTUI_ICON_COLS; /* a quick launch icon */
    } else if (look) {
      w = inner;
    } else {
      if (!ids[i] || !wl->icon_only) {
        w = ctui_utf8_width(label(wl, item));
        w = w < wl->max_width ? w : wl->max_width;
      }
      w += icon_w;
    }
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
    int active =
        !item->launcher && wl->active && strcmp(item->id, wl->active) == 0;
    CTUI_LOOK_CONTROL button = {
        .kind = CTUI_LOOK_CTL_BUTTON,
        .flags = (active ? CTUI_LOOK_CTL_CHECKED : 0) |
                 (ctui_wm_hover_on(&wl->hover, row, col0, ends[k])
                      ? CTUI_LOOK_CTL_HOVER
                      : 0)};
    if (look && !(item->launcher && ids[k]) &&
        ctui_drawn_under(&wl->under, self, row, col0, &button,
                         ends[k] - col0)) {
      /* the button says which is active: the text on its face */
      fg = item->minimized || item->launcher ? wl->dim_fg : wl->fg;
      bg = wl->bg;
    }
    int col = col0 + 1;
    ctui_widget_putc(self, comp, row, col0, ' ', fg, bg);
    if (ids[k]) {
      ctui_icon_put(self, comp, row, col, ids[k], bg);
      col += CTUI_ICON_COLS;
      if (!wl->icon_only) {
        ctui_widget_putc(self, comp, row, col++, ' ', fg, bg);
      }
    }
    col += ctui_widget_puts_cut(self, comp, row, col,
                                ids[k] && wl->icon_only ? "" : label(wl, item),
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

/* column mode: the list's columns [x0, x0 + w) (inside the list box's
 * edges in a look) */
typedef struct {
  int x0, w;
  int bar; /* the active line on the look's accent bar */
} LIST_AREA;

/* column mode: the active line's highlight from col to the list's end --
 * the look's accent bar (its text colour returned) or the colours' cells */
static const unsigned char *highlight(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                                      CTUI_WM_WINLIST *wl, const LIST_AREA *a,
                                      int row, unsigned char fg,
                                      unsigned char *bg) {
  const unsigned char *rgb =
      a->bar ? ctui_wm_look_accent_bar(&wl->under, self, row, a->x0, a->w)
             : NULL;
  if (rgb) {
    *bg = wl->bg; /* the bar under the text says it */
    return rgb;
  }
  for (int c = a->x0; c < a->x0 + a->w; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', fg, *bg);
  }
  return NULL;
}

/* a line of the terminal's part: its title, a group header or a tab, the
 * members indented */
static void render_kitty(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_WINLIST *wl, const LIST_AREA *a, int row,
                         const CTUI_WM_WINLIST_KITTY *k) {
  unsigned char fg = wl->fg, bg = wl->bg;
  const unsigned char *rgb = NULL;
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
  col = col < a->w ? col : 0;
  /* the highlight spans the row, the indent too */
  if (bg != wl->bg) {
    rgb = highlight(self, comp, wl, a, row, fg, &bg);
  }
  ctui_wm_look_puts_cut(self, comp, row, a->x0 + col, k->text, a->w - col, fg,
                        bg, rgb);
}

void ctui_wm_winlist_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WINLIST *wl = self->widget_data;
  wl->top = 0;
  wl->rows = 0;
  wl->hit_count = 0;
  wl->bar_col = -1;
  wl->x = self->x;
  wl->y = self->y;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (wl->row_mode) {
    ctui_drawn_under_begin(&wl->under);
    render_row(self, comp, wl);
    ctui_drawn_under_end(&wl->under);
    return;
  }
  if (wl->title && *wl->title) {
    char head[256];
    snprintf(head, sizeof head, "%s  %d", wl->title, wl->count);
    ctui_widget_puts(self, comp, 0, 0, head, wl->title_fg, wl->bg);
    wl->top = 1;
  }
  wl->rows = self->h - wl->top;
  /* in a look the list is a list box: sunken, the groove inside, the
   * lines within its edges */
  ctui_drawn_under_begin(&wl->under);
  LIST_AREA a = {0, self->w, 0};
  CTUI_LOOK_CONTROL box = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_FIELD,
                           .sides = 0xf,
                           .span = self->w,
                           .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                    CTUI_LOOK_BOX_FLUSH |
                                    CTUI_LOOK_BOX_FLUSH_X};
  if (wl->buttons && ctui_drawn_on()) {
    a.bar = 1;
    if (wl->list_box && self->w > 4 && wl->rows > 0 &&
        ctui_drawn_under_z(&wl->under, self, wl->top, 0, &box, self->w,
                           wl->rows, CTUI_DRAWN_UNDER_Z - 1)) {
      a = (LIST_AREA){1, self->w - 2, 1};
    }
  }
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
    if (ctui_icon_id(wl->items[i].icon)) {
      icon_w = CTUI_ICON_COLS + 1;
    }
  }
  /* more lines than fit: a scrollbar in the list's last column */
  wl->bar_col = -1;
  if (lines(wl) > wl->rows && a.w > 8) {
    wl->bar_col = a.x0 + --a.w;
  }
  if (icon_w >= a.w) {
    icon_w = 0;
  }
  for (int r = 0; r < wl->rows && wl->first + r < lines(wl); r++) {
    if (wl->first + r >= wl->count) {
      render_kitty(self, comp, wl, &a, wl->top + r,
                   &wl->kitty[wl->first + r - wl->count]);
      continue;
    }
    const CTUI_WM_WINLIST_ITEM *item = &wl->items[wl->first + r];
    int active = wl->active && strcmp(item->id, wl->active) == 0;
    unsigned char fg, bg;
    colors(wl, item, &fg, &bg);
    unsigned int id = icon_w ? ctui_icon_id(item->icon) : 0;
    /* "icon": the icon alone, the class where there's none */
    const char *text = wl->icon_only && id              ? ""
                       : wl->use_class || wl->icon_only ? item->cls
                                                        : item->caption;
    int limit = a.w - icon_w;
    if (wl->max_width > 0 && wl->max_width < limit) {
      limit = wl->max_width;
    }
    int row = wl->top + r;
    /* the highlight spans the whole row */
    const unsigned char *rgb =
        active ? highlight(self, comp, wl, &a, row, fg, &bg) : NULL;
    if (icon_w) {
      ctui_widget_puts(self, comp, row, a.x0, "   ", fg, bg);
      ctui_icon_put(self, comp, row, a.x0, id, bg);
    }
    ctui_wm_look_puts_cut(self, comp, row, a.x0 + icon_w, text, limit, fg, bg,
                          rgb);
  }
  if (wl->bar_col >= 0) {
    ctui_wm_look_scrollbar(self, comp, wl->top, wl->bar_col, wl->rows,
                           lines(wl), wl->first, wl->fg, wl->dim_fg, wl->bg);
  }
  ctui_drawn_under_end(&wl->under);
}

static void command(const char *action, const char *id, char *out, size_t cap) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"window\",\"action\":\"%s\",\"id\":", action);
  ctui_json_quote(&b, id);
  ctui_buf_add(&b, "}", 1);
  ctui_buf_move(&b, out, cap);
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
    CTUI_BUF b = {0};
    ctui_buf_printf(&b,
                    "{\"cmd\":\"window\",\"action\":\"activate\","
                    "\"id\":\"terminal\",\"tab\":%d,\"window\":%d,"
                    "\"group\":%d}",
                    wl->kitty[i - wl->count].tab,
                    wl->kitty[i - wl->count].window,
                    wl->kitty[i - wl->count].group);
    return ctui_buf_move(&b, out, cap);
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
    CTUI_BUF b = {0};
    ctui_buf_printf(&b,
                    "{\"cmd\":\"window\",\"action\":\"menu\","
                    "\"launcher\":%s,\"id\":",
                    wl->items[i].launcher ? "true" : "false");
    ctui_json_quote(&b, wl->items[i].id);
    if (wl->zone) {
      ctui_buf_add(&b, ",\"zone\":", 8);
      ctui_json_quote(&b, wl->zone);
      ctui_buf_printf(&b,
                      ",\"col\":%d,\"row\":%d,\"cols\":%d,\"rows\":%d,"
                      "\"xpixel\":%d,\"ypixel\":%d",
                      wl->x + col0, wl->y + row, wl->cols, wl->lines,
                      wl->xpixel, wl->ypixel);
    }
    ctui_buf_add(&b, "}", 1);
    return ctui_buf_move(&b, out, cap);
  }
  if (wl->items[i].launcher) {
    if (button != 0) {
      return 0;
    }
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{\"cmd\":\"launcher\",\"action\":\"run\","
                        "\"kind\":\"app\",\"mode\":\"\",\"arg\":");
    ctui_json_quote(&b, wl->items[i].id);
    ctui_buf_add(&b, "}", 1);
    return ctui_buf_move(&b, out, cap);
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

/* the click test as hover.h asks it (a left click's) */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_winlist_click(data, row, col, 0, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_WINLIST *wl = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (wl->bar_col >= 0 &&
      (ctui_scrollbar_held(m) || ctui_widget_contains(self, m->row, m->col))) {
    int to = ctui_scrollbar_mouse(&wl->bar, self, wl->top, wl->bar_col,
                                  wl->rows, lines(wl), wl->rows, wl->first, m);
    if (to >= 0) {
      wl->first = to; /* as the wheel's: follow still keeps the active one */
      return 1;
    }
  }
  if (ctui_wm_hover_motion(m)) { /* the hand, a button lit */
    return ctui_wm_hover_click(&wl->hover, self, m, wl, click_of);
  }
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
  if (ctui_wm_winsize(&ws) == 0) {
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

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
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
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&wl->conn);
}
