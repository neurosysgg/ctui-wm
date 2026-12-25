#ifndef CTUI_WM_APP_WEBVIEW_H
#define CTUI_WM_APP_WEBVIEW_H

#include "app/appshell.h"
#include "look/drawn.h"
#include "web/fetch.h"
#include "web/page.h"
#include "webview/iframes.h"
#include "webview/pagectl.h"
#include "webview/panes.h"

#include "ctui.h"

#include <stdint.h>

/* A web page on screen the way ctui-web shows one (PLAN.md "Next": the
 * HTML / CSS / HTTP additions brought to the other apps): one page view
 * (web/page.h) set up and drawn in one place, so what the browser learns
 * the apps showing HTML -- ctui-mail's mails, ctui-feeds' items and
 * linked pages, ctui-git's READMEs -- have too. It sets the page up in
 * the look's colours (the paper, the link roles), tells @media the
 * terminal's size and paper and kitty's cell size, and where controls
 * are drawn (a look, in kitty) loads the picture decoders (plugins/img,
 * plugins/svg the first time a page has an SVG) and draws the page's
 * frames, controls, panels and pictures (webview/pagectl.h); with FRAMES, a
 * frameset's frames in panes (webview/panes.h) and iframes in their boxes
 * (webview/iframes.h). Elsewhere the page is its text, as before.
 *
 * Several web views a program (a browser's tabs), one of them shown; each
 * keeps its own panes and iframes -- their history, their scripts -- while
 * it's hidden (session 209), only its pictures taken away. The first one
 * made is shown. */

enum {
  /* framesets as panes, iframes drawn in their boxes (the browser's, a
   * linked page's); without it their link lines */
  CTUI_WM_WEBVIEW_FRAMES = 1,
};

/* a program's web views: the one shown and what all of them share: the
 * picture files made (gone with the last view), the decoders loaded the
 * first time a page needs one. Zeroed to start, the app's (one a
 * program); the views point to it */
typedef struct {
  struct CTUI_WM_WEBVIEW *shown;
  CTUI_WM_PAGECTL_PICS pics;
  /* plugins/svg's and plugins/pix's decoders, NULL when they can't be
   * loaded; each tried once */
  const CTUI_WM_IMAGE_OPS *svg, *more;
  int svg_tried, more_tried;
} CTUI_WM_WEBVIEWS;

typedef struct CTUI_WM_WEBVIEW {
  CTUI_WM_WEBVIEWS *all; /* the program's */
  CTUI_WM_PAGE page;     /* the page shown; its hooks (src, local, may,
                          * bytes, visited, reader) are the app's to set */
  const CTUI_WM_APPSHELL *sh;
  int flags;
  /* a frameset's panes, the page's iframes (FRAMES; set up once it's
   * started: framed) */
  int framed;
  CTUI_WM_PANES panes;
  CTUI_WM_IFRAMES iframes;
  int look; /* colours from the look */
  CTUI_CELL roles[CMARKUP_ROLES];
  /* the look's: the page's paper (its sunken field), the face round it,
   * text, dimmed text, the accent (0xRRGGBB) */
  uint32_t paper, face, text, dim, accent;
  int drawn; /* controls drawn: pictures decoded */
  CTUI_DRAWN_UNDER under;
  int cw, ch; /* kitty's cell size the pages were laid out for */
  /* the terminal @media was told about (cols x rows, its paper dark), and
   * the size it has now while a resize settles (vp_timer running) */
  int vp_cols, vp_rows, vp_dark;
  int vp_want_cols, vp_want_rows;
  long long vp_changed; /* when it last changed (ms) */
  CTUI_TIMER *vp_timer;
  CTUI_WIDGET vp_w; /* the timer's widget: its data is the view */
  /* the link under the pointer (-1 none) and whose page it is (NULL: the
   * top page's); the pointer is a hand over it */
  int hover;
  CTUI_WM_PAGE *hover_pg;
  /* the page whose :hover the pointer is (page_hover()), NULL none */
  CTUI_WM_PAGE *pointer_pg;
  /* a frame's link aimed at _blank: the app's to open in a window of
   * its own (NULL: the top page, as _top) */
  void (*blank)(void *ctx, const char *url);
  void *blank_ctx;
} CTUI_WM_WEBVIEW;

/* `webview` set up on sh's look and style, one of all's views, fetching through
 * `fetch` (the app's), its page empty; flags CTUI_WM_WEBVIEW_*. No terminal
 * needed yet. */
void ctui_wm_webview_init(CTUI_WM_WEBVIEW *webview, CTUI_WM_WEBVIEWS *all,
                          const CTUI_WM_APPSHELL *shell, CTUI_WM_FETCH *fetch,
                          int flags);
/* once the terminal is (after ctui_wm_appshell_setup(): whether controls
 * are drawn is known then): @media told the terminal's cols x rows and
 * whether the paper is dark, the picture decoders loaded where controls
 * are drawn */
void ctui_wm_webview_start(CTUI_WM_WEBVIEW *webview, int cols, int rows);
/* `webview` gone; the pictures' files with it when it's the one shown (the last
 * freed: show another first when closing one of several) */
void ctui_wm_webview_free(CTUI_WM_WEBVIEW *webview);

/* `webview` the view shown from now on (of all's): the one before hidden (its
 * pictures taken away, its frames kept), `webview` laid out for the terminal as
 * it is now. NULL: none shown */
void ctui_wm_webview_show(CTUI_WM_WEBVIEWS *all, CTUI_WM_WEBVIEW *webview);
/* 1 if `webview` is the view shown */
int ctui_wm_webview_shown(const CTUI_WM_WEBVIEW *webview);

/* `page` (another page: a frame's, a second view's) made like w's own: its
 * colours, the pages followed, its pictures */
void ctui_wm_webview_setup(CTUI_WM_WEBVIEW *webview, CTUI_WM_PAGE *page);

/* from the widget's layout: the pages laid out again when kitty's cell
 * size changed (pictures are laid out at their own size in it): 1 if it
 * did (the app's other pages then: ctui_wm_markup_view_relayout()) */
int ctui_wm_webview_layout(CTUI_WM_WEBVIEW *webview);
/* the page drawn into self -- a frameset's panes, else the page and its
 * iframes -- its clock (<blink>, <marquee>) now: 1, or 0 when nothing
 * is shown (self untouched: the app's to say why) */
int ctui_wm_webview_draw(CTUI_WM_WEBVIEW *webview, CTUI_WIDGET *self,
                         CTUI_COMPOSITOR *comp);
/* `page` (set up by ctui_wm_webview_setup()) drawn into self, its controls
 * through `under` (the app's, one per place it draws) */
void ctui_wm_webview_draw_page(CTUI_WM_WEBVIEW *webview, CTUI_WM_PAGE *page,
                               CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                               CTUI_DRAWN_UNDER *under);
/* what was drawn under the page (its pictures, its controls) taken away:
 * when the app draws something else where it was */
void ctui_wm_webview_hide(CTUI_WM_WEBVIEW *webview);

/* the page drawn at screen cell (row, col) of self (where the page is drawn):
 * a pane's, an iframe's, else w's own, its widget in *widget_out; focus: it
 * gets the keys (a click) */
CTUI_WM_PAGE *ctui_wm_webview_at(CTUI_WM_WEBVIEW *webview, CTUI_WIDGET *self,
                                 int row, int col, CTUI_WIDGET **widget_out,
                                 int focus);
/* `mouse` on page `page_out` drawn in `page_widget` (ctui_wm_webview_at()'s):
 * ctui_wm_page_mouse(). A wheel an iframe can't follow (at its end, or
 * nothing to scroll: a player's page without its script) scrolls the page
 * round it, as in a browser; *page_out is then w's own */
int ctui_wm_webview_mouse(CTUI_WM_WEBVIEW *webview, CTUI_WIDGET *self,
                          CTUI_WM_PAGE **page_out, CTUI_WIDGET *page_widget,
                          const CTUI_MOUSE_EVENT_DATA *mouse);
/* the page with the keys (a pane, an iframe, else w's own), its widget
 * in *widget_out when it isn't w's (left alone then) */
CTUI_WM_PAGE *ctui_wm_webview_focus(CTUI_WM_WEBVIEW *webview,
                                    CTUI_WIDGET **widget_out);
/* the pointer moved over self: the link under it followed (webview->hover,
 * webview->hover_pg; the pointer's hand claimed over one,
 * ctui_pointer_shape()), the page's element under it told
 * (ctui_wm_page_hover(): :hover, mouse events). 1 if that changed or the page
 * waits for a restyle */
int ctui_wm_webview_hover(CTUI_WM_WEBVIEW *webview, CTUI_WIDGET *self,
                          const CTUI_MOUSE_EVENT_DATA *mouse);
/* no link under the pointer (a key moved the page, another came), the
 * top page's :hover none */
void ctui_wm_webview_unhover(CTUI_WM_WEBVIEW *webview);

/* a fetch result: 1 if it was the page's, a pane's or an iframe's (taken,
 * `fetched` freed), 0 if not (`fetched` untouched) */
int ctui_wm_webview_take(CTUI_WM_WEBVIEW *webview, CTUI_WM_FETCHED *fetched);
/* the fetches waiting, as ctui_wm_page_loading()'s, the panes' and
 * iframes' too */
int ctui_wm_webview_loading(CTUI_WM_WEBVIEW *webview, long long *got,
                            long long *total);
/* 1 if something shown moves (<blink>, <marquee>): drawn again on a
 * tick then */
int ctui_wm_webview_moving(const CTUI_WM_WEBVIEW *webview);
/* every fetch stopped: the page's, its sheets and pictures, the panes'
 * and iframes' */
void ctui_wm_webview_stop(CTUI_WM_WEBVIEW *webview);

#endif
