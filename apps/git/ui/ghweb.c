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

static const CTUI_WM_NET_OPS NET = {.http = cserve_net_http,
                                    .header = cserve_http_reply_header,
                                    .http_stream = cserve_net_http_stream};

static int on_fetch(CTUI_WIDGET *self, CTUI_EVENT *event) {
  GIT_UI *ui = self->widget_data;
  (void)event;
  CTUI_WM_FETCHED fetched;

  while (ctui_wm_fetch_take(ui->web.fx, &fetched)) {
    if (!ctui_wm_webview_take(&ui->web.wv, &fetched) &&
        !ctui_wm_page_take(&ui->web.card, &fetched)) {
      ctui_wm_fetched_free(&fetched);
    }
  }

  return 1;
}

int ctui_wm_git_web_init(GIT_UI *ui) {
  char dir[4096];
  ui->web.fx = ctui_wm_fetch_new(
      &NET, 4, ctui_wm_cache_dir(dir, sizeof dir) == 0 ? dir : NULL);

  if (!ui->web.fx) {
    return -1;
  }

  ctui_wm_webview_init(&ui->web.wv, &ui->web.views, &ui->sh, ui->web.fx, 0);
  ui->web.wv.page.reader = 0;
  ctui_wm_page_init(&ui->web.card, ui->web.fx);

  return 0;
}

void ctui_wm_git_web_start(GIT_UI *ui, int cols, int rows,
                           CTUI_WIDGET *widget) {
  ctui_wm_webview_start(&ui->web.wv, cols, rows);
  ctui_wm_webview_setup(&ui->web.wv, &ui->web.card);
  ui->web.card.reader = 0;
  ctui_io_watch(ctui_wm_fetch_fd(ui->web.fx), CTUI_IO_READ, widget, on_fetch);
}

void ctui_wm_git_web_free(GIT_UI *ui) {
  if (!ui->web.fx) {
    return;
  }

  ctui_drawn_under_clear(&ui->web.card_under);
  free(ui->web.card_under.put);
  free(ui->web.card_under.next);
  ctui_wm_page_free(&ui->web.card);
  ctui_wm_webview_free(&ui->web.wv);
  ctui_wm_fetch_free(ui->web.fx);
  ui->web.fx = NULL;
}

CTUI_WM_PAGE *ctui_wm_git_web_readme(GIT_UI *ui) { return &ui->web.wv.page; }
CTUI_WM_PAGE *ctui_wm_git_web_card(GIT_UI *ui) { return &ui->web.card; }

void ctui_wm_git_web_draw(GIT_UI *ui, CTUI_WM_PAGE *page, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp) {
  if (ctui_wm_webview_layout(&ui->web.wv)) {
    ctui_wm_markup_view_relayout(&ui->web.card.view);
  }

  if (page == &ui->web.card) {
    ctui_wm_webview_hide(&ui->web.wv);
    ctui_wm_webview_draw_page(&ui->web.wv, page, self, comp,
                              &ui->web.card_under);
  }

  else {
    ctui_drawn_under_clear(&ui->web.card_under);
    ctui_wm_webview_draw(&ui->web.wv, self, comp);
  }
}

void ctui_wm_git_web_hide(GIT_UI *ui) {
  ctui_wm_webview_hide(&ui->web.wv);
  ctui_drawn_under_clear(&ui->web.card_under);
}
