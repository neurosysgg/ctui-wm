/* a page's iframes drawn in their boxes (src/webview/iframes.c): made
 * again when the page's reader mode changes (its iframes are others), a
 * Wikidot [[html]] block's box fitted to its page (Wikidot's own script
 * does that in a browser), a click in a box whose top is scrolled away
 * matched on the right line of its page */
#define _GNU_SOURCE

#include "markup/view.h"
#include "web/fetch.h"
#include "web/page.h"
#include "webview/iframes.h"
#include "webview/pagectl.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define BLOCK "https://w.wdfiles.com/local--html/p/h/w.wikidot.com/"

static char g_block[8192];

/* an article reader mode keeps, the frames outside it */
static const char TOP[] =
    "<title>Top</title><article><h1>Top</h1><p>The article, long enough "
    "to be what reader mode keeps: more words, and more words, and yet "
    "more words of it, a hundred letters and then some.</p></article>"
    "<div><iframe src=\"" BLOCK "\" class=html-block-iframe></iframe>"
    "<p>between</p><iframe src=\"https://a.test/plain\"></iframe>"
    "<p>after the frames</p></div>";

/* an iframe a narrow screen doesn't show, before the block */
static const char NARROW[] =
    "<title>Narrow</title><style>@media (max-width: 600px) {"
    " .wide { display: none } }</style><p>top</p>"
    "<iframe class=wide src=\"https://a.test/plain\"></iframe>"
    "<iframe src=\"" BLOCK "\" class=html-block-iframe></iframe>";

static int net_http(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                    char *err, size_t cap) {
  memset(rep, 0, sizeof *rep);
  const char *body = !strcmp(req->url, "https://a.test/top")      ? TOP
                     : !strcmp(req->url, "https://a.test/narrow") ? NARROW
                     : !strcmp(req->url, BLOCK)                   ? g_block
                     : !strcmp(req->url, "https://a.test/plain")  ? g_block
                                                                  : NULL;
  if (!body) {
    snprintf(err, cap, "no such page");
    return -1;
  }
  static const char HDR[] = "Content-Type: text/html\r\n";
  size_t bl = strlen(body);
  char *b = malloc(bl + sizeof HDR + 1);
  memcpy(b, body, bl + 1);
  memcpy(b + bl + 1, HDR, sizeof HDR);
  rep->status = 200;
  rep->body = b;
  rep->len = bl;
  rep->headers = b + bl + 1;
  rep->headers_len = sizeof HDR - 1;
  return 0;
}

static int net_header(const CTUI_WM_HTTP_REPLY *rep, const char *name,
                      char *val, size_t cap) {
  size_t n = strlen(name);
  if (!strncasecmp(rep->headers, name, n) && rep->headers[n] == ':') {
    snprintf(val, cap, "%s", "text/html");
    return 1;
  }
  return 0;
}

static const CTUI_WM_NET_OPS NET = {.http = net_http, .header = net_header};

static CTUI_COMPOSITOR *g_comp;
static CTUI_WIDGET g_w;

/* what's fetched taken (the page's, the frames'), then a draw as the web
 * view does it: the frames synced, the page settled and drawn, the
 * frames drawn over it */
static void draw(CTUI_WM_PAGE *p, CTUI_WM_FETCH *fx) {
  struct pollfd pf = {.fd = ctui_wm_fetch_fd(fx), .events = POLLIN};
  for (int i = 0; i < 100; i++) {
    CTUI_WM_FETCHED r;
    if (ctui_wm_fetch_take(fx, &r)) {
      if (!ctui_wm_page_take(p, &r) && !ctui_wm_iframes_take(&r)) {
        ctui_wm_fetched_free(&r);
      }
      continue;
    }
    long long got = 0, total = 0;
    if (!p->job && !ctui_wm_iframes_loading(&got, &total)) {
      break;
    }
    poll(&pf, 1, 20);
  }
  for (int k = 0; k < 3; k++) {
    ctui_wm_iframes_sync(p);
    ctui_wm_page_settle(p);
    ctui_compositor_clear(g_comp);
    ctui_wm_markup_view_draw(&p->view, &g_w, g_comp);
    ctui_wm_iframes_draw(p, &g_w, g_comp, 0xffffff, 0);
  }
}

/* the k-th iframe box of p's layout (its first and last line), NULL */
static const CTUI_WM_MARKUP_FRAME *box(const CTUI_WM_PAGE *p, int k) {
  const CTUI_WM_MARKUP_LINES *l = &p->view.lines;
  for (int i = 0; i < l->nframes; i++) {
    if (l->frames[i].style == CTUI_WM_MARKUP_FRAME_IMAGE && k-- == 0) {
      return &l->frames[i];
    }
  }
  return NULL;
}

int main(void) {
  ctui_log_init(E_ALL);
  size_t n = (size_t)snprintf(g_block, sizeof g_block, "<title>Block</title>");
  for (int i = 1; i <= 40; i++) {
    n += (size_t)snprintf(g_block + n, sizeof g_block - n, "<p>line %d</p>", i);
  }
  snprintf(g_block + n, sizeof g_block - n,
           "<p><a href=\"#x\">the link at the end</a></p>");
  g_comp = ctui_compositor_create(20, 80);
  g_w = ctui_widget_make(0, 0, 80, 20, NULL, NULL, NULL);
  ctui_widget_init(&g_w, g_comp);
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(&NET, 2, NULL);
  ctui_wm_iframes_init(&(CTUI_WM_PANES_OPS){.fx = fx});

  CTUI_WM_PAGE p;
  ctui_wm_page_init(&p, fx);
  p.iframes = 1;
  p.view.controls = 1; /* laid out as where frames are drawn */
  p.reader = 1;
  ctui_wm_page_open(&p, "https://a.test/top");
  draw(&p, fx);
  CTUI_TEST_ASSERT(!box(&p, 0), "reader mode: the article, no frames");
  ctui_wm_page_set_reader(&p, 0);
  /* the frames made, then their pages fetched, then fitted */
  for (int i = 0; i < 4; i++) {
    draw(&p, fx);
  }
  const CTUI_WM_MARKUP_FRAME *b0 = box(&p, 0), *b1 = box(&p, 1);
  CTUI_TEST_ASSERT(b0 && b1, "the whole page after reader mode: two boxes");
  CTUI_WIDGET *fw = NULL;
  CTUI_WM_PAGE *fp = NULL;
  for (int r = 0; b0 && r < g_w.h && !fp; r++) {
    for (int c = 0; c < g_w.w && !fp; c++) {
      fp = ctui_wm_iframes_at(r, c, &fw, 0);
    }
  }
  CTUI_TEST_ASSERT(fp && fp->cur.url && !strcmp(fp->cur.url, BLOCK),
                   "its frames made (reader mode had none): the block's page "
                   "in its box");
  int rows0 = b0 ? b0->last - b0->first + 1 : 0;
  int rows1 = b1 ? b1->last - b1->first + 1 : 0;
  CTUI_TEST_ASSERT(fp && rows0 == fp->view.lines.nlines && rows0 > 40 &&
                       rows1 < 15,
                   "the block's box as long as its page (%d rows, its page "
                   "%d lines), another iframe as the page says (%d)",
                   rows0, fp ? fp->view.lines.nlines : -1, rows1);
  /* scrolled so the block's first rows are above the top: its link at
   * the end clicked where it shows */
  int link = -1;
  for (int i = 0; fp && i < fp->view.lines.nlinks; i++) {
    link = !strcmp(fp->view.lines.links[i], "#x") ? i : link;
  }
  int li = fp && link >= 0 ? fp->view.lines.link_line[link] : -1;
  p.view.top = b0 ? b0->first + li - 3 : 0;
  draw(&p, fx);
  b0 = box(&p, 0);
  int row = b0 ? b0->first + li - p.view.top : -1;
  int col = b0 ? b0->col + 2 : 0;
  CTUI_WM_PAGE *hit = ctui_wm_iframes_at(g_w.y + row, g_w.x + col, &fw, 0);
  int got = hit ? ctui_wm_markup_view_link_at(&hit->view, fw, g_w.y + row,
                                              g_w.x + col)
                : -2;
  CTUI_TEST_ASSERT(hit == fp && got == link,
                   "its top scrolled away: a click on the link's row hits "
                   "the link (%d, wanted %d)",
                   got, link);
  CTUI_TEST_ASSERT(fp && fp->view.top == 0 && fp->view.page > 0,
                   "the block itself doesn't scroll: its page from its top");

  /* the screen narrowed: a restyle lays out one iframe less -- the box
   * left still shows its own page, not the one before it */
  ctui_wm_markup_set_viewport(80, 20, 0);
  ctui_wm_page_open(&p, "https://a.test/narrow");
  for (int i = 0; i < 4; i++) {
    draw(&p, fx);
  }
  CTUI_TEST_ASSERT(box(&p, 0) && box(&p, 1), "wide: both iframes laid out");
  ctui_wm_markup_set_viewport(70, 20, 0);
  ctui_wm_page_restyle(&p);
  for (int i = 0; i < 2; i++) {
    draw(&p, fx);
  }
  b0 = box(&p, 0);
  fp = NULL;
  for (int r = b0 ? b0->first - p.view.top : g_w.h; r < g_w.h && !fp; r++) {
    for (int c = 0; c < g_w.w && !fp; c++) {
      fp = ctui_wm_iframes_at(g_w.y + r, g_w.x + c, &fw, 0);
    }
  }
  CTUI_TEST_ASSERT(b0 && !box(&p, 1) && fp && fp->cur.url &&
                       !strcmp(fp->cur.url, BLOCK),
                   "narrow: one box, showing the block (%s)",
                   fp && fp->cur.url ? fp->cur.url : "none");
  ctui_wm_markup_set_viewport(0, 0, 0);

  ctui_wm_iframes_free();
  ctui_wm_page_free(&p);
  ctui_wm_fetch_free(fx);
  ctui_compositor_free(g_comp);
  return ctui_test_summary();
}
