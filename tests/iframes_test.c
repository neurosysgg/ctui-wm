/* a page's iframes drawn in their boxes (src/webview/iframes.c): made
 * again when the page's reader mode changes (its iframes are others), a
 * Wikidot [[html]] block's box fitted to its page (Wikidot's own script
 * does that in a browser), a click in a box whose top is scrolled away
 * matched on the right line of its page; a wheel a frame can't follow
 * scrolls the page round it, the frame with the keys says so */
#define _GNU_SOURCE

#include "markup/view.h"
#include "web/fetch.h"
#include "web/filter.h"
#include "web/page.h"
#include "webview/iframes.h"
#include "webview/webview.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <stdatomic.h>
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

/* a long page: a frame with nothing to scroll (a player's page without
 * its script), then one longer than its box */
static char g_long[8192];
static const char TINY[] = "<title>Player</title><p>needs its script</p>";
static const char LINKED[] =
    "<title>Linked</title><p>plain words</p><p><a href=\"#x\">a link</a></p>";

/* a page with an advert's frame; how often the advert's host was asked */
static const char ADFRAME[] =
    "<title>Ad</title><p>top</p><iframe src=\"https://ads.test/x\" "
    "width=400 height=64></iframe><p>after</p>";
static atomic_int g_ads; /* the fetch workers count it */

static int net_http(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                    char *err, size_t cap) {
  memset(rep, 0, sizeof *rep);
  g_ads += !strncmp(req->url, "https://ads.test/", 17);
  const char *body = !strcmp(req->url, "https://a.test/adframe")  ? ADFRAME
                     : !strcmp(req->url, "https://a.test/top")    ? TOP
                     : !strcmp(req->url, "https://a.test/narrow") ? NARROW
                     : !strcmp(req->url, BLOCK)                   ? g_block
                     : !strcmp(req->url, "https://a.test/plain")  ? g_block
                     : !strcmp(req->url, "https://a.test/long")   ? g_long
                     : !strcmp(req->url, "https://a.test/tiny")   ? TINY
                     : !strcmp(req->url, "https://a.test/linked") ? LINKED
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
/* the program's web views; the iframes drawn (a set of their own, then a
 * view's) */
static CTUI_WM_WEBVIEWS g_views;
static CTUI_WM_IFRAMES g_own, *g_fr = &g_own;

/* what's fetched taken (the page's, the frames'), then a draw as the web
 * view does it: the frames synced, the page settled and drawn, the
 * frames drawn over it */
static void draw(CTUI_WM_PAGE *p, CTUI_WM_FETCH *fx) {
  struct pollfd pf = {.fd = ctui_wm_fetch_fd(fx), .events = POLLIN};
  for (int i = 0; i < 100; i++) {
    CTUI_WM_FETCHED r;
    if (ctui_wm_fetch_take(fx, &r)) {
      if (!ctui_wm_page_take(p, &r) && !ctui_wm_iframes_take(g_fr, &r)) {
        ctui_wm_fetched_free(&r);
      }
      continue;
    }
    long long got = 0, total = 0;
    if (!p->job && !ctui_wm_iframes_loading(g_fr, &got, &total)) {
      break;
    }
    poll(&pf, 1, 20);
  }
  for (int k = 0; k < 3; k++) {
    ctui_wm_iframes_sync(g_fr, p);
    ctui_wm_page_settle(p);
    ctui_compositor_clear(g_comp);
    ctui_wm_markup_view_draw(&p->view, &g_w, g_comp);
    ctui_wm_iframes_draw(g_fr, p, &g_w, g_comp, 0xffffff, 0);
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
  n = (size_t)snprintf(g_long, sizeof g_long,
                       "<title>Long</title><p>top</p><iframe "
                       "src=\"https://a.test/tiny\" width=400 height=160>"
                       "</iframe><iframe src=\"https://a.test/plain\" "
                       "width=400 height=160></iframe>");
  for (int i = 1; i <= 60; i++) {
    n += (size_t)snprintf(g_long + n, sizeof g_long - n, "<p>more %d</p>", i);
  }
  g_comp = ctui_compositor_create(20, 80);
  g_w = ctui_widget_make(0, 0, 80, 20, NULL, NULL, NULL);
  ctui_widget_init(&g_w, g_comp);
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(&NET, 2, NULL);
  ctui_wm_iframes_init(g_fr, &(CTUI_WM_PANES_OPS){.fx = fx});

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
      fp = ctui_wm_iframes_at(g_fr, r, c, &fw, 0);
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
  CTUI_WM_PAGE *hit =
      ctui_wm_iframes_at(g_fr, g_w.y + row, g_w.x + col, &fw, 0);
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
      fp = ctui_wm_iframes_at(g_fr, g_w.y + r, g_w.x + c, &fw, 0);
    }
  }
  CTUI_TEST_ASSERT(b0 && !box(&p, 1) && fp && fp->cur.url &&
                       !strcmp(fp->cur.url, BLOCK),
                   "narrow: one box, showing the block (%s)",
                   fp && fp->cur.url ? fp->cur.url : "none");
  ctui_wm_markup_set_viewport(0, 0, 0);
  ctui_wm_iframes_free(g_fr);
  ctui_wm_page_free(&p);

  /* the wheel over a frame: the page's when the frame can't follow it */
  CTUI_WM_WEBVIEW wv = {
      .flags = CTUI_WM_WEBVIEW_FRAMES, .all = &g_views, .framed = 1};
  ctui_wm_webview_show(&g_views, &wv);
  ctui_wm_iframes_init(&wv.iframes, &(CTUI_WM_PANES_OPS){.fx = fx});
  g_fr = &wv.iframes; /* the view's own */
  ctui_wm_page_init(&wv.page, fx);
  wv.page.iframes = 1;
  wv.page.view.controls = 1;
  ctui_wm_page_open(&wv.page, "https://a.test/long");
  for (int i = 0; i < 4; i++) {
    draw(&wv.page, fx);
  }
  int at[2][2] = {{-1, -1}, {-1, -1}}; /* each frame's first cell */
  for (int k = 0; k < 2; k++) {
    const CTUI_WM_MARKUP_FRAME *b = box(&wv.page, k);
    at[k][0] = b ? g_w.y + b->first - wv.page.view.top : -1;
    at[k][1] = b ? g_w.x + b->col : -1;
  }
  CTUI_MOUSE_EVENT_DATA m = {
      .action = CTUI_MOUSE_SCROLL_DOWN, .row = at[0][0], .col = at[0][1] + 1};
  CTUI_WM_PAGE *wp = ctui_wm_iframes_at(g_fr, m.row, m.col, &fw, 0);
  CTUI_WM_PAGE *tiny = wp;
  int what = wp ? ctui_wm_webview_mouse(&wv, &g_w, &wp, fw, &m) : -1;
  CTUI_TEST_ASSERT(tiny && tiny != &wv.page && wp == &wv.page &&
                       what == CTUI_WM_PAGE_DONE && wv.page.view.top == 3,
                   "the wheel over a frame with nothing to scroll: the page "
                   "scrolls (top %d)",
                   wv.page.view.top);
  draw(&wv.page, fx);
  b1 = box(&wv.page, 1);
  m.row = b1 ? g_w.y + b1->first - wv.page.view.top : -1;
  m.col = b1 ? g_w.x + b1->col + 1 : -1;
  wp = ctui_wm_iframes_at(g_fr, m.row, m.col, &fw, 0);
  CTUI_WM_PAGE *plain = wp;
  ctui_wm_webview_mouse(&wv, &g_w, &wp, fw, &m);
  CTUI_TEST_ASSERT(plain && wp == plain && plain->view.top == 3 &&
                       wv.page.view.top == 3,
                   "over one longer than its box: the frame scrolls, the "
                   "page stays");
  m.action = CTUI_MOUSE_SCROLL_UP;
  ctui_wm_webview_mouse(&wv, &g_w, &wp, fw, &m);
  ctui_wm_webview_mouse(&wv, &g_w, &wp, fw, &m);
  CTUI_TEST_ASSERT(plain && plain->view.top == 0 && wp == &wv.page &&
                       wv.page.view.top == 0,
                   "back at its top, the wheel goes on to the page");

  /* the keys in a frame: a tag in its top right corner */
  draw(&wv.page, fx);
  CTUI_SCREEN *s = ctui_screen_create(20, 80);
  ctui_compositor_blit(g_comp, s);
  int before = ctui_test_row_contains(s, at[1][0], "keys here");
  b1 = box(&wv.page, 1);
  int r1 = b1 ? g_w.y + b1->first - wv.page.view.top : -1;
  ctui_wm_iframes_at(g_fr, r1, b1 ? g_w.x + b1->col + 1 : -1, NULL, 1);
  draw(&wv.page, fx);
  ctui_compositor_blit(g_comp, s);
  CTUI_TEST_ASSERT(!before && r1 >= 0 &&
                       ctui_test_row_contains(s, r1, "◆ keys here · w"),
                   "a click gives a frame the keys: its tag shows");
  ctui_wm_iframes_at(g_fr, 0, 0, NULL, 1);
  draw(&wv.page, fx);
  ctui_compositor_blit(g_comp, s);
  CTUI_TEST_ASSERT(!ctui_test_row_contains(s, r1, "keys here"),
                   "a click outside: the page has them, no tag");
  ctui_screen_free(s);

  /* a second view shown (a browser's other tab): the first one's iframes
   * kept -- their pages, history, scripts -- the second's page the one
   * the keys and a click find; shown again, the same frames, not made
   * again */
  CTUI_WM_WEBVIEW other = {.flags = CTUI_WM_WEBVIEW_FRAMES, .all = &g_views};
  ctui_wm_page_init(&other.page, fx);
  int col1 = b1 ? g_w.x + b1->col + 1 : -1;
  CTUI_WM_PAGE *kept = ctui_wm_iframes_at(&wv.iframes, r1, col1, NULL, 0);
  unsigned made = wv.iframes.made;
  ctui_wm_webview_show(&g_views, &other);
  CTUI_WIDGET *ow = NULL;
  CTUI_TEST_ASSERT(
      !ctui_wm_webview_shown(&wv) && ctui_wm_webview_shown(&other) && kept &&
          wv.iframes.n == 2 && wv.iframes.made == made &&
          ctui_wm_webview_at(&other, &g_w, r1, col1, &ow, 0) == &other.page &&
          ctui_wm_webview_focus(&other, NULL) == &other.page,
      "another view shown: the first's iframes kept, the second's page "
      "alone");
  ctui_wm_webview_show(&g_views, &wv);
  draw(&wv.page, fx);
  CTUI_TEST_ASSERT(ctui_wm_webview_shown(&wv) && wv.iframes.made == made &&
                       ctui_wm_iframes_at(g_fr, r1, col1, NULL, 0) == kept,
                   "shown again: the same iframes, not made again");
  ctui_wm_page_free(&other.page);

  ctui_wm_webview_show(&g_views, NULL);
  ctui_wm_iframes_free(g_fr);
  g_fr = &g_own;
  ctui_wm_page_free(&wv.page);

  /* the pointer over a link: the hand (ctui_pointer_shape()), off it the
   * arrow */
  CTUI_WM_WEBVIEW lv = {.hover = -1};
  ctui_wm_page_init(&lv.page, fx);
  ctui_wm_page_open(&lv.page, "https://a.test/linked");
  draw(&lv.page, fx);
  int lr = -1, lc = -1, pr = -1;
  for (int r = 0; r < g_w.h && lr < 0; r++) {
    for (int c = 0; c < g_w.w && lr < 0; c++) {
      if (ctui_wm_markup_view_link_at(&lv.page.view, &g_w, r, c) >= 0) {
        lr = r;
        lc = c;
      }
    }
  }
  pr = lr > 0 ? lr - 1 : g_w.h - 1;
  CTUI_MOUSE_EVENT_DATA hm = {.action = CTUI_MOUSE_MOTION,
                              .button = -1,
                              .row = lr,
                              .col = lc,
                              .px = -1,
                              .py = -1};
  int moved = ctui_wm_webview_hover(&lv, &g_w, &hm);
  CTUI_TEST_ASSERT(lr >= 0 && moved && lv.hover >= 0 &&
                       strcmp(ctui_pointer_current(), "pointer") == 0,
                   "over a link: the hand (%s)", ctui_pointer_current());
  hm.row = pr;
  hm.col = 0;
  moved = ctui_wm_webview_hover(&lv, &g_w, &hm);
  CTUI_TEST_ASSERT(moved && lv.hover < 0 &&
                       strcmp(ctui_pointer_current(), "default") == 0,
                   "off it: the arrow (%s)", ctui_pointer_current());
  ctui_wm_page_free(&lv.page);

  /* a frame the lists block: its stand-in in the box, never asked for;
   * its link loads it this once */
  CTUI_WM_FILTER_APP fa = {.f = ctui_wm_filter_new()};
  ctui_wm_filter_add(fa.f, "||ads.test^\n", 12, "test", NULL);
  CTUI_WM_IFRAMES af;
  ctui_wm_iframes_init(&af, &(CTUI_WM_PANES_OPS){.fx = fx});
  g_fr = &af;
  CTUI_WM_PAGE ad;
  ctui_wm_page_init(&ad, fx);
  ad.filters = &fa;
  ad.reader = 0;
  ad.iframes = 1;
  ad.view.controls = 1;
  ctui_wm_page_open(&ad, "https://a.test/adframe");
  for (int i = 0; i < 3; i++) {
    draw(&ad, fx);
  }
  CTUI_WM_PAGE *bp = NULL;
  for (int r = 0; r < g_w.h && !bp; r++) {
    for (int c = 0; c < g_w.w && !bp; c++) {
      bp = ctui_wm_iframes_at(g_fr, r, c, &fw, 0);
    }
  }
  int said = 0;
  for (int i = 0; bp && i < bp->view.lines.nlines; i++) {
    const CTUI_WM_MARKUP_LINE *ln = &bp->view.lines.lines[i];
    for (uint32_t k = ln->run; k < ln->run + ln->nrun; k++) {
      said |= !strncmp(bp->view.lines.text + bp->view.lines.runs[k].off,
                       "ads.test", 8);
    }
  }
  CTUI_TEST_ASSERT(bp && bp->shows_blocked && said && g_ads == 0 &&
                       bp->view.lines.nlinks == 1 && ad.filtered == 1,
                   "a blocked frame: a line naming its host in its box, "
                   "a link to load it, nothing asked (%d %d)",
                   said, g_ads);
  if (bp) {
    ctui_wm_page_open(bp, bp->view.lines.links[0]);
    draw(&ad, fx);
  }
  CTUI_TEST_ASSERT(g_ads == 1, "its link: asked this once");
  ctui_wm_iframes_free(&af);
  ctui_wm_page_free(&ad);
  ctui_wm_filter_close(&fa);
  ctui_wm_fetch_free(fx);
  ctui_compositor_free(g_comp);
  return ctui_test_summary();
}
