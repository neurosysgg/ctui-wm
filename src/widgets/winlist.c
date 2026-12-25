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

void ctui_wm_winlist_clear(CTUI_WM_WINLIST *winlist) {
  for (int i = 0; i < winlist->count; i++) {
    free(winlist->items[i].id);
    free(winlist->items[i].caption);
    free(winlist->items[i].cls);
    free(winlist->items[i].icon);
  }

  free(winlist->items);
  winlist->items = NULL;
  winlist->count = 0;
  free(winlist->active);
  winlist->active = NULL;

  for (int i = 0; i < winlist->kitty_count; i++) {
    free(winlist->kitty[i].text);
  }

  free(winlist->kitty);
  winlist->kitty = NULL;
  winlist->kitty_count = 0;
  winlist->term_focused = 0;
}

/* the terminal zone's lines from the snapshot's "terminal" */
static void load_kitties(CTUI_WM_WINLIST *winlist, const CTUI_JSON *term) {
  const CTUI_JSON *tabs = ctui_json_get(term, "tabs");
  const char *zone = ctui_json_str(ctui_json_get(term, "zone"), "");
  size_t len = strcspn(zone, "/");

  if (!winlist->kitties || !tabs || tabs->type != CTUI_JSON_ARRAY ||
      (winlist->screen && (strlen(winlist->screen) != len ||
                           strncmp(winlist->screen, zone, len) != 0))) {
    return;
  }

  winlist->term_focused = ctui_json_bool(ctui_json_get(term, "focused"), 0);
  winlist->kitty = calloc((size_t)tabs->count + 1, sizeof *winlist->kitty);
  int count = 0; /* tabs: not the groups, not a split tab's panes */

  for (int i = 0; i < tabs->count; i++) {
    count += ctui_json_get(&tabs->items[i], "tab") &&
             !ctui_json_get(&tabs->items[i], "window");
  }

  char text[256];
  snprintf(text, sizeof text, "kitties  %d", count);
  winlist->kitty[winlist->kitty_count++].text = strdup(text);

  for (int i = 0; i < tabs->count; i++) {
    const CTUI_JSON *item = &tabs->items[i];
    CTUI_WM_WINLIST_KITTY *winlist_kitty =
        &winlist->kitty[winlist->kitty_count++];

    winlist_kitty->tab = ctui_json_int(ctui_json_get(item, "tab"), 0);
    winlist_kitty->group = ctui_json_int(ctui_json_get(item, "group"), 0);
    winlist_kitty->depth = ctui_json_int(ctui_json_get(item, "depth"), 0);
    winlist_kitty->depth = winlist_kitty->depth < 0   ? 0
                           : winlist_kitty->depth > 8 ? 8
                                                      : winlist_kitty->depth;
    winlist_kitty->window = ctui_json_int(ctui_json_get(item, "window"), 0);
    winlist_kitty->active = ctui_json_bool(ctui_json_get(item, "active"), 0);
    int panes = ctui_json_int(ctui_json_get(item, "panes"), 1);
    int folded = ctui_json_bool(ctui_json_get(item, "folded"), 0);
    /* a header: a group's, or a split tab's over its panes */
    winlist_kitty->header =
        !winlist_kitty->tab || (!winlist_kitty->window && panes > 1);
    const char *name = ctui_json_str(
        ctui_json_get(item, winlist_kitty->tab ? "title" : "name"), "");

    if (!winlist_kitty->header) {
      snprintf(text, sizeof text, "%s", *name ? name : "?");
    }

    else if (folded) {
      snprintf(text, sizeof text, "\xe2\x96\xb8 %s (%d)", /* ▸ */
               *name ? name : "group",
               winlist_kitty->tab
                   ? panes
                   : ctui_json_int(ctui_json_get(item, "count"), 0));
    }

    else {
      snprintf(text, sizeof text, "\xe2\x96\xbe %s", /* ▾ */
               *name ? name : "group");
    }

    /* a header is never the place you're at: its tab or pane is */
    winlist_kitty->active &= !winlist_kitty->header;
    winlist_kitty->text = strdup(text);
  }
}

/* rows the list scrolls through: the windows, then the terminal's part */
static int lines(const CTUI_WM_WINLIST *winlist) {
  return winlist->count + winlist->kitty_count;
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
static void order_pinned(CTUI_WM_WINLIST *winlist, const CTUI_JSON *pinned) {
  int piece_count =
      pinned && pinned->type == CTUI_JSON_ARRAY ? pinned->count : 0;
  if (!piece_count) {
    return;
  }

  CTUI_WM_WINLIST_ITEM *out =
      calloc((size_t)winlist->count + piece_count, sizeof *out);
  char *taken = calloc((size_t)(winlist->count ? winlist->count : 1), 1);
  int total = 0;

  for (int pin_at = 0; pin_at < piece_count; pin_at++) {
    const CTUI_JSON *app = &pinned->items[pin_at];
    const CTUI_JSON *ids = ctui_json_get(app, "windows");
    int had = 0;

    for (int i = 0; i < winlist->count; i++) {
      if (!taken[i] && listed(ids, winlist->items[i].id)) {
        out[total++] = winlist->items[i];
        taken[i] = 1;
        had = 1;
      }
    }

    const char *id = ctui_json_str(ctui_json_get(app, "id"), NULL);
    if (!had && id) {
      const char *name = ctui_json_str(ctui_json_get(app, "name"), id);
      out[total++] = (CTUI_WM_WINLIST_ITEM){
          .id = strdup(id),
          .caption = strdup(name),
          .cls = strdup(name),
          .icon = strdup(ctui_json_str(ctui_json_get(app, "icon_path"), "")),
          .launcher = 1};
    }
  }

  for (int i = 0; i < winlist->count; i++) {
    if (!taken[i]) {
      out[total++] = winlist->items[i];
    }
  }

  free(taken);
  free(winlist->items);
  winlist->items = out;
  winlist->count = total;
}

int ctui_wm_winlist_load(CTUI_WM_WINLIST *winlist, const CTUI_JSON *msg) {
  const CTUI_JSON *list = ctui_json_get(msg, "windows");
  if (!list || list->type != CTUI_JSON_ARRAY) {
    return 0;
  }

  ctui_wm_winlist_clear(winlist);
  const char *desktop = ctui_json_str(ctui_json_get(msg, "desktop"), "");

  winlist->active = strdup(ctui_json_str(ctui_json_get(msg, "active"), ""));
  winlist->items =
      calloc((size_t)(list->count ? list->count : 1), sizeof *winlist->items);

  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *w = &list->items[i];
    const char *id = ctui_json_str(ctui_json_get(w, "id"), NULL);
    const char *output = ctui_json_str(ctui_json_get(w, "output"), "");

    if (!id || (winlist->screen && strcmp(output, winlist->screen) != 0) ||
        (!winlist->all_desktops && !on_desktop(w, desktop))) {
      continue;
    }

    const char *caption = ctui_json_str(ctui_json_get(w, "caption"), "");
    const char *cls = ctui_json_str(ctui_json_get(w, "class"), "");
    CTUI_WM_WINLIST_ITEM *item = &winlist->items[winlist->count++];

    item->id = strdup(id);
    /* each stands in for the other when empty */
    item->caption = strdup(*caption ? caption : *cls ? cls : "?");
    item->cls = strdup(*cls ? cls : item->caption);
    item->icon = strdup(ctui_json_str(ctui_json_get(w, "icon_path"), ""));
    item->minimized = ctui_json_bool(ctui_json_get(w, "minimized"), 0);
  }

  if (winlist->pinned) {
    order_pinned(winlist, ctui_json_get(msg, "pinned"));
  }

  if (!winlist->row_mode) {
    load_kitties(winlist, ctui_json_get(msg, "terminal"));
  }

  if (winlist->first >= lines(winlist)) {
    winlist->first = lines(winlist) ? lines(winlist) - 1 : 0;
  }

  return 1;
}

static void colors(const CTUI_WM_WINLIST *winlist,
                   const CTUI_WM_WINLIST_ITEM *item, unsigned char *fg,
                   unsigned char *bg) {
  int active = !item->launcher && winlist->active &&
               strcmp(item->id, winlist->active) == 0;
  *fg = active                              ? winlist->active_fg
        : item->minimized || item->launcher ? winlist->dim_fg
                                            : winlist->fg;
  *bg = active ? winlist->active_bg : winlist->bg;
}

/* row mode: an entry's label */
static const char *label(const CTUI_WM_WINLIST *winlist,
                         const CTUI_WM_WINLIST_ITEM *item) {
  return winlist->use_class || winlist->icon_only ? item->cls : item->caption;
}

/* row mode, in a look: the inside of every window's button (the room
 * between its 1-column margins) -- the widest label would make, or
 * narrower so they all fit beside the pinned apps' icons; never less
 * than an icon and a few letters */
static int button_inner(const CTUI_WIDGET *self, const CTUI_WM_WINLIST *winlist,
                        const unsigned int *ids, int count) {
  int windows = 0;
  int room = self->w;
  int widest = 0;

  for (int i = 0; i < count; i++) {
    const CTUI_WM_WINLIST_ITEM *item = &winlist->items[i];
    int icon_w = ids[i] ? CTUI_ICON_COLS + !winlist->icon_only : 0;

    if (item->launcher && ids[i]) {
      room -= CTUI_ICON_COLS + 2 + 1;
      continue;
    }

    int w = ids[i] && winlist->icon_only ? 0 : winlist->max_width;
    widest = icon_w + w > widest ? icon_w + w : widest;
    windows++;
  }

  if (!windows) {
    return widest;
  }

  int fit = (room + 1) / windows - 1 - 2;
  int least = winlist->icon_only ? CTUI_ICON_COLS : CTUI_ICON_COLS + 1 + 4;
  return fit < widest ? (fit > least ? fit : least) : widest;
}

/* row mode: " label " per window, one column apart, then "+N" for the
 * windows that didn't fit; in a look a button under each window's */
static void render_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_WINLIST *winlist) {
  int widths[CTUI_WM_WINLIST_MAX_HITS];
  int ends[CTUI_WM_WINLIST_MAX_HITS]; /* column after entry i */
  unsigned int ids[CTUI_WM_WINLIST_MAX_HITS] = {0};
  int look = winlist->buttons && ctui_drawn_on();
  int all = winlist->count < CTUI_WM_WINLIST_MAX_HITS
                ? winlist->count
                : CTUI_WM_WINLIST_MAX_HITS;

  for (int i = 0; i < all; i++) {
    ids[i] = winlist->icons ? ctui_icon_id(winlist->items[i].icon) : 0;
  }

  int inner = look ? button_inner(self, winlist, ids, all) : 0;
  int total = 0;
  int end = 0;

  for (int i = 0; i < all; i++) {
    const CTUI_WM_WINLIST_ITEM *item = &winlist->items[i];
    int w = 0;
    /* " [icon ]label ": the icon and its gap in front of the text */
    int icon_w = ids[i] ? CTUI_ICON_COLS + !winlist->icon_only : 0;

    if (look && item->launcher && ids[i]) {
      w = CTUI_ICON_COLS; /* a quick launch icon */
    }

    else if (look) {
      w = inner;
    }

    else {
      if (!ids[i] || !winlist->icon_only) {
        w = ctui_utf8_width(label(winlist, item));
        w = w < winlist->max_width ? w : winlist->max_width;
      }

      w += icon_w;
    }

    int title_end = end + (total ? 1 : 0) + w + 2;
    if (title_end > self->w) {
      break;
    }

    widths[total] = w;
    ends[total++] = end = title_end;
  }

  char more[16] = "";
  while (total < winlist->count) {
    snprintf(more, sizeof more, "+%d", winlist->count - total);
    if (!total || ends[total - 1] + 1 + (int)strlen(more) <= self->w) {
      break;
    }

    total--;
  }

  int row = (self->h - 1) / 2;
  for (int k = 0; k < total; k++) {
    const CTUI_WM_WINLIST_ITEM *item = &winlist->items[k];
    int col0 = ends[k] - widths[k] - 2;
    unsigned char fg;
    unsigned char bg;
    colors(winlist, item, &fg, &bg);

    int active = !item->launcher && winlist->active &&
                 strcmp(item->id, winlist->active) == 0;
    CTUI_LOOK_CONTROL button = {
        .kind = CTUI_LOOK_CTL_BUTTON,
        .flags = (active ? CTUI_LOOK_CTL_CHECKED : 0) |
                 (ctui_wm_hover_on(&winlist->hover, row, col0, ends[k])
                      ? CTUI_LOOK_CTL_HOVER
                      : 0)};

    if (look && !(item->launcher && ids[k]) &&
        ctui_drawn_under(&winlist->under, self, row, col0, &button,
                         ends[k] - col0)) {
      /* the button says which is active: the text on its face */
      fg = item->minimized || item->launcher ? winlist->dim_fg : winlist->fg;
      bg = winlist->bg;
    }

    int col = col0 + 1;
    ctui_widget_putc(self, comp, row, col0, ' ', fg, bg);

    if (ids[k]) {
      ctui_icon_put(self, comp, row, col, ids[k], bg);
      col += CTUI_ICON_COLS;

      if (!winlist->icon_only) {
        ctui_widget_putc(self, comp, row, col++, ' ', fg, bg);
      }
    }

    col += ctui_widget_puts_cut(
        self, comp, row, col,
        ids[k] && winlist->icon_only ? "" : label(winlist, item),
        ends[k] - 1 - col, fg, bg);
    /* a cut can come up short ("zsh…" for "zsh —", a wide glyph at the
     * edge): the colours still span the whole entry */
    while (col < ends[k]) {
      ctui_widget_putc(self, comp, row, col++, ' ', fg, bg);
    }

    winlist->hits[winlist->hit_count++] =
        (CTUI_WM_WINLIST_HIT){.col0 = col0, .col1 = ends[k], .item = k};
  }

  if (total < winlist->count) {
    ctui_widget_puts(self, comp, row, total ? ends[total - 1] + 1 : 0, more,
                     winlist->dim_fg, winlist->bg);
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
                                      CTUI_WM_WINLIST *winlist,
                                      const LIST_AREA *area, int row,
                                      unsigned char fg, unsigned char *bg) {
  const unsigned char *rgb =
      area->bar ? ctui_wm_look_accent_bar(&winlist->under, self, row, area->x0,
                                          area->w)
                : NULL;
  if (rgb) {
    *bg = winlist->bg; /* the bar under the text says it */
    return rgb;
  }

  for (int c = area->x0; c < area->x0 + area->w; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', fg, *bg);
  }

  return NULL;
}

/* a line of the terminal's part: its title, a group header or a tab, the
 * members indented */
static void render_kitty(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_WINLIST *winlist, const LIST_AREA *area,
                         int row, const CTUI_WM_WINLIST_KITTY *winlist_kitty) {
  unsigned char fg = winlist->fg;
  unsigned char bg = winlist->bg;
  const unsigned char *rgb = NULL;
  int col = 0;

  if (winlist_kitty == winlist->kitty) {
    fg = winlist->title_fg;
  }

  else {
    col = 1 + 2 * winlist_kitty->depth;
    if (winlist_kitty->header && !winlist_kitty->active) {
      fg = winlist->dim_fg;
    }

    else if (winlist_kitty->active) {
      fg = winlist->term_focused ? winlist->active_fg : winlist->idle_fg;
      bg = winlist->term_focused ? winlist->active_bg : winlist->idle_bg;
    }
  }

  col = col < area->w ? col : 0;
  /* the highlight spans the row, the indent too */
  if (bg != winlist->bg) {
    rgb = highlight(self, comp, winlist, area, row, fg, &bg);
  }

  ctui_wm_look_puts_cut(self, comp, row, area->x0 + col, winlist_kitty->text,
                        area->w - col, fg, bg, rgb);
}

void ctui_wm_winlist_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_WINLIST *winlist = self->widget_data;
  winlist->top = 0;
  winlist->rows = 0;
  winlist->hit_count = 0;
  winlist->bar_col = -1;
  winlist->x = self->x;
  winlist->y = self->y;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  if (winlist->row_mode) {
    ctui_drawn_under_begin(&winlist->under);
    render_row(self, comp, winlist);
    ctui_drawn_under_end(&winlist->under);

    return;
  }

  if (winlist->title && *winlist->title) {
    char head[256];
    snprintf(head, sizeof head, "%s  %d", winlist->title, winlist->count);
    ctui_widget_puts(self, comp, 0, 0, head, winlist->title_fg, winlist->bg);
    winlist->top = 1;
  }

  winlist->rows = self->h - winlist->top;
  /* in a look the list is a list box: sunken, the groove inside, the
   * lines within its edges */
  ctui_drawn_under_begin(&winlist->under);
  LIST_AREA area = {0, self->w, 0};
  CTUI_LOOK_CONTROL box = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_FIELD,
                           .sides = 0xf,
                           .span = self->w,
                           .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                    CTUI_LOOK_BOX_FLUSH |
                                    CTUI_LOOK_BOX_FLUSH_X};

  if (winlist->buttons && ctui_drawn_on()) {
    area.bar = 1;
    if (winlist->list_box && self->w > 4 && winlist->rows > 0 &&
        ctui_drawn_under_z(&winlist->under, self, winlist->top, 0, &box,
                           self->w, winlist->rows, CTUI_DRAWN_UNDER_Z - 1)) {
      area = (LIST_AREA){1, self->w - 2, 1};
    }
  }

  for (int i = 0; winlist->follow && winlist->active && i < winlist->count;
       i++) {
    if (strcmp(winlist->items[i].id, winlist->active) == 0) {
      winlist->first = i < winlist->first ? i
                       : i >= winlist->first + winlist->rows
                           ? i - winlist->rows + 1
                           : winlist->first;
    }
  }

  /* captions line up: an icon column once any window has an icon */
  int icon_w = 0;
  for (int i = 0; winlist->icons && i < winlist->count; i++) {
    if (ctui_icon_id(winlist->items[i].icon)) {
      icon_w = CTUI_ICON_COLS + 1;
    }
  }

  /* more lines than fit: a scrollbar in the list's last column */
  winlist->bar_col = -1;
  if (lines(winlist) > winlist->rows && area.w > 8) {
    winlist->bar_col = area.x0 + --area.w;
  }

  if (icon_w >= area.w) {
    icon_w = 0;
  }

  for (int r = 0; r < winlist->rows && winlist->first + r < lines(winlist);
       r++) {
    if (winlist->first + r >= winlist->count) {
      render_kitty(self, comp, winlist, &area, winlist->top + r,
                   &winlist->kitty[winlist->first + r - winlist->count]);
      continue;
    }

    const CTUI_WM_WINLIST_ITEM *item = &winlist->items[winlist->first + r];
    int active = winlist->active && strcmp(item->id, winlist->active) == 0;
    unsigned char fg;
    unsigned char bg;
    colors(winlist, item, &fg, &bg);

    unsigned int id = icon_w ? ctui_icon_id(item->icon) : 0;
    /* "icon": the icon alone, the class where there's none */
    const char *text = winlist->icon_only && id ? ""
                       : winlist->use_class || winlist->icon_only
                           ? item->cls
                           : item->caption;
    int limit = area.w - icon_w;

    if (winlist->max_width > 0 && winlist->max_width < limit) {
      limit = winlist->max_width;
    }

    int row = winlist->top + r;
    /* the highlight spans the whole row */
    const unsigned char *rgb =
        active ? highlight(self, comp, winlist, &area, row, fg, &bg) : NULL;

    if (icon_w) {
      ctui_widget_puts(self, comp, row, area.x0, "   ", fg, bg);
      ctui_icon_put(self, comp, row, area.x0, id, bg);
    }

    ctui_wm_look_puts_cut(self, comp, row, area.x0 + icon_w, text, limit, fg,
                          bg, rgb);
  }

  if (winlist->bar_col >= 0) {
    ctui_wm_look_scrollbar(self, comp, winlist->top, winlist->bar_col,
                           winlist->rows, lines(winlist), winlist->first,
                           winlist->fg, winlist->dim_fg, winlist->bg);
  }

  ctui_drawn_under_end(&winlist->under);
}

static void command(const char *action, const char *id, char *out, size_t cap) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf,
                  "{\"cmd\":\"window\",\"action\":\"%s\",\"id\":", action);
  ctui_json_quote(&buf, id);
  ctui_buf_add(&buf, "}", 1);
  ctui_buf_move(&buf, out, cap);
}

int ctui_wm_winlist_click(const CTUI_WM_WINLIST *winlist, int row, int col,
                          int button, char *out, size_t cap) {
  static const char *const actions[] = {"toggle", "close"};
  if (button < 0 || button > 2) {
    return 0;
  }

  int i = -1;
  if (winlist->row_mode) {
    for (int h = 0; h < winlist->hit_count; h++) {
      if (col >= winlist->hits[h].col0 && col < winlist->hits[h].col1) {
        i = winlist->hits[h].item;
      }
    }
  }

  else if (row >= winlist->top && row - winlist->top < winlist->rows) {
    i = winlist->first + row - winlist->top;
  }

  if (i >= winlist->count && i < lines(winlist)) {
    /* the terminal's part: a left click goes there, on a tab to it */
    if (button != 0) {
      return 0;
    }

    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf,
                    "{\"cmd\":\"window\",\"action\":\"activate\","
                    "\"id\":\"terminal\",\"tab\":%d,\"window\":%d,"
                    "\"group\":%d}",
                    winlist->kitty[i - winlist->count].tab,
                    winlist->kitty[i - winlist->count].window,
                    winlist->kitty[i - winlist->count].group);
    return ctui_buf_move(&buf, out, cap);
  }

  if (i < 0 || i >= winlist->count) {
    return 0;
  }

  if (button == 2) {
    /* the app menu, opened where the click was */
    int col0 = col;
    for (int h = 0; winlist->row_mode && h < winlist->hit_count; h++) {
      if (winlist->hits[h].item == i) {
        col0 = winlist->hits[h].col0;
      }
    }

    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf,
                    "{\"cmd\":\"window\",\"action\":\"menu\","
                    "\"launcher\":%s,\"id\":",
                    winlist->items[i].launcher ? "true" : "false");
    ctui_json_quote(&buf, winlist->items[i].id);

    if (winlist->zone) {
      ctui_buf_add(&buf, ",\"zone\":", 8);
      ctui_json_quote(&buf, winlist->zone);
      ctui_buf_printf(&buf,
                      ",\"col\":%d,\"row\":%d,\"cols\":%d,\"rows\":%d,"
                      "\"xpixel\":%d,\"ypixel\":%d",
                      winlist->x + col0, winlist->y + row, winlist->cols,
                      winlist->lines, winlist->xpixel, winlist->ypixel);
    }

    ctui_buf_add(&buf, "}", 1);
    return ctui_buf_move(&buf, out, cap);
  }

  if (winlist->items[i].launcher) {
    if (button != 0) {
      return 0;
    }

    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf, "{\"cmd\":\"launcher\",\"action\":\"run\","
                          "\"kind\":\"app\",\"mode\":\"\",\"arg\":");
    ctui_json_quote(&buf, winlist->items[i].id);
    ctui_buf_add(&buf, "}", 1);

    return ctui_buf_move(&buf, out, cap);
  }

  command(actions[button], winlist->items[i].id, out, cap);
  return 1;
}

int ctui_wm_winlist_cycle(const CTUI_WM_WINLIST *winlist, int delta, char *out,
                          size_t cap) {
  /* windows only: the pinned launcher entries don't take part */
  int idx[winlist->count ? winlist->count : 1];
  int total = 0;
  int at = -1;

  for (int i = 0; i < winlist->count; i++) {
    if (winlist->items[i].launcher) {
      continue;
    }

    if (winlist->active && strcmp(winlist->items[i].id, winlist->active) == 0) {
      at = total;
    }

    idx[total++] = i;
  }

  if (!total) {
    return 0;
  }

  int slot = at < 0 ? (delta > 0 ? 0 : total - 1)
                    : ((at + delta) % total + total) % total;
  command("activate", winlist->items[idx[slot]].id, out, cap);
  return 1;
}

int ctui_wm_winlist_scroll(CTUI_WM_WINLIST *winlist, int delta) {
  int first = winlist->first + delta;
  /* no scrolling past the point where the last line is at the bottom */
  int max = lines(winlist) - winlist->rows;

  if (first > max) {
    first = max;
  }

  if (first < 0) {
    first = 0;
  }

  if (first == winlist->first) {
    return 0;
  }

  winlist->first = first;
  return 1;
}

/* the click test as hover.h asks it (a left click's) */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_winlist_click(data, row, col, 0, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_WINLIST *winlist = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (winlist->bar_col >= 0 &&
      (ctui_scrollbar_held(mouse) ||
       ctui_widget_contains(self, mouse->row, mouse->col))) {
    int to = ctui_scrollbar_mouse(
        &winlist->bar, self, winlist->top, winlist->bar_col, winlist->rows,
        lines(winlist), winlist->rows, winlist->first, mouse);
    if (to >= 0) {
      winlist->first =
          to; /* as the wheel's: follow still keeps the active one */
      return 1;
    }
  }

  if (ctui_wm_hover_motion(mouse)) {
    /* the hand, a button lit */
    return ctui_wm_hover_click(&winlist->hover, self, mouse, winlist, click_of);
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    int delta = mouse->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1;
    if (!winlist->row_mode) {
      return ctui_wm_winlist_scroll(winlist, delta);
    }

    if (ctui_wm_winlist_cycle(winlist, delta, cmd, sizeof cmd)) {
      ctui_wm_hubconn_send(&winlist->conn, cmd);
    }

    return 0;
  }

  if (mouse->action != CTUI_MOUSE_PRESS) {
    return 0;
  }

  struct winsize size;
  if (ctui_wm_winsize(&size) == 0) {
    winlist->cols = size.ws_col;
    winlist->lines = size.ws_row;
    winlist->xpixel = size.ws_xpixel;
    winlist->ypixel = size.ws_ypixel;
  }

  if (ctui_wm_winlist_click(winlist, mouse->row - self->y, mouse->col - self->x,
                            mouse->button, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&winlist->conn, cmd);
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_WINLIST *winlist = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_winlist_clear(winlist);
    return 1;
  }

  return ctui_wm_winlist_load(winlist, msg);
}

void ctui_wm_winlist_setup(CTUI_WIDGET *self) {
  CTUI_WM_WINLIST *winlist = self->widget_data;
  winlist->conn = (CTUI_WM_HUBCONN){
      .role = "windows", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&winlist->conn);
}
