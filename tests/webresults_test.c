/* ctui-web's own pages (apps/web/results.c): a URL matched back to a
 * site's template (percent escapes, '+', a charset, what can't be the
 * value), a result's fields (dot paths, templates, lists, a missing value
 * emptying its template, URL escapes in links), which URL fetches what,
 * the pages made from a JSON API, a wiki's search and article, an
 * OpenSearch feed and their errors -- and all of it through the page
 * view on a fake net: a search's results shown under the site's own URL,
 * a wiki result followed in the app, back without the net. */
#define _GNU_SOURCE

#include "base/sites.h"
#include "markup/view.h"
#include "web/fetch.h"
#include "web/page.h"
#include "web/results.h"
#include "json/json.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char SITES[] =
    "{\"sites\": {\n"
    " \"gh\": {\"name\": \"GitHub\", \"url\": "
    "\"https://github.com/search?q={q}&type=repositories\",\n"
    "   \"results\": {\"url\": \"https://api.github.com/search?q={q}\", "
    "\"list\": \"items\", \"title\": \"full_name\", \"link\": [\"html_url\", "
    "\"https://github.com/{full_name}\"], \"text\": \"description\", "
    "\"extra\": [\"language\", \"★ {stars}\", \"{missing}\"]}},\n"
    " \"w\": {\"name\": \"Wikipedia\", \"url\": "
    "\"https://en.wikipedia.org/w/index.php?search={q}\",\n"
    "   \"wiki\": {\"api\": \"https://en.wikipedia.org/w/api.php\", "
    "\"page\": \"https://en.wikipedia.org/wiki/{t}\"}},\n"
    " \"f\": {\"name\": \"Feedy\", \"url\": \"https://f.test/s/{q}\", "
    "\"feed\": \"https://f.test/rss?q={q}\"},\n"
    " \"p\": {\"name\": \"Plain\", \"url\": \"https://p.test/?q={q}\", "
    "\"results\": {\"url\": \"https://html.p.test/?q={q}\"}},\n"
    " \"ru\": {\"name\": \"Ru\", \"url\": \"https://x.ru/s/{q}/p\", "
    "\"charset\": \"windows-1251\", \"feed\": \"https://x.ru/f/{q}\"},\n"
    " \"n\": {\"name\": \"None\", \"url\": \"https://n.test/?q={q}\"}\n"
    "}}";

static const char GITHUB_JSON[] =
    "{\"total_count\": 2, \"items\": ["
    "{\"full_name\": \"a/ctui\", \"html_url\": \"https://github.com/a/ctui\", "
    "\"description\": \"TUI <lib> & more\", \"language\": \"C\", \"stars\": "
    "12},"
    "{\"full_name\": \"b/x y\", \"description\": null, \"stars\": 1.5},"
    "{\"full_name\": \"c/evil\", \"html_url\": \"javascript:alert(1)\"}]}";

static const char WSEARCH[] =
    "{\"query\": {\"searchinfo\": {\"totalhits\": 4859, \"suggestion\": "
    "\"river wm\"}, \"search\": ["
    "{\"title\": \"River (window manager)\", \"wordcount\": 900, "
    "\"snippet\": \"a <span class=\\\"searchmatch\\\">river</span> &amp; "
    "</p><b>stuff\"},"
    "{\"title\": \"AC/DC? Yes\", \"snippet\": \"\"}]}}";

static const char WPAGE[] =
    "{\"parse\": {\"title\": \"River (window manager)\", \"text\": "
    "\"<div class=\\\"mw-parser-output\\\"><p>River is a <a "
    "href=\\\"/wiki/Wayland\\\">Wayland</a> compositor.</p><h2 "
    "id=\\\"History\\\">History</h2><p>Made.</p></div>\"}}";

static const char WBOX[] =
    "{\"parse\": {\"title\": \"B\", \"text\": \"<div><p "
    "class=\\\"mw-empty-elt\\\"></p><table class=\\\"infobox vevent\\\">"
    "<tr><td><table><tr><td>in</td></tr></table>BOX</td></tr></table>"
    "<p>Lead.</p><p>Next.</p></div>\"}}";

static const char WMISSING[] =
    "{\"error\": {\"code\": \"missingtitle\", \"info\": \"The page you "
    "specified doesn't exist.\"}}";

static const char RSS[] =
    "<?xml version=\"1.0\"?><rss version=\"2.0\"><channel><title>R</title>"
    "<item><title>One</title><link>https://f.test/1</link>"
    "<description>&lt;em&gt;first&lt;/em&gt; item</description></item>"
    "<item><title>Two</title><link>ftp://f.test/2</link></item>"
    "</channel></rss>";

static CTUI_WM_SITES g_sites;

/* --- the unit tests --- */

static void test_match(void) {
  char query[256];
  CTUI_TEST_ASSERT(
      ctui_wm_results_match("https://g.test/search?q={q}&type=r", "{q}", NULL,
                            "https://g.test/search?q=a%20b+c%26&type=r", query,
                            sizeof query) == 1 &&
          !strcmp(query, "a b c&"),
      "a query decoded: %%20, '+', an escaped '&': '%s'", query);
  CTUI_TEST_ASSERT(
      !ctui_wm_results_match("https://g.test/search?q={q}&type=r", "{q}", NULL,
                             "https://g.test/search?q=a&x=1&type=r", query,
                             sizeof query) &&
          !ctui_wm_results_match("https://g.test/search?q={q}&type=r", "{q}",
                                 NULL, "https://g.test/search?q=a&type=s",
                                 query, sizeof query) &&
          !ctui_wm_results_match("https://g.test/search?q={q}&type=r", "{q}",
                                 NULL, "https://g.test/search?q=&type=r", query,
                                 sizeof query),
      "another parameter, another tail, an empty value: no match");
  CTUI_TEST_ASSERT(
      ctui_wm_results_match("https://w.test/wiki/{t}", "{t}", NULL,
                            "https://w.test/wiki/AC/DC_(band)", query,
                            sizeof query) == 1 &&
          !strcmp(query, "AC/DC_(band)") &&
          !ctui_wm_results_match("https://w.test/wiki/{t}", "{t}", NULL,
                                 "https://w.test/wiki/X?action=edit", query,
                                 sizeof query) &&
          ctui_wm_results_match("https://w.test/wiki/{t}", "{t}", NULL,
                                "https://w.test/wiki/a+b", query,
                                sizeof query) &&
          !strcmp(query, "a+b"),
      "a path: '/' kept, '?' no match, '+' stays a '+': '%s'", query);
  CTUI_TEST_ASSERT(ctui_wm_results_match(
                       "https://x.ru/s/{q}/p", "{q}", "windows-1251",
                       "https://x.ru/s/%EF%F0%E8/p", query, sizeof query) &&
                       !strcmp(query, "при"),
                   "the site's charset to UTF-8: '%s'", query);
  CTUI_TEST_ASSERT(
      !ctui_wm_results_match("https://x.test/?q={q}", "{q}", NULL,
                             "https://x.test/?q=a%00b", query, sizeof query) &&
          !ctui_wm_results_match("https://x.test/?q={q}", "{q}", NULL,
                                 "https://x.test/?q=abcdef", query, 4),
      "a NUL, or too long for out: no match");
}

static const char *field(const CTUI_JSON *item, const char *field_name,
                         int escape) {
  static char out[512];
  CTUI_BUF buf = {0};

  ctui_wm_results_field(item, field_name, escape, &buf);
  snprintf(out, sizeof out, "%s", buf.s ? buf.s : "");
  free(buf.s);

  return out;
}

static void test_fields(void) {
  char err[128];
  CTUI_JSON *item = ctui_json_parse(
      "{\"a\": {\"b\": [\"x\", 2, {\"c\": 1}, true]}, \"n\": 3, \"f\": 0.25, "
      "\"s\": \"two words\", \"z\": null, \"e\": \"\"}",
      err, sizeof err);

  CTUI_TEST_ASSERT(!strcmp(field(item, "a.b.0", 0), "x") &&
                       !strcmp(field(item, "a.b.2.c", 0), "1") &&
                       !strcmp(field(item, "a.b", 0), "x, 2, yes") &&
                       !strcmp(field(item, "n", 0), "3") &&
                       !strcmp(field(item, "f", 0), "0.25"),
                   "dot paths, list items, a list joined (its object left "
                   "out), numbers: '%s'",
                   field(item, "a.b", 0));
  CTUI_TEST_ASSERT(!strcmp(field(item, "a.b.9", 0), "") &&
                       !strcmp(field(item, "nope.x", 0), "") &&
                       !strcmp(field(item, "z", 0), ""),
                   "missing, past the end, null: nothing");
  CTUI_TEST_ASSERT(
      !strcmp(field(item, "★ {n} of {s}", 0), "★ 3 of two words") &&
          !strcmp(field(item, "★ {z}", 0), "") &&
          !strcmp(field(item, "x {e} y", 0), "") &&
          !strcmp(field(item, "{n", 0), "{n"),
      "a template; one missing or empty value empties it; an "
      "unclosed brace is text");
  CTUI_TEST_ASSERT(!strcmp(field(item, "https://h.test/{s}/<{n}>", 1),
                           "https://h.test/two%20words/<3>"),
                   "in a link, the values escaped (not the template): '%s'",
                   field(item, "https://h.test/{s}/<{n}>", 1));
  ctui_json_free(item);
}

static void test_resolve(void) {
  char out[1024];
  CTUI_TEST_ASSERT(
      ctui_wm_results_resolve(&g_sites,
                              "https://github.com/search?q=c%2B%2B%20tui&"
                              "type=repositories",
                              out, sizeof out) == 1 &&
          !strcmp(out, "https://api.github.com/search?q=c%2B%2B%20tui"),
      "a site's results URL: its API, the query as it was: '%s'", out);
  CTUI_TEST_ASSERT(
      ctui_wm_results_resolve(&g_sites,
                              "https://en.wikipedia.org/w/index.php?search=a+b",
                              out, sizeof out) == 1 &&
          strstr(out, "https://en.wikipedia.org/w/api.php?action=query&"
                      "list=search&srsearch=a%20b&") &&
          ctui_wm_results_resolve(&g_sites,
                                  "https://en.wikipedia.org/wiki/River_(x)",
                                  out, sizeof out) == 1 &&
          strstr(out, "?action=parse&page=River_%28x%29&"),
      "a wiki's search and article: api.php: '%s'", out);
  CTUI_TEST_ASSERT(ctui_wm_results_resolve(&g_sites, "https://f.test/s/x", out,
                                           sizeof out) == 1 &&
                       !strcmp(out, "https://f.test/rss?q=x") &&
                       ctui_wm_results_resolve(&g_sites, "https://p.test/?q=x",
                                               out, sizeof out) == 1 &&
                       !strcmp(out, "https://html.p.test/?q=x"),
                   "a feed's results, a plainer page");
  CTUI_TEST_ASSERT(ctui_wm_results_resolve(&g_sites,
                                           "https://x.ru/s/%EF%F0%E8/p", out,
                                           sizeof out) == 1 &&
                       !strcmp(out, "https://x.ru/f/%EF%F0%E8"),
                   "in the site's charset both ways: '%s'", out);
  CTUI_TEST_ASSERT(
      !ctui_wm_results_resolve(&g_sites, "https://n.test/?q=x", out,
                               sizeof out) &&
          !ctui_wm_results_resolve(&g_sites, "https://github.com/a/ctui", out,
                                   sizeof out) &&
          !ctui_wm_results_resolve(&g_sites, "https://en.wikipedia.org/", out,
                                   sizeof out),
      "a site without results, another page of a site's: fetched as they "
      "are");
}

/* url's page made from body into a malloc'd string, NULL on -1/1 (err) */
static char *made(const char *url, const char *body, const char *type, int *rc,
                  char *err, size_t cap) {
  CTUI_BUF buf = {0};
  *rc = ctui_wm_results_convert(&g_sites, url, body, strlen(body), type, &buf,
                                err, cap);

  if (*rc != 0) {
    free(buf.s);
    return NULL;
  }

  return buf.s;
}

static void test_convert(void) {
  char err[256];
  int rc;
  char *h = made("https://github.com/search?q=ctui&type=repositories",
                 GITHUB_JSON, "application/json", &rc, err, sizeof err);

  CTUI_TEST_ASSERT(
      h && strstr(h, "<title>GitHub: ctui</title>") &&
          strstr(h, "<a href=\"https://github.com/a/ctui\">a/ctui</a>") &&
          strstr(h, "TUI &lt;lib&gt; &amp; more") &&
          strstr(h, "C · ★ 12</small>") &&
          strstr(h, "<a href=\"https://github.com/b/x%20y\">b/x y</a>") &&
          strstr(h, "★ 1.5") && !strstr(h, "javascript:") &&
          strstr(h, "<b>c/evil</b>") && strstr(h, "3 results"),
      "a JSON API's results: escaped text, extras (a missing one left out), "
      "the second link when the first is missing, a non-http one dropped");
  free(h);
  h = made("https://github.com/search?q=ctui&type=repositories",
           "{\"message\": \"API rate limit exceeded\"}", "application/json",
           &rc, err, sizeof err);
  CTUI_TEST_ASSERT(!h && rc == -1 && strstr(err, "rate limit"),
                   "no list: the API's message: '%s'", err);
  h = made("https://github.com/search?q=ctui&type=repositories", "<html>",
           "text/html", &rc, err, sizeof err);
  CTUI_TEST_ASSERT(!h && rc == -1 && strstr(err, "isn't JSON"),
                   "not JSON: said: '%s'", err);

  h = made("https://en.wikipedia.org/w/index.php?search=river", WSEARCH,
           "application/json", &rc, err, sizeof err);
  CTUI_TEST_ASSERT(
      h &&
          strstr(h, "Did you mean <a href=\"https://en.wikipedia.org/w/"
                    "index.php?search=river%20wm\">river wm</a>") &&
          strstr(h, "the first 2 of 4859 results") &&
          strstr(h, "href=\"https://en.wikipedia.org/wiki/"
                    "River_(window_manager)\"") &&
          strstr(h, "a <b>river</b> &amp; <b>stuff</b>") &&
          !strstr(h, "</p><b>") && strstr(h, "900 words") &&
          strstr(h, "wiki/AC/DC%3F_Yes\""),
      "a wiki's search: a suggestion, the hits, article links (a '?' in a "
      "title escaped), snippets' highlights bold and their other tags "
      "dropped");
  free(h);
  h = made("https://en.wikipedia.org/wiki/River_(window_manager)", WPAGE,
           "application/json", &rc, err, sizeof err);
  CTUI_TEST_ASSERT(h && strstr(h, "<h1>River (window manager)</h1>") &&
                       strstr(h, "<a href=\"/wiki/Wayland\">") &&
                       strstr(h, "<article>"),
                   "a wiki's article: its HTML under its title");
  free(h);
  h = made("https://en.wikipedia.org/wiki/B", WBOX, "application/json", &rc,
           err, sizeof err);
  const char *lead = h ? strstr(h, "<p>Lead.</p>") : NULL;
  const char *box = h ? strstr(h, "<table class=\"infobox") : NULL;
  const char *next = h ? strstr(h, "<p>Next.</p>") : NULL;

  CTUI_TEST_ASSERT(lead && box && next && lead < box && box < next &&
                       strstr(box, "BOX</td></tr></table><p>Next"),
                   "an infobox before the lead: moved after its first "
                   "paragraph, whole (a nested table in it): %s",
                   h ? h : err);
  free(h);
  h = made("https://en.wikipedia.org/wiki/Nope", WMISSING, "application/json",
           &rc, err, sizeof err);
  CTUI_TEST_ASSERT(!h && rc == -1 && strstr(err, "doesn't exist"),
                   "a missing article: the wiki's words: '%s'", err);

  h = made("https://f.test/s/x", RSS, "application/rss+xml", &rc, err,
           sizeof err);
  CTUI_TEST_ASSERT(h && strstr(h, "<a href=\"https://f.test/1\">One</a>") &&
                       strstr(h, "<b>first</b> item") &&
                       strstr(h, "<b>Two</b>") && !strstr(h, "ftp:"),
                   "an OpenSearch feed's results");
  free(h);
  h = made("https://p.test/?q=x", "<p>as is</p>", "text/html", &rc, err,
           sizeof err);
  CTUI_TEST_ASSERT(!h && rc == 1, "a plainer page: shown as it came");
}

/* --- through the page view --- */

static int g_asked;
static char g_last[512];

static const struct {
  const char *url, *type, *body;
} NETPAGES[] = {
    {"https://api.github.com/search?q=ctui", "application/json", GITHUB_JSON},
    {"https://en.wikipedia.org/w/api.php?action=query&list=search&srsearch="
     "river&srlimit=30&srprop=snippet%7Cwordcount&format=json&formatversion=2",
     "application/json", WSEARCH},
    {"https://en.wikipedia.org/w/api.php?action=parse&page=River_%28window_"
     "manager%29&prop=text&format=json&formatversion=2&redirects=1&"
     "disableeditsection=1&disabletoc=1",
     "application/json", WPAGE},
};

static int net_http(const CSERVE_HTTP_REQ *req, CSERVE_HTTP_REPLY *reply,
                    char *err, size_t err_cap) {
  memset(reply, 0, sizeof *reply);
  __atomic_add_fetch(&g_asked, 1, __ATOMIC_SEQ_CST);
  snprintf(g_last, sizeof g_last, "%s", req->url);

  for (size_t i = 0; i < sizeof NETPAGES / sizeof *NETPAGES; i++) {
    if (strcmp(req->url, NETPAGES[i].url) != 0) {
      continue;
    }

    char hdr[128];
    int written =
        snprintf(hdr, sizeof hdr, "Content-Type: %s\r\n", NETPAGES[i].type);
    size_t text_len = strlen(NETPAGES[i].body);
    char *buf = malloc(text_len + (size_t)written + 2);

    memcpy(buf, NETPAGES[i].body, text_len + 1);
    memcpy(buf + text_len + 1, hdr, (size_t)written + 1);
    reply->status = 200;
    reply->body = buf;
    reply->len = text_len;
    reply->headers = buf + text_len + 1;
    reply->headers_len = (size_t)written;

    return 0;
  }

  snprintf(err, err_cap, "no such page: %s", req->url);
  return -1;
}

static int net_header(const CSERVE_HTTP_REPLY *reply, const char *name,
                      char *val, size_t cap) {
  size_t len = strlen(name);
  if (reply->headers && !strncasecmp(reply->headers, name, len) &&
      reply->headers[len] == ':') {
    snprintf(val, cap, "%.*s", (int)strcspn(reply->headers + len + 2, "\r"),
             reply->headers + len + 2);
    return 1;
  }

  return 0;
}

static const CTUI_WM_NET_OPS NET = {.http = net_http, .header = net_header};
static CTUI_COMPOSITOR *g_comp;
static CTUI_WIDGET g_widget;

static int settle(CTUI_WM_PAGE *page) {
  struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(page->fx), .events = POLLIN};
  for (int i = 0; i < 200 && page->job; i++) {
    CTUI_WM_FETCHED fetched;
    if (ctui_wm_fetch_take(page->fx, &fetched)) {
      if (!ctui_wm_page_take(page, &fetched)) {
        ctui_wm_fetched_free(&fetched);
      }

      continue;
    }

    poll(&poll_fd, 1, 20);
  }

  ctui_compositor_clear(g_comp);
  ctui_wm_markup_view_draw(&page->view, &g_widget, g_comp);
  return !page->job;
}

static int select_link(CTUI_WM_PAGE *page, const char *target) {
  for (int i = 0; i < page->view.lines.nlinks; i++) {
    if (!strcmp(page->view.lines.links[i], target)) {
      page->view.sel = i;
      return 1;
    }
  }

  return 0;
}

static void test_page(void) {
  g_comp = ctui_compositor_create(20, 80);
  g_widget = ctui_widget_make(0, 0, 80, 20, NULL, NULL, NULL);
  ctui_widget_init(&g_widget, g_comp);
  CTUI_WM_FETCH *fetch = ctui_wm_fetch_new(&NET, 2, NULL);
  static const CTUI_WM_PAGE_SOURCE src = {.resolve = ctui_wm_results_resolve,
                                          .convert = ctui_wm_results_convert,
                                          .ctx = &g_sites};
  CTUI_WM_PAGE page;
  ctui_wm_page_init(&page, fetch);
  page.src = &src;

  const char *gh = "https://github.com/search?q=ctui&type=repositories";
  CTUI_TEST_ASSERT(
      ctui_wm_page_open(&page, gh) == 0 && settle(&page) && !page.err[0] &&
          !strcmp(g_last, "https://api.github.com/search?q=ctui") &&
          !strcmp(page.cur.url, gh) && !strcmp(page.title, "GitHub: ctui") &&
          select_link(&page, "https://github.com/a/ctui"),
      "a search: the API fetched, its results shown under the site's own "
      "URL ('%s', '%s', %s)",
      page.cur.url ? page.cur.url : "-", page.title, page.err);
  char link[512];

  page.view.sel = -1;
  CTUI_TEST_ASSERT(ctui_wm_page_link(&page, link, sizeof link) == 0 &&
                       !strcmp(link, gh),
                   "`o` with nothing selected: the site's results page");

  ctui_wm_page_open(&page, "https://en.wikipedia.org/w/index.php?search=river");
  settle(&page);
  CTUI_TEST_ASSERT(!page.err[0] &&
                       select_link(&page, "https://en.wikipedia.org/wiki/"
                                          "River_(window_manager)"),
                   "a wiki's search shown: %s", page.err);
  int asked = g_asked;
  CTUI_TEST_ASSERT(
      ctui_wm_page_follow(&page) == CTUI_WM_PAGE_DONE && settle(&page) &&
          !page.err[0] && g_asked == asked + 1 &&
          strstr(g_last, "action=parse") &&
          !strcmp(page.title, "River (window manager)") &&
          select_link(&page, "/wiki/Wayland"),
      "a result followed: the article through api.php, in the app (%s)",
      page.err);
  char abs[512];

  CTUI_TEST_ASSERT(
      ctui_wm_page_resolve(&page, "/wiki/Wayland", abs, sizeof abs) == 0 &&
          !strcmp(abs, "https://en.wikipedia.org/wiki/Wayland"),
      "its links against the article's own URL: another "
      "article of ours: '%s'",
      abs);
  asked = g_asked;
  CTUI_TEST_ASSERT(ctui_wm_page_back(&page) && settle(&page) &&
                       g_asked == asked &&
                       strstr(page.title, "Wikipedia: river"),
                   "back to the results: kept, no net ('%s')", page.title);

  ctui_wm_page_open(&page, "https://en.wikipedia.org/wiki/Nope");
  settle(&page);
  CTUI_TEST_ASSERT(page.err[0] && strstr(page.title, "Wikipedia: river"),
                   "a failed fetch: said, the results stay: '%s'", page.err);
  ctui_wm_page_free(&page);
  ctui_wm_fetch_free(fetch);
  ctui_compositor_free(g_comp);
}

int main(void) {
  ctui_log_init(E_ALL);
  char err[256];
  int rc = ctui_wm_sites_merge(&g_sites, SITES, 0, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && !err[0] && g_sites.n == 6,
                   "the test's sites: %d (%s)", g_sites.n, err);
  const CTUI_WM_SITE *gh = ctui_wm_sites_find(&g_sites, "gh", 2);

  CTUI_TEST_ASSERT(gh && gh->results && gh->results->nlink == 2 &&
                       gh->results->nextra == 3 &&
                       !strcmp(gh->results->list, "items") &&
                       ctui_wm_sites_find(&g_sites, "w", 1)->wiki_page,
                   "\"results\" and \"wiki\" read");
  test_match();
  test_fields();
  test_resolve();
  test_convert();
  test_page();
  ctui_wm_sites_free(&g_sites);

  return ctui_test_summary();
}
