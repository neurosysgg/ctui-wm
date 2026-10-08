/* ctui-web's iframes drawn in their boxes (iframes.h). */
#define _GNU_SOURCE

#include "webview/iframes.h"

#include "look/drawn.h"
#include "web/filter.h"
#include "webview/pagectl.h"
#include "webview/scripts.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the most iframes drawn: the rest are link lines */
#define MAX_IFRAMES 8

typedef struct {
  CTUI_WM_PAGE page;
  CTUI_WIDGET w; /* where it was last drawn (screen cells), 0 x 0 none */
  /* the same, its box's rows scrolled away above the screen counted in
   * (they're its page's first rows): what the pointer is matched on */
  CTUI_WIDGET hit;
  CTUI_DRAWN_UNDER under;
  int loaded; /* its first page came (or failed): judged once */
  int text;   /* empty or failed: its link line instead */
  CTUI_WM_SCRIPTS_SLOT scripts; /* web v2 set 4 */
  /* its <iframe>'s src as written, and which of the iframes naming it
   * it is (0 the first): how its box is found in the page's layout,
   * which may show other iframes than when it was made (a restyle at
   * another width: @media) */
  char *src;
  int same;
} IFRAME;

static CTUI_WM_PANES_OPS g_ops;
static IFRAME *g_f;
static int g_n, g_focus = -1;
/* frames made anew (drop()): a loop running a frame's scripts stops when
 * a dialog of theirs let the top page move on meanwhile */
static unsigned g_made;
/* what they were made for: the top page's document, and whether it was
 * shown in reader mode (its iframes are others then: none, often) */
static const char *g_of_body, *g_of_url;
static int g_of_reader, g_of_scripted;
/* the top page's address, kept: whose site its frames' scripts are
 * judged by */
static char g_top_url[4096];

void ctui_wm_iframes_init(const CTUI_WM_PANES_OPS *ops) { g_ops = *ops; }

void ctui_wm_iframes_restyle(void) {
  for (int i = 0; i < g_n; i++) {
    ctui_wm_page_restyle(&g_f[i].page);
  }
}

static void drop(void) {
  for (int i = 0; i < g_n; i++) {
    free(g_f[i].src);
    ctui_wm_scripts_slot_drop(&g_f[i].scripts);
    ctui_drawn_under_clear(&g_f[i].under);
    free(g_f[i].under.put);
    free(g_f[i].under.next);
    ctui_wm_page_free(&g_f[i].page);
  }
  free(g_f);
  g_f = NULL;
  g_n = 0;
  g_focus = -1;
  g_made++;
}

void ctui_wm_iframes_free(void) {
  drop();
  g_of_body = g_of_url = NULL;
}

/* a link of an iframe's aimed elsewhere than itself: the top page, or a
 * window of its own (_blank) */
static int aim(void *ctx, const char *url, const char *target) {
  (void)ctx;
  if (!strcasecmp(target, "_self") || !g_ops.top) {
    return 0;
  }
  if (!strcasecmp(target, "_blank") && g_ops.blank) {
    g_ops.blank(url);
    return 1;
  }
  g_ops.top(url);
  return 1;
}

/* the index in m's pictures of its k-th iframe, -1 none */
static int nth_iframe(const CTUI_WM_MARKUP *m, int k) {
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = m ? ctui_wm_markup_images(m, &im) : 0;
  for (int i = 0; i < n; i++) {
    if (im[i].iframe && k-- == 0) {
      return i;
    }
  }
  return -1;
}

/* how many iframes of m before picture i have the same src */
static int same_before(const CTUI_WM_MARKUP *m, int i) {
  const CTUI_WM_MARKUP_IMAGE *im;
  ctui_wm_markup_images(m, &im);
  int n = 0;
  for (int k = 0; k < i; k++) {
    n +=
        im[k].iframe && im[i].src && im[k].src && !strcmp(im[k].src, im[i].src);
  }
  return n;
}

/* the frame made for m's picture i (an iframe), -1 none */
static int frame_of(const CTUI_WM_MARKUP *m, int i) {
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = m ? ctui_wm_markup_images(m, &im) : 0;
  if (i < 0 || i >= n || !im[i].iframe || !im[i].src) {
    return -1;
  }
  int same = same_before(m, i);
  for (int k = 0; k < g_n; k++) {
    if (g_f[k].src && !strcmp(g_f[k].src, im[i].src) && g_f[k].same == same) {
      return k;
    }
  }
  return -1;
}

/* frame k's picture (its box) in m, -1 none: not laid out there */
static int img_of(const CTUI_WM_MARKUP *m, int k) {
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = m ? ctui_wm_markup_images(m, &im) : 0;
  const IFRAME *f = &g_f[k];
  for (int i = 0, same = 0; f->src && i < n; i++) {
    if (im[i].iframe && im[i].src && !strcmp(im[i].src, f->src) &&
        same++ == f->same) {
      return i;
    }
  }
  return -1;
}

/* 1 if m shows nothing: no run with a letter in it */
static int empty(const CTUI_WM_MARKUP *m) {
  CTUI_WM_MARKUP_LINES l = {0};
  if (!m || ctui_wm_markup_layout(m, 60, &l) != 0) {
    return 1;
  }
  int none = 1;
  for (size_t r = 0; r < l.nruns && none; r++) {
    for (uint32_t i = 0; i < l.runs[r].len && none; i++) {
      unsigned char c = (unsigned char)l.text[l.runs[r].off + i];
      none = c == ' ' || c == '\t' || c == '\n';
    }
  }
  ctui_wm_markup_lines_free(&l);
  return none;
}

int ctui_wm_iframes_sync(CTUI_WM_PAGE *top) {
  int changed = 0;
  if (top->cur.body != g_of_body || top->cur.url != g_of_url ||
      top->reader != g_of_reader || top->scripted != g_of_scripted) {
    changed = g_n != 0;
    drop();
    g_of_body = top->cur.body;
    g_of_url = top->cur.url;
    g_of_reader = top->reader;
    /* its scripts let run: shown whole, other iframes than the reader's */
    g_of_scripted = top->scripted;
    snprintf(g_top_url, sizeof g_top_url, "%s",
             top->cur.url ? top->cur.url : "");
    int n = 0;
    while (top->iframes && !top->source && top->view.doc &&
           nth_iframe(top->view.doc, n) >= 0) {
      n++;
    }
    n = n > MAX_IFRAMES ? MAX_IFRAMES : n;
    g_f = n ? calloc((size_t)n, sizeof *g_f) : NULL;
    const CTUI_WM_MARKUP_IMAGE *im = NULL;
    if (g_f) {
      ctui_wm_markup_images(top->view.doc, &im);
    }
    for (int k = 0; g_f && im && k < n; k++) {
      IFRAME *f = &g_f[g_n++];
      f->w = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
      ctui_wm_page_init(&f->page, g_ops.fx);
      if (g_ops.setup) {
        g_ops.setup(&f->page);
      }
      f->page.reader = 0; /* a framed page is shown whole */
      f->page.aim = aim;
      f->page.aim_ctx = f;
      char url[4096];
      int i = nth_iframe(top->view.doc, k);
      const char *src = im[i].src;
      f->src = src ? strdup(src) : NULL;
      f->same = same_before(top->view.doc, i);
      if (ctui_wm_page_resolve(top, src, url, sizeof url) != 0 ||
          !ctui_wm_page_may_load(top, url, CTUI_WM_FILTER_SUBDOCUMENT) ||
          ctui_wm_page_open(&f->page, url) != 0) {
        f->loaded = f->text = 1;
      }
    }
  }
  /* those gone to their link lines (and those past the first few): so in
   * the document shown, which may be a new parse of the same page */
  int relaid = 0;
  const CTUI_WM_MARKUP_IMAGE *im;
  int nim = top->iframes && top->view.doc
                ? ctui_wm_markup_images(top->view.doc, &im)
                : 0;
  for (int i = 0; i < nim; i++) {
    int k = im[i].iframe == CTUI_WM_MARKUP_IFRAME_BOX
                ? frame_of(top->view.doc, i)
                : 0;
    if (im[i].iframe == CTUI_WM_MARKUP_IFRAME_BOX && (k < 0 || g_f[k].text)) {
      ctui_wm_markup_iframe_text(top->view.doc, i);
      relaid = 1;
    }
  }
  if (relaid) {
    ctui_wm_markup_view_relayout(&top->view);
  }
  if (g_f && g_focus >= 0 && g_f[g_focus].text) {
    g_focus = -1;
  }
  return changed || relaid;
}

/* a Wikidot [[html]] block's box as high as its page is long, as
 * Wikidot's own script (which isn't run) makes it: no scrolling inside.
 * Its page laid out at the box's width now: top laid out again when that
 * changes the box */
static void fit(CTUI_WM_PAGE *top, int img, const CTUI_WM_MARKUP_FRAME *box,
                const CTUI_WM_PAGE *p) {
  int rows = p->view.lines.nlines;
  if (!p->view.nobar || !p->view.width || rows <= 0 ||
      rows == box->last - box->first + 1) {
    return;
  }
  ctui_wm_markup_iframe_rows(top->view.doc, img, rows);
  ctui_wm_markup_view_relayout(&top->view);
}

/* the frame with the keys says so in its top right corner, in the
 * selected link's colours: they don't go to the page round it (w gives
 * them on, a click outside back) */
static void focus_tag(IFRAME *f, CTUI_COMPOSITOR *comp) {
  static const char *const tags[] = {" ◆ keys here · w ", " ◆ keys ", "◆"};
  CTUI_CELL c = ctui_wm_markup_view_cell(&f->page.view, CTUI_WM_MARKUP_SEL);
  for (int i = 0; i < 3; i++) {
    int n = ctui_utf8_width(tags[i]);
    /* left of its scrollbar, room for a few columns of the page */
    int at = f->w.w - n - (f->page.view.bar_shown ? 1 : 0);
    if (at >= (i < 2 ? 4 : 0)) {
      ctui_widget_puts_cell(&f->w, comp, 0, at, tags[i], strlen(tags[i]), &c);
      return;
    }
  }
}

void ctui_wm_iframes_draw(CTUI_WM_PAGE *top, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, uint32_t paper,
                          long long clock_ms) {
  const CTUI_WM_MARKUP_VIEW *v = &top->view;
  for (int k = 0; k < g_n; k++) {
    IFRAME *f = &g_f[k];
    f->w.x = f->w.y = f->w.w = f->w.h = 0;
    int img = f->text ? -1 : img_of(v->doc, k);
    const CTUI_WM_MARKUP_FRAME *box = NULL;
    for (int i = 0; img >= 0 && i < v->lines.nframes && !box; i++) {
      const CTUI_WM_MARKUP_FRAME *b = &v->lines.frames[i];
      box = b->style == CTUI_WM_MARKUP_FRAME_IMAGE && b->img == img ? b : NULL;
    }
    /* its rows shown: the box's, less what's scrolled past */
    int first = box ? (box->first > v->top ? box->first : v->top) : 0;
    int last = box ? (box->last < v->top + self->h - 1 ? box->last
                                                       : v->top + self->h - 1)
                   : -1;
    int cols =
        box ? (box->col + box->cols > self->w ? self->w - box->col : box->cols)
            : 0;
    if (!box || last < first || cols <= 0) {
      ctui_drawn_under_clear(&f->under);
      continue;
    }
    f->w.x = self->x + box->col;
    f->w.y = self->y + first - v->top;
    f->w.w = cols;
    f->w.h = last - first + 1;
    ctui_widget_init(&f->w, comp);
    f->hit = f->w;
    f->hit.y -= first - box->first;
    f->hit.h += first - box->first;
    CTUI_WM_PAGE *p = &f->page;
    p->view.clock_ms = clock_ms;
    if (p->view.doc) {
      ctui_wm_page_settle(p);
      /* a Wikidot [[html]] block is as long as its page (fit()): no
       * scrollbar in it, partly shown or not */
      p->view.nobar = p->cur.url && ctui_wm_scripts_wikidot_block(p->cur.url);
      /* laid out first (a restyle left it to the draw): the place it keeps
       * is what's moved past the box's hidden rows */
      ctui_wm_markup_view_ready(&p->view, &f->w);
      /* the box's top scrolled away: the page's from as far down */
      int top_was = p->view.top;
      p->view.top += first - box->first;
      ctui_wm_pagectl_draw(&p->view, &f->w, comp, &f->under, paper);
      p->view.top = top_was;
      if (k == g_focus) {
        focus_tag(f, comp);
      }
      fit(top, img, box, p);
      continue;
    }
    ctui_drawn_under_clear(&f->under);
    CTUI_CELL blank = ctui_wm_markup_view_cell(&p->view, 0);
    for (int r = 0; r < f->w.h; r++) {
      for (int c = 0; c < f->w.w; c++) {
        ctui_widget_puts_cell(&f->w, comp, r, c, " ", 1, &blank);
      }
    }
    const char *s = p->job ? "fetching…" : p->err;
    if (s[0] && first == box->first && f->w.w > 2) {
      ctui_widget_puts_cell(&f->w, comp, 0, 1, s, strlen(s), &blank);
    }
  }
}

CTUI_WM_PAGE *ctui_wm_iframes_focus(CTUI_WIDGET **w) {
  if (g_focus < 0) {
    return NULL;
  }
  if (w) {
    *w = &g_f[g_focus].w;
  }
  return &g_f[g_focus].page;
}

int ctui_wm_iframes_cycle(int dir) {
  int shown = 0;
  for (int i = 0; i < g_n; i++) {
    shown += g_f[i].w.w > 0 && g_f[i].w.h > 0;
  }
  if (!shown) {
    g_focus = -1;
    return 0;
  }
  /* -1 (the page), 0 .. g_n - 1 round, skipping those not shown */
  for (int k = 0; k <= g_n; k++) {
    g_focus += dir < 0 ? -1 : 1;
    g_focus = g_focus < -1 ? g_n - 1 : g_focus >= g_n ? -1 : g_focus;
    if (g_focus < 0 || (g_f[g_focus].w.w > 0 && g_f[g_focus].w.h > 0)) {
      break;
    }
  }
  return 1;
}

CTUI_WM_PAGE *ctui_wm_iframes_at(int row, int col, CTUI_WIDGET **w, int focus) {
  for (int i = 0; i < g_n; i++) {
    IFRAME *f = &g_f[i];
    if (f->w.w > 0 && f->w.h > 0 && ctui_widget_contains(&f->w, row, col)) {
      if (focus) {
        g_focus = i;
      }
      if (w) {
        /* a click on its page's row as drawn: from the box's real top */
        *w = &f->hit;
      }
      return &f->page;
    }
  }
  if (focus) {
    g_focus = -1;
  }
  return NULL;
}

const char *ctui_wm_iframes_name(void) {
  return g_focus >= 0 ? g_f[g_focus].page.title : "";
}

int ctui_wm_iframes_take(CTUI_WM_FETCHED *r) {
  for (int i = 0; i < g_n; i++) {
    CTUI_WM_PAGE *p = &g_f[i].page;
    if (!ctui_wm_page_take(p, r)) {
      continue;
    }
    if (!g_f[i].loaded && !p->job) {
      /* its first page: nothing to show (a script's), or not one at all */
      g_f[i].loaded = 1;
      g_f[i].text = !p->cur.body || p->err[0] || empty(p->view.doc);
    }
    return 1;
  }
  return 0;
}

int ctui_wm_iframes_loading(long long *got, long long *total) {
  int n = 0;
  for (int i = 0; i < g_n; i++) {
    long long g = 0, t = 0;
    n += ctui_wm_page_loading(&g_f[i].page, &g, &t);
    *got += g;
    *total += t;
  }
  return n;
}

int ctui_wm_iframes_moving(void) {
  for (int i = 0; i < g_n; i++) {
    if (!g_f[i].text && g_f[i].page.view.moving) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_iframes_stop(void) {
  for (int i = 0; i < g_n; i++) {
    ctui_wm_page_stop_all(&g_f[i].page);
  }
}

/* --- their scripts (web v2 set 4) --- */

int ctui_wm_iframes_scripts_waiting(void) {
  int n = 0;
  for (int i = 0; i < g_n; i++) {
    n += g_f[i].loaded &&
         ctui_wm_scripts_slot_judge(&g_f[i].scripts, &g_f[i].page, g_top_url);
  }
  return n;
}

const char *ctui_wm_iframes_scripts_asks(void) {
  for (int i = 0; i < g_n; i++) {
    const char *site = ctui_wm_scripts_slot_asks(&g_f[i].scripts);
    if (site) {
      return site;
    }
  }
  return NULL;
}

void ctui_wm_iframes_scripts_decide(const char *site, int yes,
                                    const CTUI_WM_SCRIPT_OPS *ops,
                                    const CTUI_WM_SCRIPT_UI *ui) {
  unsigned made = g_made;
  for (int i = 0; i < g_n && g_made == made; i++) {
    CTUI_WM_SCRIPTS_SLOT *s = &g_f[i].scripts;
    const char *asks = ctui_wm_scripts_slot_asks(s);
    if (s->are == CTUI_WM_SCRIPTS_WAITING &&
        (site ? asks && !strcmp(asks, site) : !asks)) {
      ctui_wm_scripts_slot_decide(s, &g_f[i].page, yes, ops, ui);
    }
  }
}

int ctui_wm_iframes_scripts_allowed(void) {
  for (int i = 0; i < g_n; i++) {
    if (ctui_wm_scripts_slot_allowed(&g_f[i].scripts)) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_iframes_scripts_start(const CTUI_WM_SCRIPT_OPS *ops,
                                   const CTUI_WM_SCRIPT_UI *ui) {
  unsigned made = g_made;
  for (int i = 0; i < g_n && g_made == made; i++) {
    if (ctui_wm_scripts_slot_allowed(&g_f[i].scripts)) {
      ctui_wm_scripts_slot_decide(&g_f[i].scripts, &g_f[i].page, 1, ops, ui);
    }
  }
}

void ctui_wm_iframes_scripts_tick(long long now_ms, int *fired) {
  unsigned made = g_made;
  for (int i = 0; i < g_n && g_made == made; i++) {
    ctui_wm_scripts_slot_tick(&g_f[i].scripts, &g_f[i].page, now_ms, fired);
  }
}

void ctui_wm_iframes_scripts_resized(void) {
  unsigned made = g_made;
  for (int i = 0; i < g_n && g_made == made; i++) {
    ctui_wm_scripts_slot_resized(&g_f[i].scripts);
  }
}

int ctui_wm_iframes_scripts_running(void) {
  for (int i = 0; i < g_n; i++) {
    if (ctui_wm_scripts_slot_running(&g_f[i].scripts)) {
      return 1;
    }
  }
  return 0;
}

long ctui_wm_iframes_scripts_next_ms(long long now_ms) {
  long next = -1;
  for (int i = 0; i < g_n; i++) {
    long w = ctui_wm_scripts_slot_next_ms(&g_f[i].scripts, now_ms);
    next = w >= 0 && (next < 0 || w < next) ? w : next;
  }
  return next;
}
