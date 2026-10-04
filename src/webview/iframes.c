/* ctui-web's iframes drawn in their boxes (iframes.h). */
#define _GNU_SOURCE

#include "webview/iframes.h"

#include "webview/pagectl.h"
#include "widgets/drawn.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the most iframes drawn: the rest are link lines */
#define MAX_IFRAMES 8

typedef struct {
  CTUI_WM_PAGE page;
  CTUI_WIDGET w; /* where it was last drawn (screen cells), 0 x 0 none */
  CTUI_WM_DRAWN_UNDER under;
  int loaded; /* its first page came (or failed): judged once */
  int text;   /* empty or failed: its link line instead */
} IFRAME;

static CTUI_WM_PANES_OPS g_ops;
static IFRAME *g_f;
static int g_n, g_focus = -1;
/* what they were made for: the top page's document */
static const char *g_of_body, *g_of_url;

void ctui_wm_iframes_init(const CTUI_WM_PANES_OPS *ops) { g_ops = *ops; }

void ctui_wm_iframes_restyle(void) {
  for (int i = 0; i < g_n; i++) {
    ctui_wm_page_restyle(&g_f[i].page);
  }
}

static void drop(void) {
  for (int i = 0; i < g_n; i++) {
    ctui_wm_drawn_under_clear(&g_f[i].under);
    free(g_f[i].under.put);
    free(g_f[i].under.next);
    ctui_wm_page_free(&g_f[i].page);
  }
  free(g_f);
  g_f = NULL;
  g_n = 0;
  g_focus = -1;
}

void ctui_wm_iframes_free(void) {
  drop();
  g_of_body = g_of_url = NULL;
}

/* a link of an iframe's aimed elsewhere than itself: the top page */
static int aim(void *ctx, const char *url, const char *target) {
  (void)ctx;
  if (!strcasecmp(target, "_self") || !g_ops.top) {
    return 0;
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
  if (top->cur.body != g_of_body || top->cur.url != g_of_url) {
    changed = g_n != 0;
    drop();
    g_of_body = top->cur.body;
    g_of_url = top->cur.url;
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
      const char *src = im[nth_iframe(top->view.doc, k)].src;
      if (ctui_wm_page_resolve(top, src, url, sizeof url) != 0 ||
          !ctui_wm_page_may_load(top, url) ||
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
  for (int i = 0, k = 0; i < nim; i++) {
    if (!im[i].iframe) {
      continue;
    }
    if (im[i].iframe == CTUI_WM_MARKUP_IFRAME_BOX &&
        (k >= g_n || g_f[k].text)) {
      ctui_wm_markup_iframe_text(top->view.doc, i);
      relaid = 1;
    }
    k++;
  }
  if (relaid) {
    ctui_wm_markup_view_relayout(&top->view);
  }
  if (g_f && g_focus >= 0 && g_f[g_focus].text) {
    g_focus = -1;
  }
  return changed || relaid;
}

void ctui_wm_iframes_draw(CTUI_WM_PAGE *top, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, uint32_t paper,
                          long long clock_ms) {
  const CTUI_WM_MARKUP_VIEW *v = &top->view;
  for (int k = 0; k < g_n; k++) {
    IFRAME *f = &g_f[k];
    f->w.x = f->w.y = f->w.w = f->w.h = 0;
    int img = f->text ? -1 : nth_iframe(v->doc, k);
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
      ctui_wm_drawn_under_clear(&f->under);
      continue;
    }
    f->w.x = self->x + box->col;
    f->w.y = self->y + first - v->top;
    f->w.w = cols;
    f->w.h = last - first + 1;
    ctui_widget_init(&f->w, comp);
    CTUI_WM_PAGE *p = &f->page;
    p->view.clock_ms = clock_ms;
    if (p->view.doc) {
      ctui_wm_page_settle(p);
      /* the box's top scrolled away: the page's from as far down */
      int top_was = p->view.top;
      p->view.top += first - box->first;
      ctui_wm_pagectl_draw(&p->view, &f->w, comp, &f->under, paper);
      p->view.top = top_was;
      continue;
    }
    ctui_wm_drawn_under_clear(&f->under);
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
        *w = &f->w;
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
