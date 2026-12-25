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

void ctui_wm_iframes_init(CTUI_WM_IFRAMES *iframes,
                          const CTUI_WM_PANES_OPS *ops) {
  memset(iframes, 0, sizeof *iframes);
  iframes->ops = *ops;
  iframes->focus = -1;
}

void ctui_wm_iframes_restyle(CTUI_WM_IFRAMES *iframes) {
  for (int i = 0; i < iframes->n; i++) {
    ctui_wm_page_restyle(&iframes->f[i].page);
  }
}

static void drop(CTUI_WM_IFRAMES *iframes) {
  for (int i = 0; i < iframes->n; i++) {
    free(iframes->f[i].src);
    ctui_wm_scripts_slot_drop(&iframes->f[i].scripts);
    ctui_drawn_under_clear(&iframes->f[i].under);
    free(iframes->f[i].under.put);
    free(iframes->f[i].under.next);
    ctui_wm_page_free(&iframes->f[i].page);
  }

  free(iframes->f);
  iframes->f = NULL;
  iframes->n = 0;
  iframes->focus = -1;
  iframes->made++;
}

void ctui_wm_iframes_hide(CTUI_WM_IFRAMES *iframes) {
  for (int i = 0; i < iframes->n; i++) {
    ctui_drawn_under_clear(&iframes->f[i].under);
  }
}

void ctui_wm_iframes_free(CTUI_WM_IFRAMES *iframes) {
  drop(iframes);
  iframes->of_body = iframes->of_url = NULL;
}

/* a link of an iframe's aimed elsewhere than itself: the top page, or a
 * window of its own (_blank) */
static int aim(void *ctx, const char *url, const char *target) {
  CTUI_WM_IFRAMES *iframes = ((IFRAME *)ctx)->of;
  if (!strcasecmp(target, "_self") || !iframes->ops.top) {
    return 0;
  }

  if (!strcasecmp(target, "_blank") && iframes->ops.blank) {
    iframes->ops.blank(iframes->ops.ctx, url);
    return 1;
  }

  iframes->ops.top(iframes->ops.ctx, url);
  return 1;
}

/* the index in `markup`'s pictures of iframe number `nth`, -1 none */
static int nth_iframe(const CMARKUP_MARKUP *markup, int nth) {
  const CMARKUP_IMAGE *image;
  int count = markup ? cmarkup_images(markup, &image) : 0;

  for (int i = 0; i < count; i++) {
    if (image[i].iframe && nth-- == 0) {
      return i;
    }
  }

  return -1;
}

/* how many iframes of `markup` before picture i have the same src */
static int same_before(const CMARKUP_MARKUP *markup, int i) {
  const CMARKUP_IMAGE *image;
  cmarkup_images(markup, &image);

  int count = 0;
  for (int k = 0; k < i; k++) {
    count += image[k].iframe && image[i].src && image[k].src &&
             !strcmp(image[k].src, image[i].src);
  }

  return count;
}

/* the frame made for `markup`'s picture i (an iframe), -1 none */
static int frame_of(CTUI_WM_IFRAMES *iframes, const CMARKUP_MARKUP *markup,
                    int i) {
  const CMARKUP_IMAGE *image;
  int count = markup ? cmarkup_images(markup, &image) : 0;

  if (i < 0 || i >= count || !image[i].iframe || !image[i].src) {
    return -1;
  }

  int same = same_before(markup, i);
  for (int k = 0; k < iframes->n; k++) {
    if (iframes->f[k].src && !strcmp(iframes->f[k].src, image[i].src) &&
        iframes->f[k].same == same) {
      return k;
    }
  }

  return -1;
}

/* frame `slot`'s picture (its box) in `markup`, -1 none: not laid out there */
static int img_of(CTUI_WM_IFRAMES *iframes, const CMARKUP_MARKUP *markup,
                  int slot) {
  const CMARKUP_IMAGE *image;
  int count = markup ? cmarkup_images(markup, &image) : 0;
  const IFRAME *iframe = &iframes->f[slot];

  for (int i = 0, same = 0; iframe->src && i < count; i++) {
    if (image[i].iframe && image[i].src && !strcmp(image[i].src, iframe->src) &&
        same++ == iframe->same) {
      return i;
    }
  }

  return -1;
}

/* 1 if `markup` shows nothing: no run with a letter in it */
static int empty(const CMARKUP_MARKUP *markup) {
  CMARKUP_LINES lines = {0};
  if (!markup || cmarkup_layout(markup, 60, &lines) != 0) {
    return 1;
  }

  int none = 1;
  for (size_t r = 0; r < lines.nruns && none; r++) {
    for (uint32_t i = 0; i < lines.runs[r].len && none; i++) {
      unsigned char ch = (unsigned char)lines.text[lines.runs[r].off + i];
      none = ch == ' ' || ch == '\t' || ch == '\n';
    }
  }

  cmarkup_lines_free(&lines);
  return none;
}

int ctui_wm_iframes_sync(CTUI_WM_IFRAMES *iframes, CTUI_WM_PAGE *top) {
  int changed = 0;
  if (top->cur.body != iframes->of_body || top->cur.url != iframes->of_url ||
      top->reader != iframes->of_reader ||
      top->scripted != iframes->of_scripted) {
    changed = iframes->n != 0;
    drop(iframes);
    iframes->of_body = top->cur.body;
    iframes->of_url = top->cur.url;
    iframes->of_reader = top->reader;
    /* its scripts let run: shown whole, other iframes than the reader's */
    iframes->of_scripted = top->scripted;
    snprintf(iframes->top_url, sizeof iframes->top_url, "%s",
             top->cur.url ? top->cur.url : "");
    int count = 0;

    while (top->iframes && !top->source && top->view.doc &&
           nth_iframe(top->view.doc, count) >= 0) {
      count++;
    }

    count = count > MAX_IFRAMES ? MAX_IFRAMES : count;
    iframes->f = count ? calloc((size_t)count, sizeof *iframes->f) : NULL;
    const CMARKUP_IMAGE *image = NULL;

    if (iframes->f) {
      cmarkup_images(top->view.doc, &image);
    }

    for (int k = 0; iframes->f && image && k < count; k++) {
      IFRAME *iframe = &iframes->f[iframes->n++];
      iframe->of = iframes;
      iframe->w = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
      ctui_wm_page_init(&iframe->page, iframes->ops.fx);

      if (iframes->ops.setup) {
        iframes->ops.setup(iframes->ops.ctx, &iframe->page);
      }

      iframe->page.reader = 0; /* a framed page is shown whole */
      iframe->page.aim = aim;
      iframe->page.aim_ctx = iframe;
      char url[4096];
      int i = nth_iframe(top->view.doc, k);
      const char *src = image[i].src;

      iframe->src = src ? strdup(src) : NULL;
      iframe->same = same_before(top->view.doc, i);
      /* one the lists block: its stand-in in the box */
      char rule[256] = "";
      int shown = -1;

      if (ctui_wm_page_resolve(top, src, url, sizeof url) == 0) {
        if (ctui_wm_page_may_load_why(top, url, CTUI_WM_FILTER_SUBDOCUMENT,
                                      rule, sizeof rule)) {
          shown = ctui_wm_page_open(&iframe->page, url);
        }

        else if (rule[0]) {
          shown = ctui_wm_page_frame_blocked(&iframe->page, url, rule);
          iframe->loaded = !shown; /* shown at once, nothing to wait for */
        }
      }

      if (shown != 0) {
        iframe->loaded = iframe->text = 1;
      }
    }
  }

  /* those gone to their link lines (and those past the first few): so in
   * the document shown, which may be a new parse of the same page */
  int relaid = 0;
  const CMARKUP_IMAGE *image;
  int total =
      top->iframes && top->view.doc ? cmarkup_images(top->view.doc, &image) : 0;

  for (int i = 0; i < total; i++) {
    int slot = image[i].iframe == CMARKUP_IFRAME_BOX
                   ? frame_of(iframes, top->view.doc, i)
                   : 0;
    if (image[i].iframe == CMARKUP_IFRAME_BOX &&
        (slot < 0 || iframes->f[slot].text)) {
      cmarkup_iframe_text(top->view.doc, i);
      relaid = 1;
    }
  }

  if (relaid) {
    ctui_wm_markup_view_relayout(&top->view);
  }

  if (iframes->f && iframes->focus >= 0 && iframes->f[iframes->focus].text) {
    iframes->focus = -1;
  }

  return changed || relaid;
}

/* a Wikidot [[html]] block's box as high as its page is long, as
 * Wikidot's own script (which isn't run) makes it: no scrolling inside.
 * Its page laid out at the box's width now: top laid out again when that
 * changes the box */
static void fit(CTUI_WM_PAGE *top, int img, const CMARKUP_FRAME *box,
                const CTUI_WM_PAGE *page) {
  int rows = page->view.lines.nlines;
  if (!page->view.nobar || !page->view.width || rows <= 0 ||
      rows == box->last - box->first + 1) {
    return;
  }

  cmarkup_iframe_rows(top->view.doc, img, rows);
  ctui_wm_markup_view_relayout(&top->view);
}

/* the frame with the keys says so in its top right corner, in the
 * selected link's colours: they don't go to the page round it (w gives
 * them on, a click outside back) */
static void focus_tag(IFRAME *iframe, CTUI_COMPOSITOR *comp) {
  static const char *const tags[] = {" ◆ keys here · w ", " ◆ keys ", "◆"};
  CTUI_CELL cell = ctui_wm_markup_view_cell(&iframe->page.view, CMARKUP_SEL);

  for (int i = 0; i < 3; i++) {
    int width = ctui_utf8_width(tags[i]);
    /* left of its scrollbar, room for a few columns of the page */
    int at = iframe->w.w - width - (iframe->page.view.bar_shown ? 1 : 0);

    if (at >= (i < 2 ? 4 : 0)) {
      ctui_widget_puts_cell(&iframe->w, comp, 0, at, tags[i], strlen(tags[i]),
                            &cell);
      return;
    }
  }
}

void ctui_wm_iframes_draw(CTUI_WM_IFRAMES *iframes, CTUI_WM_PAGE *top,
                          CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          uint32_t paper, long long clock_ms) {
  const CTUI_WM_MARKUP_VIEW *view = &top->view;
  for (int k = 0; k < iframes->n; k++) {
    IFRAME *iframe = &iframes->f[k];
    iframe->w.x = iframe->w.y = iframe->w.w = iframe->w.h = 0;
    int img = iframe->text ? -1 : img_of(iframes, view->doc, k);
    const CMARKUP_FRAME *box = NULL;

    for (int i = 0; img >= 0 && i < view->lines.nframes && !box; i++) {
      const CMARKUP_FRAME *frame = &view->lines.frames[i];
      box = frame->style == CMARKUP_FRAME_IMAGE && frame->img == img ? frame
                                                                     : NULL;
    }

    /* its rows shown: the box's, less what's scrolled past */
    int first = box ? (box->first > view->top ? box->first : view->top) : 0;
    int last =
        box ? (box->last < view->top + self->h - 1 ? box->last
                                                   : view->top + self->h - 1)
            : -1;
    int cols =
        box ? (box->col + box->cols > self->w ? self->w - box->col : box->cols)
            : 0;

    if (!box || last < first || cols <= 0) {
      ctui_drawn_under_clear(&iframe->under);
      continue;
    }

    iframe->w.x = self->x + box->col;
    iframe->w.y = self->y + first - view->top;
    iframe->w.w = cols;
    iframe->w.h = last - first + 1;
    ctui_widget_init(&iframe->w, comp);
    iframe->hit = iframe->w;
    iframe->hit.y -= first - box->first;
    iframe->hit.h += first - box->first;
    CTUI_WM_PAGE *page = &iframe->page;

    page->view.clock_ms = clock_ms;
    if (page->view.doc) {
      ctui_wm_page_settle(page);
      /* a Wikidot [[html]] block is as long as its page (fit()): no
       * scrollbar in it, partly shown or not */
      page->view.nobar =
          page->cur.url && ctui_wm_scripts_wikidot_block(page->cur.url);
      /* laid out first (a restyle left it to the draw): the place it keeps
       * is what's moved past the box's hidden rows */
      ctui_wm_markup_view_ready(&page->view, &iframe->w);
      /* the box's top scrolled away: the page's from as far down */
      int top_was = page->view.top;

      page->view.top += first - box->first;
      ctui_wm_pagectl_draw(&page->view, &iframe->w, comp, &iframe->under,
                           paper);
      page->view.top = top_was;

      if (k == iframes->focus) {
        focus_tag(iframe, comp);
      }

      fit(top, img, box, page);
      continue;
    }

    ctui_drawn_under_clear(&iframe->under);
    CTUI_CELL blank = ctui_wm_markup_view_cell(&page->view, 0);

    for (int r = 0; r < iframe->w.h; r++) {
      for (int c = 0; c < iframe->w.w; c++) {
        ctui_widget_puts_cell(&iframe->w, comp, r, c, " ", 1, &blank);
      }
    }

    const char *text = page->job ? "fetching…" : page->err;
    if (text[0] && first == box->first && iframe->w.w > 2) {
      ctui_widget_puts_cell(&iframe->w, comp, 0, 1, text, strlen(text), &blank);
    }
  }
}

CTUI_WM_PAGE *ctui_wm_iframes_focus(CTUI_WM_IFRAMES *iframes, CTUI_WIDGET **w) {
  if (iframes->focus < 0) {
    return NULL;
  }

  if (w) {
    *w = &iframes->f[iframes->focus].w;
  }

  return &iframes->f[iframes->focus].page;
}

int ctui_wm_iframes_cycle(CTUI_WM_IFRAMES *iframes, int dir) {
  int shown = 0;
  for (int i = 0; i < iframes->n; i++) {
    shown += iframes->f[i].w.w > 0 && iframes->f[i].w.h > 0;
  }

  if (!shown) {
    iframes->focus = -1;
    return 0;
  }

  /* -1 (the page), 0 .. n - 1 round, skipping those not shown */
  for (int k = 0; k <= iframes->n; k++) {
    iframes->focus += dir < 0 ? -1 : 1;
    iframes->focus = iframes->focus < -1            ? iframes->n - 1
                     : iframes->focus >= iframes->n ? -1
                                                    : iframes->focus;

    if (iframes->focus < 0 || (iframes->f[iframes->focus].w.w > 0 &&
                               iframes->f[iframes->focus].w.h > 0)) {
      break;
    }
  }

  return 1;
}

CTUI_WM_PAGE *ctui_wm_iframes_at(CTUI_WM_IFRAMES *iframes, int row, int col,
                                 CTUI_WIDGET **w, int focus) {
  for (int i = 0; i < iframes->n; i++) {
    IFRAME *iframe = &iframes->f[i];
    if (iframe->w.w > 0 && iframe->w.h > 0 &&
        ctui_widget_contains(&iframe->w, row, col)) {
      if (focus) {
        iframes->focus = i;
      }

      if (w) {
        /* a click on its page's row as drawn: from the box's real top */
        *w = &iframe->hit;
      }

      return &iframe->page;
    }
  }

  if (focus) {
    iframes->focus = -1;
  }

  return NULL;
}

const char *ctui_wm_iframes_name(const CTUI_WM_IFRAMES *iframes) {
  return iframes->focus >= 0 ? iframes->f[iframes->focus].page.title : "";
}

int ctui_wm_iframes_take(CTUI_WM_IFRAMES *iframes, CTUI_WM_FETCHED *fetched) {
  for (int i = 0; i < iframes->n; i++) {
    CTUI_WM_PAGE *page = &iframes->f[i].page;
    if (!ctui_wm_page_take(page, fetched)) {
      continue;
    }

    if (!iframes->f[i].loaded && !page->job) {
      /* its first page: nothing to show (a script's), or not one at all */
      iframes->f[i].loaded = 1;
      iframes->f[i].text =
          !page->cur.body || page->err[0] || empty(page->view.doc);
    }

    return 1;
  }

  return 0;
}

int ctui_wm_iframes_loading(CTUI_WM_IFRAMES *iframes, long long *got,
                            long long *total) {
  int count = 0;
  for (int i = 0; i < iframes->n; i++) {
    long long group_at = 0;
    long long when = 0;

    count += ctui_wm_page_loading(&iframes->f[i].page, &group_at, &when);
    *got += group_at;
    *total += when;
  }

  return count;
}

int ctui_wm_iframes_moving(const CTUI_WM_IFRAMES *iframes) {
  for (int i = 0; i < iframes->n; i++) {
    if (!iframes->f[i].text && iframes->f[i].page.view.moving) {
      return 1;
    }
  }

  return 0;
}

void ctui_wm_iframes_stop(CTUI_WM_IFRAMES *iframes) {
  for (int i = 0; i < iframes->n; i++) {
    ctui_wm_page_stop_all(&iframes->f[i].page);
  }
}

/* --- their scripts (web v2 set 4) --- */

int ctui_wm_iframes_scripts_waiting(CTUI_WM_IFRAMES *iframes,
                                    CTUI_WM_SCRIPT_SITES *sites) {
  int count = 0;
  for (int i = 0; i < iframes->n; i++) {
    count +=
        iframes->f[i].loaded &&
        ctui_wm_scripts_slot_judge(&iframes->f[i].scripts, &iframes->f[i].page,
                                   iframes->top_url, sites);
  }

  return count;
}

const char *ctui_wm_iframes_scripts_asks(const CTUI_WM_IFRAMES *iframes) {
  for (int i = 0; i < iframes->n; i++) {
    const char *site = ctui_wm_scripts_slot_asks(&iframes->f[i].scripts);
    if (site) {
      return site;
    }
  }

  return NULL;
}

void ctui_wm_iframes_scripts_decide(CTUI_WM_IFRAMES *iframes, const char *site,
                                    int yes, const CTUI_WM_SCRIPT_OPS *ops,
                                    const CTUI_WM_SCRIPT_UI *ui) {
  unsigned made = iframes->made;
  for (int i = 0; i < iframes->n && iframes->made == made; i++) {
    CTUI_WM_SCRIPTS_SLOT *slot = &iframes->f[i].scripts;
    const char *asks = ctui_wm_scripts_slot_asks(slot);

    if (slot->are == CTUI_WM_SCRIPTS_WAITING &&
        (site ? asks && !strcmp(asks, site) : !asks)) {
      ctui_wm_scripts_slot_decide(slot, &iframes->f[i].page, yes, ops, ui);
    }
  }
}

int ctui_wm_iframes_scripts_allowed(const CTUI_WM_IFRAMES *iframes) {
  for (int i = 0; i < iframes->n; i++) {
    if (ctui_wm_scripts_slot_allowed(&iframes->f[i].scripts)) {
      return 1;
    }
  }

  return 0;
}

void ctui_wm_iframes_scripts_start(CTUI_WM_IFRAMES *iframes,
                                   const CTUI_WM_SCRIPT_OPS *ops,
                                   const CTUI_WM_SCRIPT_UI *ui) {
  unsigned made = iframes->made;
  for (int i = 0; i < iframes->n && iframes->made == made; i++) {
    if (ctui_wm_scripts_slot_allowed(&iframes->f[i].scripts)) {
      ctui_wm_scripts_slot_decide(&iframes->f[i].scripts, &iframes->f[i].page,
                                  1, ops, ui);
    }
  }
}

void ctui_wm_iframes_scripts_tick(CTUI_WM_IFRAMES *iframes, long long now_ms,
                                  int *fired) {
  unsigned made = iframes->made;
  for (int i = 0; i < iframes->n && iframes->made == made; i++) {
    ctui_wm_scripts_slot_tick(&iframes->f[i].scripts, &iframes->f[i].page,
                              now_ms, fired);
  }
}

void ctui_wm_iframes_scripts_resized(CTUI_WM_IFRAMES *iframes) {
  unsigned made = iframes->made;
  for (int i = 0; i < iframes->n && iframes->made == made; i++) {
    ctui_wm_scripts_slot_resized(&iframes->f[i].scripts);
  }
}

int ctui_wm_iframes_scripts_running(const CTUI_WM_IFRAMES *iframes) {
  for (int i = 0; i < iframes->n; i++) {
    if (ctui_wm_scripts_slot_running(&iframes->f[i].scripts)) {
      return 1;
    }
  }

  return 0;
}

long ctui_wm_iframes_scripts_next_ms(const CTUI_WM_IFRAMES *iframes,
                                     long long now_ms) {
  long next = -1;
  for (int i = 0; i < iframes->n; i++) {
    long w = ctui_wm_scripts_slot_next_ms(&iframes->f[i].scripts, now_ms);
    next = w >= 0 && (next < 0 || w < next) ? w : next;
  }

  return next;
}
