/* A web page on screen the way ctui-web shows one (webview.h). */
#define _GNU_SOURCE

#include "webview/webview.h"

#include "base/plugin.h"
#include "web/cookies.h"
#include "webview/iframes.h"
#include "webview/pagectl.h"
#include "webview/pagelook.h"
#include "webview/panes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* w is shown and draws frames: the panes and iframes are its */
static int framed(const CTUI_WM_WEBVIEW *w) {
  return (w->flags & CTUI_WM_WEBVIEW_FRAMES) && w == w->all->shown;
}

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* the SVG decoder (plugins/svg: librsvg, ~12 MB), loaded the first time a
 * page has an SVG; NULL from then on if it can't be */
static const CTUI_WM_IMAGE_OPS *svg_ops(void *ctx) {
  CTUI_WM_WEBVIEWS *all = ctx;
  if (!all->svg_tried) {
    all->svg_tried = 1;
    char err[256];
    const CTUI_WM_PLUGIN *svg =
        ctui_wm_plugin_load("svg", NULL, err, sizeof err);
    all->svg = svg ? svg->image : NULL;
    if (!all->svg) {
      ctui_logf(E_WRN, "[CTUI_WM:WEBVIEW] - no SVG pictures: %s\n",
                svg ? "no image slot" : err);
    }
  }
  return all->svg;
}

/* the decoder for pictures img doesn't know (plugins/pix: ctui-rs's
 * lightcraft codecs, ~4 MB of Rust), loaded the first time a page has one;
 * NULL from then on if it can't be (built without ctui-rs, say) */
static const CTUI_WM_IMAGE_OPS *more_ops(void *ctx) {
  CTUI_WM_WEBVIEWS *all = ctx;
  if (!all->more_tried) {
    all->more_tried = 1;
    char err[256];
    const CTUI_WM_PLUGIN *pix =
        ctui_wm_plugin_load("pix", NULL, err, sizeof err);
    all->more = pix && pix->image && pix->image->kind ? pix->image : NULL;
    if (!all->more) {
      ctui_logf(E_INF, "[CTUI_WM:WEBVIEW] - no TIFF/PSD/JXL/RAW pictures: %s\n",
                pix ? "no image slot" : err);
    }
  }
  return all->more;
}

/* the view's picture: kept by the page, drawn by pagectl (n5) into the
 * program's files (the page's decoders' ctx: set up here) */
static unsigned picture(void *ctx, int img, int cols, int rows) {
  CTUI_WM_PAGE *pp = ctx;
  CTUI_WM_WEBVIEWS *all = pp->decoders_ctx;
  const CTUI_WM_PAGE_PIC *c = ctui_wm_page_picture(pp, img);
  if (!c) {
    return 0;
  }
  uint64_t key = 0xcbf29ce484222325ULL;
  for (const unsigned char *s = (const unsigned char *)c->url; *s; s++) {
    key = (key ^ *s) * 0x100000001b3ULL;
  }
  const CTUI_WM_MARKUP_IMAGE *im;
  int n = pp->view.doc ? ctui_wm_markup_images(pp->view.doc, &im) : 0;
  int fit = img >= 0 && img < n ? im[img].fit : CTUI_WM_CSS_FIT_FILL;
  unsigned id =
      ctui_wm_pagectl_animation(&all->pics, c->rgba, c->w, c->h, c->gap0,
                                c->more, c->nmore, fit, key, cols, rows);
  const char *failed = id ? NULL : ctui_wm_pagectl_failed(&all->pics);
  if (failed) {
    ctui_wm_page_msg(pp, CTUI_WM_PAGE_WARN,
                     "picture %s (%dx%d) can't be drawn: %s", c->url, c->w,
                     c->h, failed);
  }
  return id;
}

static void colours(CTUI_WM_WEBVIEW *w, CTUI_WM_PAGE *p) {
  p->view.style = &w->sh->style;
  p->view.roles = w->look ? w->roles : NULL;
}

void ctui_wm_webview_init(CTUI_WM_WEBVIEW *w, CTUI_WM_WEBVIEWS *all,
                          const CTUI_WM_APPSHELL *sh, CTUI_WM_FETCH *fx,
                          int flags) {
  memset(w, 0, sizeof *w);
  w->all = all;
  w->sh = sh;
  w->flags = flags;
  w->hover = -1;
  w->look = sh->has_look;
  if (w->look) {
    const CTUI_LOOK *l = &sh->look;
    ctui_wm_pagelook_roles(l, w->roles);
    w->face = ctui_wm_pagelook_rgb(l, CTUI_LOOK_FACE);
    w->paper = ctui_wm_pagelook_rgb(l, CTUI_LOOK_GROOVE);
    w->text = ctui_wm_pagelook_rgb(l, CTUI_LOOK_TEXT);
    w->accent = ctui_wm_pagelook_rgb(l, CTUI_LOOK_ACCENT);
    w->dim = ctui_wm_pagelook_mix(w->text, w->face, 40);
  }
  ctui_wm_page_init(&w->page, fx);
  w->page.decoders_ctx = all;
  /* the program's pictures made on its fetcher's work thread */
  if (!all->pics.fx) {
    all->pics.fx = fx;
  }
  colours(w, &w->page);
  if (!all->shown) {
    all->shown = w;
  }
}

/* the frames' hooks: ctx is the program's views, the frames the shown
 * one's. A frame's page made like the page's own */
static void frame_setup(void *ctx, CTUI_WM_PAGE *p) {
  CTUI_WM_WEBVIEWS *all = ctx;
  if (all->shown) {
    ctui_wm_webview_setup(all->shown, p);
  }
}

/* a frame's link aimed at the top (_top, a name no frame has): the
 * page's own */
static void frame_top(void *ctx, const char *url) {
  CTUI_WM_WEBVIEWS *all = ctx;
  if (all->shown && ctui_wm_page_open(&all->shown->page, url) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WEBVIEW] - can't open %s\n", url);
  }
}

/* one aimed at _blank: the app's new window, else the top */
static void frame_blank(void *ctx, const char *url) {
  CTUI_WM_WEBVIEWS *all = ctx;
  if (all->shown && all->shown->blank) {
    all->shown->blank(all->shown->blank_ctx, url);
  } else {
    frame_top(ctx, url);
  }
}

void ctui_wm_webview_start(CTUI_WM_WEBVIEW *w, int cols, int rows) {
  /* @media sees the terminal: its cells as px, the paper's darkness */
  unsigned luma = ((w->paper >> 16 & 255) * 299 + (w->paper >> 8 & 255) * 587 +
                   (w->paper & 255) * 114) /
                  1000;
  w->vp_cols = w->vp_want_cols = cols;
  w->vp_rows = w->vp_want_rows = rows;
  w->vp_dark = !w->look || luma < 128;
  ctui_wm_markup_set_viewport(cols, rows, w->vp_dark);
  if (ctui_drawn_on()) {
    /* pictures where the look draws: their decoders only then */
    char err[256];
    const CTUI_WM_PLUGIN *img =
        ctui_wm_plugin_load("img", NULL, err, sizeof err);
    if (img && img->image) {
      w->drawn = 1;
      w->page.img = img->image;
      w->page.svg = svg_ops;
      w->page.more = more_ops;
      w->page.view.picture = picture;
      w->page.view.picture_ctx = &w->page;
      /* iframes drawn in their boxes, where frames are drawn */
      w->page.iframes = (w->flags & CTUI_WM_WEBVIEW_FRAMES) != 0;
    } else {
      ctui_logf(E_WRN, "[CTUI_WM:WEBVIEW] - no pictures: %s\n", err);
    }
  }
  if (w->flags & CTUI_WM_WEBVIEW_FRAMES) {
    CTUI_WM_PANES_OPS ops = {.fx = w->page.fx,
                             .setup = frame_setup,
                             .top = frame_top,
                             .blank = frame_blank,
                             .ctx = w->all};
    if (!w->all->framed) {
      w->all->framed = 1;
      ctui_wm_panes_init(&w->all->panes, &ops);
      ctui_wm_iframes_init(&w->all->iframes, &ops);
    } else {
      /* another view's: its fetches the last one started's, as before */
      w->all->panes.ops = ops;
      w->all->iframes.ops = ops;
    }
  }
  ctui_wm_webview_layout(w);
}

/* a resize: the pages are laid out at their new width at once (the view
 * does it), but restyled -- @media, vw / vh, what sits beside what --
 * only once the size has stayed put this long, not for each step of a
 * window being dragged (a big page parses in a quarter second) */
#define RESIZE_SETTLE_MS 250

static int resize_settled(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_WEBVIEW *w = self->widget_data;
  if (now_ms() - w->vp_changed < RESIZE_SETTLE_MS) {
    return 0;
  }
  ctui_timer_cancel(w->vp_timer);
  w->vp_timer = NULL;
  if (w->vp_want_cols == w->vp_cols && w->vp_want_rows == w->vp_rows) {
    return 0;
  }
  w->vp_cols = w->vp_want_cols;
  w->vp_rows = w->vp_want_rows;
  ctui_wm_markup_set_viewport(w->vp_cols, w->vp_rows, w->vp_dark);
  ctui_wm_page_restyle(&w->page);
  if (framed(w)) {
    ctui_wm_panes_restyle(&w->all->panes);
    ctui_wm_iframes_restyle(&w->all->iframes);
  }
  ctui_logf(E_DBG, "[CTUI_WM:WEBVIEW] - resized to %dx%d: restyled\n",
            w->vp_cols, w->vp_rows);
  return 1;
}

/* the terminal's size seen at a draw: a new one waits to settle */
static void resized(CTUI_WM_WEBVIEW *w, const CTUI_COMPOSITOR *comp) {
  if (!w->vp_cols ||
      (comp->cols == w->vp_want_cols && comp->rows == w->vp_want_rows)) {
    return;
  }
  w->vp_want_cols = comp->cols;
  w->vp_want_rows = comp->rows;
  w->vp_changed = now_ms();
  if (!w->vp_timer) {
    w->vp_w = ctui_widget_make(0, 0, 0, 0, w, NULL, NULL);
    w->vp_timer =
        ctui_timer_register(RESIZE_SETTLE_MS / 2, &w->vp_w, resize_settled);
  }
}

void ctui_wm_webview_free(CTUI_WM_WEBVIEW *w) {
  if (w->vp_timer) {
    ctui_timer_cancel(w->vp_timer);
    w->vp_timer = NULL;
  }
  w->pointer_pg = NULL; /* no events told while it goes */
  ctui_wm_webview_unhover(w);
  ctui_wm_webview_hide(w);
  free(w->under.put);
  free(w->under.next);
  CTUI_WM_WEBVIEWS *all = w->all;
  int shown = w == all->shown;
  if (framed(w)) {
    ctui_wm_panes_free(&all->panes);
    ctui_wm_iframes_free(&all->iframes);
  }
  ctui_wm_page_free(&w->page);
  /* the pictures' files are the program's: gone with the view shown,
   * freed last */
  if (shown) {
    ctui_wm_pagectl_pictures_clear(&all->pics);
    all->shown = NULL;
  }
}

void ctui_wm_webview_show(CTUI_WM_WEBVIEWS *all, CTUI_WM_WEBVIEW *w) {
  CTUI_WM_WEBVIEW *was = all->shown;
  if (was == w) {
    return;
  }
  if (was) {
    ctui_wm_webview_unhover(was);
    ctui_wm_webview_hide(was);
    if (was->vp_timer) {
      ctui_timer_cancel(was->vp_timer);
      was->vp_timer = NULL;
    }
  }
  all->shown = w;
  if (!was || !w) {
    return;
  }
  /* laid out for the terminal as it is now: @media's, the cells' */
  w->vp_want_cols = was->vp_want_cols;
  w->vp_want_rows = was->vp_want_rows;
  if (w->vp_cols != was->vp_cols || w->vp_rows != was->vp_rows) {
    w->vp_cols = was->vp_cols;
    w->vp_rows = was->vp_rows;
    ctui_wm_page_restyle(&w->page);
  }
  ctui_wm_webview_layout(w);
}

int ctui_wm_webview_shown(const CTUI_WM_WEBVIEW *w) {
  return w == w->all->shown;
}

void ctui_wm_webview_setup(CTUI_WM_WEBVIEW *w, CTUI_WM_PAGE *p) {
  /* first-party: the top page's site's cookies only */
  if (!w->page.cur.url ||
      ctui_wm_cookies_url_site(w->page.cur.url, p->party, sizeof p->party)) {
    snprintf(p->party, sizeof p->party, "-");
  }
  colours(w, p);
  p->visited = w->page.visited;
  p->img = w->page.img;
  p->svg = w->page.svg;
  p->more = w->page.more;
  p->decoders_ctx = w->all;
  p->filters = w->page.filters;
  p->styles = w->page.styles;
  p->may = w->page.may;
  p->may_ctx = w->page.may_ctx;
  if (w->page.view.picture) {
    p->view.picture = picture;
    p->view.picture_ctx = p;
  }
}

int ctui_wm_webview_layout(CTUI_WM_WEBVIEW *w) {
  /* pictures at their own size in the cells kitty says it has (a font
   * size changed comes with a resize) */
  int cw = 0, ch = 0;
  if (ctui_drawn_on() && ctui_drawn_cell_px(&cw, &ch) == 0 &&
      (cw != w->cw || ch != w->ch)) {
    w->cw = cw;
    w->ch = ch;
    ctui_wm_markup_set_cell(cw, ch);
    ctui_wm_markup_view_relayout(&w->page.view);
    return 1;
  }
  return 0;
}

int ctui_wm_webview_draw(CTUI_WM_WEBVIEW *w, CTUI_WIDGET *self,
                         CTUI_COMPOSITOR *comp) {
  /* <blink> and <marquee> move by it */
  long long now = now_ms();
  resized(w, comp);
  int frames = framed(w);
  if (frames && ctui_wm_panes_sync(&w->all->panes, &w->page)) {
    ctui_wm_webview_unhover(w);
  }
  if (frames && ctui_wm_panes_count(&w->all->panes)) {
    /* a frameset: its frames in panes, the lines between */
    ctui_drawn_under_clear(&w->under);
    const CTUI_STYLE *st = &w->sh->style;
    CTUI_CELL line = w->look ? ctui_wm_pagelook_cell(w->dim, w->face, 0)
                             : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
    CTUI_CELL focus = w->look ? ctui_wm_pagelook_cell(w->accent, w->face, 0)
                              : (CTUI_CELL){.fg = st->title_fg, .bg = st->bg};
    ctui_wm_panes_draw(&w->all->panes, self, comp, w->paper, &line, &focus,
                       now);
    return 1;
  }
  if (!w->page.view.doc) {
    ctui_drawn_under_clear(&w->under);
    return 0;
  }
  ctui_wm_page_settle(&w->page);
  if (frames && ctui_wm_iframes_sync(&w->all->iframes, &w->page)) {
    ctui_wm_webview_unhover(w);
  }
  w->page.view.clock_ms = now;
  ctui_wm_pagectl_draw(&w->page.view, self, comp, &w->under, w->paper);
  if (frames) {
    ctui_wm_iframes_draw(&w->all->iframes, &w->page, self, comp, w->paper, now);
  }
  return 1;
}

void ctui_wm_webview_draw_page(CTUI_WM_WEBVIEW *w, CTUI_WM_PAGE *p,
                               CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                               CTUI_DRAWN_UNDER *u) {
  p->view.clock_ms = now_ms();
  resized(w, comp);
  ctui_wm_page_settle(p);
  ctui_wm_pagectl_draw(&p->view, self, comp, u, w->paper);
}

void ctui_wm_webview_hide(CTUI_WM_WEBVIEW *w) {
  ctui_drawn_under_clear(&w->under);
  if (framed(w)) {
    /* made again (with their own unders) when the page is drawn next */
    ctui_wm_iframes_free(&w->all->iframes);
    ctui_wm_panes_free(&w->all->panes);
  }
}

CTUI_WM_PAGE *ctui_wm_webview_at(CTUI_WM_WEBVIEW *w, CTUI_WIDGET *self, int row,
                                 int col, CTUI_WIDGET **pw, int focus) {
  if (framed(w)) {
    if (ctui_wm_panes_count(&w->all->panes)) {
      CTUI_WM_PAGE *p = ctui_wm_panes_at(&w->all->panes, row, col, pw, focus);
      if (p) {
        return p;
      }
    }
    CTUI_WM_PAGE *f = ctui_wm_iframes_at(&w->all->iframes, row, col, pw, focus);
    if (f) {
      return f;
    }
  }
  *pw = self;
  return &w->page;
}

int ctui_wm_webview_mouse(CTUI_WM_WEBVIEW *w, CTUI_WIDGET *self,
                          CTUI_WM_PAGE **p, CTUI_WIDGET *pw,
                          const CTUI_MOUSE_EVENT_DATA *m) {
  int what = ctui_wm_page_mouse(*p, pw, m);
  if (what == CTUI_WM_PAGE_NONE && *p != &w->page &&
      (m->action == CTUI_MOUSE_SCROLL_UP ||
       m->action == CTUI_MOUSE_SCROLL_DOWN) &&
      framed(w) &&
      ctui_wm_iframes_at(&w->all->iframes, m->row, m->col, NULL, 0) == *p) {
    *p = &w->page;
    what = ctui_wm_page_mouse(*p, self, m);
  }
  return what;
}

CTUI_WM_PAGE *ctui_wm_webview_focus(CTUI_WM_WEBVIEW *w, CTUI_WIDGET **pw) {
  if (framed(w)) {
    CTUI_WM_PAGE *f = ctui_wm_panes_focus(&w->all->panes, pw);
    f = f ? f : ctui_wm_iframes_focus(&w->all->iframes, pw);
    if (f) {
      return f;
    }
  }
  return &w->page;
}

/* the link under the pointer: link (-1 none) on p, the hand over one
 * (claimed during a mouse event, else set: a key moved the page) */
static void hover_set(CTUI_WM_WEBVIEW *w, int link, CTUI_WM_PAGE *p) {
  w->hover = link;
  w->hover_pg = link >= 0 && p != &w->page ? p : NULL;
  ctui_pointer_shape(link >= 0 ? "pointer" : NULL);
}

void ctui_wm_webview_unhover(CTUI_WM_WEBVIEW *w) {
  /* a frame's page may be gone by now (the panes, iframes made again):
   * only the top page is told */
  if (w->pointer_pg == &w->page) {
    ctui_wm_page_hover(&w->page, NULL, NULL);
  }
  w->pointer_pg = NULL;
  hover_set(w, -1, NULL);
}

int ctui_wm_webview_hover(CTUI_WM_WEBVIEW *w, CTUI_WIDGET *self,
                          const CTUI_MOUSE_EVENT_DATA *m) {
  CTUI_WIDGET *pw;
  CTUI_WM_PAGE *p = ctui_wm_webview_at(w, self, m->row, m->col, &pw, 0);
  int link = ctui_widget_contains(self, m->row, m->col)
                 ? ctui_wm_markup_view_link_at(&p->view, pw, m->row, m->col)
                 : -1;
  CTUI_WM_PAGE *on = link >= 0 && p != &w->page ? p : NULL;
  int restyled = 0;
  if (w->pointer_pg && w->pointer_pg != p) {
    restyled |= ctui_wm_page_hover(w->pointer_pg, NULL, NULL);
  }
  w->pointer_pg = p;
  restyled |= ctui_wm_page_hover(
      p, pw, ctui_widget_contains(self, m->row, m->col) ? m : NULL);
  if (link == w->hover && on == w->hover_pg) {
    if (link >= 0) {
      ctui_pointer_shape("pointer"); /* claimed again: each event settles */
    }
    return restyled;
  }
  hover_set(w, link, p);
  return 1;
}

int ctui_wm_webview_take(CTUI_WM_WEBVIEW *w, CTUI_WM_FETCHED *r) {
  /* a picture's files made: drawn by the next draw */
  if (ctui_wm_pagectl_take(&w->all->pics, r) ||
      ctui_wm_page_take(&w->page, r)) {
    return 1;
  }
  return framed(w) && (ctui_wm_panes_take(&w->all->panes, r) ||
                       ctui_wm_iframes_take(&w->all->iframes, r));
}

int ctui_wm_webview_loading(CTUI_WM_WEBVIEW *w, long long *got,
                            long long *total) {
  int n = ctui_wm_page_loading(&w->page, got, total);
  if (framed(w)) {
    n += ctui_wm_panes_loading(&w->all->panes, got, total);
    n += ctui_wm_iframes_loading(&w->all->iframes, got, total);
  }
  return n;
}

int ctui_wm_webview_moving(const CTUI_WM_WEBVIEW *w) {
  return w->page.view.moving ||
         (framed(w) && (ctui_wm_panes_moving(&w->all->panes) ||
                        ctui_wm_iframes_moving(&w->all->iframes)));
}

void ctui_wm_webview_stop(CTUI_WM_WEBVIEW *w) {
  ctui_wm_page_stop_all(&w->page);
  if (framed(w)) {
    ctui_wm_panes_stop(&w->all->panes);
    ctui_wm_iframes_stop(&w->all->iframes);
  }
}
