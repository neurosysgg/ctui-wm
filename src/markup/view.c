#include "markup/view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_markup_view_set(CTUI_WM_MARKUP_VIEW *v, CTUI_WM_MARKUP *doc) {
  ctui_wm_markup_lines_free(&v->lines);
  ctui_wm_markup_free(v->doc);
  v->doc = doc;
  v->top = 0;
  v->sel = -1;
  v->goto_anchor[0] = '\0';
  v->goto_top = 0;
  v->goto_node = 0;
  v->mark_from = v->mark_to = 0;
  v->width = 0; /* laid out on the next render */
  v->keep_span = 0;
  ctui_wm_markup_view_revisit(v);
}

void ctui_wm_markup_view_relayout(CTUI_WM_MARKUP_VIEW *v) {
  if (v->width && v->top >= 0 && v->top < v->lines.nlines &&
      v->lines.line_span && !v->keep_span) {
    v->keep_span = v->lines.line_span[v->top] + 1;
  }
  v->width = 0;
}

void ctui_wm_markup_view_revisit(CTUI_WM_MARKUP_VIEW *v) {
  free(v->vis);
  v->vis = NULL;
  v->nvis = 0;
  free(v->tabs);
  v->tabs = NULL;
  v->ntabs = -1;
  v->tabs_up = 0;
}

/* each link's tabindex (v->tabs), NULL when none says one */
static const int *tabs(CTUI_WM_MARKUP_VIEW *v) {
  if (v->ntabs == v->lines.nlinks) {
    return v->tabs;
  }
  free(v->tabs);
  v->tabs = NULL;
  v->ntabs = v->lines.nlinks;
  v->tabs_up = 0;
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(v->doc);
  int any = 0;
  for (int e = 0; d && !any && (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
    any = d->nodes[e].type == CTUI_WM_DOM_ELEM &&
          ctui_wm_dom_attr(d, e, "tabindex") != NULL;
  }
  if (!any || v->lines.nlinks == 0 ||
      !(v->tabs = calloc((size_t)v->lines.nlinks, sizeof *v->tabs))) {
    return NULL;
  }
  for (int i = 0; i < v->lines.nlinks; i++) {
    int e = ctui_wm_markup_link_node(v->doc, &v->lines, i);
    const char *t = e > 0 ? ctui_wm_dom_attr(d, e, "tabindex") : NULL;
    char *end;
    long n = t ? strtol(t, &end, 10) : 0;
    n = t && end != t ? n : 0;
    v->tabs[i] = n < 0 ? -1 : n > 32767 ? 32767 : (int)n;
    v->tabs_up |= v->tabs[i] > 0;
  }
  return v->tabs;
}

/* link was followed before (asked once, kept) */
static int visited(CTUI_WM_MARKUP_VIEW *v, int link) {
  if (!v->visited || link < 0 || link >= v->lines.nlinks) {
    return 0;
  }
  if (v->nvis != v->lines.nlinks) {
    unsigned char *m = calloc((size_t)v->lines.nlinks, 1);
    if (!m) {
      return 0;
    }
    free(v->vis);
    v->vis = m;
    v->nvis = v->lines.nlinks;
  }
  if (!v->vis[link]) {
    v->vis[link] = v->visited(v->visited_ctx, v->lines.links[link]) ? 2 : 1;
  }
  return v->vis[link] == 2;
}

void ctui_wm_markup_view_free(CTUI_WM_MARKUP_VIEW *v) {
  ctui_wm_markup_view_revisit(v);
  v->ntabs = 0;
  free(v->ctls);
  v->ctls = NULL;
  v->nctls = v->ctls_cap = 0;
  ctui_wm_markup_lines_free(&v->lines);
  ctui_wm_markup_free(v->doc);
  v->doc = NULL;
}

static int scroll_to(CTUI_WM_MARKUP_VIEW *v, int top) {
  int max = v->lines.nlines - v->page;
  top = top > max ? max : top;
  top = top < 0 ? 0 : top;
  int moved = top != v->top;
  v->top = top;
  return moved;
}

int ctui_wm_markup_view_anchor(CTUI_WM_MARKUP_VIEW *v, const char *id) {
  if (v->width == 0) {
    snprintf(v->goto_anchor, sizeof v->goto_anchor, "%s", id);
    v->goto_top = 0;
    return 1;
  }
  int li = ctui_wm_markup_anchor_line(&v->lines, id);
  if (li < 0) {
    return 0;
  }
  scroll_to(v, li);
  return 1;
}

int ctui_wm_markup_view_focus(CTUI_WM_MARKUP_VIEW *v, int node) {
  if (v->width == 0) {
    v->goto_node = node + 1;
    return 1;
  }
  for (int l = 0; l < v->lines.nlinks; l++) {
    int li = v->lines.link_line[l];
    if (li >= 0 && ctui_wm_markup_link_node(v->doc, &v->lines, l) == node) {
      v->sel = l;
      if (v->page > 0 && (li < v->top || li >= v->top + v->page)) {
        scroll_to(v, li - 1);
      }
      return 1;
    }
  }
  return 0;
}

void ctui_wm_markup_view_place(CTUI_WM_MARKUP_VIEW *v, int top, int sel) {
  v->sel = sel >= -1 ? sel : -1;
  if (v->width == 0) {
    v->goto_top = top >= 0 ? top + 1 : 1;
    v->goto_anchor[0] = '\0';
    /* read before the layout (a framed page's draw keeps it): already so */
    v->top = top >= 0 ? top : 0;
  } else {
    scroll_to(v, top);
  }
}

int ctui_wm_markup_view_node(CTUI_WM_MARKUP_VIEW *v, int node) {
  int from, to;
  if (!ctui_wm_markup_node_spans(v->doc, node, &from, &to)) {
    v->mark_from = v->mark_to = 0;
    return 0;
  }
  v->mark_from = from;
  v->mark_to = to;
  int first, last;
  if (v->width &&
      ctui_wm_markup_node_lines(v->doc, &v->lines, node, &first, &last)) {
    if (first < v->top || last >= v->top + v->page) {
      /* all of it if it fits, else its start; a line of what's before */
      int fits = last - first + 1 <= v->page - 1;
      scroll_to(v, fits && last >= v->top + v->page ? last - v->page + 2
                                                    : first - 1);
    }
  }
  return 1;
}

/* the next link (dir 1) or previous one (-1) from the selected one, by
 * where it shows; the first from the top of the view if none is */
/* link a before link b in Tab's order: positive tabindex first (lowest
 * first), then the rest; each by where it shows */
static int tab_before(const CTUI_WM_MARKUP_VIEW *v, int a, int b) {
  int ta = v->tabs[a], tb = v->tabs[b];
  if ((ta > 0) != (tb > 0)) {
    return ta > 0;
  }
  if (ta > 0 && ta != tb) {
    return ta < tb;
  }
  int la = v->lines.link_line[a], lb = v->lines.link_line[b];
  return la != lb ? la < lb : a < b;
}

/* Tab with positive tabindexes on the page: the next / previous in
 * tab_before()'s order, from the selected one (none or a skipped one:
 * the first / last) */
static int select_ordered(CTUI_WM_MARKUP_VIEW *v, int dir) {
  int best = -1, cur = v->sel >= 0 && v->tabs[v->sel] >= 0 ? v->sel : -1;
  for (int i = 0; i < v->lines.nlinks; i++) {
    if (i == cur || v->tabs[i] < 0 || v->lines.link_line[i] < 0) {
      continue;
    }
    int ok =
        cur < 0 || (dir > 0 ? tab_before(v, cur, i) : tab_before(v, i, cur));
    if (ok && (best < 0 ||
               (dir > 0 ? tab_before(v, i, best) : tab_before(v, best, i)))) {
      best = i;
    }
  }
  return best;
}

int ctui_wm_markup_view_select(CTUI_WM_MARKUP_VIEW *v, int dir) {
  const CTUI_WM_MARKUP_LINES *l = &v->lines;
  const int *ti = tabs(v);
  if (ti && v->tabs_up) {
    int best = select_ordered(v, dir);
    if (best < 0) {
      return 0;
    }
    v->sel = best;
    int li = l->link_line[best];
    if (li < v->top || li >= v->top + v->page) {
      scroll_to(v, li - v->page / 3);
    }
    return 1;
  }
  int best = -1;
  int from = v->sel >= 0 ? l->link_line[v->sel]
                         : (dir > 0 ? v->top - 1 : v->top + v->page);
  for (int i = 0; i < l->nlinks; i++) {
    int li = l->link_line[i];
    if (li < 0 || i == v->sel || (ti && ti[i] < 0)) {
      continue;
    }
    /* same line: by index, in the direction */
    int after = li > from || (li == from && v->sel >= 0 && i > v->sel);
    int before = li < from || (li == from && v->sel >= 0 && i < v->sel);
    if ((dir > 0 && after &&
         (best < 0 || li < l->link_line[best] ||
          (li == l->link_line[best] && i < best))) ||
        (dir < 0 && before &&
         (best < 0 || li > l->link_line[best] ||
          (li == l->link_line[best] && i > best)))) {
      best = i;
    }
  }
  if (best < 0) {
    return 0;
  }
  v->sel = best;
  int li = l->link_line[best];
  if (li < v->top || li >= v->top + v->page) {
    scroll_to(v, li - v->page / 3);
  }
  return 1;
}

int ctui_wm_markup_view_key(CTUI_WM_MARKUP_VIEW *v,
                            const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = v->page > 1 ? v->page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    return scroll_to(v, v->top - 1);
  case CTUI_KEY_DOWN:
    return scroll_to(v, v->top + 1);
  case CTUI_KEY_PGUP:
    return scroll_to(v, v->top - page);
  case CTUI_KEY_PGDN:
    return scroll_to(v, v->top + page);
  case CTUI_KEY_CHAR:
    return kp->ch == ' ' && !kp->mods ? scroll_to(v, v->top + page) : 0;
  case CTUI_KEY_HOME:
    return scroll_to(v, 0);
  case CTUI_KEY_END:
    return scroll_to(v, v->lines.nlines);
  case CTUI_KEY_TAB:
    return ctui_wm_markup_view_select(v, kp->mods & CTUI_MOD_SHIFT ? -1 : 1);
  case CTUI_KEY_BACKTAB:
    return ctui_wm_markup_view_select(v, -1);
  default:
    return 0;
  }
}

static int width_n(const char *s, size_t n) {
  int w = 0;
  size_t i = 0;
  while (i < n) {
    int cw;
    size_t k = ctui_utf8_cluster(s + i, n - i, NULL, &cw);
    if (k == 0) {
      break;
    }
    w += cw;
    i += k;
  }
  return w;
}

int ctui_wm_markup_view_mouse(CTUI_WM_MARKUP_VIEW *v, const CTUI_WIDGET *self,
                              const CTUI_MOUSE_EVENT_DATA *m) {
  if (v->bar_shown) {
    int to = ctui_scrollbar_mouse(&v->bar, self, 0, self->w - 1, v->page,
                                  v->lines.nlines, v->page, v->top, m);
    if (to >= 0) {
      return scroll_to(v, to);
    }
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP) {
    return scroll_to(v, v->top - 3);
  }
  if (m->action == CTUI_MOUSE_SCROLL_DOWN) {
    return scroll_to(v, v->top + 3);
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  int link = ctui_wm_markup_view_link_at(v, self, m->row, m->col);
  if (link < 0) {
    return 0;
  }
  v->sel = link;
  return 2;
}

int ctui_wm_markup_view_link_at(const CTUI_WM_MARKUP_VIEW *v,
                                const CTUI_WIDGET *self, int row, int col) {
  if (!ctui_widget_contains(self, row, col)) {
    return -1;
  }
  int li = v->top + row - self->y;
  if (li < 0 || li >= v->lines.nlines) {
    return -1;
  }
  const CTUI_WM_MARKUP_LINE *line = &v->lines.lines[li];
  int at = 0, want = col - self->x;
  for (uint32_t r = line->run; r < line->run + line->nrun; r++) {
    const CTUI_WM_MARKUP_RUN *x = &v->lines.runs[r];
    int w = width_n(v->lines.text + x->off, x->len);
    if (want >= at && want < at + w && x->link >= 0) {
      return x->link;
    }
    at += w;
  }
  return -1;
}

const char *ctui_wm_markup_view_link_url(const CTUI_WM_MARKUP_VIEW *v,
                                         int link) {
  return link >= 0 && link < v->lines.nlinks ? v->lines.links[link] : NULL;
}

int ctui_wm_markup_view_link_cell(const CTUI_WM_MARKUP_VIEW *v, int link,
                                  int *row, int *col) {
  if (link < 0 || link >= v->lines.nlinks) {
    return -1;
  }
  int li = v->lines.link_line[link];
  if (li < v->top || li >= v->top + v->page || li >= v->lines.nlines) {
    return -1;
  }
  const CTUI_WM_MARKUP_LINE *l = &v->lines.lines[li];
  int c = 0;
  for (uint32_t i = l->run; i < l->run + l->nrun; i++) {
    const CTUI_WM_MARKUP_RUN *x = &v->lines.runs[i];
    if (x->link == link) {
      *row = li - v->top;
      *col = c;
      return 0;
    }
    c += width_n(v->lines.text + x->off, x->len);
  }
  return -1;
}

int ctui_wm_markup_view_link_box(const CTUI_WM_MARKUP_VIEW *v, int link,
                                 int *row, int *col, int *cols) {
  if (link < 0 || link >= v->lines.nlinks) {
    return -1;
  }
  int li = v->lines.link_line[link];
  if (li < v->top || li >= v->top + v->page || li >= v->lines.nlines) {
    return -1;
  }
  const CTUI_WM_MARKUP_LINE *l = &v->lines.lines[li];
  int c = 0, from = -1, to = -1;
  for (uint32_t i = l->run; i < l->run + l->nrun; i++) {
    const CTUI_WM_MARKUP_RUN *x = &v->lines.runs[i];
    int w = width_n(v->lines.text + x->off, x->len);
    if (x->link == link && !(x->ctl & CTUI_WM_MARKUP_CTL_EDGE)) {
      from = from < 0 ? c : from;
      to = c + w;
    } else if (from >= 0 && x->link != link) {
      break;
    }
    c += w;
  }
  if (from < 0) {
    return -1;
  }
  *row = li - v->top;
  *col = from;
  *cols = to - from;
  return 0;
}

const char *ctui_wm_markup_view_link_target(const CTUI_WM_MARKUP_VIEW *v,
                                            int link) {
  return link >= 0 && link < v->lines.nlinks && v->lines.link_targets
             ? v->lines.link_targets[link]
             : NULL;
}

const char *ctui_wm_markup_view_link_title(const CTUI_WM_MARKUP_VIEW *v,
                                           int link) {
  return link >= 0 && link < v->lines.nlinks && v->lines.link_titles
             ? v->lines.link_titles[link]
             : NULL;
}

const char *ctui_wm_markup_view_link(const CTUI_WM_MARKUP_VIEW *v) {
  return v->sel >= 0 && v->sel < v->lines.nlinks ? v->lines.links[v->sel]
                                                 : NULL;
}

CTUI_CELL ctui_wm_markup_view_cell(const CTUI_WM_MARKUP_VIEW *v, int role) {
  if (v->roles) {
    return v->roles[role];
  }
  const CTUI_STYLE *st = ctui_style_of(v->style);
  CTUI_CELL c = {.fg = st->fg, .bg = st->bg};
  switch (role) {
  case CTUI_WM_MARKUP_HEADING:
  case CTUI_WM_MARKUP_HEADING3:
    c.fg = st->title_fg;
    break;
  case CTUI_WM_MARKUP_CODE:
    /* a grey panel: 256 colours, what every terminal ctui runs in has */
    c = (CTUI_CELL){.fg = 252, .bg = 236, .color_mode = CTUI_COLOR_MODE_256};
    break;
  case CTUI_WM_MARKUP_LINK:
    c.fg = CTUI_COLOR_BLUE;
    c.attr = CTUI_ATTR_UNDERLINE;
    break;
  case CTUI_WM_MARKUP_VISITED:
    c.fg = CTUI_COLOR_MAGENTA;
    c.attr = CTUI_ATTR_UNDERLINE;
    break;
  case CTUI_WM_MARKUP_MARK:
  case CTUI_WM_MARKUP_DIM:
    c.fg = st->dim_fg;
    break;
  case CTUI_WM_MARKUP_NOTE:
    c.fg = CTUI_COLOR_BLUE;
    break;
  case CTUI_WM_MARKUP_TIP:
    c.fg = CTUI_COLOR_GREEN;
    break;
  case CTUI_WM_MARKUP_IMPORTANT:
    c.fg = CTUI_COLOR_MAGENTA;
    break;
  case CTUI_WM_MARKUP_WARNING:
    c.fg = CTUI_COLOR_YELLOW;
    break;
  case CTUI_WM_MARKUP_CAUTION:
    c.fg = CTUI_COLOR_RED;
    break;
  case CTUI_WM_MARKUP_QUOTE1:
    c.fg = CTUI_COLOR_CYAN;
    break;
  case CTUI_WM_MARKUP_QUOTE2:
    c.fg = CTUI_COLOR_GREEN;
    break;
  case CTUI_WM_MARKUP_QUOTE3:
  case CTUI_WM_MARKUP_MAGENTA:
    c.fg = CTUI_COLOR_MAGENTA;
    break;
  case CTUI_WM_MARKUP_RED:
    c.fg = CTUI_COLOR_RED;
    break;
  case CTUI_WM_MARKUP_YELLOW:
    c.fg = CTUI_COLOR_YELLOW;
    break;
  case CTUI_WM_MARKUP_GREEN:
    c.fg = CTUI_COLOR_GREEN;
    break;
  case CTUI_WM_MARKUP_CYAN:
    c.fg = CTUI_COLOR_CYAN;
    break;
  case CTUI_WM_MARKUP_BLUE:
    c.fg = CTUI_COLOR_BLUE;
    break;
  case CTUI_WM_MARKUP_SEL:
    c.fg = st->sel_fg;
    c.bg = st->sel_bg;
    break;
  default:
    break;
  }
  return c;
}

/* c's foreground from h (a hue's cell), its background kept: as far as
 * the two colour modes mix (a 256-colour code panel takes a basic ink as
 * its index, a basic one a truecolor ink as RGB_FG) */
static void hue_fg(CTUI_CELL *c, CTUI_CELL h) {
  if (h.color_mode == CTUI_COLOR_MODE_RGB) {
    if (c->color_mode == CTUI_COLOR_MODE_256) {
      return;
    }
    if (c->color_mode == CTUI_COLOR_MODE_BASIC) {
      c->color_mode = CTUI_COLOR_MODE_RGB_FG;
    }
    c->fg_r = h.fg_r;
    c->fg_g = h.fg_g;
    c->fg_b = h.fg_b;
  } else if (h.color_mode == CTUI_COLOR_MODE_BASIC && h.fg) {
    if (c->color_mode == CTUI_COLOR_MODE_BASIC) {
      c->fg = h.fg;
    } else if (c->color_mode == CTUI_COLOR_MODE_256) {
      c->fg = (unsigned char)(h.fg - 1); /* CTUI_COLOR_RED = ANSI 1 + 1 */
    }
  }
}

/* s[0..n) from col on, cut at column w; returns the new col */
static int draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                int w, const char *s, size_t n, const CTUI_CELL *cell) {
  if (col + width_n(s, n) <= w) {
    return col + ctui_widget_puts_cell(self, comp, row, col, s, n, cell);
  }
  size_t i = 0;
  while (i < n) {
    int cw;
    size_t k = ctui_utf8_cluster(s + i, n - i, NULL, &cw);
    if (k == 0 || col + cw > w) {
      break;
    }
    col += ctui_widget_puts_cell(self, comp, row, col, s + i, k, cell);
    i += k;
  }
  return w;
}

/* x is the selected link's, or in the marked element */
static int selected(const CTUI_WM_MARKUP_VIEW *v, const CTUI_WM_MARKUP_RUN *x) {
  return (x->link >= 0 && x->link == v->sel) ||
         (x->span >= v->mark_from && x->span < v->mark_to);
}

/* c's background rgb (CTUI_LOOK_CTL_TINT-style: 0x1000000 | 0xRRGGBB, 0
 * leaves it): only over an RGB cell's */
static void paint_bg(CTUI_CELL *c, uint32_t rgb) {
  if (!(rgb & 0x1000000u) || (c->color_mode != CTUI_COLOR_MODE_RGB &&
                              c->color_mode != CTUI_COLOR_MODE_RGB_FG)) {
    return;
  }
  c->color_mode = CTUI_COLOR_MODE_RGB;
  c->bg_r = (unsigned char)(rgb >> 16);
  c->bg_g = (unsigned char)(rgb >> 8);
  c->bg_b = (unsigned char)rgb;
}

/* x's role: a link's VISITED when it was followed */
static int link_role(CTUI_WM_MARKUP_VIEW *v, const CTUI_WM_MARKUP_RUN *x) {
  return x->role == CTUI_WM_MARKUP_LINK && visited(v, x->link)
             ? CTUI_WM_MARKUP_VISITED
             : x->role;
}

/* x is the selected link's and gets a focus rectangle (controls drawn,
 * not in a marked element) instead of the SEL colours */
static int focused(const CTUI_WM_MARKUP_VIEW *v, const CTUI_WM_MARKUP_RUN *x) {
  return v->controls && x->link >= 0 && x->link == v->sel &&
         !(x->span >= v->mark_from && x->span < v->mark_to);
}

/* a cell's foreground as 0x1000000 | 0xRRGGBB, 0 when not RGB */
static uint32_t cell_fg(const CTUI_CELL *c) {
  return c->color_mode == CTUI_COLOR_MODE_RGB ||
                 c->color_mode == CTUI_COLOR_MODE_RGB_FG
             ? 0x1000000u | (uint32_t)c->fg_r << 16 | (uint32_t)c->fg_g << 8 |
                   c->fg_b
             : 0;
}

/* a new entry at the end of ctls, NULL without memory */
static CTUI_WM_MARKUP_VIEW_CTL *ctl_new(CTUI_WM_MARKUP_VIEW *v) {
  if (v->ctls && v->nctls < v->ctls_cap) {
    return &v->ctls[v->nctls++];
  }
  int cap = v->ctls_cap ? v->ctls_cap * 2 : 16;
  CTUI_WM_MARKUP_VIEW_CTL *c = realloc(v->ctls, (size_t)cap * sizeof *c);
  if (c == NULL) {
    return NULL;
  }
  v->ctls = c;
  v->ctls_cap = cap;
  return &v->ctls[v->nctls++];
}

/* the selected link's text from col to end on row: a FOCUS in ctls, the
 * one before it grown when it ends there */
static void focus_at(CTUI_WM_MARKUP_VIEW *v, int row, int col, int end,
                     uint32_t ink, uint32_t ground) {
  if (end <= col) {
    return;
  }
  CTUI_WM_MARKUP_VIEW_CTL *last = v->nctls ? &v->ctls[v->nctls - 1] : NULL;
  if (last && last->ctl == CTUI_WM_MARKUP_CTL_FOCUS && last->row == row &&
      last->col + last->cols == col) {
    last->cols = end - last->col;
    return;
  }
  CTUI_WM_MARKUP_VIEW_CTL *c = ctl_new(v);
  if (c) {
    *c = (CTUI_WM_MARKUP_VIEW_CTL){
        row, col, end - col, CTUI_WM_MARKUP_CTL_FOCUS, ink, ground};
  }
}

/* x's attributes onto cell: the markup's own (blink) left out; an
 * underline's style (CSS's text-decoration-style) and its own colour (its
 * hue's role's, text-decoration-color) */
static void run_attr(CTUI_WM_MARKUP_VIEW *v, const CTUI_WM_MARKUP_RUN *x,
                     CTUI_CELL *cell) {
  cell->attr |= (unsigned char)(x->attr & 0xffu & ~CTUI_WM_MARKUP_ATTR_BLINK);
  if (!(cell->attr & CTUI_ATTR_UNDERLINE)) {
    return;
  }
  cell->attr = (unsigned char)((cell->attr & ~CTUI_ATTR_UL_MASK) |
                               CTUI_ATTR_UL(CTUI_WM_CSS_UL_STYLE(x->attr)));
  unsigned hue = CTUI_WM_CSS_UL_HUE(x->attr);
  if (!hue) {
    return;
  }
  CTUI_CELL h = ctui_wm_markup_view_cell(v, ctui_wm_markup_hue_role((int)hue));
  if (h.color_mode == CTUI_COLOR_MODE_RGB ||
      h.color_mode == CTUI_COLOR_MODE_RGB_FG) {
    cell->ul_mode = CTUI_COLOR_MODE_RGB;
    cell->ul_r = h.fg_r, cell->ul_g = h.fg_g, cell->ul_b = h.fg_b;
  } else if (h.color_mode == CTUI_COLOR_MODE_256) {
    cell->ul_mode = CTUI_COLOR_MODE_256;
    cell->ul_r = h.fg;
  } else if (h.fg != CTUI_COLOR_DEFAULT) {
    cell->ul_mode = CTUI_COLOR_MODE_256; /* a basic colour's index */
    cell->ul_r = (unsigned char)(h.fg - 1);
  }
}

/* the cell x is drawn in: its role's, its hue's colour, selected; its
 * background where controls are drawn */
static CTUI_CELL run_cell(CTUI_WM_MARKUP_VIEW *v, const CTUI_WM_MARKUP_RUN *x) {
  CTUI_CELL cell = ctui_wm_markup_view_cell(v, link_role(v, x));
  run_attr(v, x, &cell);
  if (x->hue &&
      (x->role == CTUI_WM_MARKUP_TEXT || x->role == CTUI_WM_MARKUP_CODE)) {
    hue_fg(&cell, ctui_wm_markup_view_cell(v, ctui_wm_markup_hue_role(x->hue)));
  }
  if (selected(v, x)) {
    cell = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_SEL);
    run_attr(v, x, &cell);
  } else if (v->controls && x->bg && x->bg < CTUI_WM_CSS_PANELS) {
    paint_bg(&cell, v->panels[x->bg]);
  }
  return cell;
}

/* a control's run drawn from col to end on row: its place in ctls, the
 * one before it grown when it's the same control's */
static void ctl_at(CTUI_WM_MARKUP_VIEW *v, const CTUI_WM_MARKUP_RUN *x,
                   const CTUI_WM_MARKUP_RUN *prev, int row, int col, int end) {
  if (end <= col) {
    return;
  }
  CTUI_WM_MARKUP_VIEW_CTL *last = v->nctls ? &v->ctls[v->nctls - 1] : NULL;
  if (last && last->ctl == CTUI_WM_MARKUP_CTL_FOCUS && v->nctls > 1) {
    /* a selected control's focus over its label: the control goes on */
    last = &v->ctls[v->nctls - 2];
  }
  if (last && prev && prev->ctl && prev->ctl_id == x->ctl_id &&
      ((prev->ctl ^ x->ctl) & CTUI_WM_MARKUP_CTL_KIND) == 0 &&
      last->row == row && last->col + last->cols == col) {
    last->cols = end - last->col;
    return;
  }
  CTUI_WM_MARKUP_VIEW_CTL *c = ctl_new(v);
  if (c) {
    *c = (CTUI_WM_MARKUP_VIEW_CTL){
        row, col, end - col, x->ctl & ~CTUI_WM_MARKUP_CTL_EDGE, 0, 0};
  }
}

/* a control's text over the terminal's own background, where an image
 * below the text shows */
static void bare(CTUI_CELL *c) {
  if (c->color_mode == CTUI_COLOR_MODE_RGB) {
    c->color_mode = CTUI_COLOR_MODE_RGB_FG;
  }
  if (c->color_mode != CTUI_COLOR_MODE_256) {
    c->bg = CTUI_COLOR_DEFAULT;
  }
}

/* blanks for s[0..n), as wide */
static int blank(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                 int w, const char *s, size_t n, const CTUI_CELL *cell) {
  for (int k = width_n(s, n); k > 0 && col < w; k--) {
    ctui_widget_putc_cell(self, comp, row, col++, ' ', cell);
  }
  return col;
}

/* lays the document out w columns wide, keeping the first line's place
 * roughly */
static int lay_out(CTUI_WM_MARKUP_VIEW *v, int w) {
  double at = v->lines.nlines ? (double)v->top / v->lines.nlines : 0;
  int flags = v->controls
                  ? CTUI_WM_MARKUP_LAYOUT_CHIPS | CTUI_WM_MARKUP_LAYOUT_FRAMES
                  : 0;
  if (ctui_wm_markup_layout_as(v->doc, w, flags, &v->lines) < 0) {
    return -1;
  }
  v->width = w;
  v->laid_controls = v->controls;
  ctui_wm_markup_view_revisit(v);
  v->top = (int)(at * v->lines.nlines);
  if (v->keep_span > 0 && v->lines.line_span) {
    /* the first line showing that span, or what came after it */
    int li = 0;
    while (li + 1 < v->lines.nlines &&
           v->lines.line_span[li] < v->keep_span - 1) {
      li++;
    }
    v->top = li;
  }
  v->keep_span = 0;
  if (v->goto_anchor[0]) {
    int li = ctui_wm_markup_anchor_line(&v->lines, v->goto_anchor);
    v->top = li >= 0 ? li : v->top;
  } else if (v->goto_top > 0) {
    v->top = v->goto_top - 1;
  }
  v->goto_anchor[0] = '\0';
  v->goto_top = 0;
  if (v->sel >= v->lines.nlinks) {
    v->sel = -1;
  }
  if (v->goto_node > 0) {
    int node = v->goto_node - 1;
    v->goto_node = 0;
    ctui_wm_markup_view_focus(v, node);
  }
  return 0;
}

/* 1 if c is on the page's paper, or a code block's (what a frame under
 * it paints instead) */
static int on_paper(const CTUI_WM_MARKUP_VIEW *v, const CTUI_CELL *c) {
  for (int k = 0; k < 2; k++) {
    CTUI_CELL p = ctui_wm_markup_view_cell(v, k ? CTUI_WM_MARKUP_CODE
                                                : CTUI_WM_MARKUP_TEXT);
    if (c->color_mode == CTUI_COLOR_MODE_RGB &&
        p.color_mode == CTUI_COLOR_MODE_RGB) {
      if (c->bg_r == p.bg_r && c->bg_g == p.bg_g && c->bg_b == p.bg_b) {
        return 1;
      }
    } else if (c->color_mode == p.color_mode && c->bg == p.bg) {
      return 1;
    }
  }
  return 0;
}

/* the cells over the frames shown on the terminal's own background (the
 * frames are drawn below the text), but where something has a colour of
 * its own (a selected link) */
static void bare_frames(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                        CTUI_COMPOSITOR *comp, int w) {
  for (int i = 0; i < v->lines.nframes; i++) {
    const CTUI_WM_MARKUP_FRAME *f = &v->lines.frames[i];
    if (f->first >= v->top + self->h) {
      break; /* by their first line */
    }
    int from = f->first > v->top ? f->first - v->top : 0;
    int to = f->last - v->top < self->h - 1 ? f->last - v->top : self->h - 1;
    for (int r = from; r <= to; r++) {
      int y = self->y + r;
      for (int c = f->col; c < f->col + f->cols && c < w; c++) {
        int x = self->x + c;
        if (y < 0 || y >= comp->rows || x < 0 || x >= comp->cols) {
          continue;
        }
        CTUI_CELL *cell = &comp->cells[y * comp->cols + x];
        if (on_paper(v, cell)) {
          bare(cell);
        }
      }
    }
  }
  /* a legend over its box's top edge: its cells hide the edge again */
  CTUI_CELL paper = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_TEXT);
  uint32_t on = paper.color_mode == CTUI_COLOR_MODE_RGB
                    ? 0x1000000u | (uint32_t)paper.bg_r << 16 |
                          (uint32_t)paper.bg_g << 8 | paper.bg_b
                    : 0;
  for (int i = 0; i < v->lines.nframes; i++) {
    const CTUI_WM_MARKUP_FRAME *f = &v->lines.frames[i];
    int y = self->y + f->first - v->top;
    if (f->first >= v->top + self->h) {
      break;
    }
    if (f->gap_cols < 1 || f->first < v->top || y < 0 || y >= comp->rows) {
      continue;
    }
    uint32_t rgb = f->fill && f->fill < CTUI_WM_CSS_PANELS && v->panels[f->fill]
                       ? v->panels[f->fill]
                       : on;
    for (int c = f->col + f->gap; c < f->col + f->gap + f->gap_cols && c < w;
         c++) {
      int x = self->x + c;
      if (x >= 0 && x < comp->cols) {
        paint_bg(&comp->cells[y * comp->cols + x], rgb);
      }
    }
  }
}

unsigned ctui_wm_markup_view_picture(const CTUI_WM_MARKUP_VIEW *v,
                                     const CTUI_WM_MARKUP_FRAME *f) {
  return v->picture && f->style == CTUI_WM_MARKUP_FRAME_IMAGE
             ? v->picture(v->picture_ctx, f->img, f->cols,
                          f->last - f->first + 1)
             : 0;
}

/* the pictures shown: kitty's placeholders over their boxes' cells, each
 * row its row of the image (the alt text under them as laid out where
 * there's none yet) */
static void pictures(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                     CTUI_COMPOSITOR *comp, int w) {
  for (int i = 0; i < v->lines.nframes; i++) {
    const CTUI_WM_MARKUP_FRAME *f = &v->lines.frames[i];
    if (f->first >= v->top + self->h) {
      break;
    }
    if (f->style != CTUI_WM_MARKUP_FRAME_IMAGE || f->last < v->top ||
        f->col + f->cols > w) {
      continue;
    }
    unsigned id = ctui_wm_markup_view_picture(v, f);
    if (!id) {
      continue;
    }
    /* its clear pixels show the cell's background: the paper (bared
     * for frames), a panel */
    CTUI_CELL paper = ctui_wm_markup_view_cell(v, CTUI_WM_MARKUP_TEXT);
    for (int li = f->first > v->top ? f->first : v->top;
         li <= f->last && li < v->top + self->h; li++) {
      int y = self->y + li - v->top;
      for (int c = f->col; c < f->col + f->cols; c++) {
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
        cell.kitty_row = (unsigned char)(li - f->first + 1);
        if (cell.color_mode != CTUI_COLOR_MODE_RGB) {
          cell.color_mode = CTUI_COLOR_MODE_RGB_FG;
          cell.bg = under.bg;
        }
        ctui_widget_putc_cell(self, comp, li - v->top, c,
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
static int blinked_off(CTUI_WM_MARKUP_VIEW *v, const CTUI_WM_MARKUP_RUN *x) {
  if (!(x->attr & CTUI_WM_MARKUP_ATTR_BLINK) || !v->clock_ms) {
    return 0;
  }
  v->moving = 1;
  return v->clock_ms / BLINK_MS % 2 == 1;
}

/* where a marquee's text starts in its window now (columns from its left
 * edge; negative: partly out on the left) */
static int marquee_shift(const CTUI_WM_MARKUP_LINE *l, long long clock_ms) {
  long long t = clock_ms / MARQUEE_MS;
  int win = l->mq_w, len = l->mq_len;
  int room = win - len;
  if (l->marquee == CTUI_WM_MARKUP_MARQUEE_ALTERNATE && room > 0) {
    /* back and forth inside the window */
    long long p = t % (2 * room);
    return (int)(p < room ? p : 2 * room - p);
  }
  long long span = (long long)win + len;
  int k = (int)(t % (span > 0 ? span : 1));
  return l->marquee == CTUI_WM_MARKUP_MARQUEE_RIGHT ? k - len : win - k;
}

/* a marquee line: its text through its window, shifted by the clock, the
 * rest of the line where it would be had the text the window's width */
static void marquee_line(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                         CTUI_COMPOSITOR *comp, int r,
                         const CTUI_WM_MARKUP_LINE *line, int w) {
  v->moving = 1;
  int shift = marquee_shift(line, v->clock_ms);
  int from = line->mq_col, to = line->mq_col + line->mq_len;
  int win_to = from + line->mq_w;
  int col = 0;
  for (uint32_t i = line->run; i < line->run + line->nrun; i++) {
    const CTUI_WM_MARKUP_RUN *x = &v->lines.runs[i];
    CTUI_CELL cell = run_cell(v, x);
    int off = blinked_off(v, x);
    const char *s = v->lines.text + x->off;
    for (size_t k = 0; k < x->len;) {
      int cw;
      size_t c = ctui_utf8_cluster(s + k, x->len - k, NULL, &cw);
      if (c == 0) {
        break;
      }
      int at = col < from ? col
               : col < to ? from + shift + (col - from)
                          : col - line->mq_len + line->mq_w;
      int lo = col >= from && col < to ? from : 0;
      int hi = col >= from && col < to ? win_to : w;
      if (at >= lo && at + cw <= hi && at + cw <= w) {
        if (off) {
          blank(self, comp, r, at, w, s + k, c, &cell);
        } else {
          ctui_widget_puts_cell(self, comp, r, at, s + k, c, &cell);
        }
      }
      col += cw;
      k += c;
    }
  }
}

void ctui_wm_markup_view_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_markup_view_draw(self->widget_data, self, comp);
}

int ctui_wm_markup_view_ready(CTUI_WM_MARKUP_VIEW *v, const CTUI_WIDGET *self) {
  if (v->doc == NULL || self->w < 1) {
    return -1;
  }
  const CTUI_STYLE *st = ctui_style_of(v->style);
  /* a scrollbar takes the last column: laid out a column narrower when
   * the whole width holds more than the pane shows */
  int can = self->w > 1 && self->h > 0 && st->control && !v->nobar;
  if (v->laid_controls != v->controls) {
    v->width = 0; /* chips or box drawing: laid out again */
  }
  if (v->width != self->w && (!can || v->width != self->w - 1) &&
      lay_out(v, self->w) < 0) {
    return -1;
  }
  if (can && v->width == self->w && v->lines.nlines > self->h &&
      lay_out(v, self->w - 1) < 0) {
    return -1;
  }
  if (v->width == self->w - 1 && (!can || v->lines.nlines <= self->h) &&
      lay_out(v, self->w) < 0) {
    return -1;
  }
  return 0;
}

void ctui_wm_markup_view_draw(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                              CTUI_COMPOSITOR *comp) {
  if (ctui_wm_markup_view_ready(v, self) != 0) {
    return;
  }
  const CTUI_STYLE *st = ctui_style_of(v->style);
  int w = v->width;
  v->bar_shown = w < self->w;
  v->page = self->h;
  scroll_to(v, v->top);
  if (v->roles) {
    CTUI_CELL paper = v->roles[CTUI_WM_MARKUP_TEXT];
    paper.attr = 0;
    for (int r = 0; r < self->h; r++) {
      for (int c = 0; c < w; c++) {
        ctui_widget_putc_cell(self, comp, r, c, ' ', &paper);
      }
    }
  }
  v->nctls = 0;
  v->moving = 0;
  for (int r = 0; r < self->h && v->top + r < v->lines.nlines; r++) {
    const CTUI_WM_MARKUP_LINE *line = &v->lines.lines[v->top + r];
    int col = 0;
    if (line->marquee && v->clock_ms) {
      marquee_line(v, self, comp, r, line, w);
      continue;
    }
    for (uint32_t i = line->run; i < line->run + line->nrun; i++) {
      const CTUI_WM_MARKUP_RUN *x = &v->lines.runs[i];
      if (v->controls &&
          (x->ctl & CTUI_WM_MARKUP_CTL_KIND) == CTUI_WM_MARKUP_CTL_CHIP &&
          !(x->ctl & CTUI_WM_MARKUP_CTL_EDGE)) {
        /* a chip's text as it is, over the frame (a selected link's
         * highlight over it) */
        CTUI_CELL cell = run_cell(v, x);
        if (!selected(v, x) && !(x->bg && v->panels[x->bg])) {
          bare(&cell);
        }
        int end =
            draw(self, comp, r, col, w, v->lines.text + x->off, x->len, &cell);
        ctl_at(v, x, i > line->run ? x - 1 : NULL, r, col, end);
        col = end;
        continue;
      }
      if (v->controls && x->ctl) {
        int off =
            x->role == CTUI_WM_MARKUP_DIM || (x->ctl & CTUI_WM_MARKUP_CTL_OFF);
        CTUI_CELL cell = ctui_wm_markup_view_cell(
            v, off ? CTUI_WM_MARKUP_DIM : CTUI_WM_MARKUP_CONTROL);
        run_attr(v, x, &cell);
        bare(&cell);
        const char *s = v->lines.text + x->off;
        int end = x->ctl & CTUI_WM_MARKUP_CTL_EDGE
                      ? blank(self, comp, r, col, w, s, x->len, &cell)
                      : draw(self, comp, r, col, w, s, x->len, &cell);
        ctl_at(v, x, i > line->run ? x - 1 : NULL, r, col, end);
        int kind = x->ctl & CTUI_WM_MARKUP_CTL_KIND;
        int box = kind == CTUI_WM_MARKUP_CTL_CHECK ||
                  kind == CTUI_WM_MARKUP_CTL_RADIO;
        const CTUI_WM_MARKUP_RUN *nx =
            i + 1 < line->run + line->nrun ? x + 1 : NULL;
        if (focused(v, x) && box && v->nctls &&
            !(nx && nx->link == x->link && !nx->ctl)) {
          /* a box without its label after it: the focus is its own */
          v->ctls[v->nctls - 1].ctl |= CTUI_WM_MARKUP_CTL_SEL;
        } else if (focused(v, x) && !(x->ctl & CTUI_WM_MARKUP_CTL_EDGE)) {
          /* the selected control (form.c's links): 95's focus rectangle
           * round its label */
          focus_at(v, r, col, end, cell_fg(&cell), 0);
        }
        col = end;
        continue;
      }
      if (focused(v, x)) {
        /* the selected link in its colours, a focus rectangle under it */
        CTUI_CELL cell = ctui_wm_markup_view_cell(v, link_role(v, x));
        run_attr(v, x, &cell);
        uint32_t ground =
            x->bg && x->bg < CTUI_WM_CSS_PANELS ? v->panels[x->bg] : 0;
        uint32_t ink = cell_fg(&cell);
        bare(&cell);
        int end =
            draw(self, comp, r, col, w, v->lines.text + x->off, x->len, &cell);
        focus_at(v, r, col, end, ink, ground);
        col = end;
        continue;
      }
      CTUI_CELL cell = run_cell(v, x);
      col = blinked_off(v, x) ? blank(self, comp, r, col, w,
                                      v->lines.text + x->off, x->len, &cell)
                              : draw(self, comp, r, col, w,
                                     v->lines.text + x->off, x->len, &cell);
    }
    if (line->fill) {
      CTUI_CELL cell = ctui_wm_markup_view_cell(v, line->fill);
      for (; col < w; col++) {
        ctui_widget_putc_cell(self, comp, r, col, ' ', &cell);
      }
    }
  }
  if (v->controls) {
    bare_frames(v, self, comp, w);
    pictures(v, self, comp, w);
  }
  if (v->bar_shown) {
    ctui_scrollbar_render(self, comp, st, 0, w, self->h, v->lines.nlines,
                          self->h, v->top);
  }
}
