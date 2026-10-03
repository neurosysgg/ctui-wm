/* ctui-git's web pages (webview/webview.h): a GitHub repo's README and a
 * search result's card drawn as ctui-web draws a page -- frames, tables,
 * code on its field, the README's pictures and badges (relative ones from
 * the repo's raw files) -- fetched over the net plugin's client. */
#define _GNU_SOURCE

#include "git_internal.h"

#include "http.h"
#include "net.h"
#include "web/cache.h"
#include "webview/webview.h"

#include <stdlib.h>

static const CTUI_WM_NET_OPS NET = {.http = ctui_wm_net_http,
                                    .header = ctui_wm_http_reply_header,
                                    .http_stream = ctui_wm_net_http_stream};

static CTUI_WM_FETCH *g_fx;
static CTUI_WM_WEBVIEW g_wv; /* its page: the README */
static CTUI_WM_PAGE g_card;
static CTUI_WM_DRAWN_UNDER g_card_under;

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  CTUI_WM_FETCHED r;
  while (ctui_wm_fetch_take(g_fx, &r)) {
    if (!ctui_wm_webview_take(&g_wv, &r) && !ctui_wm_page_take(&g_card, &r)) {
      ctui_wm_fetched_free(&r);
    }
  }
  return 1;
}

int ctui_wm_git_web_init(void) {
  char dir[4096];
  g_fx = ctui_wm_fetch_new(
      &NET, 4, ctui_wm_cache_dir(dir, sizeof dir) == 0 ? dir : NULL);
  if (!g_fx) {
    return -1;
  }
  ctui_wm_webview_init(&g_wv, &g_sh, g_fx, 0);
  g_wv.page.reader = 0;
  ctui_wm_page_init(&g_card, g_fx);
  return 0;
}

void ctui_wm_git_web_start(int cols, int rows, CTUI_WIDGET *w) {
  ctui_wm_webview_start(&g_wv, cols, rows);
  ctui_wm_webview_setup(&g_wv, &g_card);
  g_card.reader = 0;
  ctui_io_watch(ctui_wm_fetch_fd(g_fx), CTUI_IO_READ, w, on_fetch);
}

void ctui_wm_git_web_free(void) {
  if (!g_fx) {
    return;
  }
  ctui_wm_drawn_under_clear(&g_card_under);
  free(g_card_under.put);
  free(g_card_under.next);
  ctui_wm_page_free(&g_card);
  ctui_wm_webview_free(&g_wv);
  ctui_wm_fetch_free(g_fx);
  g_fx = NULL;
}

CTUI_WM_PAGE *ctui_wm_git_web_readme(void) { return &g_wv.page; }
CTUI_WM_PAGE *ctui_wm_git_web_card(void) { return &g_card; }

void ctui_wm_git_web_draw(CTUI_WM_PAGE *p, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp) {
  if (ctui_wm_webview_layout(&g_wv)) {
    ctui_wm_markup_view_relayout(&g_card.view);
  }
  if (p == &g_card) {
    ctui_wm_webview_hide(&g_wv);
    ctui_wm_webview_draw_page(&g_wv, p, self, comp, &g_card_under);
  } else {
    ctui_wm_drawn_under_clear(&g_card_under);
    ctui_wm_webview_draw(&g_wv, self, comp);
  }
}

void ctui_wm_git_web_hide(void) {
  ctui_wm_webview_hide(&g_wv);
  ctui_wm_drawn_under_clear(&g_card_under);
}
