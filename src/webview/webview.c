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

/* `webview` draws frames: its panes and iframes are set up */
static int framed(const CTUI_WM_WEBVIEW *webview) { return webview->framed; }

static long long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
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
  CTUI_WM_PAGE *picture_page = ctx;
  CTUI_WM_WEBVIEWS *all = picture_page->decoders_ctx;
  /* one the filter lists blocked: its stand-in, at the box's pixels */
  int cell_w = 0;
  int cell_h = 0;
  const CTUI_WM_PAGE_PIC *pic =
      ctui_drawn_cell_px(&cell_w, &cell_h) == 0
          ? ctui_wm_page_standin(picture_page, img, cols * cell_w,
                                 rows * cell_h)
          : NULL;

  pic = pic ? pic : ctui_wm_page_picture(picture_page, img);
  if (!pic) {
    return 0;
  }

  uint64_t key = 0xcbf29ce484222325ULL;
  for (const unsigned char *bytes = (const unsigned char *)pic->url; *bytes;
       bytes++) {
    key = (key ^ *bytes) * 0x100000001b3ULL;
  }

  const CMARKUP_IMAGE *image;
  int count = picture_page->view.doc
                  ? cmarkup_images(picture_page->view.doc, &image)
                  : 0;
  int fit = img >= 0 && img < count ? image[img].fit : CMARKUP_CSS_FIT_FILL;
  unsigned id = ctui_wm_pagectl_animation(&all->pics, pic->rgba, pic->w, pic->h,
                                          pic->gap0, pic->more, pic->nmore, fit,
                                          key, cols, rows);
  const char *failed = id ? NULL : ctui_wm_pagectl_failed(&all->pics);

  if (failed) {
    ctui_wm_page_msg(picture_page, CTUI_WM_PAGE_WARN,
                     "picture %s (%dx%d) can't be drawn: %s", pic->url, pic->w,
                     pic->h, failed);
  }

  return id;
}

static void colours(CTUI_WM_WEBVIEW *webview, CTUI_WM_PAGE *page) {
  page->view.style = &webview->sh->style;
  page->view.roles = webview->look ? webview->roles : NULL;
}

void ctui_wm_webview_init(CTUI_WM_WEBVIEW *webview, CTUI_WM_WEBVIEWS *all,
                          const CTUI_WM_APPSHELL *shell, CTUI_WM_FETCH *fetch,
                          int flags) {
  memset(webview, 0, sizeof *webview);
  webview->all = all;
  webview->sh = shell;
  webview->flags = flags;
  webview->hover = -1;
  webview->look = shell->has_look;

  if (webview->look) {
    const CTUI_LOOK *look = &shell->look;
    ctui_wm_pagelook_roles(look, webview->roles);
    webview->face = ctui_wm_pagelook_rgb(look, CTUI_LOOK_FACE);
    webview->paper = ctui_wm_pagelook_rgb(look, CTUI_LOOK_GROOVE);
    webview->text = ctui_wm_pagelook_rgb(look, CTUI_LOOK_TEXT);
    webview->accent = ctui_wm_pagelook_rgb(look, CTUI_LOOK_ACCENT);
    webview->dim = ctui_wm_pagelook_mix(webview->text, webview->face, 40);
  }

  ctui_wm_page_init(&webview->page, fetch);
  webview->page.decoders_ctx = all;

  /* the program's pictures made on its fetcher's work thread */
  if (!all->pics.fx) {
    all->pics.fx = fetch;
  }

  colours(webview, &webview->page);
  if (!all->shown) {
    all->shown = webview;
  }
}

/* the frames' hooks: ctx is their view. A frame's page made like the
 * page's own */
static void frame_setup(void *ctx, CTUI_WM_PAGE *page) {
  ctui_wm_webview_setup(ctx, page);
}

/* a frame's link aimed at the top (_top, a name no frame has): the
 * page's own */
static void frame_top(void *ctx, const char *url) {
  CTUI_WM_WEBVIEW *webview = ctx;
  if (ctui_wm_page_open(&webview->page, url) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WEBVIEW] - can't open %s\n", url);
  }
}

/* one aimed at _blank: the app's new window, else the top */
static void frame_blank(void *ctx, const char *url) {
  CTUI_WM_WEBVIEW *webview = ctx;
  if (webview->blank) {
    webview->blank(webview->blank_ctx, url);
  }

  else {
    frame_top(ctx, url);
  }
}

void ctui_wm_webview_start(CTUI_WM_WEBVIEW *webview, int cols, int rows) {
  /* @media sees the terminal: its cells as px, the paper's darkness */
  unsigned luma =
      ((webview->paper >> 16 & 255) * 299 + (webview->paper >> 8 & 255) * 587 +
       (webview->paper & 255) * 114) /
      1000;
  webview->vp_cols = webview->vp_want_cols = cols;
  webview->vp_rows = webview->vp_want_rows = rows;
  webview->vp_dark = !webview->look || luma < 128;
  cmarkup_set_viewport(cols, rows, webview->vp_dark);

  if (ctui_drawn_on()) {
    /* pictures where the look draws: their decoders only then */
    char err[256];
    const CTUI_WM_PLUGIN *img =
        ctui_wm_plugin_load("img", NULL, err, sizeof err);

    if (img && img->image) {
      webview->drawn = 1;
      webview->page.img = img->image;
      webview->page.svg = svg_ops;
      webview->page.more = more_ops;
      webview->page.view.picture = picture;
      webview->page.view.picture_ctx = &webview->page;
      /* iframes drawn in their boxes, where frames are drawn */
      webview->page.iframes = (webview->flags & CTUI_WM_WEBVIEW_FRAMES) != 0;
    }

    else {
      ctui_logf(E_WRN, "[CTUI_WM:WEBVIEW] - no pictures: %s\n", err);
    }
  }

  if ((webview->flags & CTUI_WM_WEBVIEW_FRAMES) && !webview->framed) {
    CTUI_WM_PANES_OPS ops = {.fx = webview->page.fx,
                             .setup = frame_setup,
                             .top = frame_top,
                             .blank = frame_blank,
                             .ctx = webview};
    webview->framed = 1;
    ctui_wm_panes_init(&webview->panes, &ops);
    ctui_wm_iframes_init(&webview->iframes, &ops);
  }

  ctui_wm_webview_layout(webview);
}

/* a resize: the pages are laid out at their new width at once (the view
 * does it), but restyled -- @media, vw / vh, what sits beside what --
 * only once the size has stayed put this long, not for each step of a
 * window being dragged (a big page parses in a quarter second) */
#define RESIZE_SETTLE_MS 250

static int resize_settled(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_WEBVIEW *webview = self->widget_data;

  if (now_ms() - webview->vp_changed < RESIZE_SETTLE_MS) {
    return 0;
  }

  ctui_timer_cancel(webview->vp_timer);
  webview->vp_timer = NULL;

  if (webview->vp_want_cols == webview->vp_cols &&
      webview->vp_want_rows == webview->vp_rows) {
    return 0;
  }

  webview->vp_cols = webview->vp_want_cols;
  webview->vp_rows = webview->vp_want_rows;
  cmarkup_set_viewport(webview->vp_cols, webview->vp_rows, webview->vp_dark);
  ctui_wm_page_restyle(&webview->page);

  if (framed(webview)) {
    ctui_wm_panes_restyle(&webview->panes);
    ctui_wm_iframes_restyle(&webview->iframes);
  }

  ctui_logf(E_DBG, "[CTUI_WM:WEBVIEW] - resized to %dx%d: restyled\n",
            webview->vp_cols, webview->vp_rows);
  return 1;
}

/* the terminal's size seen at a draw: a new one waits to settle */
static void resized(CTUI_WM_WEBVIEW *webview, const CTUI_COMPOSITOR *comp) {
  if (!webview->vp_cols || (comp->cols == webview->vp_want_cols &&
                            comp->rows == webview->vp_want_rows)) {
    return;
  }

  webview->vp_want_cols = comp->cols;
  webview->vp_want_rows = comp->rows;
  webview->vp_changed = now_ms();

  if (!webview->vp_timer) {
    webview->vp_w = ctui_widget_make(0, 0, 0, 0, webview, NULL, NULL);
    webview->vp_timer = ctui_timer_register(RESIZE_SETTLE_MS / 2,
                                            &webview->vp_w, resize_settled);
  }
}

void ctui_wm_webview_free(CTUI_WM_WEBVIEW *webview) {
  if (webview->vp_timer) {
    ctui_timer_cancel(webview->vp_timer);
    webview->vp_timer = NULL;
  }

  webview->pointer_pg = NULL; /* no events told while it goes */
  ctui_wm_webview_unhover(webview);
  ctui_wm_webview_hide(webview);
  free(webview->under.put);
  free(webview->under.next);
  CTUI_WM_WEBVIEWS *all = webview->all;
  int shown = webview == all->shown;

  if (framed(webview)) {
    ctui_wm_panes_free(&webview->panes);
    ctui_wm_iframes_free(&webview->iframes);
  }

  ctui_wm_page_free(&webview->page);
  /* the pictures' files are the program's: gone with the view shown,
   * freed last */
  if (shown) {
    ctui_wm_pagectl_pictures_clear(&all->pics);
    all->shown = NULL;
  }
}

void ctui_wm_webview_show(CTUI_WM_WEBVIEWS *all, CTUI_WM_WEBVIEW *webview) {
  CTUI_WM_WEBVIEW *was = all->shown;
  if (was == webview) {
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

  all->shown = webview;
  if (!was || !webview) {
    return;
  }

  /* laid out for the terminal as it is now: @media's, the cells' */
  webview->vp_want_cols = was->vp_want_cols;
  webview->vp_want_rows = was->vp_want_rows;

  if (webview->vp_cols != was->vp_cols || webview->vp_rows != was->vp_rows) {
    webview->vp_cols = was->vp_cols;
    webview->vp_rows = was->vp_rows;
    ctui_wm_page_restyle(&webview->page);

    if (framed(webview)) {
      ctui_wm_panes_restyle(&webview->panes);
      ctui_wm_iframes_restyle(&webview->iframes);
    }
  }

  ctui_wm_webview_layout(webview);
}

int ctui_wm_webview_shown(const CTUI_WM_WEBVIEW *webview) {
  return webview == webview->all->shown;
}

void ctui_wm_webview_setup(CTUI_WM_WEBVIEW *webview, CTUI_WM_PAGE *page) {
  /* first-party: the top page's site's cookies only */
  if (!webview->page.cur.url ||
      ctui_wm_cookies_url_site(webview->page.cur.url, page->party,
                               sizeof page->party)) {
    snprintf(page->party, sizeof page->party, "-");
  }

  free(page->top);
  page->top = webview->page.cur.url ? strdup(webview->page.cur.url) : NULL;
  colours(webview, page);
  page->visited = webview->page.visited;
  page->img = webview->page.img;
  page->svg = webview->page.svg;
  page->more = webview->page.more;
  page->decoders_ctx = webview->all;
  page->filters = webview->page.filters;
  page->styles = webview->page.styles;
  page->may = webview->page.may;
  page->may_ctx = webview->page.may_ctx;

  if (webview->page.view.picture) {
    page->view.picture = picture;
    page->view.picture_ctx = page;
  }
}

int ctui_wm_webview_layout(CTUI_WM_WEBVIEW *webview) {
  /* pictures at their own size in the cells kitty says it has (a font
   * size changed comes with a resize) */
  int cell_w = 0;
  int cell_h = 0;

  if (ctui_drawn_on() && ctui_drawn_cell_px(&cell_w, &cell_h) == 0 &&
      (cell_w != webview->cw || cell_h != webview->ch)) {
    webview->cw = cell_w;
    webview->ch = cell_h;
    cmarkup_set_cell(cell_w, cell_h);
    ctui_wm_markup_view_relayout(&webview->page.view);

    return 1;
  }

  return 0;
}

int ctui_wm_webview_draw(CTUI_WM_WEBVIEW *webview, CTUI_WIDGET *self,
                         CTUI_COMPOSITOR *comp) {
  /* <blink> and <marquee> move by it */
  long long now = now_ms();
  resized(webview, comp);
  int frames = framed(webview);

  if (frames && ctui_wm_panes_sync(&webview->panes, &webview->page)) {
    ctui_wm_webview_unhover(webview);
  }

  if (frames && ctui_wm_panes_count(&webview->panes)) {
    /* a frameset: its frames in panes, the lines between */
    ctui_drawn_under_clear(&webview->under);
    const CTUI_STYLE *style = &webview->sh->style;
    CTUI_CELL line = webview->look
                         ? ctui_wm_pagelook_cell(webview->dim, webview->face, 0)
                         : (CTUI_CELL){.fg = style->dim_fg, .bg = style->bg};
    CTUI_CELL focus =
        webview->look ? ctui_wm_pagelook_cell(webview->accent, webview->face, 0)
                      : (CTUI_CELL){.fg = style->title_fg, .bg = style->bg};

    ctui_wm_panes_draw(&webview->panes, self, comp, webview->paper, &line,
                       &focus, now);
    return 1;
  }

  if (!webview->page.view.doc) {
    ctui_drawn_under_clear(&webview->under);
    return 0;
  }

  ctui_wm_page_settle(&webview->page);
  if (frames && ctui_wm_iframes_sync(&webview->iframes, &webview->page)) {
    ctui_wm_webview_unhover(webview);
  }

  webview->page.view.clock_ms = now;
  ctui_wm_pagectl_draw(&webview->page.view, self, comp, &webview->under,
                       webview->paper);

  if (frames) {
    ctui_wm_iframes_draw(&webview->iframes, &webview->page, self, comp,
                         webview->paper, now);
  }

  return 1;
}

void ctui_wm_webview_draw_page(CTUI_WM_WEBVIEW *webview, CTUI_WM_PAGE *page,
                               CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                               CTUI_DRAWN_UNDER *under) {
  page->view.clock_ms = now_ms();
  resized(webview, comp);
  ctui_wm_page_settle(page);
  ctui_wm_pagectl_draw(&page->view, self, comp, under, webview->paper);
}

void ctui_wm_webview_hide(CTUI_WM_WEBVIEW *webview) {
  ctui_drawn_under_clear(&webview->under);
  if (framed(webview)) {
    ctui_wm_iframes_hide(&webview->iframes);
    ctui_wm_panes_hide(&webview->panes);
  }
}

CTUI_WM_PAGE *ctui_wm_webview_at(CTUI_WM_WEBVIEW *webview, CTUI_WIDGET *self,
                                 int row, int col, CTUI_WIDGET **widget_out,
                                 int focus) {
  if (framed(webview)) {
    if (ctui_wm_panes_count(&webview->panes)) {
      CTUI_WM_PAGE *page =
          ctui_wm_panes_at(&webview->panes, row, col, widget_out, focus);
      if (page) {
        return page;
      }
    }

    CTUI_WM_PAGE *found_page =
        ctui_wm_iframes_at(&webview->iframes, row, col, widget_out, focus);
    if (found_page) {
      return found_page;
    }
  }

  *widget_out = self;
  return &webview->page;
}

int ctui_wm_webview_mouse(CTUI_WM_WEBVIEW *webview, CTUI_WIDGET *self,
                          CTUI_WM_PAGE **page_out, CTUI_WIDGET *page_widget,
                          const CTUI_MOUSE_EVENT_DATA *mouse) {
  int what = ctui_wm_page_mouse(*page_out, page_widget, mouse);
  if (what == CTUI_WM_PAGE_NONE && *page_out != &webview->page &&
      (mouse->action == CTUI_MOUSE_SCROLL_UP ||
       mouse->action == CTUI_MOUSE_SCROLL_DOWN) &&
      framed(webview) &&
      ctui_wm_iframes_at(&webview->iframes, mouse->row, mouse->col, NULL, 0) ==
          *page_out) {
    *page_out = &webview->page;
    what = ctui_wm_page_mouse(*page_out, self, mouse);
  }

  return what;
}

CTUI_WM_PAGE *ctui_wm_webview_focus(CTUI_WM_WEBVIEW *webview,
                                    CTUI_WIDGET **widget_out) {
  if (framed(webview)) {
    CTUI_WM_PAGE *focus_page = ctui_wm_panes_focus(&webview->panes, widget_out);
    focus_page = focus_page
                     ? focus_page
                     : ctui_wm_iframes_focus(&webview->iframes, widget_out);

    if (focus_page) {
      return focus_page;
    }
  }

  return &webview->page;
}

/* the link under the pointer: link (-1 none) on `page`, the hand over one
 * (claimed during a mouse event, else set: a key moved the page) */
static void hover_set(CTUI_WM_WEBVIEW *webview, int link, CTUI_WM_PAGE *page) {
  webview->hover = link;
  webview->hover_pg = link >= 0 && page != &webview->page ? page : NULL;
  ctui_pointer_shape(link >= 0 ? "pointer" : NULL);
}

void ctui_wm_webview_unhover(CTUI_WM_WEBVIEW *webview) {
  /* a frame's page may be gone by now (the panes, iframes made again):
   * only the top page is told */
  if (webview->pointer_pg == &webview->page) {
    ctui_wm_page_hover(&webview->page, NULL, NULL);
  }

  webview->pointer_pg = NULL;
  hover_set(webview, -1, NULL);
}

int ctui_wm_webview_hover(CTUI_WM_WEBVIEW *webview, CTUI_WIDGET *self,
                          const CTUI_MOUSE_EVENT_DATA *mouse) {
  CTUI_WIDGET *page_widget;
  CTUI_WM_PAGE *page = ctui_wm_webview_at(webview, self, mouse->row, mouse->col,
                                          &page_widget, 0);
  int link = ctui_widget_contains(self, mouse->row, mouse->col)
                 ? ctui_wm_markup_view_link_at(&page->view, page_widget,
                                               mouse->row, mouse->col)
                 : -1;
  CTUI_WM_PAGE *on = link >= 0 && page != &webview->page ? page : NULL;
  int restyled = 0;

  if (webview->pointer_pg && webview->pointer_pg != page) {
    restyled |= ctui_wm_page_hover(webview->pointer_pg, NULL, NULL);
  }

  webview->pointer_pg = page;
  restyled |= ctui_wm_page_hover(
      page, page_widget,
      ctui_widget_contains(self, mouse->row, mouse->col) ? mouse : NULL);

  if (link == webview->hover && on == webview->hover_pg) {
    if (link >= 0) {
      ctui_pointer_shape("pointer"); /* claimed again: each event settles */
    }

    return restyled;
  }

  hover_set(webview, link, page);
  return 1;
}

int ctui_wm_webview_take(CTUI_WM_WEBVIEW *webview, CTUI_WM_FETCHED *fetched) {
  /* a picture's files made: drawn by the next draw */
  if (ctui_wm_pagectl_take(&webview->all->pics, fetched) ||
      ctui_wm_page_take(&webview->page, fetched)) {
    return 1;
  }

  return framed(webview) && (ctui_wm_panes_take(&webview->panes, fetched) ||
                             ctui_wm_iframes_take(&webview->iframes, fetched));
}

int ctui_wm_webview_loading(CTUI_WM_WEBVIEW *webview, long long *got,
                            long long *total) {
  int count = ctui_wm_page_loading(&webview->page, got, total);
  if (framed(webview)) {
    count += ctui_wm_panes_loading(&webview->panes, got, total);
    count += ctui_wm_iframes_loading(&webview->iframes, got, total);
  }

  return count;
}

int ctui_wm_webview_moving(const CTUI_WM_WEBVIEW *webview) {
  return webview->page.view.moving ||
         (framed(webview) && (ctui_wm_panes_moving(&webview->panes) ||
                              ctui_wm_iframes_moving(&webview->iframes)));
}

void ctui_wm_webview_stop(CTUI_WM_WEBVIEW *webview) {
  ctui_wm_page_stop_all(&webview->page);
  if (framed(webview)) {
    ctui_wm_panes_stop(&webview->panes);
    ctui_wm_iframes_stop(&webview->iframes);
  }
}
