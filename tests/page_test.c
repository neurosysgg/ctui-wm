/* the page view (src/web/page.c) on a fetcher whose net is a table here:
 * a page shown in reader mode, its links resolved against where a
 * redirect led and its <base>, "#name" scrolled to without a fetch,
 * back and forward with each page's place (from the bytes kept, no fetch),
 * reader mode off and on from the same bytes, reload past the cache, a
 * meta refresh followed in place, markdown and plain text by type, what
 * isn't a page handed to the app, and the sheets a page links to fetched,
 * kept and cascaded in the page's order, those they @import before them. */
#define _GNU_SOURCE

#include "markup/view.h"
#include "web/fetch.h"
#include "web/page.h"
#include "web/url.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int g_asked; /* requests the fake net saw */
static char g_last[256];

/* a long page: a heading far down to scroll to */
static char g_long[8192];
/* a picture past what decodes at once: "PIC 640 480", blanks after */
static char g_big[40000];

static const struct {
  const char *url, *type, *body, *moved; /* moved: where a redirect led */
} PAGES[] = {
    {"https://a.test/start", "text/html; charset=utf-8",
     "<html><head><title>Start</title></head><body><nav>menu</nav>"
     "<article><h1>Start page</h1><p>Go <a href=\"next\">next</a>, "
     "<a href=\"#far\">far down</a>, <a href=\"mailto:x@y\">mail</a>, "
     "<a href=\"/pic.png\">a picture</a>.</p></article></body></html>",
     NULL},
    {"https://a.test/next", "text/html", "", "https://b.test/dir/moved"},
    {"https://a.test/pic.png", "image/png", "\x89PNG", NULL},
    {"https://a.test/old", "text/html",
     "<html><head><meta http-equiv=refresh content=\"0; url=/start\">"
     "</head><body>moved</body></html>",
     NULL},
    {"https://a.test/readme", "text/markdown", "# Read me\n\n**bold**\n", NULL},
    {"https://a.test/notes.txt", "text/plain", "line one\n> quoted\n", NULL},
    {"https://a.test/latin", "text/html; charset=iso-8859-1", "<p>caf\xe9</p>",
     NULL},
    /* linked sheets: one hides .a, an alternate one would hide .d, the
     * <style> hides .c and the sheet after it shows .c again */
    {"https://a.test/styled", "text/html",
     "<html><head><title>Styled</title>"
     "<link rel=stylesheet href=\"css/a.css#x\">"
     "<link rel=\"alternate stylesheet\" href=\"css/alt.css\">"
     "<link rel=stylesheet href=\"css/gone.css\">"
     "<link rel=stylesheet media=print href=\"css/print.css\">"
     "<style>.c{display:none}</style>"
     "<link rel=StyleSheet href=\"/css/b.css\"></head><body><article>"
     "<p class=a>hidden by a sheet</p><p>plain text</p>"
     "<p class=c>shown by the later sheet</p>"
     "<p class=d>an alternate sheet is not used</p></article></body></html>",
     NULL},
    {"https://a.test/styled2", "text/html",
     "<html><head><link rel=stylesheet href=\"css/a.css\"></head><body>"
     "<article><p class=a>hidden again</p><p>second page</p></article>"
     "</body></html>",
     NULL},
    {"https://a.test/css/a.css", "text/css", ".a{display:none}", NULL},
    {"https://a.test/css/b.css", "text/css; charset=utf-8", ".c{display:block}",
     NULL},
    {"https://a.test/css/alt.css", "text/css", ".d{display:none}", NULL},
    {"https://a.test/css/print.css", "text/css", "p{display:none}", NULL},
    /* @import: a linked sheet's (relative to it, two deep, media
     * honoured, itself cut) and a <style>'s (relative to the page); one
     * after a rule doesn't count */
    {"https://a.test/imports", "text/html",
     "<html><head><link rel=stylesheet href=\"css/i.css\">"
     "<style>p.x{color:red}</style><style>@import 'css/s.css';</style>"
     "</head><body><article>"
     "<p class=j>hidden by an import</p><p class=k>its importer wins</p>"
     "<p class=m>hidden two deep</p><p class=s>hidden by a style's</p>"
     "<p class=late>a late import is not one</p><p>imported page</p>"
     "</article></body></html>",
     NULL},
    {"https://a.test/css/i.css", "text/css",
     "@charset \"utf-8\"; @layer base; @import url(\"sub/j.css\") screen;"
     "@import url(print2.css) print; @IMPORT \"i.css\" supports(display: "
     "grid); .k{display:block}",
     NULL},
    {"https://a.test/css/sub/j.css", "text/css",
     "@import 'k2.css' layer(x); .j,.k{display:none}", NULL},
    {"https://a.test/css/sub/k2.css", "text/css", ".m{display:none}", NULL},
    {"https://a.test/css/s.css", "text/css",
     ".s{display:none} @import 'late.css';", NULL},
    {"https://a.test/css/late.css", "text/css", ".late{display:none}", NULL},
    /* n5: pictures (the fake decoder below reads "PIC w h") */
    {"https://a.test/pics", "text/html",
     "<html><body><article><p>Pictures: <img src=\"img/one.png#x\" "
     "alt=one> <img src=\"/img/two.gif\" alt=two> "
     "<img src=\"img/gone.png\" alt=gone> <img src=\"img/bad.png\" "
     "alt=bad> <img src=\"data:image/png;base64,UElDIDggOA==\" alt=data> "
     "<img src=\"img/one.png\" alt=again> and enough text to be the "
     "page's content, more than a hundred characters of it.</p>"
     "</article></body></html>",
     NULL},
    {"https://a.test/img/one.png", "image/png", "PIC 320 160", NULL},
    {"https://a.test/img/two.gif", "image/gif", "PIC 16 16", NULL},
    {"https://a.test/img/bad.png", "image/png", "garbage", NULL},
    {"https://a.test/bigpic", "text/html",
     "<p><img src=\"img/big.png\" alt=big> <img src=\"img/two.gif\" "
     "alt=small></p>",
     NULL},
    /* SVGs to the SVG decoder, an HTML page given as a picture not */
    {"https://a.test/svgs", "text/html",
     "<p><img src=\"logo.svg\" alt=logo> <img src=\"notsvg\" alt=page> "
     "<img src=\"data:image/svg+xml,%3Csvg%20width='4'%3E%3C/svg%3E\" "
     "alt=inline></p>",
     NULL},
    {"https://a.test/logo.svg", "image/svg+xml",
     "\xef\xbb\xbf<?xml version=\"1.0\"?>\n<!-- a <svg> in a comment -->\n"
     "<!DOCTYPE svg>\n<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>",
     NULL},
    /* an iframe beside a picture */
    {"https://a.test/framed", "text/html",
     "<p>a page <img src=\"img/one.png\" alt=one> with a frame</p>"
     "<iframe src=\"/start\" title=Start></iframe><p>below it</p>",
     NULL},
    /* a page of the net linking into the disk */
    {"https://a.test/tofile", "text/html",
     "<p><a href=\"file:///etc/hostname\">here</a></p>", NULL},
    /* a form sent by GET, a <details> opened */
    {"https://a.test/form", "text/html",
     "<title>Form</title><form action=found><input name=q>"
     "<input type=submit value=Find></form>"
     "<details><summary>More</summary><p>inside it</p></details>",
     NULL},
    /* login forms (pw2): the password field shown, the user name field
     * before it, where the form goes */
    {"https://a.test:443/login", "text/html",
     "<form action=/session method=POST><input type=search name=q>"
     "<input name=login id=login_field><input type=hidden name=t value=x>"
     "<input type=email name=other><input type=password name=password>"
     "<input type=submit value='Sign in'></form>",
     NULL},
    {"https://a.test/getlogin", "text/html",
     "<input name=lone><form><input type=text name=u disabled>"
     "<input type=password name=p></form>",
     NULL},
    {"https://a.test/hiddenlogin", "text/html",
     "<form method=post><input name=u><input type=password name=p "
     "style='display:none'></form><form method=post "
     "action='https://B.test:443/in'><input type=password name=pin></form>",
     NULL},
    /* CSS-only tabs (t1): the panel the fragment names shows */
    {"https://a.test/tabs", "text/html",
     "<title>Tabs</title><style>.panel { display: none }"
     " .panel:target { display: block }</style>"
     "<p><a href=\"#one\">One</a> <a href=\"#two\">Two</a></p>"
     "<div class=panel id=one>first panel</div>"
     "<div class=panel id=two>second panel</div>",
     NULL},
    {"https://a.test/found?q=two+words", "text/html",
     "<title>Found</title><p>results</p>", NULL},
    /* a sign-in form sent by POST, its action's query kept */
    {"https://a.test/signin", "text/html",
     "<title>Sign in</title><form method=post action=\"login?next=/x#f\">"
     "<input name=user value=me><input type=password name=pass>"
     "<input type=submit name=go value=\"Sign in\"></form>"
     "<form method=post enctype=multipart/form-data action=up>"
     "<input name=n value='a\"b'><input type=file name=f>"
     "<button>Up</button></form>",
     NULL},
    /* events (set 3): links in a tab order of their own, a form */
    {"https://a.test/events", "text/html",
     "<title>Events</title><div id=box><p><a href=next>next</a> "
     "<a href=start tabindex=-1>skip</a> <a href=readme tabindex=2>two</a> "
     "<a href=notes.txt tabindex=1>one</a></p><form id=f action=found>"
     "<input name=q> <input type=checkbox name=c> <input type=submit "
     "value=Find></form><p id=t>some text</p></div>",
     NULL},
    /* :hover: a link's own look under the pointer, a tip that drops
     * down */
    {"https://a.test/hover", "text/html",
     "<title>Hover</title><style>a:hover { text-transform: uppercase }"
     " .tip { display: none } .has:hover .tip { display: inline }</style>"
     "<p id=plain>plain words here</p><p><a href=x>link</a> after</p>"
     "<p class=has>menu <span class=tip>tip text</span></p>",
     NULL},
    {"https://a.test/notsvg", "text/html",
     "<!DOCTYPE html><html><body><svg></svg></body></html>", NULL},
};

static const char MOVED[] =
    "<html><head><title>Moved</title><base href=\"/other/\"></head><body>"
    "<main><h1>Next page</h1><p>A <a href=\"rel\">relative</a> link and "
    "<a href=\"#top\">a fragment</a>, with text to be the content of "
    "it, more than a hundred characters of it, yes.</p></main>"
    "<footer>foot</footer></body></html>";

static int net_http_one(const CSERVE_HTTP_REQ *req, CSERVE_HTTP_REPLY *reply,
                        char *err, size_t err_cap) {
  memset(reply, 0, sizeof *reply);
  __atomic_add_fetch(&g_asked, 1, __ATOMIC_SEQ_CST);
  snprintf(g_last, sizeof g_last, "%s", req->url);
  const char *type = NULL;
  const char *body = NULL;
  const char *moved = NULL;
  static char posted[1024];

  if (req->method && !strcmp(req->method, "POST")) {
    /* what came, shown back */
    snprintf(posted, sizeof posted,
             "<title>Posted</title><p>to %s</p><p>as %s</p><pre>%.*s</pre>",
             req->url, req->content_type ? req->content_type : "?",
             (int)req->body_len, req->body ? req->body : "");
    type = "text/html";
    body = posted;
  }

  else if (!strcmp(req->url, "https://a.test/long")) {
    type = "text/html";
    body = g_long;
  }

  else if (!strcmp(req->url, "https://a.test/img/big.png")) {
    type = "image/png";
    body = g_big;
  }

  for (size_t i = 0; i < sizeof PAGES / sizeof *PAGES && !body; i++) {
    if (!strcmp(req->url, PAGES[i].url)) {
      type = PAGES[i].type;
      body = PAGES[i].moved ? MOVED : PAGES[i].body;
      moved = PAGES[i].moved;
    }
  }

  if (!body) {
    snprintf(err, err_cap, "no such page");
    return -1;
  }

  char hdr[256];
  int written = snprintf(hdr, sizeof hdr, "Content-Type: %s\r\n", type);
  size_t text_len = strlen(body);
  size_t match_len = moved ? strlen(moved) + 1 : 0;
  char *buf = malloc(text_len + (size_t)written + 2 + match_len);

  memcpy(buf, body, text_len + 1);
  memcpy(buf + text_len + 1, hdr, (size_t)written + 1);
  reply->status = 200;
  reply->body = buf;
  reply->len = text_len;
  reply->headers = buf + text_len + 1;
  reply->headers_len = (size_t)written;

  if (moved) {
    memcpy(buf + text_len + written + 2, moved, match_len);
    reply->url = buf + text_len + written + 2;
  }

  return 0;
}

/* the fake server answers one request at a time: the fetch workers call
 * it in parallel, and its globals (the last request, what was posted)
 * aren't theirs to race on */
static int net_http(const CSERVE_HTTP_REQ *req, CSERVE_HTTP_REPLY *reply,
                    char *err, size_t err_cap) {
  static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&one);
  int rc = net_http_one(req, reply, err, err_cap);

  pthread_mutex_unlock(&one);
  return rc;
}

static int net_header(const CSERVE_HTTP_REPLY *reply, const char *name,
                      char *val, size_t cap) {
  size_t len = strlen(name);
  for (const char *line = reply->headers; line && *line;) {
    const char *end = strstr(line, "\r\n");
    if (!end) {
      break;
    }

    if (!strncasecmp(line, name, len) && line[len] == ':') {
      const char *value = line + len + 1;
      while (*value == ' ') {
        value++;
      }

      snprintf(val, cap, "%.*s", (int)(end - value), value);
      return 1;
    }

    line = end + 2;
  }

  return 0;
}

static const CTUI_WM_NET_OPS NET = {.http = net_http, .header = net_header};

static CTUI_COMPOSITOR *g_comp;
static CTUI_WIDGET g_widget;

/* a linked sheet (or a picture) still coming */
static int sheets_busy(const CTUI_WM_PAGE *page) {
  for (int i = 0; i < page->nsheets; i++) {
    if (page->sheets[i].job) {
      return 1;
    }
  }

  for (int i = 0; i < page->npics; i++) {
    if (page->pics[i].job) {
      return 1;
    }
  }

  return 0;
}

/* the pictures' decoder: "PIC w h" is a w x h grey picture, the rest an
 * error */
/* bumped by the work thread too (a big picture) */
static _Atomic int g_decoded;
static int fake_decode(const void *data, size_t len, int max,
                       unsigned char **rgba, int *w, int *h, int *new_w,
                       int *new_h, char *err, size_t err_cap) {
  int a;
  int b;
  char buf[32];

  snprintf(buf, sizeof buf, "%.*s", (int)(len < 31 ? len : 31),
           (const char *)data);
  g_decoded++;

  if (sscanf(buf, "PIC %d %d", &a, &b) != 2 || a < 1 || b < 1) {
    snprintf(err, err_cap, "not a picture");
    *rgba = NULL;
    return -1;
  }

  *new_w = a;
  *new_h = b;
  *w = a > max ? max : a;
  *h = b > max ? max : b;
  *rgba = calloc((size_t)*w * (size_t)*h, 4);

  return 0;
}

static const CTUI_WM_IMAGE_OPS IMG = {.decode = fake_decode};

/* the SVG decoder: every SVG a 24 x 12 picture; asked for by svg() */
static int g_svgs, g_svg_asked;
static int fake_svg(const void *data, size_t len, int max, unsigned char **rgba,
                    int *w, int *h, int *new_w, int *new_h, char *err,
                    size_t err_cap) {
  (void)data;
  (void)len;
  (void)max;
  (void)err;
  (void)err_cap;
  g_svgs++;
  *w = *new_w = 24;
  *h = *new_h = 12;
  *rgba = calloc(24 * 12, 4);

  return 0;
}
static const CTUI_WM_IMAGE_OPS SVG = {.decode = fake_svg};
static const CTUI_WM_IMAGE_OPS *svg_ops(void *ctx) {
  (void)ctx;
  g_svg_asked++;
  return &SVG;
}

/* an animation's decoder: "ANI w h n" is n frames of w x h, 10 ms
 * apart from 20; "ANI w h 1" a still one (decode()d then) */
static int fake_kind(const void *data, size_t len) {
  return len >= 3 && !memcmp(data, "ANI", 3) ? 'g' : 0;
}
static int fake_frames(const void *data, size_t len, int max, int max_frames,
                       size_t budget, CTUI_WM_IMAGE_FRAME **frames, int *count,
                       int *w, int *h, int *new_w, int *new_h, char *err,
                       size_t err_cap) {
  (void)max;
  (void)budget;
  char buf[32];
  int a;
  int b;
  int shown;

  snprintf(buf, sizeof buf, "%.*s", (int)(len < 31 ? len : 31),
           (const char *)data);
  if (sscanf(buf, "ANI %d %d %d", &a, &b, &shown) != 3 || shown < 1) {
    snprintf(err, err_cap, "not one");
    return -1;
  }

  shown = shown > max_frames ? max_frames : shown;
  *frames = calloc((size_t)shown, sizeof **frames);

  for (int i = 0; i < shown; i++) {
    (*frames)[i].rgba = calloc((size_t)a * (size_t)b, 4);
    (*frames)[i].gap_ms = 20 + 10 * i;
  }

  *count = shown;
  *w = *new_w = a;
  *h = *new_h = b;

  return 0;
}
static int fake_still(const void *data, size_t len, int max,
                      unsigned char **rgba, int *w, int *h, int *new_w,
                      int *new_h, char *err, size_t err_cap) {
  (void)data;
  (void)len;
  (void)max;
  (void)err;
  (void)err_cap;
  *w = *new_w = *h = *new_h = 3;
  *rgba = calloc(9, 4);

  return 0;
}
static const CTUI_WM_IMAGE_OPS ANI = {
    .kind = fake_kind, .decode = fake_still, .frames = fake_frames};

/* an animated picture: its frames after the first kept with their gaps,
 * a still one decoded as before */
static void test_animation(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.img = &ANI;
  ctui_wm_page_show_html(&page, "about:ani",
                         "<p><img src=\"data:,ANI%204%202%203\"> "
                         "<img src=\"data:,ANI%205%205%201\"></p>");
  const CTUI_WM_PAGE_PIC *a = ctui_wm_page_picture(&page, 0);
  const CTUI_WM_PAGE_PIC *b = ctui_wm_page_picture(&page, 1);

  CTUI_TEST_ASSERT(a && a->rgba && a->w == 4 && a->h == 2 && a->nmore == 2 &&
                       a->gap0 == 20 && a->more && a->more[0].gap_ms == 30 &&
                       a->more[1].gap_ms == 40 && a->more[1].rgba,
                   "3 frames: the first as the picture (20 ms), two more "
                   "(30, 40 ms)");
  CTUI_TEST_ASSERT(b && b->rgba && b->w == 3 && !b->nmore && !b->more,
                   "a still one: decode()d (its 3 x 3), no frames");
  ctui_wm_page_free(&page);
}

/* what img's kind() doesn't know: "TIF" the other decoder's (5 x 5) */
static int g_more_asked, g_more;
static int more_kind(const void *data, size_t len) {
  return len >= 3 && !memcmp(data, "TIF", 3) ? 't' : 0;
}
static int more_decode(const void *data, size_t len, int max,
                       unsigned char **rgba, int *w, int *h, int *new_w,
                       int *new_h, char *err, size_t err_cap) {
  (void)data;
  (void)len;
  (void)max;
  (void)err;
  (void)err_cap;
  g_more++;
  *w = *new_w = *h = *new_h = 5;
  *rgba = calloc(25, 4);

  return 0;
}
static const CTUI_WM_IMAGE_OPS MORE = {.kind = more_kind,
                                       .decode = more_decode};
static const CTUI_WM_IMAGE_OPS *more_ops(void *ctx) {
  (void)ctx;
  g_more_asked++;
  return &MORE;
}

/* a picture img's kind() doesn't know goes to the other decoder (asked for
 * then, not before) when that one knows it; what neither knows stays
 * img's; without the other decoder img decodes everything */
static void test_more(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.img = &ANI;
  page.more = more_ops;
  ctui_wm_page_show_html(&page, "about:more",
                         "<p><img src=\"data:,ANI%204%202%201\"></p>");
  CTUI_TEST_ASSERT(g_more_asked == 0, "img knows it: the other not asked");
  ctui_wm_page_free(&page);
  ctui_wm_page_init(&page, fetch);
  page.img = &ANI;
  page.more = more_ops;
  ctui_wm_page_show_html(&page, "about:more",
                         "<p><img src=\"data:,TIF%20x\"> "
                         "<img src=\"data:,odd\"></p>");
  const CMARKUP_IMAGE *image;
  int count = cmarkup_images(page.view.doc, &image);

  CTUI_TEST_ASSERT(count == 2 && image[0].nw == 5 && image[1].nw == 3 &&
                       g_more == 1 && g_more_asked == 2,
                   "TIF by the other decoder (%d, asked %d), the rest img's",
                   g_more, g_more_asked);
  ctui_wm_page_free(&page);
  ctui_wm_page_init(&page, fetch);
  page.img = &ANI;
  ctui_wm_page_show_html(&page, "about:more", "<p><img src=\"data:,TIF%20x\">");
  count = cmarkup_images(page.view.doc, &image);
  CTUI_TEST_ASSERT(count == 1 && image[0].nw == 3 && g_more == 1,
                   "no other decoder: img's");
  ctui_wm_page_free(&page);
}

static int settle(CTUI_WM_PAGE *page);

/* p5: a big picture decoded on the fetcher's work thread -- its fetch
 * done, it's still loading (its decoding the picture's job) and its size
 * comes with the job's result; a small one decoded at once */
static void test_big_picture(CTUI_WM_FETCH *fetcher) {
  memset(g_big, ' ', sizeof g_big - 1);
  memcpy(g_big, "PIC 640 480", 11);
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetcher);
  page.img = &IMG;
  ctui_wm_page_open(&page, "https://a.test/bigpic");
  struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetcher), .events = POLLIN};
  unsigned fetch = 0;
  int decoding = 0;
  int small_at_once = 0;

  for (int i = 0; i < 200 && (page.job || sheets_busy(&page) || !fetch); i++) {
    CTUI_WM_FETCHED fetched;
    if (!ctui_wm_fetch_take(fetcher, &fetched)) {
      poll(&poll_fd, 1, 20);
      continue;
    }

    if (!ctui_wm_page_take(&page, &fetched)) {
      ctui_wm_fetched_free(&fetched);
    }

    for (int k = 0; k < page.npics; k++) {
      const CTUI_WM_PAGE_PIC *pic = &page.pics[k];
      int big = strstr(pic->url, "big.png") != NULL;
      long long got;
      long long total;

      fetch = big && !fetch ? pic->job : fetch;
      decoding |= big && pic->job && pic->job != fetch && !pic->rgba &&
                  ctui_wm_page_loading(&page, &got, &total) > 0;
      small_at_once |= !big && !pic->job && pic->rgba;
    }
  }

  settle(&page);
  const CMARKUP_IMAGE *image;
  int count = cmarkup_images(page.view.doc, &image);
  const CTUI_WM_PAGE_PIC *big = ctui_wm_page_picture(&page, 0);
  long long got;
  long long total;
  CTUI_TEST_ASSERT(fetch && decoding && small_at_once && count == 2 &&
                       image[0].nw == 640 && image[0].nh == 480 && big &&
                       big->rgba && big->w == 640 && image[1].nw == 16 &&
                       !ctui_wm_page_loading(&page, &got, &total),
                   "the big one decoded as a job of its own after its "
                   "fetch (%d), loading meanwhile; its size given when it "
                   "came; the small one at once (%d)",
                   decoding, small_at_once);
  /* gone while it decodes: the job cancelled, nothing comes for it */
  ctui_wm_page_free(&page);
  ctui_wm_page_init(&page, fetcher);
  page.img = &IMG;
  ctui_wm_page_open(&page, "https://a.test/bigpic");
  int left = 0;

  for (int i = 0; i < 200 && !left; i++) {
    CTUI_WM_FETCHED fetched;
    if (!ctui_wm_fetch_take(fetcher, &fetched)) {
      poll(&poll_fd, 1, 20);
      continue;
    }

    if (!ctui_wm_page_take(&page, &fetched)) {
      ctui_wm_fetched_free(&fetched);
    }

    for (int k = 0; k < page.npics; k++) {
      left |= strstr(page.pics[k].url, "big.png") && page.pics[k].job &&
              !page.pics[k].rgba &&
              !ctui_wm_fetch_progress(fetcher, fetch, &got, &total);
    }
  }

  ctui_wm_page_free(&page);
  CTUI_WM_FETCHED fetched;
  int more = 0;

  for (int i = 0; i < 10; i++) {
    if (ctui_wm_fetch_take(fetcher, &fetched)) {
      more++;
      ctui_wm_fetched_free(&fetched);
    }

    poll(&poll_fd, 1, 20);
  }

  CTUI_TEST_ASSERT(left && more == 0 && ctui_wm_fetch_pending(fetcher) == 0,
                   "freed while decoding: its job cancelled (%d after)", more);
}

/* n5: a page's pictures fetched once each by URL (relative ones
 * resolved, a fragment dropped, a data: URI decoded at once), their sizes
 * given to the document, failures marked, the loading count */
static void test_pictures(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.img = &IMG;
  int asked = g_asked;

  ctui_wm_page_open(&page, "https://a.test/pics");
  for (int i = 0; i < 200 && page.job; i++) {
    CTUI_WM_FETCHED fetched;
    if (ctui_wm_fetch_take(fetch, &fetched)) {
      if (!ctui_wm_page_take(&page, &fetched)) {
        ctui_wm_fetched_free(&fetched);
      }

      break;
    }

    struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
    poll(&poll_fd, 1, 20);
  }

  long long got;
  long long total;
  int loading = ctui_wm_page_loading(&page, &got, &total);

  CTUI_TEST_ASSERT(!page.job && page.npics == 5 && loading == 4 &&
                       g_decoded == 1,
                   "shown: its pictures asked for, one each (%d), the data: "
                   "one decoded at once (%d), four loading (%d)",
                   page.npics, g_decoded, loading);
  settle(&page);
  const CMARKUP_IMAGE *image;
  int count = cmarkup_images(page.view.doc, &image);
  const CTUI_WM_PAGE_PIC *one = ctui_wm_page_picture(&page, 0);
  CTUI_TEST_ASSERT(
      count == 6 && image[0].nw == 320 && image[0].nh == 160 &&
          image[1].nw == 16 && image[2].failed && image[3].failed &&
          image[4].nw == 8 && image[5].nw == 320 && one &&
          !strcmp(one->url, "https://a.test/img/one.png") && one->rgba &&
          ctui_wm_page_picture(&page, 5) == one &&
          !ctui_wm_page_picture(&page, 2) && g_asked - asked == 5 &&
          !ctui_wm_page_loading(&page, &got, &total),
      "come: their own sizes in the document, the missing and "
      "the bad one failed, five requests (%d)",
      g_asked - asked);
  /* the dev console's: the requests and what went wrong */
  int docs = 0;
  int pics = 0;
  int done = 1;
  int gone = -1;
  int bad = 0;

  for (int i = 0; i < page.nreqs; i++) {
    docs += page.reqs[i].kind == 'd';
    pics += page.reqs[i].kind == 'p';
    done &= page.reqs[i].done;

    if (page.reqs[i].url && strstr(page.reqs[i].url, "gone.png")) {
      gone = page.reqs[i].status;
    }
  }

  for (int i = 0; i < page.nmsgs; i++) {
    bad += page.msgs[i].level == CTUI_WM_PAGE_WARN &&
           (strstr(page.msgs[i].text, "gone.png: no such page") ||
            strstr(page.msgs[i].text, "bad.png: not a picture"));
  }

  CTUI_TEST_ASSERT(page.nreqs == 5 && docs == 1 && pics == 4 && done &&
                       gone == 0 && page.reqs[0].kind == 'd' &&
                       page.reqs[0].status == 200 &&
                       !strcmp(page.reqs[0].type, "text/html"),
                   "Network: the document and the four pictures fetched, "
                   "their answers (%d requests, gone's failed: %d)",
                   page.nreqs, gone);
  CTUI_TEST_ASSERT(bad == 2,
                   "Console: the missing and the bad picture (%d of "
                   "%d)",
                   bad, page.nmsgs);
  /* Stop while they come: forgotten, asked for again next time */
  ctui_wm_page_free(&page);
  ctui_wm_page_init(&page, fetch);
  page.img = &IMG;
  ctui_wm_page_open(&page, "https://a.test/pics");

  for (int i = 0; i < 200 && page.job; i++) {
    CTUI_WM_FETCHED fetched;
    if (ctui_wm_fetch_take(fetch, &fetched)) {
      if (!ctui_wm_page_take(&page, &fetched)) {
        ctui_wm_fetched_free(&fetched);
      }

      break;
    }

    struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
    poll(&poll_fd, 1, 20);
  }

  int was = ctui_wm_page_loading(&page, &got, &total);
  ctui_wm_page_stop_all(&page);
  CTUI_TEST_ASSERT(was == 4 && !ctui_wm_page_loading(&page, &got, &total) &&
                       page.npics == 1,
                   "Stop: the pictures coming forgotten (%d were), the "
                   "data: one kept",
                   was);
  ctui_wm_page_reload(&page);
  settle(&page);
  cmarkup_images(page.view.doc, &image);
  CTUI_TEST_ASSERT(page.npics == 5 && image[0].nw == 320,
                   "shown again: asked for again, and come (%d)", page.npics);
  /* again: kept, nothing fetched */
  asked = g_asked;
  ctui_wm_page_reload(&page);
  settle(&page);
  cmarkup_images(page.view.doc, &image);
  CTUI_TEST_ASSERT(g_asked - asked == 1 && image[0].nw == 320 &&
                       image[2].failed,
                   "the page again: its pictures from what's kept (%d asked)",
                   g_asked - asked);
  ctui_wm_page_free(&page);
}

/* SVGs: told by their text (a BOM, an XML declaration, comments, a
 * doctype before <svg>; not an HTML page with an <svg> in it), drawn
 * through the decoder the app gives, a data: URI's percent-encoded one
 * too; without one they fail */
static void test_svgs(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.img = &IMG;
  page.svg = svg_ops;
  int decoded = g_decoded;

  ctui_wm_page_open(&page, "https://a.test/svgs");
  settle(&page);
  settle(&page);
  const CMARKUP_IMAGE *image;
  int count = cmarkup_images(page.view.doc, &image);

  CTUI_TEST_ASSERT(count == 3 && image[0].nw == 24 && image[2].nw == 24 &&
                       image[1].failed && g_svgs == 2 && g_svg_asked == 2 &&
                       g_decoded - decoded == 1,
                   "SVGs drawn by the SVG decoder (%d, asked %d), the HTML "
                   "page by the other (%d), failed",
                   g_svgs, g_svg_asked, g_decoded - decoded);
  ctui_wm_page_free(&page);
  ctui_wm_page_init(&page, fetch);
  page.img = &IMG;
  ctui_wm_page_open(&page, "https://a.test/svgs");
  settle(&page);
  settle(&page);
  count = cmarkup_images(page.view.doc, &image);
  CTUI_TEST_ASSERT(count == 3 && image[0].failed && image[2].failed &&
                       g_svgs == 2,
                   "no SVG decoder: they fail (%d)", g_svgs);
  ctui_wm_page_free(&page);
  /* an inline <svg>: a picture of its own source, a quiet one */
  ctui_wm_page_init(&page, fetch);
  page.img = &IMG;
  page.svg = svg_ops;
  ctui_wm_page_show_html(&page, "about:svg",
                         "<p>a <svg width=16 height=16 viewBox='0 0 16 16'>"
                         "<path d='M0 0h16v16z'/></svg> b <svg><title>Logo"
                         "</title></svg></p>");
  count = cmarkup_images(page.view.doc, &image);
  CTUI_TEST_ASSERT(
      count == 2 && image[0].quiet && !image[1].quiet && image[0].w == 16 &&
          image[0].nw == 24 &&
          !strncmp(image[0].src, "data:image/svg+xml;base64,", 26) &&
          g_svgs == 4,
      "inline: both decoded by the SVG decoder (%d), the "
      "untitled one quiet, its size from width=",
      g_svgs);
  ctui_wm_page_free(&page);
}

/* the page's results (its sheets' too) waited for and handed to it (the
 * app's loop) */
static int settle(CTUI_WM_PAGE *page) {
  struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(page->fx), .events = POLLIN};
  for (int i = 0; i < 200 && (page->job || sheets_busy(page)); i++) {
    CTUI_WM_FETCHED fetched;
    if (ctui_wm_fetch_take(page->fx, &fetched)) {
      if (!ctui_wm_page_take(page, &fetched)) {
        ctui_wm_fetched_free(&fetched);
      }

      continue;
    }

    poll(&poll_fd, 1, 20);
  }

  /* drawn as the web view does: a restyle waiting done, the view laid
   * out (and gone to its anchor) */
  ctui_wm_page_settle(page);
  ctui_compositor_clear(g_comp);
  ctui_wm_markup_view_draw(&page->view, &g_widget, g_comp);

  return !page->job;
}

/* the text of the view's line i */
static const char *vline(const CTUI_WM_PAGE *page, int i) {
  static char buf[1024];
  size_t slot = 0;
  buf[0] = '\0';
  const CMARKUP_LINES *lines = &page->view.lines;

  if (i < 0 || i >= lines->nlines) {
    return "(none)";
  }

  for (uint32_t r = lines->lines[i].run;
       r < lines->lines[i].run + lines->lines[i].nrun; r++) {
    if (slot + lines->runs[r].len + 1 < sizeof buf) {
      memcpy(buf + slot, lines->text + lines->runs[r].off, lines->runs[r].len);
      slot += lines->runs[r].len;
    }
  }

  buf[slot] = '\0';
  return buf;
}

static int has_line(const CTUI_WM_PAGE *page, const char *text) {
  for (int i = 0; i < page->view.lines.nlines; i++) {
    if (strstr(vline(page, i), text)) {
      return 1;
    }
  }

  return 0;
}

/* anchor id's line on screen (the end of a page can't come to the top) */
static int shows(const CTUI_WM_PAGE *page, const char *id) {
  int line = cmarkup_anchor_line(&page->view.lines, id);
  return line >= page->view.top && line < page->view.top + page->view.page;
}

/* the link written as target selected */
static int select_link(CTUI_WM_PAGE *page, const char *target) {
  for (int i = 0; i < page->view.lines.nlinks; i++) {
    if (!strcmp(page->view.lines.links[i], target)) {
      page->view.sel = i;
      return 1;
    }
  }

  return 0;
}

/* the cell link (as written) is drawn in, from the last draw: its fg */
static int link_fg(const CTUI_WM_PAGE *page, const char *target) {
  for (int r = 0; r < g_widget.h; r++) {
    for (int c = 0; c < g_widget.w; c++) {
      const char *url = ctui_wm_markup_view_link_url(
          &page->view,
          ctui_wm_markup_view_link_at(&page->view, &g_widget, r, c));
      if (url && !strcmp(url, target)) {
        return g_comp->cells[r * g_comp->cols + c].fg;
      }
    }
  }

  return -1;
}

/* n3: the visited store (a file's round trip, stale lines dropped, the
 * file written again) and links to pages shown drawn as visited */
static void test_visited(CTUI_WM_FETCH *fetch) {
  char dir[] = "/tmp/ctui-visited-XXXXXX";
  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a scratch dir");
    return;
  }

  char path[256];
  snprintf(path, sizeof path, "%s/sub/visited", dir);
  CTUI_WM_VISITED visited;
  long long now = (long long)time(NULL);

  CTUI_TEST_ASSERT(
      ctui_wm_visited_open(&visited, path) == 0 && visited.n == 0 &&
          ctui_wm_visited_add(&visited, "https://x.test/a", now) == 1 &&
          ctui_wm_visited_add(&visited, "https://x.test/a", now) == 0 &&
          ctui_wm_visited_add(&visited, "https://x.test/b#f", now) == 1 &&
          ctui_wm_visited_add(&visited, "bad\nline", now) == 0 &&
          ctui_wm_visited_has(&visited, "https://x.test/a") &&
          !ctui_wm_visited_has(&visited, "https://x.test/b") &&
          ctui_wm_visited_has(&visited, "https://x.test/b#f"),
      "visits kept by URL, the fragment its own; a line break "
      "never written");
  ctui_wm_visited_add(&visited, "https://x.test/a", now + 2 * 86400);
  ctui_wm_visited_free(&visited);
  FILE *file = fopen(path, "a");

  if (file) {
    fprintf(file, "%lld https://x.test/old\n", now - 200 * 86400LL);
    for (int i = 0; i < 300; i++) {
      fprintf(file, "%lld https://x.test/a\n", now);
    }

    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  CTUI_TEST_ASSERT(ctui_wm_visited_open(&visited, path) == 0 &&
                       visited.n == 2 &&
                       ctui_wm_visited_has(&visited, "https://x.test/a") &&
                       !ctui_wm_visited_has(&visited, "https://x.test/old"),
                   "loaded from the file (made with its folder), the stale "
                   "visit dropped (%zu)",
                   visited.n);
  ctui_wm_visited_free(&visited);
  int lines = 0;
  file = fopen(path, "r");
  char buf[256];

  while (file && fgets(buf, sizeof buf, file)) {
    lines++;
  }

  if (file) {
    fclose(file);
  }

  CTUI_TEST_ASSERT(lines == 2,
                   "mostly repeats: written again, a line a URL "
                   "(%d)",
                   lines);
  unlink(path);
  snprintf(buf, sizeof buf, "%s/sub", dir);
  rmdir(buf);
  rmdir(dir);

  /* the page marks what it shows; the view draws links to it as visited */
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  ctui_wm_visited_open(&visited, NULL);
  page.visited = &visited;
  ctui_wm_page_open(&page, "https://a.test/start");
  settle(&page);
  CTUI_TEST_ASSERT(ctui_wm_visited_has(&visited, "https://a.test/start") &&
                       link_fg(&page, "next") == CTUI_COLOR_BLUE &&
                       link_fg(&page, "#far") == CTUI_COLOR_BLUE,
                   "a page shown is visited; its links not yet (%d %d)",
                   link_fg(&page, "next"), link_fg(&page, "#far"));
  select_link(&page, "#far");
  ctui_wm_page_follow(&page);
  settle(&page);
  ctui_wm_markup_view_place(&page.view, 0, -1);
  settle(&page);
  CTUI_TEST_ASSERT(ctui_wm_visited_has(&visited, "https://a.test/start#far") &&
                       link_fg(&page, "#far") == CTUI_COLOR_MAGENTA &&
                       link_fg(&page, "next") == CTUI_COLOR_BLUE,
                   "a place in the page followed: that link visited (%d)",
                   link_fg(&page, "#far"));
  select_link(&page, "next");
  ctui_wm_page_follow(&page);
  settle(&page);
  CTUI_TEST_ASSERT(
      ctui_wm_visited_has(&visited, "https://a.test/next") &&
          ctui_wm_visited_has(&visited, "https://b.test/dir/moved"),
      "a link through a redirect: both URLs visited");
  ctui_wm_page_back(&page);
  settle(&page);
  ctui_wm_markup_view_place(&page.view, 0, -1);
  settle(&page);
  CTUI_TEST_ASSERT(link_fg(&page, "next") == CTUI_COLOR_MAGENTA,
                   "back: the followed link drawn as visited (%d)",
                   link_fg(&page, "next"));
  ctui_wm_page_free(&page);
  ctui_wm_visited_free(&visited);
}

/* frames' targets: a link with target= (else the page's <base target>)
 * is the app's to open where it names; _self, a fragment and a page with
 * no taker open here */
static char g_aimed[256], g_aim_at[64];
static int g_aim_take;

static int aim(void *ctx, const char *url, const char *target) {
  (void)ctx;
  snprintf(g_aimed, sizeof g_aimed, "%s", url);
  snprintf(g_aim_at, sizeof g_aim_at, "%s", target);

  return g_aim_take;
}

static void test_aim(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.aim = aim;
  g_aim_take = 1;
  ctui_wm_page_show_html(
      &page, "https://a.test/frame",
      "<base target=main><p><a href=readme target=nav>to nav</a> "
      "<a href=notes.txt>by base</a> <a href=start target=_self>self</a> "
      "<a href=#top target=nav>fragment</a></p>");
  settle(&page);
  CTUI_TEST_ASSERT(!strcmp(page.target, "main"), "<base target>: '%s'",
                   page.target);
  page.view.sel = 0;
  int what = ctui_wm_page_follow(&page);

  CTUI_TEST_ASSERT(what == CTUI_WM_PAGE_DONE && !page.job &&
                       !strcmp(g_aimed, "https://a.test/readme") &&
                       !strcmp(g_aim_at, "nav"),
                   "target=nav: the app's, the URL made absolute (%s, %s)",
                   g_aimed, g_aim_at);
  page.view.sel = 1;
  g_aimed[0] = 0;
  ctui_wm_page_follow(&page);
  CTUI_TEST_ASSERT(!strcmp(g_aimed, "https://a.test/notes.txt") &&
                       !strcmp(g_aim_at, "main"),
                   "no target=: the page's <base target> (%s)", g_aim_at);
  page.view.sel = 2;
  g_aimed[0] = 0;
  ctui_wm_page_follow(&page);
  CTUI_TEST_ASSERT(!g_aimed[0] && page.want &&
                       !strcmp(page.want, "https://a.test/start"),
                   "target=_self: opened here");
  settle(&page);
  ctui_wm_page_show_html(&page, "https://a.test/frame",
                         "<p><a href=readme target=nav>to nav</a></p>");
  settle(&page);
  g_aim_take = 0;
  page.view.sel = 0;
  ctui_wm_page_follow(&page);
  CTUI_TEST_ASSERT(!strcmp(g_aim_at, "nav") && page.want &&
                       !strcmp(page.want, "https://a.test/readme") &&
                       !page.target[0],
                   "a target the app doesn't take: opened here");
  ctui_wm_page_free(&page);
}

/* ctui-web's tabs reopened: a page resumed at its place (fetched, put
 * back where it was once it came, nothing behind it), its history put
 * back without fetching -- gone to, each page fetched */
static void test_resume(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);

  int asked = g_asked;
  CTUI_TEST_ASSERT(
      ctui_wm_page_history_add(&page, 0, "https://a.test/start", "Start", -1,
                               -1) == 0 &&
          ctui_wm_page_history_add(&page, 1, "https://a.test/readme", "Readme",
                                   -1, -1) == 0 &&
          page.nback == 1 && page.nfwd == 1 && g_asked == asked &&
          !strcmp(page.back[0].title, "Start") && !page.back[0].body,
      "the history put back: nothing fetched");
  CTUI_TEST_ASSERT(
      ctui_wm_page_resume(&page, "https://a.test/long", 12, -1) == 0 &&
          page.job && settle(&page) && page.view.top == 12 && page.nback == 1 &&
          page.nfwd == 1 && g_asked == asked + 1,
      "resumed: fetched, at its place (top %d), nothing pushed", page.view.top);
  CTUI_TEST_ASSERT(ctui_wm_page_back(&page) && settle(&page) &&
                       !strcmp(page.cur.url, "https://a.test/start") &&
                       !strcmp(page.title, "Start") && page.nfwd == 2 &&
                       g_asked == asked + 2,
                   "back: its page fetched");
  CTUI_TEST_ASSERT(ctui_wm_page_go(&page, 2) && settle(&page) &&
                       !strcmp(page.cur.url, "https://a.test/readme") &&
                       page.nback == 2 && page.nfwd == 0,
                   "forward past the resumed one: the page put ahead");
  ctui_wm_page_free(&page);
}

/* n6: several pages back or forward at once (Go's list), the titles the
 * history keeps, the source shown, an own page under about: */
static void test_go(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  ctui_wm_page_open(&page, "https://a.test/start");
  settle(&page);
  ctui_wm_page_open(&page, "https://a.test/readme");
  settle(&page);
  ctui_wm_page_open(&page, "https://a.test/notes.txt");
  settle(&page);
  CTUI_TEST_ASSERT(page.nback == 2 && !strcmp(page.back[0].title, "Start") &&
                       !strcmp(page.back[1].title, "https://a.test/readme"),
                   "the pages left keep their titles ('%s' '%s')",
                   page.back[0].title, page.back[1].title);
  CTUI_TEST_ASSERT(!ctui_wm_page_go(&page, -3) && !ctui_wm_page_go(&page, 1) &&
                       ctui_wm_page_go(&page, -2) && settle(&page) &&
                       !strcmp(page.cur.url, "https://a.test/start") &&
                       page.nback == 0 && page.nfwd == 2 &&
                       !strcmp(page.fwd[1].url, "https://a.test/readme") &&
                       !strcmp(page.fwd[0].url, "https://a.test/notes.txt"),
                   "two back at once: the passed one nearest ahead");
  CTUI_TEST_ASSERT(ctui_wm_page_go(&page, 2) && settle(&page) &&
                       !strcmp(page.cur.url, "https://a.test/notes.txt") &&
                       page.nback == 2 && page.nfwd == 0 &&
                       !strcmp(page.back[1].url, "https://a.test/readme"),
                   "and two forward again");
  ctui_wm_page_go(&page, -2);
  settle(&page);
  ctui_wm_page_set_source(&page, 1);
  settle(&page);
  CTUI_TEST_ASSERT(has_line(&page, "<title>Start</title>") && page.source,
                   "the source: the page's bytes as text (%s)",
                   vline(&page, 0));
  ctui_wm_page_show_html(&page, "about:keys",
                         "<title>Keys</title><p>the keys page</p>");
  settle(&page);
  CTUI_TEST_ASSERT(!strcmp(page.cur.url, "about:keys") && !page.source &&
                       !strcmp(page.title, "Keys") &&
                       has_line(&page, "the keys page") && page.nfwd == 0 &&
                       page.nback == 1,
                   "an own page: shown under its about: address, the one "
                   "before it behind, the source off");
  CTUI_TEST_ASSERT(ctui_wm_page_back(&page) && settle(&page) &&
                       !strcmp(page.cur.url, "https://a.test/start") &&
                       ctui_wm_page_forward(&page) && settle(&page) &&
                       has_line(&page, "the keys page"),
                   "back from it and forward to it again, from its bytes");
  ctui_wm_page_free(&page);
}

static CTUI_KEYPRESS_EVENT_DATA key(CTUI_KEYTYPE key_type, unsigned mods) {
  return (CTUI_KEYPRESS_EVENT_DATA){.type = key_type, .mods = mods};
}

/* the link standing for the shown page's element named name, -1 none */
/* the link of the nth control named name, -1 */
static int control_nth(const CTUI_WM_PAGE *page, const char *name, int nth) {
  const CMARKUP_DOM *dom = cmarkup_dom(page->view.doc);
  for (int link = 0; dom && link < page->view.lines.nlinks; link++) {
    int elem = cmarkup_control(page->view.doc, link);
    if (elem >= 0 && !strcmp(cmarkup_dom_name(dom, elem), name) && nth-- == 0) {
      return link;
    }
  }

  return -1;
}

static int control_named(const CTUI_WM_PAGE *page, const char *name) {
  return control_nth(page, name, 0);
}

/* forms: Enter on a field asks the app for its text, which sends its
 * form (GET: the URL opened); a summary opens its details where the page
 * is; the state goes with the document */
static void test_form(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.reader = 0;
  ctui_wm_page_open(&page, "https://a.test/form");
  settle(&page);
  CTUI_KEYPRESS_EVENT_DATA enter = key(CTUI_KEY_ENTER, 0);

  page.view.sel = control_named(&page, "summary");
  CTUI_TEST_ASSERT(page.view.sel >= 0 && !has_line(&page, "inside it") &&
                       ctui_wm_page_key(&page, &enter) == CTUI_WM_PAGE_DONE &&
                       settle(&page) && has_line(&page, "inside it") &&
                       page.view.sel == control_named(&page, "summary") &&
                       page.form.n == 1,
                   "Enter on a summary: its details open, parsed again, the "
                   "summary still selected");
  page.view.sel = control_named(&page, "input");
  CTUI_TEST_ASSERT(ctui_wm_page_key(&page, &enter) == CTUI_WM_PAGE_FIELD &&
                       page.field > 0,
                   "Enter on a field: the app's to ask for its text");
  CTUI_TEST_ASSERT(
      ctui_wm_page_field_text(&page, "two words") == CTUI_WM_PAGE_DONE &&
          settle(&page) &&
          !strcmp(page.cur.url, "https://a.test/found?q=two+words") &&
          has_line(&page, "results") && page.form.n == 0,
      "given text: the form sent, the page it led to (%s), the "
      "state from scratch",
      page.cur.url);
  CTUI_TEST_ASSERT(ctui_wm_page_back(&page) && settle(&page) &&
                       !has_line(&page, "inside it"),
                   "back: the form page as it came");
  ctui_wm_page_free(&page);
}

/* a field's value now */
static const char *value_of(const CTUI_WM_PAGE *page, int node) {
  static CTUI_BUF buf;
  static CTUI_BUF label;

  buf.len = label.len = 0;
  ctui_buf_printf(&buf, "%s", "");
  cmarkup_control_value(page->view.doc, node, &buf, &label);

  return buf.s;
}

static const char *name_of(const CTUI_WM_PAGE *page, int node) {
  const char *name =
      node > 0 ? cmarkup_dom_attr(cmarkup_dom(page->view.doc), node, "name")
               : NULL;
  return name ? name : "";
}

/* pw2: a page's login form found among the controls shown, filled from
 * a saved login as if typed, nothing sent */
static void test_login(CTUI_WM_FETCH *fetch) {
  char out[512];
  CTUI_TEST_ASSERT(
      ctui_wm_url_origin("HTTPS://me:pw@GitHub.com:443/login?x#y", out,
                         sizeof out) == 0 &&
          !strcmp(out, "https://github.com"),
      "an origin: lower case, no userinfo, path or default port (%s)", out);
  CTUI_TEST_ASSERT(
      ctui_wm_url_origin("http://a.test:8080", out, sizeof out) == 0 &&
          !strcmp(out, "http://a.test:8080") &&
          ctui_wm_url_origin("http://a.test:80/", out, sizeof out) == 0 &&
          !strcmp(out, "http://a.test"),
      "another port kept, http's own dropped");
  CTUI_TEST_ASSERT(ctui_wm_url_origin("about:home", out, sizeof out) == -1 &&
                       ctui_wm_url_origin("file:///etc/x", out, sizeof out) ==
                           -1 &&
                       ctui_wm_url_origin("https://", out, sizeof out) == -1 &&
                       ctui_wm_url_origin("https://a.test", out, 8) == -1,
                   "no origin: about:, a file, no host, too long");
  CTUI_TEST_ASSERT(ctui_wm_url_origin("https://a.test@b@evil.test/x", out,
                                      sizeof out) == 0 &&
                       !strcmp(out, "https://evil.test"),
                   "the host after the userinfo's last '@' (fuzz): %s", out);

  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.reader = 0;
  CTUI_WM_PAGE_LOGIN page_login;

  ctui_wm_page_open(&page, "https://a.test/form");
  settle(&page);
  CTUI_TEST_ASSERT(!ctui_wm_page_login_form(&page, &page_login) &&
                       page_login.pass < 0,
                   "no password field: no login form");
  ctui_wm_page_open(&page, "https://a.test:443/login");
  settle(&page);
  CTUI_TEST_ASSERT(
      ctui_wm_page_login_form(&page, &page_login) &&
          !strcmp(name_of(&page, page_login.pass), "password") &&
          !strcmp(name_of(&page, page_login.user), "other") &&
          page_login.form > 0 && !strcmp(page_login.origin, "https://a.test") &&
          !strcmp(page_login.action, "https://a.test") && !page_login.get,
      "found: the password field, the user name field just "
      "before it (not the search), a POST to its own site");
  CTUI_TEST_ASSERT(ctui_wm_page_login_fill(&page, &page_login, "", "me@a.test",
                                           "s3cret") == 0 &&
                       !page.job && page.restyle && settle(&page) &&
                       !strcmp(page.cur.url, "https://a.test:443/login") &&
                       ctui_wm_page_login_form(&page, &page_login) &&
                       !strcmp(value_of(&page, page_login.user), "me@a.test") &&
                       !strcmp(value_of(&page, page_login.pass), "s3cret"),
                   "filled as typed (restyled), nothing sent");
  int login = -1;

  for (int elem = 0;
       (elem = cmarkup_dom_next(cmarkup_dom(page.view.doc), elem, 0, 0)) >= 0 &&
       login < 0;) {
    login = !strcmp(name_of(&page, elem), "login") ? elem : -1;
  }

  CTUI_TEST_ASSERT(ctui_wm_page_login_fill(&page, &page_login, "login_field",
                                           "octo", "pw2") == 0 &&
                       settle(&page) &&
                       !strcmp(value_of(&page, login), "octo") &&
                       !strcmp(value_of(&page, page_login.user), "me@a.test"),
                   "the saved field's name (an id here) before the guess");
  CTUI_WM_PAGE_LOGIN old = page_login;

  old.trees--;
  CTUI_TEST_ASSERT(ctui_wm_page_login_fill(&page, &old, "", "x", "y") == -1,
                   "a form of a tree that's gone: not filled");

  ctui_wm_page_open(&page, "https://a.test/getlogin");
  settle(&page);
  CTUI_TEST_ASSERT(ctui_wm_page_login_form(&page, &page_login) &&
                       page_login.user < 0 && page_login.get &&
                       !strcmp(page_login.action, "https://a.test"),
                   "a GET form; a disabled field and one outside the form "
                   "aren't its user name");
  CTUI_TEST_ASSERT(
      ctui_wm_page_login_fill(&page, &page_login, "", "me", "pw") == 0 &&
          settle(&page) && !strcmp(value_of(&page, page_login.pass), "pw"),
      "no user name field: the password alone");
  ctui_wm_page_open(&page, "https://a.test/hiddenlogin");
  settle(&page);
  CTUI_TEST_ASSERT(ctui_wm_page_login_form(&page, &page_login) &&
                       !strcmp(name_of(&page, page_login.pass), "pin") &&
                       page_login.user < 0 &&
                       !strcmp(page_login.action, "https://b.test") &&
                       !page_login.get,
                   "a hidden password field skipped; the next form's posts "
                   "to another site");
  ctui_wm_page_set_source(&page, 1);
  settle(&page);
  CTUI_TEST_ASSERT(!ctui_wm_page_login_form(&page, &page_login),
                   "the page's source: no form");
  ctui_wm_page_free(&page);
}

/* t1: :target matches the fragment's element -- the page opened at it,
 * a "#" link followed (restyled, gone to it), back again */
static void test_target(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.reader = 0;
  ctui_wm_page_open(&page, "https://a.test/tabs#one");
  settle(&page);
  CTUI_TEST_ASSERT(has_line(&page, "first panel") &&
                       !has_line(&page, "second panel"),
                   "opened at #one: its panel shows, the other not");
  CTUI_TEST_ASSERT(ctui_wm_page_open(&page, "https://a.test/tabs#two") == 0 &&
                       !page.job && page.restyle == 2 && settle(&page) &&
                       has_line(&page, "second panel") &&
                       !has_line(&page, "first panel"),
                   "#two followed: no fetch, restyled, the other panel");
  CTUI_TEST_ASSERT(ctui_wm_page_back(&page) && settle(&page) &&
                       has_line(&page, "first panel") &&
                       !has_line(&page, "second panel"),
                   "back: #one's panel again");
  ctui_wm_page_open(&page, "https://a.test/start");
  settle(&page);
  CTUI_TEST_ASSERT(ctui_wm_page_open(&page, "https://a.test/start#far") == 0 &&
                       !page.restyle,
                   "a page without :target rules: only scrolled");
  ctui_wm_page_free(&page);
}

/* the element of the shown document whose id= is id, -1 none */
static int by_id(const CTUI_WM_PAGE *page, const char *id) {
  const CMARKUP_DOM *dom = cmarkup_dom(page->view.doc);
  for (int elem = 0; dom && elem >= 0;
       elem = cmarkup_dom_next(dom, elem, 0, 0)) {
    const char *value = dom->nodes[elem].type == CMARKUP_DOM_ELEM
                            ? cmarkup_dom_attr(dom, elem, "id")
                            : NULL;
    if (value && !strcmp(value, id)) {
      return elem;
    }
  }

  return -1;
}

/* the inspector's edits (s0): an attribute, a text, an element taken out
 * -- shown at the next settle from the tree the page has (no parse), and
 * made again in order when it is parsed again */
static void test_edits(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.reader = 0;
  ctui_wm_page_open(&page, "https://a.test/tabs#one");
  settle(&page);
  const CMARKUP_DOM *dom = cmarkup_dom(page.view.doc);
  int one = by_id(&page, "one");
  int two = by_id(&page, "two");
  int links = dom ? dom->nodes[one].prev : -1;

  while (links >= 0 && dom->nodes[links].type != CMARKUP_DOM_ELEM) {
    links = dom->nodes[links].prev;
  }

  CTUI_TEST_ASSERT(one > 0 && two > 0 && links > 0 && has_line(&page, "One"),
                   "the tabs page");
  CTUI_TEST_ASSERT(
      ctui_wm_page_edit(&page, CMARKUP_EDIT_ATTR, two, "class", NULL) == 0 &&
          ctui_wm_page_edit(&page, CMARKUP_EDIT_TEXT, one, NULL,
                            "edited <panel>") == 0 &&
          ctui_wm_page_edit(&page, CMARKUP_EDIT_REMOVE, links, NULL, NULL) ==
              0 &&
          page.restyle && has_line(&page, "first panel"),
      "edits kept, not shown before a settle");
  CTUI_TEST_ASSERT(
      ctui_wm_page_edit(&page, CMARKUP_EDIT_ATTR, 9999, "x", "y") == -1,
      "no edit of a node it hasn't");
  settle(&page);
  CTUI_TEST_ASSERT(cmarkup_dom(page.view.doc) == dom,
                   "settled from the same tree (no parse)");
  CTUI_TEST_ASSERT(
      has_line(&page, "second panel") && has_line(&page, "edited <panel>") &&
          !has_line(&page, "first panel") && !has_line(&page, "One"),
      "the edits shown: a class gone, a text, the links gone");
  CTUI_TEST_ASSERT(
      ctui_wm_page_edit(&page, CMARKUP_EDIT_TEXT, one, NULL, "again") == 0 &&
          settle(&page) && has_line(&page, "again") &&
          !has_line(&page, "edited <panel>"),
      "a text set twice: the last one");
  /* parsed again from the source (a sheet arriving would): the edits
   * made again, in order */
  ctui_wm_page_set_reader(&page, 0);
  settle(&page);
  CTUI_TEST_ASSERT(cmarkup_dom(page.view.doc) != dom &&
                       has_line(&page, "second panel") &&
                       has_line(&page, "again") && !has_line(&page, "One"),
                   "parsed again: the same page");
  ctui_wm_page_open(&page, "https://a.test/start");
  settle(&page);
  CTUI_TEST_ASSERT(page.form.n == 0, "another page: the edits gone");
  ctui_wm_page_free(&page);
}

/* what the page's listeners heard (test_events) */
static char g_heard[512];
static int g_ev_cancel; /* the next ones cancel */

static void ev_hear(void *ctx, CMARKUP_DOM *dom, CMARKUP_DOM_EVENT *event) {
  (void)ctx;
  size_t len = strlen(g_heard);
  const char *href = cmarkup_dom_attr(dom, event->target, "href");

  snprintf(g_heard + len, sizeof g_heard - len, "%s@%s%s%s ", event->type,
           cmarkup_dom_name(dom, event->target), href ? ":" : "",
           href ? href : "");
  if (event->key) {
    len = strlen(g_heard);
    snprintf(g_heard + len - 1, sizeof g_heard - len + 1, "[%s] ", event->key);
  }

  event->cancel = g_ev_cancel;
}

/* a listener changing the tree: p#t's text */
static void ev_retext(void *ctx, CMARKUP_DOM *dom, CMARKUP_DOM_EVENT *event) {
  (void)ctx;
  cmarkup_dom_set_text(dom, event->node, "clicked");
}

/* the shown document's events (set 3): Tab's order with tabindex=, the
 * focus moving, a click cancelled (link, check box), a click on text
 * changing the tree (restyled), a form's submit cancelled, keys, typing */
static void test_events(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.reader = 0;
  ctui_wm_page_open(&page, "https://a.test/events");
  settle(&page);
  CMARKUP_DOM *dom = cmarkup_dom_edit(page.view.doc);
  CTUI_KEYPRESS_EVENT_DATA tab = key(CTUI_KEY_TAB, 0);
  /* the order: tabindex 1, 2, then the rest where they show; -1 never */
  char order[256] = "";

  for (int i = 0; i < 6; i++) {
    ctui_wm_page_key(&page, &tab);
    const char *line = ctui_wm_markup_view_link(&page.view);
    size_t len = strlen(order);

    snprintf(order + len, sizeof order - len, "%s,",
             line && *line ? line : "ctl");
  }

  CTUI_TEST_ASSERT(!strcmp(order, "notes.txt,readme,next,ctl,ctl,ctl,"),
                   "Tab: tabindex 1, 2, then in order, -1 skipped: %s", order);
  /* focus and blur as it moves: only where they happen, focusin and
   * focusout up to the document */
  page.view.sel = -1;
  ctui_wm_page_focus_moved(&page);
  CTUI_TEST_ASSERT(
      dom && cmarkup_dom_listen(dom, 0, "focus", ev_hear, NULL) == 0 &&
          cmarkup_dom_listen(dom, 0, "blur", ev_hear, NULL) == 0 &&
          cmarkup_dom_listen(dom, 0, "focusin", ev_hear, NULL) == 0 &&
          cmarkup_dom_listen(dom, 0, "focusout", ev_hear, NULL) == 0 &&
          cmarkup_dom_listen(dom, 0, "click", ev_hear, NULL) == 0,
      "listening on the document");
  g_heard[0] = '\0';
  ctui_wm_page_key(&page, &tab);
  ctui_wm_page_key(&page, &tab);
  CTUI_TEST_ASSERT(!strcmp(g_heard, "focusin@a:notes.txt focusout@a:notes.txt "
                                    "focusin@a:readme "),
                   "the focus moving: %s", g_heard);
  /* a click cancelled: not followed */
  select_link(&page, "next");
  g_heard[0] = '\0';
  g_ev_cancel = 1;
  int asked = g_asked;
  CTUI_TEST_ASSERT(ctui_wm_page_follow(&page) == CTUI_WM_PAGE_DONE &&
                       !page.job && g_asked == asked &&
                       !strcmp(page.title, "Events") &&
                       strstr(g_heard, "click@a:next"),
                   "a cancelled click: not followed (%s)", g_heard);
  int box = control_named(&page, "input") + 1; /* the check box after q */
  page.view.sel = box;
  int edits = page.form.n;

  CTUI_TEST_ASSERT(ctui_wm_page_follow(&page) == CTUI_WM_PAGE_DONE &&
                       page.form.n == edits,
                   "a check box's cancelled click: not ticked");
  g_ev_cancel = 0;
  CTUI_TEST_ASSERT(ctui_wm_page_follow(&page) == CTUI_WM_PAGE_DONE &&
                       page.form.n == edits + 1,
                   "not cancelled: ticked");
  /* a click on text: its element; a listener changing the tree */
  settle(&page);
  int line = -1;

  for (int i = 0; i < page.view.lines.nlines && line < 0; i++) {
    line = strstr(vline(&page, i), "some text") ? i : -1;
  }

  int found = line >= 0 ? ctui_wm_page_node_at(&page, &g_widget,
                                               line - page.view.top, 2)
                        : -1;
  dom = cmarkup_dom_edit(page.view.doc);
  CTUI_TEST_ASSERT(found > 0 && !strcmp(cmarkup_dom_name(dom, found), "p") &&
                       !strcmp(cmarkup_dom_attr(dom, found, "id"), "t"),
                   "the element at a cell: p#t (line %d)", line);
  cmarkup_dom_listen(dom, found, "click", ev_retext, NULL);
  CTUI_MOUSE_EVENT_DATA click = {.action = CTUI_MOUSE_PRESS,
                                 .button = 0,
                                 .row = g_widget.y + line - page.view.top,
                                 .col = g_widget.x + 2};

  g_heard[0] = '\0';
  ctui_wm_page_mouse(&page, &g_widget, &click);
  CTUI_TEST_ASSERT(!strcmp(g_heard, "click@p ") && page.restyle &&
                       settle(&page) && has_line(&page, "clicked") &&
                       !has_line(&page, "some text"),
                   "clicked: heard, the tree changed, restyled (%s)", g_heard);
  /* a form's submit cancelled: what was typed stays, nothing sent */
  dom = cmarkup_dom_edit(page.view.doc);
  int form = -1;

  for (int elem = 0;
       (elem = cmarkup_dom_next(dom, elem, 0, 0)) >= 0 && form < 0;) {
    form = !strcmp(cmarkup_dom_name(dom, elem), "form") ? elem : -1;
  }

  cmarkup_dom_listen(dom, form, "submit", ev_hear, NULL);
  cmarkup_dom_listen(dom, 0, "change", ev_hear, NULL);
  g_ev_cancel = 1;
  g_heard[0] = '\0';
  page.view.sel = control_named(&page, "input");
  CTUI_KEYPRESS_EVENT_DATA enter = key(CTUI_KEY_ENTER, 0);

  g_ev_cancel = 0;
  CTUI_TEST_ASSERT(ctui_wm_page_key(&page, &enter) == CTUI_WM_PAGE_FIELD,
                   "Enter on the field: its text asked for");
  g_ev_cancel = 1;
  g_heard[0] = '\0';
  asked = g_asked;
  int result = ctui_wm_page_field_text(&page, "two words");

  CTUI_TEST_ASSERT(result == CTUI_WM_PAGE_DONE && !page.job &&
                       g_asked == asked && strstr(g_heard, "change@input") &&
                       strstr(g_heard, "submit@form"),
                   "submit cancelled: not sent (%s)", g_heard);
  settle(&page);
  CTUI_TEST_ASSERT(has_line(&page, "two words"), "what was typed stays");
  /* keys before the app's */
  dom = cmarkup_dom_edit(page.view.doc);
  cmarkup_dom_listen(dom, 0, "keydown", ev_hear, NULL);
  g_heard[0] = '\0';
  CTUI_KEYPRESS_EVENT_DATA x = {.type = CTUI_KEY_CHAR, .ch = 'x'};
  CTUI_KEYPRESS_EVENT_DATA up = key(CTUI_KEY_UP, 0);

  CTUI_TEST_ASSERT(ctui_wm_page_keydown(&page, &x) == 1,
                   "a cancelled key: not the app's");
  g_ev_cancel = 0;
  CTUI_TEST_ASSERT(ctui_wm_page_keydown(&page, &up) == 0 &&
                       strstr(g_heard, "[x]") && strstr(g_heard, "[ArrowUp]"),
                   "keydown at the focus, named as the web names them: %s",
                   g_heard);
  /* typing in place: input as it goes, change at the end */
  cmarkup_dom_listen(dom, 0, "input", ev_hear, NULL);
  page.view.sel = control_named(&page, "input");
  ctui_wm_page_key(&page, &enter);
  g_heard[0] = '\0';
  CTUI_TEST_ASSERT(
      ctui_wm_page_field_typed(&page, "a", 0) == CTUI_WM_PAGE_NONE &&
          ctui_wm_page_field_typed(&page, "ab", 1) == CTUI_WM_PAGE_DONE &&
          page.field == -1 && !page.job,
      "typed: kept, not sent");
  CTUI_TEST_ASSERT(!strcmp(g_heard, "input@input input@input change@input "),
                   "input as it goes, change at the end: %s", g_heard);
  settle(&page);
  CTUI_TEST_ASSERT(has_line(&page, "ab"), "its text shown");
  ctui_wm_page_free(&page);
}

/* the pointer at the cell where `text` starts on its line (row, col of
 * g_widget), NULL if no line has it */
static CTUI_MOUSE_EVENT_DATA *pointer_at(const CTUI_WM_PAGE *page,
                                         const char *text,
                                         CTUI_MOUSE_EVENT_DATA *mouse) {
  for (int i = 0; i < page->view.lines.nlines; i++) {
    const char *line = vline(page, i);
    const char *at = strstr(line, text);

    if (at) {
      *mouse = (CTUI_MOUSE_EVENT_DATA){.action = CTUI_MOUSE_MOTION,
                                       .button = -1,
                                       .row = g_widget.y + i - page->view.top,
                                       .col = g_widget.x + (int)(at - line)};
      return mouse;
    }
  }

  return NULL;
}

/* :hover where the pointer is: restyled only when a rule cares, the
 * mouse's events told; a rule that shows something keeps it a drop-down */
static void test_hover(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.reader = 0;
  ctui_wm_page_open(&page, "https://a.test/hover");
  settle(&page);
  CTUI_MOUSE_EVENT_DATA mouse;
  CTUI_TEST_ASSERT(pointer_at(&page, "plain", &mouse) &&
                       ctui_wm_page_hover(&page, &g_widget, &mouse) == 0 &&
                       !page.restyle,
                   "over plain text: no rule cares, no restyle");
  CTUI_TEST_ASSERT(pointer_at(&page, "link", &mouse) &&
                       ctui_wm_page_hover(&page, &g_widget, &mouse) == 1 &&
                       settle(&page) && has_line(&page, "LINK after"),
                   "over the link: a:hover's look");
  CTUI_TEST_ASSERT(ctui_wm_page_hover(&page, &g_widget, &mouse) == 0,
                   "the same element again: nothing");
  /* a page slow to restyle doesn't follow the pointer */
  long long ms = page.styled_ms;
  page.styled_ms = CTUI_WM_PAGE_LIVE_MS + 1;
  CTUI_MOUSE_EVENT_DATA off;
  CTUI_TEST_ASSERT(
      pointer_at(&page, "plain", &off) &&
          ctui_wm_page_hover(&page, &g_widget, &off) == 0 && !page.restyle &&
          ctui_wm_page_hover(&page, &g_widget, &mouse) == 0 && !page.restyle,
      "a slow page: not restyled for the pointer");
  page.styled_ms = ms;
  /* beside the link on its line: what holds it, not the link */
  CTUI_TEST_ASSERT(
      pointer_at(&page, "after", &mouse) &&
          (mouse.col += 8, ctui_wm_page_hover(&page, &g_widget, &mouse)) == 1 &&
          settle(&page) && has_line(&page, "link after"),
      "beside the link: not it");
  CTUI_TEST_ASSERT(pointer_at(&page, "menu", &mouse) &&
                       ctui_wm_page_hover(&page, &g_widget, &mouse) == 0 &&
                       !has_line(&page, "tip text"),
                   "a rule that shows: still a drop-down, no restyle");
  /* the events, as a browser tells them */
  CMARKUP_DOM *dom = cmarkup_dom_edit(page.view.doc);
  int anchor = -1;

  for (int elem = 0;
       (elem = cmarkup_dom_next(dom, elem, 0, 0)) >= 0 && anchor < 0;) {
    anchor = !strcmp(cmarkup_dom_name(dom, elem), "a") ? elem : -1;
  }

  cmarkup_dom_listen(dom, 0, "mouseover", ev_hear, NULL);
  cmarkup_dom_listen(dom, 0, "mouseout", ev_hear, NULL);
  cmarkup_dom_listen(dom, anchor, "mouseenter", ev_hear, NULL);
  cmarkup_dom_listen(dom, anchor, "mouseleave", ev_hear, NULL);
  g_heard[0] = '\0';
  pointer_at(&page, "link", &mouse);
  ctui_wm_page_hover(&page, &g_widget, &mouse);
  CTUI_TEST_ASSERT(!strcmp(g_heard, "mouseout@p mouseover@a:x mouseenter@a:x "),
                   "onto the link: %s", g_heard);
  g_heard[0] = '\0';
  ctui_wm_page_hover(&page, &g_widget, NULL);
  CTUI_TEST_ASSERT(!strcmp(g_heard, "mouseout@a:x mouseleave@a:x ") &&
                       page.restyle && settle(&page) &&
                       has_line(&page, "link after"),
                   "off the page: %s", g_heard);
  ctui_wm_page_free(&page);
}

static void test_post(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.reader = 0;
  ctui_wm_page_open(&page, "https://a.test/signin");
  settle(&page);
  CTUI_KEYPRESS_EVENT_DATA enter = key(CTUI_KEY_ENTER, 0);
  int pass = control_nth(&page, "input", 1);
  CTUI_TEST_ASSERT(pass >= 0 && (page.view.sel = pass, 1) &&
                       ctui_wm_page_key(&page, &enter) == CTUI_WM_PAGE_FIELD,
                   "the password field asks for its text");
  int asked = g_asked;

  CTUI_TEST_ASSERT(ctui_wm_page_field_text(&page, "a b&c") ==
                           CTUI_WM_PAGE_POST &&
                       page.post_url && !page.job && g_asked == asked,
                   "Enter in it: a POST waiting for the app, nothing sent");
  CTUI_TEST_ASSERT(
      page.post_url && !strcmp(page.post_url, "https://a.test/login?next=/x") &&
          !strcmp(page.post_body, "user=me&pass=a+b%26c&go=Sign+in") &&
          !strcmp(page.post_type, "application/x-www-form-urlencoded"),
      "its action (query kept, fragment not), the fields "
      "urlencoded with the submit button: %s %s",
      page.post_url ? page.post_url : "-",
      page.post_body ? page.post_body : "-");
  CTUI_TEST_ASSERT(ctui_wm_page_post(&page) == 0 && !page.post_url &&
                       settle(&page) && !strcmp(page.title, "Posted") &&
                       has_line(&page, "user=me&pass=a+b%26c&go=Sign+in") &&
                       page.nback == 1,
                   "sent: its reply shown, the form page on the back stack");
  CTUI_TEST_ASSERT(ctui_wm_page_post(&page) == -1, "nothing waits now");
  CTUI_TEST_ASSERT(ctui_wm_page_back(&page) && settle(&page) &&
                       !strcmp(page.title, "Sign in"),
                   "back: the form again");
  page.view.sel = control_named(&page, "button");
  CTUI_TEST_ASSERT(
      ctui_wm_page_key(&page, &enter) == CTUI_WM_PAGE_POST && page.post_body &&
          !strncmp(page.post_type,
                   "multipart/form-data; boundary=----ctui-web-", 43),
      "multipart: its boundary in the type");
  const char *buf = page.post_type + 30;
  char want[512];

  snprintf(want, sizeof want,
           "--%s\r\nContent-Disposition: form-data; name=\"n\"\r\n\r\na\"b\r\n"
           "--%s\r\nContent-Disposition: form-data; name=\"f\"; "
           "filename=\"\"\r\nContent-Type: application/octet-stream\r\n\r\n\r\n"
           "--%s--\r\n",
           buf, buf, buf);
  CTUI_TEST_ASSERT(page.post_body && !strcmp(page.post_body, want) &&
                       page.post_len == strlen(want),
                   "... each field a part, a file input empty: %s",
                   page.post_body ? page.post_body : "-");
  ctui_wm_page_post_drop(&page);
  CTUI_TEST_ASSERT(!page.post_url && !page.post_body, "dropped");
  ctui_wm_page_free(&page);
}

/* the app's own pages (p->local): made at once, shown whole, gone back to
 * and reloaded without the net; one sending elsewhere (a search) */
static int g_made;
static int fake_local(void *ctx, const char *url, CTUI_BUF *html, char *to,
                      size_t cap) {
  (void)ctx;
  if (!strncmp(url, "about:go?", 9)) {
    /* about:go?q=WORDS: a form's GET, sent to a page of the net */
    snprintf(to, cap, "https://a.test/found?%s", url + 9);
    return 1;
  }

  if (strcmp(url, "about:mine")) {
    return -1;
  }

  g_made++;
  ctui_buf_printf(html,
                  "<title>Mine</title><nav>kept nav</nav><p>made %d</p>"
                  "<p><a href=\"https://a.test/start\">start</a></p>"
                  "<form action=\"about:go\"><input name=q></form>",
                  g_made);
  return 0;
}

static void test_local(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  CTUI_TEST_ASSERT(ctui_wm_page_open(&page, "about:mine") == -1,
                   "without the hook: about: isn't opened");
  page.local = fake_local;
  int asked = g_asked;

  CTUI_TEST_ASSERT(ctui_wm_page_open(&page, "about:mine") == 0 && !page.job &&
                       settle(&page) && !strcmp(page.title, "Mine") &&
                       has_line(&page, "made 1") &&
                       has_line(&page, "kept nav") && g_asked == asked,
                   "the app's page: at once, whole though in reader mode, no "
                   "net");
  CTUI_TEST_ASSERT(ctui_wm_page_open(&page, "about:other") == -1 &&
                       !strcmp(page.cur.url, "about:mine"),
                   "one the app doesn't make: refused, the page stays");
  page.view.sel = 0;

  while (page.view.sel < page.view.lines.nlinks &&
         strcmp(ctui_wm_markup_view_link(&page.view)
                    ? ctui_wm_markup_view_link(&page.view)
                    : "",
                "https://a.test/start")) {
    page.view.sel++;
  }

  CTUI_TEST_ASSERT(ctui_wm_page_follow(&page) == CTUI_WM_PAGE_DONE &&
                       settle(&page) &&
                       !strcmp(page.cur.url, "https://a.test/start"),
                   "its link followed out to the net");
  CTUI_TEST_ASSERT(ctui_wm_page_back(&page) && !page.job && settle(&page) &&
                       !strcmp(page.cur.url, "about:mine") &&
                       has_line(&page, "made 1"),
                   "back: as it was (its bytes kept)");
  ctui_wm_page_reload(&page);
  CTUI_TEST_ASSERT(!page.job && settle(&page) && has_line(&page, "made 2"),
                   "reload: made again");
  page.view.sel = control_named(&page, "input");
  CTUI_KEYPRESS_EVENT_DATA enter = key(CTUI_KEY_ENTER, 0);

  CTUI_TEST_ASSERT(
      ctui_wm_page_key(&page, &enter) == CTUI_WM_PAGE_FIELD &&
          ctui_wm_page_field_text(&page, "two words") == CTUI_WM_PAGE_DONE &&
          settle(&page) &&
          !strcmp(page.cur.url, "https://a.test/found?q=two+words"),
      "its form sent to about:go, which sends it on: %s", page.cur.url);
  CTUI_TEST_ASSERT(ctui_wm_page_back(&page) &&
                       !strcmp(page.cur.url, "about:mine"),
                   "back from there: the app's page");
  ctui_wm_page_free(&page);
}

static void put(const char *dir, const char *name, const char *text) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

/* iframes: never fetched as pictures; a page that doesn't draw them
 * (page->iframes 0, the text tier) shows their link lines, one that does
 * keeps their boxes for the app */
static void test_iframes(CTUI_WM_FETCH *fetch) {
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.img = &IMG;
  page.reader = 0;
  int asked = g_asked;

  ctui_wm_page_open(&page, "https://a.test/framed");
  settle(&page);
  const CMARKUP_IMAGE *image;
  int count = cmarkup_images(page.view.doc, &image);

  CTUI_TEST_ASSERT(count == 2 && image[1].iframe == CMARKUP_IFRAME_TEXT &&
                       has_line(&page, "[embedded: Start]") &&
                       page.npics == 1 && g_asked - asked <= 2,
                   "not drawn: its link line, only the picture fetched (%d "
                   "pictures, %d requests)",
                   page.npics, g_asked - asked);
  page.iframes = 1;
  ctui_wm_page_reload(&page);
  settle(&page);
  count = cmarkup_images(page.view.doc, &image);
  CTUI_TEST_ASSERT(count == 2 && image[1].iframe == CMARKUP_IFRAME_BOX &&
                       page.npics == 1,
                   "drawn by the app: its box kept, still not a picture");
  ctui_wm_page_free(&page);
}

/* file:// pages: read from the disk, typed by their names, their sheets
 * and links relative to them, a folder as an index; the disk out of a web
 * page's reach */
static void test_files(CTUI_WM_FETCH *fetch) {
  char dir[] = "/tmp/ctui-page-test-XXXXXX";
  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return;
  }

  char sub[600];
  snprintf(sub, sizeof sub, "%s/sub dir", dir);
  mkdir(sub, 0700);
  put(dir, "index.html",
      "<title>Mine</title><link rel=stylesheet href=\"own.css\">"
      "<p class=gone>hidden by its sheet</p><p>local page</p>"
      "<p><a href=\"sub%20dir/b.txt\">plain</a></p>");
  put(dir, "own.css", ".gone{display:none}");
  put(sub, "b.txt", "<b>not markup</b>\n");
  put(sub, ".hidden", "x");
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.reader = 0;
  char url[700];
  snprintf(url, sizeof url, "file://%s/index.html", dir);
  int asked = g_asked;

  CTUI_TEST_ASSERT(
      ctui_wm_page_open(&page, url) == 0 && settle(&page) &&
          !strcmp(page.title, "Mine") && has_line(&page, "local page") &&
          !has_line(&page, "hidden by its sheet") && g_asked == asked,
      "a local page: its sheet beside it applied, no net (%s)", page.err);
  CTUI_TEST_ASSERT(ctui_wm_page_may_fetch(&page, "file:///etc/hostname") &&
                       ctui_wm_page_may_fetch(&page, "https://a.test/x"),
                   "a local page may load files and the net");
  CTUI_TEST_ASSERT(select_link(&page, "sub%20dir/b.txt") &&
                       ctui_wm_page_follow(&page) == CTUI_WM_PAGE_DONE &&
                       settle(&page) && has_line(&page, "<b>not markup</b>") &&
                       !strncmp(page.cur.type, "text/plain", 10),
                   "its link to a .txt with a space: plain text (%s %s)",
                   page.cur.url, page.err);
  snprintf(url, sizeof url, "file://%s/sub%%20dir", dir);
  char want[700];

  snprintf(want, sizeof want, "file://%s/sub%%20dir/", dir);
  CTUI_TEST_ASSERT(
      ctui_wm_page_open(&page, url) == 0 && settle(&page) &&
          !strcmp(page.cur.url, want) && has_line(&page, "b.txt") &&
          has_line(&page, "Parent folder") && !has_line(&page, ".hidden"),
      "a folder: its index, the URL ending in / (%s)", page.cur.url);
  CTUI_TEST_ASSERT(select_link(&page, "./b.txt") &&
                       ctui_wm_page_follow(&page) == CTUI_WM_PAGE_DONE &&
                       settle(&page) && has_line(&page, "<b>not markup</b>"),
                   "a file in the index followed");
  snprintf(url, sizeof url, "file://%s/nothing.html", dir);
  CTUI_TEST_ASSERT(ctui_wm_page_open(&page, url) == 0 && settle(&page) &&
                       page.err[0],
                   "a missing file: an error (%s)", page.err);

  ctui_wm_page_open(&page, "https://a.test/tofile");
  settle(&page);
  CTUI_TEST_ASSERT(!ctui_wm_page_may_fetch(&page, "file:///etc/hostname"),
                   "a web page may not load files");
  CTUI_TEST_ASSERT(select_link(&page, "file:///etc/hostname") &&
                       ctui_wm_page_follow(&page) == CTUI_WM_PAGE_OUTSIDE &&
                       !page.job &&
                       !strcmp(page.cur.url, "https://a.test/tofile"),
                   "nor follow a link into the disk");
  ctui_wm_page_free(&page);
  char cmd[700];

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
  CTUI_TEST_ASSERT(system(cmd) == 0, "scratch folder removed");

  char out[256];
  CTUI_TEST_ASSERT(ctui_wm_url_of_path("~/a b/c#d.html", "/w", "/home/u", out,
                                       sizeof out) == 0 &&
                       !strcmp(out, "file:///home/u/a%20b/c%23d.html"),
                   "a path under ~: %s", out);
  CTUI_TEST_ASSERT(ctui_wm_url_of_path("../x/./y.html", "/w/v", NULL, out,
                                       sizeof out) == 0 &&
                       !strcmp(out, "file:///w/x/y.html"),
                   "a relative path from cwd: %s", out);
  CTUI_TEST_ASSERT(ctui_wm_url_of_path("/", NULL, NULL, out, sizeof out) == 0 &&
                       !strcmp(out, "file:///"),
                   "the root: %s", out);
  CTUI_TEST_ASSERT(
      ctui_wm_url_of_path("x", NULL, NULL, out, sizeof out) == -1 &&
          ctui_wm_url_of_path("~", "/w", NULL, out, sizeof out) == -1,
      "nothing to go from: -1");
}

/* the app's word on remote content (ctui-mail's) and its own bytes for a
 * picture (a mail's cid: parts) */
static int g_may;
static int may(void *ctx, const char *url) {
  (void)ctx;
  (void)url;
  return g_may;
}

static int own(void *ctx, const char *url, const char **body, size_t *len) {
  (void)ctx;
  if (strcmp(url, "cid:logo@x")) {
    return -1;
  }

  *body = "PIC 8 4";
  *len = 7;
  return 0;
}

/* everything the shown page waits for come */
static void settle_all(CTUI_WM_PAGE *page) {
  struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(page->fx), .events = POLLIN};
  long long got;
  long long total;

  for (int i = 0; i < 200 && ctui_wm_page_loading(page, &got, &total); i++) {
    CTUI_WM_FETCHED fetched;
    if (ctui_wm_fetch_take(page->fx, &fetched)) {
      if (!ctui_wm_page_take(page, &fetched)) {
        ctui_wm_fetched_free(&fetched);
      }

      continue;
    }

    poll(&poll_fd, 1, 20);
  }

  settle(page);
}

static void test_gate(CTUI_WM_FETCH *fetch) {
  static const char HTML[] =
      "<link rel=stylesheet href=\"https://a.test/css/a.css\">"
      "<p>Hi <img src=\"cid:logo@x\" alt=logo> "
      "<img src=\"https://a.test/img/one.png\" alt=one> "
      "<img src=\"file:///etc/x.png\" alt=file> <span class=a>hidden</span>";
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.img = &IMG;
  page.reader = 0;
  page.may = may;
  page.bytes = own;
  g_may = 0;
  int asked = g_asked;

  CTUI_TEST_ASSERT(ctui_wm_page_show(&page, "mid:m@x", HTML, sizeof HTML - 1,
                                     "text/html") == 0,
                   "a document shown under its own address");
  settle_all(&page);
  const CMARKUP_IMAGE *image;
  int count = cmarkup_images(page.view.doc, &image);

  CTUI_TEST_ASSERT(g_asked == asked && page.blocked == 2 && count == 3 &&
                       image[0].nw == 8 && ctui_wm_page_picture(&page, 0) &&
                       !ctui_wm_page_picture(&page, 1) &&
                       has_line(&page, "hidden"),
                   "the app said no: the sheet and the web picture not "
                   "fetched (%d asked), counted (%d); the app's own one shown",
                   g_asked - asked, page.blocked);
  g_may = 1;
  ctui_wm_page_clear(&page);
  int cids = 0;

  for (int i = 0; i < page.npics; i++) {
    cids += !strncmp(page.pics[i].url, "cid:", 4);
  }

  CTUI_TEST_ASSERT(!page.view.doc && !page.cur.url && !page.nback && !cids &&
                       page.img == &IMG && page.may == may && !page.reader,
                   "cleared: nothing shown, the app's own pictures dropped, "
                   "what the app set kept");
  ctui_wm_page_show(&page, "mid:m@x", HTML, sizeof HTML - 1, "text/html");
  settle_all(&page);
  count = cmarkup_images(page.view.doc, &image);
  CTUI_TEST_ASSERT(g_asked - asked == 2 && !page.blocked && count == 3 &&
                       ctui_wm_page_picture(&page, 1) && image[1].nw == 320 &&
                       !ctui_wm_page_picture(&page, 2) &&
                       !has_line(&page, "hidden"),
                   "then yes: the sheet and the picture come (%d asked), a "
                   "file never",
                   g_asked - asked);
  /* markdown under a raw file's address: its relative picture from there */
  static const char MARKDOWN[] = "# Read me\n\n![one](img/one.png)\n";

  ctui_wm_page_clear(&page);
  ctui_wm_page_show(&page, "https://a.test/readme.md", MARKDOWN,
                    sizeof MARKDOWN - 1, "text/markdown");
  settle_all(&page);
  const CTUI_WM_PAGE_PIC *one = ctui_wm_page_picture(&page, 0);

  CTUI_TEST_ASSERT(has_line(&page, "Read me") && one &&
                       !strcmp(one->url, "https://a.test/img/one.png"),
                   "markdown shown at an address: its picture resolved "
                   "against it");
  ctui_wm_page_free(&page);
}

int main(void) {
  ctui_log_init(E_ALL);
  size_t written = (size_t)snprintf(
      g_long, sizeof g_long, "<title>Long</title><body><main><h1>Long</h1>");

  for (int i = 0; i < 60; i++) {
    written +=
        (size_t)snprintf(g_long + written, sizeof g_long - written,
                         "<p>paragraph %d, with some words in it</p>", i);
  }

  snprintf(g_long + written, sizeof g_long - written,
           "<h2 id=far>Far</h2><p>the end</p></main></body>");
  g_comp = ctui_compositor_create(10, 60);
  g_widget = ctui_widget_make(0, 0, 60, 10, NULL, NULL, NULL);
  ctui_widget_init(&g_widget, g_comp);

  CTUI_WM_FETCH *fetch = ctui_wm_fetch_new(&NET, 2, NULL);
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  CTUI_TEST_ASSERT(ctui_wm_page_open(&page, "ftp://x/y") == -1 && !page.job,
                   "only http(s) is fetched");
  long long got;
  long long total;
  CTUI_TEST_ASSERT(ctui_wm_page_open(&page, "https://a.test/start") == 0 &&
                       page.job &&
                       ctui_wm_page_loading(&page, &got, &total) == 1,
                   "loading: the page awaited");
  CTUI_TEST_ASSERT(
      settle(&page) && !page.err[0] && !strcmp(page.title, "Start") &&
          !strcmp(vline(&page, 0), "Start page") && !has_line(&page, "menu") &&
          ctui_wm_page_loading(&page, &got, &total) == 0 && !got && !total,
      "a page in reader mode, its title: '%s' '%s' %s", page.title,
      vline(&page, 0), page.err);

  /* the link under the pointer (a browser's status line) */
  int next_at = -1;
  int heading = 0;

  for (int r = 0; r < g_widget.h && next_at < 0; r++) {
    for (int c = 0; c < g_widget.w && next_at < 0; c++) {
      int found = ctui_wm_markup_view_link_at(&page.view, &g_widget, r, c);
      const char *link_url = ctui_wm_markup_view_link_url(&page.view, found);

      heading |= r == 0 && found >= 0;
      next_at = link_url && !strcmp(link_url, "next") ? r * 1000 + c : -1;
    }
  }

  CTUI_TEST_ASSERT(
      next_at >= 0 && !heading &&
          ctui_wm_markup_view_link_at(&page.view, &g_widget, 99, 0) < 0 &&
          !ctui_wm_markup_view_link_url(&page.view, -1),
      "the link at a cell: 'next' at row %d col %d, none on the "
      "heading or outside",
      next_at / 1000, next_at % 1000);

  /* a link through a redirect: the base is where it led, then <base> */
  select_link(&page, "next");
  CTUI_KEYPRESS_EVENT_DATA enter = key(CTUI_KEY_ENTER, 0);
  CTUI_TEST_ASSERT(ctui_wm_page_key(&page, &enter) == CTUI_WM_PAGE_DONE &&
                       settle(&page) &&
                       !strcmp(page.cur.url, "https://b.test/dir/moved") &&
                       !strcmp(page.base, "https://b.test/other/") &&
                       has_line(&page, "Next page") &&
                       !has_line(&page, "foot") && page.nback == 1,
                   "Enter on a link: fetched, redirected; the page is where "
                   "it led, its <base> kept ('%s' '%s')",
                   page.cur.url, page.base);
  char abs[256];
  CTUI_TEST_ASSERT(
      ctui_wm_page_resolve(&page, "rel", abs, sizeof abs) == 0 &&
          !strcmp(abs, "https://b.test/other/rel") &&
          ctui_wm_page_resolve(&page, "#top", abs, sizeof abs) == 0 &&
          !strcmp(abs, "https://b.test/dir/moved#top"),
      "relative links against <base>, a fragment against the page: '%s'", abs);

  /* back: from the bytes kept, no fetch */
  int asked = g_asked;
  CTUI_KEYPRESS_EVENT_DATA backspace = {.type = CTUI_KEY_CHAR, .ch = 0x7F};

  CTUI_TEST_ASSERT(ctui_wm_page_key(&page, &backspace) == CTUI_WM_PAGE_DONE &&
                       !page.job && settle(&page) && g_asked == asked &&
                       !strcmp(page.cur.url, "https://a.test/start") &&
                       page.nfwd == 1 && page.nback == 0 &&
                       !strcmp(ctui_wm_markup_view_link(&page.view), "next"),
                   "Backspace: back without the net, the link selected "
                   "again");
  CTUI_TEST_ASSERT(ctui_wm_page_key(&page, &backspace) == CTUI_WM_PAGE_START,
                   "nothing before: the app's (ctui-feeds' item text)");
  CTUI_KEYPRESS_EVENT_DATA fwd = key(CTUI_KEY_RIGHT, CTUI_MOD_ALT);

  CTUI_TEST_ASSERT(ctui_wm_page_key(&page, &fwd) == CTUI_WM_PAGE_DONE &&
                       settle(&page) && g_asked == asked &&
                       has_line(&page, "Next page"),
                   "Alt+Right: forward again");

  /* what it doesn't show */
  ctui_wm_page_back(&page);
  settle(&page);
  select_link(&page, "mailto:x@y");
  CTUI_TEST_ASSERT(ctui_wm_page_follow(&page) == CTUI_WM_PAGE_OUTSIDE &&
                       !strcmp(page.outside, "mailto:x@y"),
                   "another scheme: the app's");
  select_link(&page, "/pic.png");
  CTUI_TEST_ASSERT(ctui_wm_page_follow(&page) == CTUI_WM_PAGE_DONE &&
                       settle(&page) && strstr(page.err, "not a page") &&
                       !strcmp(page.outside, "https://a.test/pic.png") &&
                       !strcmp(page.cur.url, "https://a.test/start"),
                   "an image: not shown, the page stays, its URL the "
                   "app's: '%s'",
                   page.err);

  /* reader off and on, from the bytes */
  asked = g_asked;
  ctui_wm_page_set_reader(&page, 0);
  settle(&page);
  CTUI_TEST_ASSERT(has_line(&page, "menu") && g_asked == asked,
                   "reader off: all of it, no fetch");
  ctui_wm_page_set_reader(&page, 1);
  settle(&page);
  CTUI_TEST_ASSERT(!has_line(&page, "menu"), "and on again");
  CTUI_KEYPRESS_EVENT_DATA f5_key = key(CTUI_KEY_F5, 0);

  CTUI_TEST_ASSERT(ctui_wm_page_key(&page, &f5_key) == CTUI_WM_PAGE_DONE &&
                       page.job && settle(&page) && g_asked == asked + 1 &&
                       !strcmp(page.cur.url, "https://a.test/start"),
                   "F5: fetched again, in place");

  /* a fragment: scrolled to, in the history, no fetch */
  ctui_wm_page_open(&page, "https://a.test/long");
  settle(&page);
  asked = g_asked;
  int back_before = page.nback;

  CTUI_TEST_ASSERT(ctui_wm_page_open(&page, "https://a.test/long#far") == 0 &&
                       !page.job && settle(&page) && g_asked == asked &&
                       shows(&page, "far") && page.view.top > 0 &&
                       page.nback == back_before + 1,
                   "#far: scrolled to (top %d), no fetch", page.view.top);
  ctui_wm_page_back(&page);
  settle(&page);
  CTUI_TEST_ASSERT(page.view.top == 0 && g_asked == asked,
                   "back: the top again");
  ctui_wm_page_open(&page, "https://a.test/start");
  settle(&page);
  ctui_wm_page_open(&page, "https://a.test/long#far");
  settle(&page);
  CTUI_TEST_ASSERT(shows(&page, "far") && page.view.top > 0,
                   "a page opened at its fragment (top %d)", page.view.top);
  int far = page.view.top;

  ctui_wm_page_back(&page);
  settle(&page);
  ctui_wm_page_forward(&page);
  settle(&page);
  CTUI_TEST_ASSERT(page.view.top == far, "forward: its place again");

  /* a meta refresh: the page it names, in its place */
  back_before = page.nback;
  ctui_wm_page_open(&page, "https://a.test/old");
  settle(&page);
  CTUI_TEST_ASSERT(!strcmp(page.cur.url, "https://a.test/start") &&
                       page.nback == back_before + 1,
                   "a meta refresh followed ('%s'), one history step",
                   page.cur.url);

  ctui_wm_page_open(&page, "https://a.test/readme");
  settle(&page);
  CTUI_TEST_ASSERT(!strcmp(vline(&page, 0), "Read me") &&
                       cmarkup_anchor_line(&page.view.lines, "read-me") == 0,
                   "text/markdown as markdown, its heading an anchor");
  ctui_wm_page_open(&page, "https://a.test/notes.txt");
  settle(&page);
  CTUI_TEST_ASSERT(!strcmp(vline(&page, 0), "line one"), "text/plain as text");
  ctui_wm_page_open(&page, "https://a.test/latin");
  settle(&page);
  CTUI_TEST_ASSERT(!strcmp(vline(&page, 0), "café"),
                   "the Content-Type's charset: '%s'", vline(&page, 0));
  ctui_wm_page_open(&page, "https://a.test/missing");
  settle(&page);
  CTUI_TEST_ASSERT(strstr(page.err, "no such page") &&
                       !strcmp(page.cur.url, "https://a.test/latin"),
                   "a failure: said, the page stays: '%s'", page.err);

  /* reload before anything came: the URL asked for, fetched again */
  CTUI_WM_PAGE other_page;
  ctui_wm_page_init(&other_page, fetch);
  ctui_wm_page_open(&other_page, "https://a.test/readme");
  CTUI_TEST_ASSERT(ctui_wm_page_reload(&other_page) == 0 && other_page.want &&
                       !strcmp(other_page.want, "https://a.test/readme") &&
                       settle(&other_page) &&
                       !strcmp(other_page.cur.url, "https://a.test/readme"),
                   "reload while the first page is coming: the same URL");
  ctui_wm_page_free(&other_page);

  /* a long history: only the nearest pages' bytes are kept */
  for (int i = 0; i < 12; i++) {
    ctui_wm_page_open(&page,
                      i % 2 ? "https://a.test/start" : "https://a.test/readme");
    settle(&page);
  }

  int kept = 0;
  for (int i = 0; i < page.nback; i++) {
    kept += page.back[i].body != NULL;
  }

  CTUI_TEST_ASSERT(kept == 8 && page.nback > 12,
                   "bytes kept for the nearest 8 (%d of %d)", kept, page.nback);
  asked = g_asked;

  while (ctui_wm_page_back(&page)) {
    settle(&page);
  }

  CTUI_TEST_ASSERT(
      g_asked > asked && !strcmp(page.cur.url, "https://a.test/start"),
      "the older ones fetched again on the way back (%d)", g_asked - asked);

  /* linked sheets */
  asked = g_asked;
  ctui_wm_page_open(&page, "https://a.test/styled");
  struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};

  for (int i = 0; i < 200 && page.job; i++) {
    CTUI_WM_FETCHED fetched;
    if (!ctui_wm_fetch_take(fetch, &fetched)) {
      poll(&poll_fd, 1, 20);
    }

    else if (!ctui_wm_page_take(&page, &fetched)) {
      ctui_wm_fetched_free(&fetched);
    }
  }

  CTUI_TEST_ASSERT(!page.job && ctui_wm_page_loading(&page, &got, &total) == 3,
                   "shown, its three sheets still awaited");
  settle(&page);
  CTUI_TEST_ASSERT(!has_line(&page, "hidden by a sheet") &&
                       has_line(&page, "plain text") &&
                       has_line(&page, "shown by the later sheet") &&
                       has_line(&page, "an alternate sheet is not used"),
                   "the linked sheets cascaded in the page's order, the "
                   "alternate and print ones not (%s / %s)",
                   vline(&page, 0), vline(&page, 1));
  CTUI_TEST_ASSERT(g_asked - asked == 4 && page.nsheets == 3 && !page.err[0],
                   "the page and its three sheets fetched, a fragment "
                   "dropped (%d asked, %d kept)",
                   g_asked - asked, page.nsheets);
  asked = g_asked;
  ctui_wm_page_open(&page, "https://a.test/styled2");
  settle(&page);
  CTUI_TEST_ASSERT(g_asked == asked + 1 && !has_line(&page, "hidden again") &&
                       has_line(&page, "second page"),
                   "another page of the site: its sheet kept, styled at once "
                   "(%d asked)",
                   g_asked - asked);
  ctui_wm_page_set_reader(&page, 0);
  settle(&page);
  CTUI_TEST_ASSERT(!has_line(&page, "hidden again") &&
                       has_line(&page, "second page"),
                   "the whole page: the same sheets (%s / %s)", vline(&page, 0),
                   vline(&page, 1));
  asked = g_asked;
  ctui_wm_page_back(&page);
  settle(&page);
  CTUI_TEST_ASSERT(g_asked == asked && !has_line(&page, "hidden by a sheet") &&
                       has_line(&page, "shown by the later sheet"),
                   "back: styled from the sheets kept, no net (%d asked)",
                   g_asked - asked);
  asked = g_asked;
  ctui_wm_page_reload(&page);
  settle(&page);
  CTUI_TEST_ASSERT(
      g_asked - asked == 4 && !has_line(&page, "hidden by a sheet"),
      "reload: the sheets come again too (%d asked)", g_asked - asked);

  /* @import */
  asked = g_asked;
  ctui_wm_page_open(&page, "https://a.test/imports");
  settle(&page);
  CTUI_TEST_ASSERT(!has_line(&page, "hidden by an import") &&
                       has_line(&page, "its importer wins") &&
                       !has_line(&page, "hidden two deep") &&
                       !has_line(&page, "hidden by a style's") &&
                       has_line(&page, "a late import is not one") &&
                       has_line(&page, "imported page"),
                   "imported sheets cascaded before their importer, each "
                   "relative to its sheet (%s / %s)",
                   vline(&page, 0), vline(&page, 1));
  CTUI_TEST_ASSERT(g_asked - asked == 5,
                   "the page and four sheets fetched: not the print one, the "
                   "late one or a sheet importing itself (%d asked)",
                   g_asked - asked);

  ctui_wm_page_free(&page);
  test_visited(fetch);
  test_pictures(fetch);
  test_big_picture(fetch);
  test_svgs(fetch);
  test_animation(fetch);
  test_more(fetch);
  test_go(fetch);
  test_resume(fetch);
  test_aim(fetch);
  test_form(fetch);
  test_login(fetch);
  test_target(fetch);
  test_edits(fetch);
  test_events(fetch);
  test_hover(fetch);
  test_post(fetch);
  test_local(fetch);
  test_files(fetch);
  test_gate(fetch);
  test_iframes(fetch);
  ctui_wm_fetch_free(fetch);
  ctui_compositor_free(g_comp);

  return ctui_test_summary();
}
