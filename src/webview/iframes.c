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

typedef struct CTUI_WM_IFRAME {
  CTUI_WM_IFRAMES *of;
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

void ctui_wm_iframes_init(CTUI_WM_IFRAMES *fr, const CTUI_WM_PANES_OPS *ops) {
  memset(fr, 0, sizeof *fr);
  fr->ops = *ops;
  fr->focus = -1;
}

void ctui_wm_iframes_restyle(CTUI_WM_IFRAMES *fr) {
  for (int i = 0; i < fr->n; i++) {
    ctui_wm_page_restyle(&fr->f[i].page);
  }
}

static void drop(CTUI_WM_IFRAMES *fr) {
  for (int i = 0; i < fr->n; i++) {
    free(fr->f[i].src);
    ctui_wm_scripts_slot_drop(&fr->f[i].scripts);
    ctui_drawn_under_clear(&fr->f[i].under);
    free(fr->f[i].under.put);
    free(fr->f[i].under.next);
    ctui_wm_page_free(&fr->f[i].page);
  }
  free(fr->f);
  fr->f = NULL;
  fr->n = 0;
  fr->focus = -1;
  fr->made++;
}

void ctui_wm_iframes_hide(CTUI_WM_IFRAMES *fr) {
  for (int i = 0; i < fr->n; i++) {
    ctui_drawn_under_clear(&fr->f[i].under);
  }
}

void ctui_wm_iframes_free(CTUI_WM_IFRAMES *fr) {
  drop(fr);
  fr->of_body = fr->of_url = NULL;
}

/* a link of an iframe's aimed elsewhere than itself: the top page, or a
 * window of its own (_blank) */
static int aim(void *ctx, const char *url, const char *target) {
  CTUI_WM_IFRAMES *fr = ((IFRAME *)ctx)->of;
  if (!strcasecmp(target, "_self") || !fr->ops.top) {
    return 0;
  }
  if (!strcasecmp(target, "_blank") && fr->ops.blank) {
    fr->ops.blank(fr->ops.ctx, url);
    return 1;
  }
  fr->ops.top(fr->ops.ctx, url);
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
static int frame_of(CTUI_WM_IFRAMES *fr, const CTUI_WM_MARKUP *m, int i) {
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = m ? ctui_wm_markup_images(m, &im) : 0;
  if (i < 0 || i >= n || !im[i].iframe || !im[i].src) {
    return -1;
  }
  int same = same_before(m, i);
  for (int k = 0; k < fr->n; k++) {
    if (fr->f[k].src && !strcmp(fr->f[k].src, im[i].src) &&
        fr->f[k].same == same) {
      return k;
    }
  }
  return -1;
}

/* frame k's picture (its box) in m, -1 none: not laid out there */
static int img_of(CTUI_WM_IFRAMES *fr, const CTUI_WM_MARKUP *m, int k) {
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = m ? ctui_wm_markup_images(m, &im) : 0;
  const IFRAME *f = &fr->f[k];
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

int ctui_wm_iframes_sync(CTUI_WM_IFRAMES *fr, CTUI_WM_PAGE *top) {
  int changed = 0;
  if (top->cur.body != fr->of_body || top->cur.url != fr->of_url ||
      top->reader != fr->of_reader || top->scripted != fr->of_scripted) {
    changed = fr->n != 0;
    drop(fr);
    fr->of_body = top->cur.body;
    fr->of_url = top->cur.url;
    fr->of_reader = top->reader;
    /* its scripts let run: shown whole, other iframes than the reader's */
    fr->of_scripted = top->scripted;
    snprintf(fr->top_url, sizeof fr->top_url, "%s",
             top->cur.url ? top->cur.url : "");
    int n = 0;
    while (top->iframes && !top->source && top->view.doc &&
           nth_iframe(top->view.doc, n) >= 0) {
      n++;
    }
    n = n > MAX_IFRAMES ? MAX_IFRAMES : n;
    fr->f = n ? calloc((size_t)n, sizeof *fr->f) : NULL;
    const CTUI_WM_MARKUP_IMAGE *im = NULL;
    if (fr->f) {
      ctui_wm_markup_images(top->view.doc, &im);
    }
    for (int k = 0; fr->f && im && k < n; k++) {
      IFRAME *f = &fr->f[fr->n++];
      f->of = fr;
      f->w = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
      ctui_wm_page_init(&f->page, fr->ops.fx);
      if (fr->ops.setup) {
        fr->ops.setup(fr->ops.ctx, &f->page);
      }
      f->page.reader = 0; /* a framed page is shown whole */
      f->page.aim = aim;
      f->page.aim_ctx = f;
      char url[4096];
      int i = nth_iframe(top->view.doc, k);
      const char *src = im[i].src;
      f->src = src ? strdup(src) : NULL;
      f->same = same_before(top->view.doc, i);
      /* one the lists block: its stand-in in the box */
      char rule[256] = "";
      int shown = -1;
      if (ctui_wm_page_resolve(top, src, url, sizeof url) == 0) {
        if (ctui_wm_page_may_load_why(top, url, CTUI_WM_FILTER_SUBDOCUMENT,
                                      rule, sizeof rule)) {
          shown = ctui_wm_page_open(&f->page, url);
        } else if (rule[0]) {
          shown = ctui_wm_page_frame_blocked(&f->page, url, rule);
          f->loaded = !shown; /* shown at once, nothing to wait for */
        }
      }
      if (shown != 0) {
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
                ? frame_of(fr, top->view.doc, i)
                : 0;
    if (im[i].iframe == CTUI_WM_MARKUP_IFRAME_BOX && (k < 0 || fr->f[k].text)) {
      ctui_wm_markup_iframe_text(top->view.doc, i);
      relaid = 1;
    }
  }
  if (relaid) {
    ctui_wm_markup_view_relayout(&top->view);
  }
  if (fr->f && fr->focus >= 0 && fr->f[fr->focus].text) {
    fr->focus = -1;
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

void ctui_wm_iframes_draw(CTUI_WM_IFRAMES *fr, CTUI_WM_PAGE *top,
                          CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          uint32_t paper, long long clock_ms) {
  const CTUI_WM_MARKUP_VIEW *v = &top->view;
  for (int k = 0; k < fr->n; k++) {
    IFRAME *f = &fr->f[k];
    f->w.x = f->w.y = f->w.w = f->w.h = 0;
    int img = f->text ? -1 : img_of(fr, v->doc, k);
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
      if (k == fr->focus) {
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

CTUI_WM_PAGE *ctui_wm_iframes_focus(CTUI_WM_IFRAMES *fr, CTUI_WIDGET **w) {
  if (fr->focus < 0) {
    return NULL;
  }
  if (w) {
    *w = &fr->f[fr->focus].w;
  }
  return &fr->f[fr->focus].page;
}

int ctui_wm_iframes_cycle(CTUI_WM_IFRAMES *fr, int dir) {
  int shown = 0;
  for (int i = 0; i < fr->n; i++) {
    shown += fr->f[i].w.w > 0 && fr->f[i].w.h > 0;
  }
  if (!shown) {
    fr->focus = -1;
    return 0;
  }
  /* -1 (the page), 0 .. n - 1 round, skipping those not shown */
  for (int k = 0; k <= fr->n; k++) {
    fr->focus += dir < 0 ? -1 : 1;
    fr->focus = fr->focus < -1       ? fr->n - 1
                : fr->focus >= fr->n ? -1
                                     : fr->focus;
    if (fr->focus < 0 ||
        (fr->f[fr->focus].w.w > 0 && fr->f[fr->focus].w.h > 0)) {
      break;
    }
  }
  return 1;
}

CTUI_WM_PAGE *ctui_wm_iframes_at(CTUI_WM_IFRAMES *fr, int row, int col,
                                 CTUI_WIDGET **w, int focus) {
  for (int i = 0; i < fr->n; i++) {
    IFRAME *f = &fr->f[i];
    if (f->w.w > 0 && f->w.h > 0 && ctui_widget_contains(&f->w, row, col)) {
      if (focus) {
        fr->focus = i;
      }
      if (w) {
        /* a click on its page's row as drawn: from the box's real top */
        *w = &f->hit;
      }
      return &f->page;
    }
  }
  if (focus) {
    fr->focus = -1;
  }
  return NULL;
}

const char *ctui_wm_iframes_name(const CTUI_WM_IFRAMES *fr) {
  return fr->focus >= 0 ? fr->f[fr->focus].page.title : "";
}

int ctui_wm_iframes_take(CTUI_WM_IFRAMES *fr, CTUI_WM_FETCHED *r) {
  for (int i = 0; i < fr->n; i++) {
    CTUI_WM_PAGE *p = &fr->f[i].page;
    if (!ctui_wm_page_take(p, r)) {
      continue;
    }
    if (!fr->f[i].loaded && !p->job) {
      /* its first page: nothing to show (a script's), or not one at all */
      fr->f[i].loaded = 1;
      fr->f[i].text = !p->cur.body || p->err[0] || empty(p->view.doc);
    }
    return 1;
  }
  return 0;
}

int ctui_wm_iframes_loading(CTUI_WM_IFRAMES *fr, long long *got,
                            long long *total) {
  int n = 0;
  for (int i = 0; i < fr->n; i++) {
    long long g = 0, t = 0;
    n += ctui_wm_page_loading(&fr->f[i].page, &g, &t);
    *got += g;
    *total += t;
  }
  return n;
}

int ctui_wm_iframes_moving(const CTUI_WM_IFRAMES *fr) {
  for (int i = 0; i < fr->n; i++) {
    if (!fr->f[i].text && fr->f[i].page.view.moving) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_iframes_stop(CTUI_WM_IFRAMES *fr) {
  for (int i = 0; i < fr->n; i++) {
    ctui_wm_page_stop_all(&fr->f[i].page);
  }
}

/* --- their scripts (web v2 set 4) --- */

int ctui_wm_iframes_scripts_waiting(CTUI_WM_IFRAMES *fr,
                                    CTUI_WM_SCRIPT_SITES *sites) {
  int n = 0;
  for (int i = 0; i < fr->n; i++) {
    n += fr->f[i].loaded &&
         ctui_wm_scripts_slot_judge(&fr->f[i].scripts, &fr->f[i].page,
                                    fr->top_url, sites);
  }
  return n;
}

const char *ctui_wm_iframes_scripts_asks(const CTUI_WM_IFRAMES *fr) {
  for (int i = 0; i < fr->n; i++) {
    const char *site = ctui_wm_scripts_slot_asks(&fr->f[i].scripts);
    if (site) {
      return site;
    }
  }
  return NULL;
}

void ctui_wm_iframes_scripts_decide(CTUI_WM_IFRAMES *fr, const char *site,
                                    int yes, const CTUI_WM_SCRIPT_OPS *ops,
                                    const CTUI_WM_SCRIPT_UI *ui) {
  unsigned made = fr->made;
  for (int i = 0; i < fr->n && fr->made == made; i++) {
    CTUI_WM_SCRIPTS_SLOT *s = &fr->f[i].scripts;
    const char *asks = ctui_wm_scripts_slot_asks(s);
    if (s->are == CTUI_WM_SCRIPTS_WAITING &&
        (site ? asks && !strcmp(asks, site) : !asks)) {
      ctui_wm_scripts_slot_decide(s, &fr->f[i].page, yes, ops, ui);
    }
  }
}

int ctui_wm_iframes_scripts_allowed(const CTUI_WM_IFRAMES *fr) {
  for (int i = 0; i < fr->n; i++) {
    if (ctui_wm_scripts_slot_allowed(&fr->f[i].scripts)) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_iframes_scripts_start(CTUI_WM_IFRAMES *fr,
                                   const CTUI_WM_SCRIPT_OPS *ops,
                                   const CTUI_WM_SCRIPT_UI *ui) {
  unsigned made = fr->made;
  for (int i = 0; i < fr->n && fr->made == made; i++) {
    if (ctui_wm_scripts_slot_allowed(&fr->f[i].scripts)) {
      ctui_wm_scripts_slot_decide(&fr->f[i].scripts, &fr->f[i].page, 1, ops,
                                  ui);
    }
  }
}

void ctui_wm_iframes_scripts_tick(CTUI_WM_IFRAMES *fr, long long now_ms,
                                  int *fired) {
  unsigned made = fr->made;
  for (int i = 0; i < fr->n && fr->made == made; i++) {
    ctui_wm_scripts_slot_tick(&fr->f[i].scripts, &fr->f[i].page, now_ms, fired);
  }
}

void ctui_wm_iframes_scripts_resized(CTUI_WM_IFRAMES *fr) {
  unsigned made = fr->made;
  for (int i = 0; i < fr->n && fr->made == made; i++) {
    ctui_wm_scripts_slot_resized(&fr->f[i].scripts);
  }
}

int ctui_wm_iframes_scripts_running(const CTUI_WM_IFRAMES *fr) {
  for (int i = 0; i < fr->n; i++) {
    if (ctui_wm_scripts_slot_running(&fr->f[i].scripts)) {
      return 1;
    }
  }
  return 0;
}

long ctui_wm_iframes_scripts_next_ms(const CTUI_WM_IFRAMES *fr,
                                     long long now_ms) {
  long next = -1;
  for (int i = 0; i < fr->n; i++) {
    long w = ctui_wm_scripts_slot_next_ms(&fr->f[i].scripts, now_ms);
    next = w >= 0 && (next < 0 || w < next) ? w : next;
  }
  return next;
}
