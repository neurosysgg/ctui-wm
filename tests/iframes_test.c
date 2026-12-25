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

static int net_http(const CSERVE_HTTP_REQ *req, CSERVE_HTTP_REPLY *reply,
                    char *err, size_t cap) {
  memset(reply, 0, sizeof *reply);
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
  size_t text_len = strlen(body);
  char *buf = malloc(text_len + sizeof HDR + 1);

  memcpy(buf, body, text_len + 1);
  memcpy(buf + text_len + 1, HDR, sizeof HDR);
  reply->status = 200;
  reply->body = buf;
  reply->len = text_len;
  reply->headers = buf + text_len + 1;
  reply->headers_len = sizeof HDR - 1;

  return 0;
}

static int net_header(const CSERVE_HTTP_REPLY *reply, const char *name,
                      char *val, size_t cap) {
  size_t len = strlen(name);
  if (!strncasecmp(reply->headers, name, len) && reply->headers[len] == ':') {
    snprintf(val, cap, "%s", "text/html");
    return 1;
  }

  return 0;
}

static const CTUI_WM_NET_OPS NET = {.http = net_http, .header = net_header};

static CTUI_COMPOSITOR *g_comp;
static CTUI_WIDGET g_widget;
/* the program's web views; the iframes drawn (a set of their own, then a
 * view's) */
static CTUI_WM_WEBVIEWS g_views;
static CTUI_WM_IFRAMES g_own, *g_iframes = &g_own;

/* what's fetched taken (the page's, the frames'), then a draw as the web
 * view does it: the frames synced, the page settled and drawn, the
 * frames drawn over it */
static void draw(CTUI_WM_PAGE *page, CTUI_WM_FETCH *fetch) {
  struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
  for (int i = 0; i < 100; i++) {
    CTUI_WM_FETCHED fetched;
    if (ctui_wm_fetch_take(fetch, &fetched)) {
      if (!ctui_wm_page_take(page, &fetched) &&
          !ctui_wm_iframes_take(g_iframes, &fetched)) {
        ctui_wm_fetched_free(&fetched);
      }

      continue;
    }

    long long got = 0;
    long long total = 0;

    if (!page->job && !ctui_wm_iframes_loading(g_iframes, &got, &total)) {
      break;
    }

    poll(&poll_fd, 1, 20);
  }

  for (int k = 0; k < 3; k++) {
    ctui_wm_iframes_sync(g_iframes, page);
    ctui_wm_page_settle(page);
    ctui_compositor_clear(g_comp);
    ctui_wm_markup_view_draw(&page->view, &g_widget, g_comp);
    ctui_wm_iframes_draw(g_iframes, page, &g_widget, g_comp, 0xffffff, 0);
  }
}

/* iframe box number `nth` of `page`'s layout (its first and last line), NULL */
static const CMARKUP_FRAME *box(const CTUI_WM_PAGE *page, int nth) {
  const CMARKUP_LINES *lines = &page->view.lines;
  for (int i = 0; i < lines->nframes; i++) {
    if (lines->frames[i].style == CMARKUP_FRAME_IMAGE && nth-- == 0) {
      return &lines->frames[i];
    }
  }

  return NULL;
}

int main(void) {
  ctui_log_init(E_ALL);
  size_t written =
      (size_t)snprintf(g_block, sizeof g_block, "<title>Block</title>");

  for (int i = 1; i <= 40; i++) {
    written += (size_t)snprintf(g_block + written, sizeof g_block - written,
                                "<p>line %d</p>", i);
  }

  snprintf(g_block + written, sizeof g_block - written,
           "<p><a href=\"#x\">the link at the end</a></p>");
  written = (size_t)snprintf(g_long, sizeof g_long,
                             "<title>Long</title><p>top</p><iframe "
                             "src=\"https://a.test/tiny\" width=400 height=160>"
                             "</iframe><iframe src=\"https://a.test/plain\" "
                             "width=400 height=160></iframe>");

  for (int i = 1; i <= 60; i++) {
    written += (size_t)snprintf(g_long + written, sizeof g_long - written,
                                "<p>more %d</p>", i);
  }

  g_comp = ctui_compositor_create(20, 80);
  g_widget = ctui_widget_make(0, 0, 80, 20, NULL, NULL, NULL);
  ctui_widget_init(&g_widget, g_comp);
  CTUI_WM_FETCH *fetch = ctui_wm_fetch_new(&NET, 2, NULL);
  ctui_wm_iframes_init(g_iframes, &(CTUI_WM_PANES_OPS){.fx = fetch});

  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.iframes = 1;
  page.view.controls = 1; /* laid out as where frames are drawn */
  page.reader = 1;
  ctui_wm_page_open(&page, "https://a.test/top");
  draw(&page, fetch);
  CTUI_TEST_ASSERT(!box(&page, 0), "reader mode: the article, no frames");
  ctui_wm_page_set_reader(&page, 0);

  /* the frames made, then their pages fetched, then fitted */
  for (int i = 0; i < 4; i++) {
    draw(&page, fetch);
  }

  const CMARKUP_FRAME *b0 = box(&page, 0);
  const CMARKUP_FRAME *b1 = box(&page, 1);
  CTUI_TEST_ASSERT(b0 && b1, "the whole page after reader mode: two boxes");
  CTUI_WIDGET *frame_widget = NULL;
  CTUI_WM_PAGE *frame_page = NULL;

  for (int r = 0; b0 && r < g_widget.h && !frame_page; r++) {
    for (int c = 0; c < g_widget.w && !frame_page; c++) {
      frame_page = ctui_wm_iframes_at(g_iframes, r, c, &frame_widget, 0);
    }
  }

  CTUI_TEST_ASSERT(frame_page && frame_page->cur.url &&
                       !strcmp(frame_page->cur.url, BLOCK),
                   "its frames made (reader mode had none): the block's page "
                   "in its box");
  int rows0 = b0 ? b0->last - b0->first + 1 : 0;
  int rows1 = b1 ? b1->last - b1->first + 1 : 0;
  CTUI_TEST_ASSERT(frame_page && rows0 == frame_page->view.lines.nlines &&
                       rows0 > 40 && rows1 < 15,
                   "the block's box as long as its page (%d rows, its page "
                   "%d lines), another iframe as the page says (%d)",
                   rows0, frame_page ? frame_page->view.lines.nlines : -1,
                   rows1);
  /* scrolled so the block's first rows are above the top: its link at
   * the end clicked where it shows */
  int link = -1;

  for (int i = 0; frame_page && i < frame_page->view.lines.nlinks; i++) {
    link = !strcmp(frame_page->view.lines.links[i], "#x") ? i : link;
  }

  int line =
      frame_page && link >= 0 ? frame_page->view.lines.link_line[link] : -1;
  page.view.top = b0 ? b0->first + line - 3 : 0;
  draw(&page, fetch);
  b0 = box(&page, 0);
  int row = b0 ? b0->first + line - page.view.top : -1;
  int col = b0 ? b0->col + 2 : 0;
  CTUI_WM_PAGE *hit = ctui_wm_iframes_at(g_iframes, g_widget.y + row,
                                         g_widget.x + col, &frame_widget, 0);
  int got =
      hit ? ctui_wm_markup_view_link_at(&hit->view, frame_widget,
                                        g_widget.y + row, g_widget.x + col)
          : -2;

  CTUI_TEST_ASSERT(hit == frame_page && got == link,
                   "its top scrolled away: a click on the link's row hits "
                   "the link (%d, wanted %d)",
                   got, link);
  CTUI_TEST_ASSERT(frame_page && frame_page->view.top == 0 &&
                       frame_page->view.page > 0,
                   "the block itself doesn't scroll: its page from its top");

  /* the screen narrowed: a restyle lays out one iframe less -- the box
   * left still shows its own page, not the one before it */
  cmarkup_set_viewport(80, 20, 0);
  ctui_wm_page_open(&page, "https://a.test/narrow");

  for (int i = 0; i < 4; i++) {
    draw(&page, fetch);
  }

  CTUI_TEST_ASSERT(box(&page, 0) && box(&page, 1),
                   "wide: both iframes laid out");
  cmarkup_set_viewport(70, 20, 0);
  ctui_wm_page_restyle(&page);

  for (int i = 0; i < 2; i++) {
    draw(&page, fetch);
  }

  b0 = box(&page, 0);
  frame_page = NULL;

  for (int r = b0 ? b0->first - page.view.top : g_widget.h;
       r < g_widget.h && !frame_page; r++) {
    for (int c = 0; c < g_widget.w && !frame_page; c++) {
      frame_page = ctui_wm_iframes_at(g_iframes, g_widget.y + r, g_widget.x + c,
                                      &frame_widget, 0);
    }
  }

  CTUI_TEST_ASSERT(b0 && !box(&page, 1) && frame_page && frame_page->cur.url &&
                       !strcmp(frame_page->cur.url, BLOCK),
                   "narrow: one box, showing the block (%s)",
                   frame_page && frame_page->cur.url ? frame_page->cur.url
                                                     : "none");
  cmarkup_set_viewport(0, 0, 0);
  ctui_wm_iframes_free(g_iframes);
  ctui_wm_page_free(&page);

  /* the wheel over a frame: the page's when the frame can't follow it */
  CTUI_WM_WEBVIEW web_view = {
      .flags = CTUI_WM_WEBVIEW_FRAMES, .all = &g_views, .framed = 1};
  ctui_wm_webview_show(&g_views, &web_view);
  ctui_wm_iframes_init(&web_view.iframes, &(CTUI_WM_PANES_OPS){.fx = fetch});
  g_iframes = &web_view.iframes; /* the view's own */
  ctui_wm_page_init(&web_view.page, fetch);
  web_view.page.iframes = 1;
  web_view.page.view.controls = 1;
  ctui_wm_page_open(&web_view.page, "https://a.test/long");

  for (int i = 0; i < 4; i++) {
    draw(&web_view.page, fetch);
  }

  int at[2][2] = {{-1, -1}, {-1, -1}}; /* each frame's first cell */
  for (int k = 0; k < 2; k++) {
    const CMARKUP_FRAME *frame = box(&web_view.page, k);
    at[k][0] = frame ? g_widget.y + frame->first - web_view.page.view.top : -1;
    at[k][1] = frame ? g_widget.x + frame->col : -1;
  }

  CTUI_MOUSE_EVENT_DATA mouse = {
      .action = CTUI_MOUSE_SCROLL_DOWN, .row = at[0][0], .col = at[0][1] + 1};
  CTUI_WM_PAGE *wheel_page =
      ctui_wm_iframes_at(g_iframes, mouse.row, mouse.col, &frame_widget, 0);
  CTUI_WM_PAGE *tiny = wheel_page;
  int what = wheel_page
                 ? ctui_wm_webview_mouse(&web_view, &g_widget, &wheel_page,
                                         frame_widget, &mouse)
                 : -1;

  CTUI_TEST_ASSERT(tiny && tiny != &web_view.page &&
                       wheel_page == &web_view.page &&
                       what == CTUI_WM_PAGE_DONE && web_view.page.view.top == 3,
                   "the wheel over a frame with nothing to scroll: the page "
                   "scrolls (top %d)",
                   web_view.page.view.top);
  draw(&web_view.page, fetch);
  b1 = box(&web_view.page, 1);
  mouse.row = b1 ? g_widget.y + b1->first - web_view.page.view.top : -1;
  mouse.col = b1 ? g_widget.x + b1->col + 1 : -1;
  wheel_page =
      ctui_wm_iframes_at(g_iframes, mouse.row, mouse.col, &frame_widget, 0);
  CTUI_WM_PAGE *plain = wheel_page;
  ctui_wm_webview_mouse(&web_view, &g_widget, &wheel_page, frame_widget,
                        &mouse);
  CTUI_TEST_ASSERT(plain && wheel_page == plain && plain->view.top == 3 &&
                       web_view.page.view.top == 3,
                   "over one longer than its box: the frame scrolls, the "
                   "page stays");
  mouse.action = CTUI_MOUSE_SCROLL_UP;
  ctui_wm_webview_mouse(&web_view, &g_widget, &wheel_page, frame_widget,
                        &mouse);
  ctui_wm_webview_mouse(&web_view, &g_widget, &wheel_page, frame_widget,
                        &mouse);
  CTUI_TEST_ASSERT(plain && plain->view.top == 0 &&
                       wheel_page == &web_view.page &&
                       web_view.page.view.top == 0,
                   "back at its top, the wheel goes on to the page");

  /* the keys in a frame: a tag in its top right corner */
  draw(&web_view.page, fetch);
  CTUI_SCREEN *screen = ctui_screen_create(20, 80);
  ctui_compositor_blit(g_comp, screen);
  int before = ctui_test_row_contains(screen, at[1][0], "keys here");
  b1 = box(&web_view.page, 1);
  int button_row = b1 ? g_widget.y + b1->first - web_view.page.view.top : -1;

  ctui_wm_iframes_at(g_iframes, button_row, b1 ? g_widget.x + b1->col + 1 : -1,
                     NULL, 1);
  draw(&web_view.page, fetch);
  ctui_compositor_blit(g_comp, screen);
  CTUI_TEST_ASSERT(
      !before && button_row >= 0 &&
          ctui_test_row_contains(screen, button_row, "◆ keys here · w"),
      "a click gives a frame the keys: its tag shows");
  ctui_wm_iframes_at(g_iframes, 0, 0, NULL, 1);
  draw(&web_view.page, fetch);
  ctui_compositor_blit(g_comp, screen);
  CTUI_TEST_ASSERT(!ctui_test_row_contains(screen, button_row, "keys here"),
                   "a click outside: the page has them, no tag");
  ctui_screen_free(screen);

  /* a second view shown (a browser's other tab): the first one's iframes
   * kept -- their pages, history, scripts -- the second's page the one
   * the keys and a click find; shown again, the same frames, not made
   * again */
  CTUI_WM_WEBVIEW other = {.flags = CTUI_WM_WEBVIEW_FRAMES, .all = &g_views};
  ctui_wm_page_init(&other.page, fetch);
  int col1 = b1 ? g_widget.x + b1->col + 1 : -1;
  CTUI_WM_PAGE *kept =
      ctui_wm_iframes_at(&web_view.iframes, button_row, col1, NULL, 0);
  unsigned made = web_view.iframes.made;
  ctui_wm_webview_show(&g_views, &other);
  CTUI_WIDGET *other_widget = NULL;

  CTUI_TEST_ASSERT(
      !ctui_wm_webview_shown(&web_view) && ctui_wm_webview_shown(&other) &&
          kept && web_view.iframes.n == 2 && web_view.iframes.made == made &&
          ctui_wm_webview_at(&other, &g_widget, button_row, col1, &other_widget,
                             0) == &other.page &&
          ctui_wm_webview_focus(&other, NULL) == &other.page,
      "another view shown: the first's iframes kept, the second's page "
      "alone");
  ctui_wm_webview_show(&g_views, &web_view);
  draw(&web_view.page, fetch);
  CTUI_TEST_ASSERT(
      ctui_wm_webview_shown(&web_view) && web_view.iframes.made == made &&
          ctui_wm_iframes_at(g_iframes, button_row, col1, NULL, 0) == kept,
      "shown again: the same iframes, not made again");
  ctui_wm_page_free(&other.page);

  ctui_wm_webview_show(&g_views, NULL);
  ctui_wm_iframes_free(g_iframes);
  g_iframes = &g_own;
  ctui_wm_page_free(&web_view.page);

  /* the pointer over a link: the hand (ctui_pointer_shape()), off it the
   * arrow */
  CTUI_WM_WEBVIEW lone_view = {.hover = -1};
  ctui_wm_page_init(&lone_view.page, fetch);
  ctui_wm_page_open(&lone_view.page, "https://a.test/linked");
  draw(&lone_view.page, fetch);
  int link_row = -1;
  int link_col = -1;
  int prev_row = -1;

  for (int r = 0; r < g_widget.h && link_row < 0; r++) {
    for (int c = 0; c < g_widget.w && link_row < 0; c++) {
      if (ctui_wm_markup_view_link_at(&lone_view.page.view, &g_widget, r, c) >=
          0) {
        link_row = r;
        link_col = c;
      }
    }
  }

  prev_row = link_row > 0 ? link_row - 1 : g_widget.h - 1;
  CTUI_MOUSE_EVENT_DATA hover_event = {.action = CTUI_MOUSE_MOTION,
                                       .button = -1,
                                       .row = link_row,
                                       .col = link_col,
                                       .px = -1,
                                       .py = -1};
  int moved = ctui_wm_webview_hover(&lone_view, &g_widget, &hover_event);

  CTUI_TEST_ASSERT(link_row >= 0 && moved && lone_view.hover >= 0 &&
                       strcmp(ctui_pointer_current(), "pointer") == 0,
                   "over a link: the hand (%s)", ctui_pointer_current());
  hover_event.row = prev_row;
  hover_event.col = 0;
  moved = ctui_wm_webview_hover(&lone_view, &g_widget, &hover_event);
  CTUI_TEST_ASSERT(moved && lone_view.hover < 0 &&
                       strcmp(ctui_pointer_current(), "default") == 0,
                   "off it: the arrow (%s)", ctui_pointer_current());
  ctui_wm_page_free(&lone_view.page);

  /* a frame the lists block: its stand-in in the box, never asked for;
   * its link loads it this once */
  CTUI_WM_FILTER_APP app = {.f = ctui_wm_filter_new()};
  ctui_wm_filter_add(app.f, "||ads.test^\n", 12, "test", NULL);
  CTUI_WM_IFRAMES other_frames;
  ctui_wm_iframes_init(&other_frames, &(CTUI_WM_PANES_OPS){.fx = fetch});
  g_iframes = &other_frames;
  CTUI_WM_PAGE other_page;
  ctui_wm_page_init(&other_page, fetch);
  other_page.filters = &app;
  other_page.reader = 0;
  other_page.iframes = 1;
  other_page.view.controls = 1;
  ctui_wm_page_open(&other_page, "https://a.test/adframe");

  for (int i = 0; i < 3; i++) {
    draw(&other_page, fetch);
  }

  CTUI_WM_PAGE *button_page = NULL;
  for (int r = 0; r < g_widget.h && !button_page; r++) {
    for (int c = 0; c < g_widget.w && !button_page; c++) {
      button_page = ctui_wm_iframes_at(g_iframes, r, c, &frame_widget, 0);
    }
  }

  int said = 0;
  for (int i = 0; button_page && i < button_page->view.lines.nlines; i++) {
    const CMARKUP_LINE *line_at = &button_page->view.lines.lines[i];
    for (uint32_t k = line_at->run; k < line_at->run + line_at->nrun; k++) {
      said |= !strncmp(button_page->view.lines.text +
                           button_page->view.lines.runs[k].off,
                       "ads.test", 8);
    }
  }

  CTUI_TEST_ASSERT(button_page && button_page->shows_blocked && said &&
                       g_ads == 0 && button_page->view.lines.nlinks == 1 &&
                       other_page.filtered == 1,
                   "a blocked frame: a line naming its host in its box, "
                   "a link to load it, nothing asked (%d %d)",
                   said, g_ads);
  if (button_page) {
    ctui_wm_page_open(button_page, button_page->view.lines.links[0]);
    draw(&other_page, fetch);
  }

  CTUI_TEST_ASSERT(g_ads == 1, "its link: asked this once");
  ctui_wm_iframes_free(&other_frames);
  ctui_wm_page_free(&other_page);
  ctui_wm_filter_close(&app);
  ctui_wm_fetch_free(fetch);
  ctui_compositor_free(g_comp);

  return ctui_test_summary();
}
