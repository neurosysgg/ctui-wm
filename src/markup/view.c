#include "markup/view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_markup_view_set(CTUI_WM_MARKUP_VIEW *view, CMARKUP_MARKUP *doc) {
  cmarkup_lines_free(&view->lines);
  cmarkup_free(view->doc);
  view->doc = doc;
  view->top = 0;
  view->sel = -1;
  view->goto_anchor[0] = '\0';
  view->goto_top = 0;
  view->goto_node = 0;
  view->mark_from = view->mark_to = 0;
  view->width = 0; /* laid out on the next render */
  view->keep_span = 0;
  ctui_wm_markup_view_revisit(view);
}

void ctui_wm_markup_view_relayout(CTUI_WM_MARKUP_VIEW *view) {
  if (view->width && view->top >= 0 && view->top < view->lines.nlines &&
      view->lines.line_span && !view->keep_span) {
    view->keep_span = view->lines.line_span[view->top] + 1;
  }

  view->width = 0;
}

void ctui_wm_markup_view_revisit(CTUI_WM_MARKUP_VIEW *view) {
  free(view->vis);
  view->vis = NULL;
  view->nvis = 0;
  free(view->tabs);
  view->tabs = NULL;
  view->ntabs = -1;
  view->tabs_up = 0;
}

/* each link's tabindex (view->tabs), NULL when none says one */
static const int *tabs(CTUI_WM_MARKUP_VIEW *view) {
  if (view->ntabs == view->lines.nlinks) {
    return view->tabs;
  }

  free(view->tabs);
  view->tabs = NULL;
  view->ntabs = view->lines.nlinks;
  view->tabs_up = 0;
  const CMARKUP_DOM *dom = cmarkup_dom(view->doc);
  int any = 0;

  for (int elem = 0;
       dom && !any && (elem = cmarkup_dom_next(dom, elem, 0, 0)) >= 0;) {
    any = dom->nodes[elem].type == CMARKUP_DOM_ELEM &&
          cmarkup_dom_attr(dom, elem, "tabindex") != NULL;
  }

  if (!any || view->lines.nlinks == 0 ||
      !(view->tabs = calloc((size_t)view->lines.nlinks, sizeof *view->tabs))) {
    return NULL;
  }

  for (int i = 0; i < view->lines.nlinks; i++) {
    int elem = cmarkup_link_node(view->doc, &view->lines, i);
    const char *text =
        elem > 0 ? cmarkup_dom_attr(dom, elem, "tabindex") : NULL;
    char *end;
    long number = text ? strtol(text, &end, 10) : 0;

    number = text && end != text ? number : 0;
    view->tabs[i] = number < 0 ? -1 : number > 32767 ? 32767 : (int)number;
    view->tabs_up |= view->tabs[i] > 0;
  }

  return view->tabs;
}

/* link was followed before (asked once, kept) */
static int visited(CTUI_WM_MARKUP_VIEW *view, int link) {
  if (!view->visited || link < 0 || link >= view->lines.nlinks) {
    return 0;
  }

  if (view->nvis != view->lines.nlinks) {
    unsigned char *buf = calloc((size_t)view->lines.nlinks, 1);
    if (!buf) {
      return 0;
    }

    free(view->vis);
    view->vis = buf;
    view->nvis = view->lines.nlinks;
  }

  if (!view->vis[link]) {
    view->vis[link] =
        view->visited(view->visited_ctx, view->lines.links[link]) ? 2 : 1;
  }

  return view->vis[link] == 2;
}

void ctui_wm_markup_view_free(CTUI_WM_MARKUP_VIEW *view) {
  ctui_wm_markup_view_revisit(view);
  view->ntabs = 0;
  free(view->ctls);
  view->ctls = NULL;
  view->nctls = view->ctls_cap = 0;
  cmarkup_lines_free(&view->lines);
  cmarkup_free(view->doc);
  view->doc = NULL;
}

static int scroll_to(CTUI_WM_MARKUP_VIEW *view, int top) {
  int max = view->lines.nlines - view->page;
  top = top > max ? max : top;
  top = top < 0 ? 0 : top;
  int moved = top != view->top;

  view->top = top;
  return moved;
}

int ctui_wm_markup_view_anchor(CTUI_WM_MARKUP_VIEW *view, const char *id) {
  if (view->width == 0) {
    snprintf(view->goto_anchor, sizeof view->goto_anchor, "%s", id);
    view->goto_top = 0;
    return 1;
  }

  int line = cmarkup_anchor_line(&view->lines, id);
  if (line < 0) {
    return 0;
  }

  scroll_to(view, line);
  return 1;
}

int ctui_wm_markup_view_focus(CTUI_WM_MARKUP_VIEW *view, int node) {
  if (view->width == 0) {
    view->goto_node = node + 1;
    return 1;
  }

  for (int link = 0; link < view->lines.nlinks; link++) {
    int line = view->lines.link_line[link];
    if (line >= 0 && cmarkup_link_node(view->doc, &view->lines, link) == node) {
      view->sel = link;
      if (view->page > 0 &&
          (line < view->top || line >= view->top + view->page)) {
        scroll_to(view, line - 1);
      }

      return 1;
    }
  }

  return 0;
}

void ctui_wm_markup_view_place(CTUI_WM_MARKUP_VIEW *view, int top, int sel) {
  view->sel = sel >= -1 ? sel : -1;
  if (view->width == 0) {
    view->goto_top = top >= 0 ? top + 1 : 1;
    view->goto_anchor[0] = '\0';
    /* read before the layout (a framed page's draw keeps it): already so */
    view->top = top >= 0 ? top : 0;
  }

  else {
    scroll_to(view, top);
  }
}

int ctui_wm_markup_view_node(CTUI_WM_MARKUP_VIEW *view, int node) {
  int from;
  int to;

  if (!cmarkup_node_spans(view->doc, node, &from, &to)) {
    view->mark_from = view->mark_to = 0;
    return 0;
  }

  view->mark_from = from;
  view->mark_to = to;
  int first;
  int last;

  if (view->width &&
      cmarkup_node_lines(view->doc, &view->lines, node, &first, &last)) {
    if (first < view->top || last >= view->top + view->page) {
      /* all of it if it fits, else its start; a line of what's before */
      int fits = last - first + 1 <= view->page - 1;
      scroll_to(view, fits && last >= view->top + view->page
                          ? last - view->page + 2
                          : first - 1);
    }
  }

  return 1;
}

/* the next link (dir 1) or previous one (-1) from the selected one, by
 * where it shows; the first from the top of the view if none is */
/* link a before link b in Tab's order: positive tabindex first (lowest
 * first), then the rest; each by where it shows */
static int tab_before(const CTUI_WM_MARKUP_VIEW *view, int a, int b) {
  int tab = view->tabs[a];
  int tab_elem = view->tabs[b];

  if ((tab > 0) != (tab_elem > 0)) {
    return tab > 0;
  }

  if (tab > 0 && tab != tab_elem) {
    return tab < tab_elem;
  }

  int len_a = view->lines.link_line[a];
  int len_b = view->lines.link_line[b];
  return len_a != len_b ? len_a < len_b : a < b;
}

/* Tab with positive tabindexes on the page: the next / previous in
 * tab_before()'s order, from the selected one (none or a skipped one:
 * the first / last) */
static int select_ordered(CTUI_WM_MARKUP_VIEW *view, int dir) {
  int best = -1;
  int cur = view->sel >= 0 && view->tabs[view->sel] >= 0 ? view->sel : -1;

  for (int i = 0; i < view->lines.nlinks; i++) {
    if (i == cur || view->tabs[i] < 0 || view->lines.link_line[i] < 0) {
      continue;
    }

    int ok = cur < 0 ||
             (dir > 0 ? tab_before(view, cur, i) : tab_before(view, i, cur));
    if (ok && (best < 0 || (dir > 0 ? tab_before(view, i, best)
                                    : tab_before(view, best, i)))) {
      best = i;
    }
  }

  return best;
}

int ctui_wm_markup_view_select(CTUI_WM_MARKUP_VIEW *view, int dir) {
  const CMARKUP_LINES *lines = &view->lines;
  const int *title_at = tabs(view);

  if (title_at && view->tabs_up) {
    int best = select_ordered(view, dir);
    if (best < 0) {
      return 0;
    }

    view->sel = best;
    int line = lines->link_line[best];

    if (line < view->top || line >= view->top + view->page) {
      scroll_to(view, line - view->page / 3);
    }

    return 1;
  }

  int best = -1;
  int from = view->sel >= 0
                 ? lines->link_line[view->sel]
                 : (dir > 0 ? view->top - 1 : view->top + view->page);

  for (int i = 0; i < lines->nlinks; i++) {
    int line = lines->link_line[i];
    if (line < 0 || i == view->sel || (title_at && title_at[i] < 0)) {
      continue;
    }

    /* same line: by index, in the direction */
    int after =
        line > from || (line == from && view->sel >= 0 && i > view->sel);
    int before =
        line < from || (line == from && view->sel >= 0 && i < view->sel);

    if ((dir > 0 && after &&
         (best < 0 || line < lines->link_line[best] ||
          (line == lines->link_line[best] && i < best))) ||
        (dir < 0 && before &&
         (best < 0 || line > lines->link_line[best] ||
          (line == lines->link_line[best] && i > best)))) {
      best = i;
    }
  }

  if (best < 0) {
    return 0;
  }

  view->sel = best;
  int line = lines->link_line[best];

  if (line < view->top || line >= view->top + view->page) {
    scroll_to(view, line - view->page / 3);
  }

  return 1;
}

int ctui_wm_markup_view_key(CTUI_WM_MARKUP_VIEW *view,
                            const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int page = view->page > 1 ? view->page - 1 : 1;
  switch (keypress->type) {
  case CTUI_KEY_UP:
    return scroll_to(view, view->top - 1);
  case CTUI_KEY_DOWN:
    return scroll_to(view, view->top + 1);
  case CTUI_KEY_PGUP:
    return scroll_to(view, view->top - page);
  case CTUI_KEY_PGDN:
    return scroll_to(view, view->top + page);
  case CTUI_KEY_CHAR:
    return keypress->ch == ' ' && !keypress->mods
               ? scroll_to(view, view->top + page)
               : 0;
  case CTUI_KEY_HOME:
    return scroll_to(view, 0);
  case CTUI_KEY_END:
    return scroll_to(view, view->lines.nlines);
  case CTUI_KEY_TAB:
    return ctui_wm_markup_view_select(view,
                                      keypress->mods & CTUI_MOD_SHIFT ? -1 : 1);
  case CTUI_KEY_BACKTAB:
    return ctui_wm_markup_view_select(view, -1);
  default:
    return 0;
  }
}

static int width_n(const char *text, size_t len) {
  int w = 0;
  size_t i = 0;

  while (i < len) {
    int cell_w;
    size_t cluster_len = ctui_utf8_cluster(text + i, len - i, NULL, &cell_w);

    if (cluster_len == 0) {
      break;
    }

    w += cell_w;
    i += cluster_len;
  }

  return w;
}

int ctui_wm_markup_view_mouse(CTUI_WM_MARKUP_VIEW *view,
                              const CTUI_WIDGET *self,
                              const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (view->bar_shown) {
    int to =
        ctui_scrollbar_mouse(&view->bar, self, 0, self->w - 1, view->page,
                             view->lines.nlines, view->page, view->top, mouse);
    if (to >= 0) {
      return scroll_to(view, to);
    }
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  if (mouse->action == CTUI_MOUSE_SCROLL_UP) {
    return scroll_to(view, view->top - 3);
  }

  if (mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    return scroll_to(view, view->top + 3);
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 0;
  }

  int link = ctui_wm_markup_view_link_at(view, self, mouse->row, mouse->col);
  if (link < 0) {
    return 0;
  }

  view->sel = link;
  return 2;
}

int ctui_wm_markup_view_link_at(const CTUI_WM_MARKUP_VIEW *view,
                                const CTUI_WIDGET *self, int row, int col) {
  if (!ctui_widget_contains(self, row, col)) {
    return -1;
  }

  int line_at = view->top + row - self->y;
  if (line_at < 0 || line_at >= view->lines.nlines) {
    return -1;
  }

  const CMARKUP_LINE *line = &view->lines.lines[line_at];
  int at = 0;
  int want = col - self->x;

  for (uint32_t r = line->run; r < line->run + line->nrun; r++) {
    const CMARKUP_RUN *x = &view->lines.runs[r];
    int w = width_n(view->lines.text + x->off, x->len);

    if (want >= at && want < at + w && x->link >= 0) {
      return x->link;
    }

    at += w;
  }

  return -1;
}

const char *ctui_wm_markup_view_link_url(const CTUI_WM_MARKUP_VIEW *view,
                                         int link) {
  return link >= 0 && link < view->lines.nlinks ? view->lines.links[link]
                                                : NULL;
}

int ctui_wm_markup_view_link_cell(const CTUI_WM_MARKUP_VIEW *view, int link,
                                  int *row, int *col) {
  if (link < 0 || link >= view->lines.nlinks) {
    return -1;
  }

  int line = view->lines.link_line[link];
  if (line < view->top || line >= view->top + view->page ||
      line >= view->lines.nlines) {
    return -1;
  }

  const CMARKUP_LINE *line_at = &view->lines.lines[line];
  int cell_at = 0;

  for (uint32_t i = line_at->run; i < line_at->run + line_at->nrun; i++) {
    const CMARKUP_RUN *x = &view->lines.runs[i];
    if (x->link == link) {
      *row = line - view->top;
      *col = cell_at;
      return 0;
    }

    cell_at += width_n(view->lines.text + x->off, x->len);
  }

  return -1;
}

int ctui_wm_markup_view_link_box(const CTUI_WM_MARKUP_VIEW *view, int link,
                                 int *row, int *col, int *cols) {
  if (link < 0 || link >= view->lines.nlinks) {
    return -1;
  }

  int line = view->lines.link_line[link];
  if (line < view->top || line >= view->top + view->page ||
      line >= view->lines.nlines) {
    return -1;
  }

  const CMARKUP_LINE *line_at = &view->lines.lines[line];
  int cell_at = 0;
  int from = -1;
  int to = -1;

  for (uint32_t i = line_at->run; i < line_at->run + line_at->nrun; i++) {
    const CMARKUP_RUN *x = &view->lines.runs[i];
    int w = width_n(view->lines.text + x->off, x->len);

    if (x->link == link && !(x->ctl & CMARKUP_CTL_EDGE)) {
      from = from < 0 ? cell_at : from;
      to = cell_at + w;
    }

    else if (from >= 0 && x->link != link) {
      break;
    }

    cell_at += w;
  }

  if (from < 0) {
    return -1;
  }

  *row = line - view->top;
  *col = from;
  *cols = to - from;

  return 0;
}

const char *ctui_wm_markup_view_link_target(const CTUI_WM_MARKUP_VIEW *view,
                                            int link) {
  return link >= 0 && link < view->lines.nlinks && view->lines.link_targets
             ? view->lines.link_targets[link]
             : NULL;
}

const char *ctui_wm_markup_view_link_title(const CTUI_WM_MARKUP_VIEW *view,
                                           int link) {
  return link >= 0 && link < view->lines.nlinks && view->lines.link_titles
             ? view->lines.link_titles[link]
             : NULL;
}

const char *ctui_wm_markup_view_link(const CTUI_WM_MARKUP_VIEW *view) {
  return view->sel >= 0 && view->sel < view->lines.nlinks
             ? view->lines.links[view->sel]
             : NULL;
}

CTUI_CELL ctui_wm_markup_view_cell(const CTUI_WM_MARKUP_VIEW *view, int role) {
  if (view->roles) {
    return view->roles[role];
  }

  const CTUI_STYLE *style = ctui_style_of(view->style);
  CTUI_CELL cell = {.fg = style->fg, .bg = style->bg};

  switch (role) {
  case CMARKUP_HEADING:
  case CMARKUP_HEADING3:
    cell.fg = style->title_fg;
    break;
  case CMARKUP_CODE:
    /* a grey panel: 256 colours, what every terminal ctui runs in has */
    cell = (CTUI_CELL){.fg = 252, .bg = 236, .color_mode = CTUI_COLOR_MODE_256};
    break;
  case CMARKUP_LINK:
    cell.fg = CTUI_COLOR_BLUE;
    cell.attr = CTUI_ATTR_UNDERLINE;
    break;
  case CMARKUP_VISITED:
    cell.fg = CTUI_COLOR_MAGENTA;
    cell.attr = CTUI_ATTR_UNDERLINE;
    break;
  case CMARKUP_MARK:
  case CMARKUP_DIM:
    cell.fg = style->dim_fg;
    break;
  case CMARKUP_NOTE:
    cell.fg = CTUI_COLOR_BLUE;
    break;
  case CMARKUP_TIP:
    cell.fg = CTUI_COLOR_GREEN;
    break;
  case CMARKUP_IMPORTANT:
    cell.fg = CTUI_COLOR_MAGENTA;
    break;
  case CMARKUP_WARNING:
    cell.fg = CTUI_COLOR_YELLOW;
    break;
  case CMARKUP_CAUTION:
    cell.fg = CTUI_COLOR_RED;
    break;
  case CMARKUP_QUOTE1:
    cell.fg = CTUI_COLOR_CYAN;
    break;
  case CMARKUP_QUOTE2:
    cell.fg = CTUI_COLOR_GREEN;
    break;
  case CMARKUP_QUOTE3:
  case CMARKUP_MAGENTA:
    cell.fg = CTUI_COLOR_MAGENTA;
    break;
  case CMARKUP_RED:
    cell.fg = CTUI_COLOR_RED;
    break;
  case CMARKUP_YELLOW:
    cell.fg = CTUI_COLOR_YELLOW;
    break;
  case CMARKUP_GREEN:
    cell.fg = CTUI_COLOR_GREEN;
    break;
  case CMARKUP_CYAN:
    cell.fg = CTUI_COLOR_CYAN;
    break;
  case CMARKUP_BLUE:
    cell.fg = CTUI_COLOR_BLUE;
    break;
  case CMARKUP_SEL:
    cell.fg = style->sel_fg;
    cell.bg = style->sel_bg;
    break;
  default:
    break;
  }

  return cell;
}

/* `cell`'s foreground from h (a hue's cell), its background kept: as far as
 * the two colour modes mix (a 256-colour code panel takes a basic ink as
 * its index, a basic one a truecolor ink as RGB_FG) */
static void hue_fg(CTUI_CELL *cell, CTUI_CELL h) {
  if (h.color_mode == CTUI_COLOR_MODE_RGB) {
    if (cell->color_mode == CTUI_COLOR_MODE_256) {
      return;
    }

    if (cell->color_mode == CTUI_COLOR_MODE_BASIC) {
      cell->color_mode = CTUI_COLOR_MODE_RGB_FG;
    }

    cell->fg_r = h.fg_r;
    cell->fg_g = h.fg_g;
    cell->fg_b = h.fg_b;
  }

  else if (h.color_mode == CTUI_COLOR_MODE_BASIC && h.fg) {
    if (cell->color_mode == CTUI_COLOR_MODE_BASIC) {
      cell->fg = h.fg;
    }

    else if (cell->color_mode == CTUI_COLOR_MODE_256) {
      cell->fg = (unsigned char)(h.fg - 1); /* CTUI_COLOR_RED = ANSI 1 + 1 */
    }
  }
}

/* text[0..len) from col on, cut at column w; returns the new col */
static int draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                int w, const char *text, size_t len, const CTUI_CELL *cell) {
  if (col + width_n(text, len) <= w) {
    return col + ctui_widget_puts_cell(self, comp, row, col, text, len, cell);
  }

  size_t i = 0;
  while (i < len) {
    int cell_w;
    size_t cluster_len = ctui_utf8_cluster(text + i, len - i, NULL, &cell_w);

    if (cluster_len == 0 || col + cell_w > w) {
      break;
    }

    col += ctui_widget_puts_cell(self, comp, row, col, text + i, cluster_len,
                                 cell);
    i += cluster_len;
  }

  return w;
}

/* x is the selected link's, or in the marked element */
static int selected(const CTUI_WM_MARKUP_VIEW *view, const CMARKUP_RUN *x) {
  return (x->link >= 0 && x->link == view->sel) ||
         (x->span >= view->mark_from && x->span < view->mark_to);
}

/* `cell`'s background rgb (CTUI_LOOK_CTL_TINT-style: 0x1000000 | 0xRRGGBB, 0
 * leaves it): only over an RGB cell's */
static void paint_bg(CTUI_CELL *cell, uint32_t rgb) {
  if (!(rgb & 0x1000000u) || (cell->color_mode != CTUI_COLOR_MODE_RGB &&
                              cell->color_mode != CTUI_COLOR_MODE_RGB_FG)) {
    return;
  }

  cell->color_mode = CTUI_COLOR_MODE_RGB;
  cell->bg_r = (unsigned char)(rgb >> 16);
  cell->bg_g = (unsigned char)(rgb >> 8);
  cell->bg_b = (unsigned char)rgb;
}

/* x's role: a link's VISITED when it was followed */
static int link_role(CTUI_WM_MARKUP_VIEW *view, const CMARKUP_RUN *x) {
  return x->role == CMARKUP_LINK && visited(view, x->link) ? CMARKUP_VISITED
                                                           : x->role;
}

/* x is the selected link's and gets a focus rectangle (controls drawn,
 * not in a marked element) instead of the SEL colours */
static int focused(const CTUI_WM_MARKUP_VIEW *view, const CMARKUP_RUN *x) {
  return view->controls && x->link >= 0 && x->link == view->sel &&
         !(x->span >= view->mark_from && x->span < view->mark_to);
}

/* a cell's foreground as 0x1000000 | 0xRRGGBB, 0 when not RGB */
static uint32_t cell_fg(const CTUI_CELL *cell) {
  return cell->color_mode == CTUI_COLOR_MODE_RGB ||
                 cell->color_mode == CTUI_COLOR_MODE_RGB_FG
             ? 0x1000000u | (uint32_t)cell->fg_r << 16 |
                   (uint32_t)cell->fg_g << 8 | cell->fg_b
             : 0;
}

/* a new entry at the end of ctls, NULL without memory */
static CTUI_WM_MARKUP_VIEW_CTL *ctl_new(CTUI_WM_MARKUP_VIEW *view) {
  if (view->ctls && view->nctls < view->ctls_cap) {
    return &view->ctls[view->nctls++];
  }

  int cap = view->ctls_cap ? view->ctls_cap * 2 : 16;
  CTUI_WM_MARKUP_VIEW_CTL *ctl = realloc(view->ctls, (size_t)cap * sizeof *ctl);

  if (ctl == NULL) {
    return NULL;
  }

  view->ctls = ctl;
  view->ctls_cap = cap;
  return &view->ctls[view->nctls++];
}

/* the selected link's text from col to end on row: a FOCUS in ctls, the
 * one before it grown when it ends there */
static void focus_at(CTUI_WM_MARKUP_VIEW *view, int row, int col, int end,
                     uint32_t ink, uint32_t ground) {
  if (end <= col) {
    return;
  }

  CTUI_WM_MARKUP_VIEW_CTL *last =
      view->nctls ? &view->ctls[view->nctls - 1] : NULL;
  if (last && last->ctl == CMARKUP_CTL_FOCUS && last->row == row &&
      last->col + last->cols == col) {
    last->cols = end - last->col;
    return;
  }

  CTUI_WM_MARKUP_VIEW_CTL *view_ctl = ctl_new(view);
  if (view_ctl) {
    *view_ctl = (CTUI_WM_MARKUP_VIEW_CTL){
        row, col, end - col, CMARKUP_CTL_FOCUS, ink, ground};
  }
}

/* x's attributes onto cell: the markup's own (blink) left out; an
 * underline's style (CSS's text-decoration-style) and its own colour (its
 * hue's role's, text-decoration-color) */
static void run_attr(CTUI_WM_MARKUP_VIEW *view, const CMARKUP_RUN *x,
                     CTUI_CELL *cell) {
  cell->attr |= (unsigned char)(x->attr & 0xffu & ~CMARKUP_ATTR_BLINK);
  if (!(cell->attr & CTUI_ATTR_UNDERLINE)) {
    return;
  }

  cell->attr = (unsigned char)((cell->attr & ~CTUI_ATTR_UL_MASK) |
                               CTUI_ATTR_UL(CMARKUP_CSS_UL_STYLE(x->attr)));
  unsigned hue = CMARKUP_CSS_UL_HUE(x->attr);

  if (!hue) {
    return;
  }

  CTUI_CELL h = ctui_wm_markup_view_cell(view, cmarkup_hue_role((int)hue));
  if (h.color_mode == CTUI_COLOR_MODE_RGB ||
      h.color_mode == CTUI_COLOR_MODE_RGB_FG) {
    cell->ul_mode = CTUI_COLOR_MODE_RGB;
    cell->ul_r = h.fg_r;
    cell->ul_g = h.fg_g;
    cell->ul_b = h.fg_b;
  }

  else if (h.color_mode == CTUI_COLOR_MODE_256) {
    cell->ul_mode = CTUI_COLOR_MODE_256;
    cell->ul_r = h.fg;
  }

  else if (h.fg != CTUI_COLOR_DEFAULT) {
    cell->ul_mode = CTUI_COLOR_MODE_256; /* a basic colour's index */
    cell->ul_r = (unsigned char)(h.fg - 1);
  }
}

/* the cell x is drawn in: its role's, its hue's colour, selected; its
 * background where controls are drawn */
static CTUI_CELL run_cell(CTUI_WM_MARKUP_VIEW *view, const CMARKUP_RUN *x) {
  CTUI_CELL cell = ctui_wm_markup_view_cell(view, link_role(view, x));
  run_attr(view, x, &cell);

  if (x->hue && (x->role == CMARKUP_TEXT || x->role == CMARKUP_CODE)) {
    hue_fg(&cell, ctui_wm_markup_view_cell(view, cmarkup_hue_role(x->hue)));
  }

  if (selected(view, x)) {
    cell = ctui_wm_markup_view_cell(view, CMARKUP_SEL);
    run_attr(view, x, &cell);
  }

  else if (view->controls && x->bg && x->bg < CMARKUP_CSS_PANELS) {
    paint_bg(&cell, view->panels[x->bg]);
  }

  return cell;
}

/* a control's run drawn from col to end on row: its place in ctls, the
 * one before it grown when it's the same control's */
static void ctl_at(CTUI_WM_MARKUP_VIEW *view, const CMARKUP_RUN *x,
                   const CMARKUP_RUN *prev, int row, int col, int end) {
  if (end <= col) {
    return;
  }

  CTUI_WM_MARKUP_VIEW_CTL *last =
      view->nctls ? &view->ctls[view->nctls - 1] : NULL;
  if (last && last->ctl == CMARKUP_CTL_FOCUS && view->nctls > 1) {
    /* a selected control's focus over its label: the control goes on */
    last = &view->ctls[view->nctls - 2];
  }

  if (last && prev && prev->ctl && prev->ctl_id == x->ctl_id &&
      ((prev->ctl ^ x->ctl) & CMARKUP_CTL_KIND) == 0 && last->row == row &&
      last->col + last->cols == col) {
    last->cols = end - last->col;
    return;
  }

  CTUI_WM_MARKUP_VIEW_CTL *view_ctl = ctl_new(view);
  if (view_ctl) {
    *view_ctl = (CTUI_WM_MARKUP_VIEW_CTL){
        row, col, end - col, x->ctl & ~CMARKUP_CTL_EDGE, 0, 0};
  }
}

/* a control's text over the terminal's own background, where an image
 * below the text shows */
static void bare(CTUI_CELL *cell) {
  if (cell->color_mode == CTUI_COLOR_MODE_RGB) {
    cell->color_mode = CTUI_COLOR_MODE_RGB_FG;
  }

  if (cell->color_mode != CTUI_COLOR_MODE_256) {
    cell->bg = CTUI_COLOR_DEFAULT;
  }
}

/* blanks for text[0..len), as wide */
static int blank(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                 int w, const char *text, size_t len, const CTUI_CELL *cell) {
  for (int k = width_n(text, len); k > 0 && col < w; k--) {
    ctui_widget_putc_cell(self, comp, row, col++, ' ', cell);
  }

  return col;
}

/* lays the document out w columns wide, keeping the first line's place
 * roughly */
static int lay_out(CTUI_WM_MARKUP_VIEW *view, int w) {
  double at = view->lines.nlines ? (double)view->top / view->lines.nlines : 0;
  int flags = view->controls ? CMARKUP_LAYOUT_CHIPS | CMARKUP_LAYOUT_FRAMES : 0;

  if (cmarkup_layout_as(view->doc, w, flags, &view->lines) < 0) {
    return -1;
  }

  view->width = w;
  view->laid_controls = view->controls;
  ctui_wm_markup_view_revisit(view);
  view->top = (int)(at * view->lines.nlines);

  if (view->keep_span > 0 && view->lines.line_span) {
    /* the first line showing that span, or what came after it */
    int line = 0;
    while (line + 1 < view->lines.nlines &&
           view->lines.line_span[line] < view->keep_span - 1) {
      line++;
    }

    view->top = line;
  }

  view->keep_span = 0;
  if (view->goto_anchor[0]) {
    int line = cmarkup_anchor_line(&view->lines, view->goto_anchor);
    view->top = line >= 0 ? line : view->top;
  }

  else if (view->goto_top > 0) {
    view->top = view->goto_top - 1;
  }

  view->goto_anchor[0] = '\0';
  view->goto_top = 0;

  if (view->sel >= view->lines.nlinks) {
    view->sel = -1;
  }

  if (view->goto_node > 0) {
    int node = view->goto_node - 1;
    view->goto_node = 0;
    ctui_wm_markup_view_focus(view, node);
  }

  return 0;
}

/* 1 if `cell` is on the page's paper, or a code block's (what a frame under
 * it paints instead) */
static int on_paper(const CTUI_WM_MARKUP_VIEW *view, const CTUI_CELL *cell) {
  for (int k = 0; k < 2; k++) {
    CTUI_CELL paper =
        ctui_wm_markup_view_cell(view, k ? CMARKUP_CODE : CMARKUP_TEXT);
    if (cell->color_mode == CTUI_COLOR_MODE_RGB &&
        paper.color_mode == CTUI_COLOR_MODE_RGB) {
      if (cell->bg_r == paper.bg_r && cell->bg_g == paper.bg_g &&
          cell->bg_b == paper.bg_b) {
        return 1;
      }
    }

    else if (cell->color_mode == paper.color_mode && cell->bg == paper.bg) {
      return 1;
    }
  }

  return 0;
}

/* the cells over the frames shown on the terminal's own background (the
 * frames are drawn below the text), but where something has a colour of
 * its own (a selected link) */
static void bare_frames(CTUI_WM_MARKUP_VIEW *view, CTUI_WIDGET *self,
                        CTUI_COMPOSITOR *comp, int w) {
  for (int i = 0; i < view->lines.nframes; i++) {
    const CMARKUP_FRAME *frame = &view->lines.frames[i];
    if (frame->first >= view->top + self->h) {
      break; /* by their first line */
    }

    int from = frame->first > view->top ? frame->first - view->top : 0;
    int to = frame->last - view->top < self->h - 1 ? frame->last - view->top
                                                   : self->h - 1;

    for (int r = from; r <= to; r++) {
      int y = self->y + r;
      for (int c = frame->col; c < frame->col + frame->cols && c < w; c++) {
        int x = self->x + c;
        if (y < 0 || y >= comp->rows || x < 0 || x >= comp->cols) {
          continue;
        }

        CTUI_CELL *cell = &comp->cells[y * comp->cols + x];
        if (on_paper(view, cell)) {
          bare(cell);
        }
      }
    }
  }

  /* a legend over its box's top edge: its cells hide the edge again */
  CTUI_CELL paper = ctui_wm_markup_view_cell(view, CMARKUP_TEXT);
  uint32_t on = paper.color_mode == CTUI_COLOR_MODE_RGB
                    ? 0x1000000u | (uint32_t)paper.bg_r << 16 |
                          (uint32_t)paper.bg_g << 8 | paper.bg_b
                    : 0;

  for (int i = 0; i < view->lines.nframes; i++) {
    const CMARKUP_FRAME *page_frame = &view->lines.frames[i];
    int y = self->y + page_frame->first - view->top;

    if (page_frame->first >= view->top + self->h) {
      break;
    }

    if (page_frame->gap_cols < 1 || page_frame->first < view->top || y < 0 ||
        y >= comp->rows) {
      continue;
    }

    uint32_t rgb = page_frame->fill && page_frame->fill < CMARKUP_CSS_PANELS &&
                           view->panels[page_frame->fill]
                       ? view->panels[page_frame->fill]
                       : on;
    for (int c = page_frame->col + page_frame->gap;
         c < page_frame->col + page_frame->gap + page_frame->gap_cols && c < w;
         c++) {
      int x = self->x + c;
      if (x >= 0 && x < comp->cols) {
        paint_bg(&comp->cells[y * comp->cols + x], rgb);
      }
    }
  }
}

unsigned ctui_wm_markup_view_picture(const CTUI_WM_MARKUP_VIEW *view,
                                     const CMARKUP_FRAME *frame) {
  return view->picture && frame->style == CMARKUP_FRAME_IMAGE
             ? view->picture(view->picture_ctx, frame->img, frame->cols,
                             frame->last - frame->first + 1)
             : 0;
}

/* the pictures shown: kitty's placeholders over their boxes' cells, each
 * row its row of the image (the alt text under them as laid out where
 * there's none yet) */
static void pictures(CTUI_WM_MARKUP_VIEW *view, CTUI_WIDGET *self,
                     CTUI_COMPOSITOR *comp, int w) {
  for (int i = 0; i < view->lines.nframes; i++) {
    const CMARKUP_FRAME *frame = &view->lines.frames[i];
    if (frame->first >= view->top + self->h) {
      break;
    }

    if (frame->style != CMARKUP_FRAME_IMAGE || frame->last < view->top ||
        frame->col + frame->cols > w) {
      continue;
    }

    unsigned id = ctui_wm_markup_view_picture(view, frame);
    if (!id) {
      continue;
    }

    /* its clear pixels show the cell's background: the paper (bared
     * for frames), a panel */
    CTUI_CELL paper = ctui_wm_markup_view_cell(view, CMARKUP_TEXT);
    for (int line = frame->first > view->top ? frame->first : view->top;
         line <= frame->last && line < view->top + self->h; line++) {
      int y = self->y + line - view->top;
      for (int c = frame->col; c < frame->col + frame->cols; c++) {
        int x = self->x + c;
        if (y < 0 || y >= comp->rows || x < 0 || x >= comp->cols) {
          continue;
        }

        CTUI_CELL under = comp->cells[y * comp->cols + x];
        if (under.color_mode != CTUI_COLOR_MODE_RGB) {
          under = paper;
        }

        CTUI_CELL cell = under;
        cell.fg_r = (unsigned char)(id >> 16);
        cell.fg_g = (unsigned char)(id >> 8);
        cell.fg_b = (unsigned char)id;
        cell.attr = 0;
        cell.kitty_row = (unsigned char)(line - frame->first + 1);

        if (cell.color_mode != CTUI_COLOR_MODE_RGB) {
          cell.color_mode = CTUI_COLOR_MODE_RGB_FG;
          cell.bg = under.bg;
        }

        ctui_widget_putc_cell(self, comp, line - view->top, c,
                              CTUI_GFX_KITTY_PLACEHOLDER, &cell);
      }
    }
  }
}

/* a <blink>'s text off for the second half of each second (Netscape's
 * pace) */
#define BLINK_MS 500
/* a <marquee> moves a column this often (Netscape's 6 px each 85 ms) */
#define MARQUEE_MS 125

/* x blinks and is off now */
static int blinked_off(CTUI_WM_MARKUP_VIEW *view, const CMARKUP_RUN *x) {
  if (!(x->attr & CMARKUP_ATTR_BLINK) || !view->clock_ms) {
    return 0;
  }

  view->moving = 1;
  return view->clock_ms / BLINK_MS % 2 == 1;
}

/* where a marquee's text starts in its window now (columns from its left
 * edge; negative: partly out on the left) */
static int marquee_shift(const CMARKUP_LINE *line, long long clock_ms) {
  long long when = clock_ms / MARQUEE_MS;
  int win = line->mq_w;
  int len = line->mq_len;
  int room = win - len;

  if (line->marquee == CMARKUP_MARQUEE_ALTERNATE && room > 0) {
    /* back and forth inside the window */
    long long pos = when % (2 * room);
    return (int)(pos < room ? pos : 2 * room - pos);
  }

  long long span = (long long)win + len;
  int shift = (int)(when % (span > 0 ? span : 1));
  return line->marquee == CMARKUP_MARQUEE_RIGHT ? shift - len : win - shift;
}

/* a marquee line: its text through its window, shifted by the clock, the
 * rest of the line where it would be had the text the window's width */
static void marquee_line(CTUI_WM_MARKUP_VIEW *view, CTUI_WIDGET *self,
                         CTUI_COMPOSITOR *comp, int row_at,
                         const CMARKUP_LINE *line, int w) {
  view->moving = 1;
  int shift = marquee_shift(line, view->clock_ms);
  int from = line->mq_col;
  int to = line->mq_col + line->mq_len;
  int win_to = from + line->mq_w;
  int col = 0;

  for (uint32_t i = line->run; i < line->run + line->nrun; i++) {
    const CMARKUP_RUN *x = &view->lines.runs[i];
    CTUI_CELL cell = run_cell(view, x);
    int off = blinked_off(view, x);
    const char *text = view->lines.text + x->off;

    for (size_t k = 0; k < x->len;) {
      int cell_w;
      size_t cluster_len =
          ctui_utf8_cluster(text + k, x->len - k, NULL, &cell_w);

      if (cluster_len == 0) {
        break;
      }

      int at = col < from ? col
               : col < to ? from + shift + (col - from)
                          : col - line->mq_len + line->mq_w;
      int lo = col >= from && col < to ? from : 0;
      int hi = col >= from && col < to ? win_to : w;

      if (at >= lo && at + cell_w <= hi && at + cell_w <= w) {
        if (off) {
          blank(self, comp, row_at, at, w, text + k, cluster_len, &cell);
        }

        else {
          ctui_widget_puts_cell(self, comp, row_at, at, text + k, cluster_len,
                                &cell);
        }
      }

      col += cell_w;
      k += cluster_len;
    }
  }
}

void ctui_wm_markup_view_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_markup_view_draw(self->widget_data, self, comp);
}

int ctui_wm_markup_view_ready(CTUI_WM_MARKUP_VIEW *view,
                              const CTUI_WIDGET *self) {
  if (view->doc == NULL || self->w < 1) {
    return -1;
  }

  const CTUI_STYLE *style = ctui_style_of(view->style);
  /* a scrollbar takes the last column: laid out a column narrower when
   * the whole width holds more than the pane shows */
  int can = self->w > 1 && self->h > 0 && style->control && !view->nobar;

  if (view->laid_controls != view->controls) {
    view->width = 0; /* chips or box drawing: laid out again */
  }

  if (view->width != self->w && (!can || view->width != self->w - 1) &&
      lay_out(view, self->w) < 0) {
    return -1;
  }

  if (can && view->width == self->w && view->lines.nlines > self->h &&
      lay_out(view, self->w - 1) < 0) {
    return -1;
  }

  if (view->width == self->w - 1 && (!can || view->lines.nlines <= self->h) &&
      lay_out(view, self->w) < 0) {
    return -1;
  }

  return 0;
}

void ctui_wm_markup_view_draw(CTUI_WM_MARKUP_VIEW *view, CTUI_WIDGET *self,
                              CTUI_COMPOSITOR *comp) {
  if (ctui_wm_markup_view_ready(view, self) != 0) {
    return;
  }

  const CTUI_STYLE *style = ctui_style_of(view->style);
  int w = view->width;

  view->bar_shown = w < self->w;
  view->page = self->h;
  scroll_to(view, view->top);

  if (view->roles) {
    CTUI_CELL paper = view->roles[CMARKUP_TEXT];
    paper.attr = 0;

    for (int r = 0; r < self->h; r++) {
      for (int c = 0; c < w; c++) {
        ctui_widget_putc_cell(self, comp, r, c, ' ', &paper);
      }
    }
  }

  view->nctls = 0;
  view->moving = 0;

  for (int r = 0; r < self->h && view->top + r < view->lines.nlines; r++) {
    const CMARKUP_LINE *line = &view->lines.lines[view->top + r];
    int col = 0;

    if (line->marquee && view->clock_ms) {
      marquee_line(view, self, comp, r, line, w);
      continue;
    }

    for (uint32_t i = line->run; i < line->run + line->nrun; i++) {
      const CMARKUP_RUN *x = &view->lines.runs[i];
      if (view->controls && (x->ctl & CMARKUP_CTL_KIND) == CMARKUP_CTL_CHIP &&
          !(x->ctl & CMARKUP_CTL_EDGE)) {
        /* a chip's text as it is, over the frame (a selected link's
         * highlight over it) */
        CTUI_CELL cell = run_cell(view, x);
        if (!selected(view, x) && !(x->bg && view->panels[x->bg])) {
          bare(&cell);
        }

        int end = draw(self, comp, r, col, w, view->lines.text + x->off, x->len,
                       &cell);
        ctl_at(view, x, i > line->run ? x - 1 : NULL, r, col, end);
        col = end;
        continue;
      }

      if (view->controls && x->ctl) {
        int off = x->role == CMARKUP_DIM || (x->ctl & CMARKUP_CTL_OFF);
        CTUI_CELL cell =
            ctui_wm_markup_view_cell(view, off ? CMARKUP_DIM : CMARKUP_CONTROL);

        run_attr(view, x, &cell);
        bare(&cell);
        const char *text = view->lines.text + x->off;
        int end = x->ctl & CMARKUP_CTL_EDGE
                      ? blank(self, comp, r, col, w, text, x->len, &cell)
                      : draw(self, comp, r, col, w, text, x->len, &cell);
        ctl_at(view, x, i > line->run ? x - 1 : NULL, r, col, end);
        int kind = x->ctl & CMARKUP_CTL_KIND;
        int box = kind == CMARKUP_CTL_CHECK || kind == CMARKUP_CTL_RADIO;
        const CMARKUP_RUN *next_run =
            i + 1 < line->run + line->nrun ? x + 1 : NULL;

        if (focused(view, x) && box && view->nctls &&
            !(next_run && next_run->link == x->link && !next_run->ctl)) {
          /* a box without its label after it: the focus is its own */
          view->ctls[view->nctls - 1].ctl |= CMARKUP_CTL_SEL;
        }

        else if (focused(view, x) && !(x->ctl & CMARKUP_CTL_EDGE)) {
          /* the selected control (form.c's links): 95's focus rectangle
           * round its label */
          focus_at(view, r, col, end, cell_fg(&cell), 0);
        }

        col = end;
        continue;
      }

      if (focused(view, x)) {
        /* the selected link in its colours, a focus rectangle under it */
        CTUI_CELL cell = ctui_wm_markup_view_cell(view, link_role(view, x));
        run_attr(view, x, &cell);
        uint32_t ground =
            x->bg && x->bg < CMARKUP_CSS_PANELS ? view->panels[x->bg] : 0;
        uint32_t ink = cell_fg(&cell);
        bare(&cell);
        int end = draw(self, comp, r, col, w, view->lines.text + x->off, x->len,
                       &cell);

        focus_at(view, r, col, end, ink, ground);
        col = end;
        continue;
      }

      CTUI_CELL cell = run_cell(view, x);
      col = blinked_off(view, x)
                ? blank(self, comp, r, col, w, view->lines.text + x->off,
                        x->len, &cell)
                : draw(self, comp, r, col, w, view->lines.text + x->off, x->len,
                       &cell);
    }

    if (line->fill) {
      CTUI_CELL cell = ctui_wm_markup_view_cell(view, line->fill);
      for (; col < w; col++) {
        ctui_widget_putc_cell(self, comp, r, col, ' ', &cell);
      }
    }
  }

  if (view->controls) {
    bare_frames(view, self, comp, w);
    pictures(view, self, comp, w);
  }

  if (view->bar_shown) {
    ctui_scrollbar_render(self, comp, style, 0, w, self->h, view->lines.nlines,
                          self->h, view->top);
  }
}
