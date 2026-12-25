/* ctui-web's site sources (apps/web): OpenSearch descriptions (1.1 and
 * Mozilla's <SearchPlugin>), templates in their spellings, the <link
 * rel="search"> scan, .mozlz4, a Firefox/Zen search.json's added engines,
 * DuckDuckGo's bangs, keys, and the user's sites.json edited in place. */
#define _DEFAULT_SOURCE

#include "web/opensearch.h"
#include "web/siteimport.h"

#include "base/sites.h"
#include "web/feed.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char OS11[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<OpenSearchDescription xmlns=\"http://a9.com/-/spec/opensearch/1.1/\"\n"
    "    xmlns:moz=\"http://www.mozilla.org/2006/browser/search/\">\n"
    "  <ShortName>  Arch &amp; Wiki </ShortName>\n"
    "  <InputEncoding>UTF-8</InputEncoding>\n"
    "  <Url type=\"application/x-suggestions+json\" method=\"get\"\n"
    "       template=\"https://w.example/api?action=opensearch&amp;"
    "search={searchTerms}&amp;n={count?}\"/>\n"
    "  <Url type=\"text/html\" method=\"post\" "
    "template=\"https://w.example/post\"/>\n"
    "  <Url type=\"text/html\" rel=\"results\"\n"
    "       template=\"https://w.example/s?q={searchTerms}&amp;"
    "p={startPage?}&amp;ie={inputEncoding}&amp;c={count}\"/>\n"
    "  <Url type=\"application/rss+xml\" "
    "template=\"https://w.example/rss/{searchTerms}\"/>\n"
    "  <moz:SearchForm>https://w.example/search</moz:SearchForm>\n"
    "</OpenSearchDescription>\n";

static const char MOZ[] =
    "<SearchPlugin xmlns=\"http://www.mozilla.org/2006/browser/search/\">\n"
    "<ShortName>Old</ShortName>\n"
    "<InputEncoding>ISO-8859-1</InputEncoding>\n"
    "<Url type=\"text/html\" method=\"GET\" template=\"https://o.example/"
    "find\">\n"
    "  <Param name=\"q\" value=\"{searchTerms}\"/>\n"
    "  <Param name=\"src\" value=\"a b&amp;c\"/>\n"
    "</Url>\n"
    "</SearchPlugin>\n";

static void test_opensearch(void) {
  CTUI_WM_OPENSEARCH opensearch;
  char err[256];
  CTUI_TEST_ASSERT(ctui_wm_opensearch_is(OS11, sizeof OS11 - 1) &&
                       ctui_wm_opensearch_is(MOZ, sizeof MOZ - 1) &&
                       !ctui_wm_opensearch_is("<html><head>", 12),
                   "a description is told from a page by its root");
  int rc = ctui_wm_opensearch_parse(OS11, sizeof OS11 - 1, &opensearch, err,
                                    sizeof err);

  CTUI_TEST_ASSERT(rc == 0 && strcmp(opensearch.name, "Arch & Wiki") == 0 &&
                       !opensearch.charset[0],
                   "1.1: the name trimmed and decoded, UTF-8 = no charset");
  CTUI_TEST_ASSERT(
      strcmp(opensearch.url, "https://w.example/s?q={q}&p=&ie=UTF-8&c=20") == 0,
      "the GET text/html results (not the POST), its parameters filled "
      "(%s)",
      opensearch.url);
  CTUI_TEST_ASSERT(strcmp(opensearch.suggest,
                          "https://w.example/api?action=opensearch&search={q}"
                          "&n=") == 0 &&
                       strcmp(opensearch.feed, "https://w.example/rss/{q}") ==
                           0 &&
                       strcmp(opensearch.form, "https://w.example/search") == 0,
                   "suggestions, an RSS results feed, moz:SearchForm");
  rc = ctui_wm_opensearch_parse(MOZ, sizeof MOZ - 1, &opensearch, err,
                                sizeof err);
  CTUI_TEST_ASSERT(
      rc == 0 &&
          strcmp(opensearch.url, "https://o.example/"
                                 "find?q={q}&src=a%20b%26c") == 0 &&
          strcmp(opensearch.charset, "ISO-8859-1") == 0,
      "Mozilla's: the <Param>s become the query (%s)", opensearch.url);
  static const char POST_ONLY[] =
      "<OpenSearchDescription><Url type=\"text/html\" method=\"POST\" "
      "template=\"https://x/{searchTerms}\"/></OpenSearchDescription>";

  CTUI_TEST_ASSERT(ctui_wm_opensearch_parse(POST_ONLY, sizeof POST_ONLY - 1,
                                            &opensearch, err,
                                            sizeof err) == -1 &&
                       strstr(err, "GET"),
                   "only a POST: refused (%s)", err);
  CTUI_TEST_ASSERT(
      ctui_wm_opensearch_parse("<rss/>", 6, &opensearch, err, sizeof err) == -1,
      "not a description: refused");

  char text[256];
  CTUI_TEST_ASSERT(
      ctui_wm_opensearch_template("https://x/?q=%s", text, sizeof text) == 0 &&
          strcmp(text, "https://x/?q={q}") == 0 &&
          ctui_wm_opensearch_template("https://x/{{{s}}}", text, sizeof text) ==
              0 &&
          strcmp(text, "https://x/{q}") == 0 &&
          ctui_wm_opensearch_template("https://x/{q}?l={a:language}", text,
                                      sizeof text) == 0 &&
          strcmp(text, "https://x/{q}?l=*") == 0,
      "%%s, {{{s}}}, {q}, a prefixed parameter");
  CTUI_TEST_ASSERT(
      ctui_wm_opensearch_template("https://x/{searchTerms}/{geo:box}", text,
                                  sizeof text) == -1 &&
          ctui_wm_opensearch_template("https://x/plain", text, sizeof text) ==
              -1,
      "a required parameter it can't fill, no query: refused");

  static const char PAGE[] =
      "<html><head><link rel=\"alternate\" type=\"application/rss+xml\" "
      "href=\"/feed\"><link rel=\"search\" title=\"x\" "
      "type=\"application/opensearchdescription+xml\" href=\"/os.xml?a=1&amp;"
      "b=2\"></head><body><link rel=\"search\" "
      "type=\"application/opensearchdescription+xml\" href=\"/late\">";
  static const char *const types[] = {CTUI_WM_OPENSEARCH_TYPE, NULL};
  char *links[4];
  int count =
      ctui_wm_feed_head_links(PAGE, sizeof PAGE - 1, "search", types, links, 4);

  CTUI_TEST_ASSERT(count == 1 && strcmp(links[0], "/os.xml?a=1&b=2") == 0,
                   "<link rel=\"search\">: in the head only, decoded");
  for (int i = 0; i < count; i++) {
    free(links[i]);
  }

  count = ctui_wm_feed_links(PAGE, sizeof PAGE - 1, links, 4);
  CTUI_TEST_ASSERT(count == 1 && strcmp(links[0], "/feed") == 0,
                   "the feed scan is unchanged");

  for (int i = 0; i < count; i++) {
    free(links[i]);
  }
}

/* a .mozlz4 of text as one LZ4 block of literals only */
static size_t mozlz4_literal(const char *text, unsigned char *out) {
  size_t len = strlen(text);
  size_t left_len = 0;

  memcpy(out, "mozLz40\0", 8);
  out[8] = (unsigned char)len;
  out[9] = (unsigned char)(len >> 8);
  out[10] = out[11] = 0;
  left_len = 12;
  out[left_len++] = 0xf0;
  size_t left = len - 15;

  while (left >= 255) {
    out[left_len++] = 255;
    left -= 255;
  }

  out[left_len++] = (unsigned char)left;
  memcpy(out + left_len, text, len);
  return left_len + len;
}

static const char FIREFOX_XML[] =
    "{\"version\":14,\"engines\":["
    "{\"id\":\"google\",\"_name\":\"Google\",\"_isConfigEngine\":true},"
    "{\"_name\":\"Mine Search\",\"_definedAliases\":[\"@mine\",\"@m\"],"
    "\"_urls\":[{\"template\":\"https://mine.example/s\",\"type\":"
    "\"text/html\",\"params\":[{\"name\":\"q\",\"value\":\"{searchTerms}\"},"
    "{\"name\":\"x\",\"value\":\"1\"}]},{\"template\":\"https://mine.example/"
    "ac?q={searchTerms}\",\"type\":\"application/x-suggestions+json\"}]},"
    "{\"_name\":\"Posty\",\"_urls\":[{\"template\":\"https://p.example/\","
    "\"method\":\"POST\"}]},"
    "{\"_name\":\"No Alias\",\"_metaData\":{},\"_urls\":[{\"template\":"
    "\"https://na.example/?q={searchTerms}\"}]}"
    "]}";

static void test_imports(void) {
  unsigned char buf[4096];
  size_t size = mozlz4_literal(FIREFOX_XML, buf);
  char *json = NULL;
  size_t len = 0;
  CTUI_TEST_ASSERT(ctui_wm_mozlz4((char *)buf, size, &json, &len) == 0 &&
                       len == strlen(FIREFOX_XML) &&
                       strcmp(json, FIREFOX_XML) == 0,
                   ".mozlz4: a block of literals");
  CTUI_WM_SITES sites = {0};
  int skipped = 0;
  char err[256];
  int got = ctui_wm_siteimport_firefox(json, &sites, &skipped, err, sizeof err);

  free(json);
  json = NULL;
  const CTUI_WM_SITE *site = ctui_wm_sites_find(&sites, "m", 1);

  CTUI_TEST_ASSERT(
      got == 2 && skipped == 1 && site && strcmp(site->key, "mine") == 0 &&
          strcmp(site->url, "https://mine.example/s?q={q}&x=1") == 0 &&
          site->suggest && site->user,
      "search.json: added engines only, aliases without their "
      "@, params into the query, a POST skipped (got %d, "
      "skipped %d)",
      got, skipped);
  CTUI_TEST_ASSERT(ctui_wm_sites_find(&sites, "no", 2) != NULL,
                   "no alias: the name's first word");
  CTUI_TEST_ASSERT(
      ctui_wm_siteimport_firefox("[]", &sites, &skipped, err, sizeof err) == -1,
      "not search.json: refused");
  ctui_wm_sites_free(&sites);

  /* "abc" then a match 3 back, 9 long (overlapping), then "x" */
  static const unsigned char OVER[] = {'m', 'o', 'z', 'L', 'z',  '4',  '0',
                                       0,   13,  0,   0,   0,    0x35, 'a',
                                       'b', 'c', 3,   0,   0x10, 'x'};
  CTUI_TEST_ASSERT(
      ctui_wm_mozlz4((const char *)OVER, sizeof OVER, &json, &len) == 0 &&
          strcmp(json, "abcabcabcabcx") == 0,
      "an overlapping match copied byte by byte (%s)", json ? json : "");
  free(json);
  static const unsigned char BAD[] = {'m', 'o', 'z', 'L',  'z', '4', '0', 0, 13,
                                      0,   0,   0,   0x35, 'a', 'b', 'c', 9, 0};
  CTUI_TEST_ASSERT(ctui_wm_mozlz4((const char *)BAD, sizeof BAD, &json, &len) ==
                           -1 &&
                       ctui_wm_mozlz4("mozLz40", 7, &json, &len) == -1,
                   "a match before the start, a cut header: refused");

  static const char BANGS[] =
      "[{\"t\":\"gh\",\"s\":\"GitHub\",\"d\":\"github.com\",\"u\":"
      "\"https://github.com/search?q={{{s}}}\"},"
      "{\"t\":\"aw\",\"s\":\"ArchWiki\",\"d\":\"wiki.archlinux.org\",\"u\":"
      "\"https://wiki.archlinux.org/index.php?search={{{s}}}\"},"
      "{\"t\":\"rel\",\"s\":\"Relative\",\"d\":\"x\",\"u\":\"/x?q={{{s}}}\"}]";
  const char *keys[] = {"aw", "rel", "none", NULL};

  sites = (CTUI_WM_SITES){0};
  got = ctui_wm_siteimport_bangs(BANGS, keys, &sites, err, sizeof err);
  const CTUI_WM_SITE *arch_site = ctui_wm_sites_find(&sites, "aw", 2);

  CTUI_TEST_ASSERT(got == 1 && sites.n == 1 && arch_site &&
                       strcmp(arch_site->url, "https://wiki.archlinux.org/"
                                              "index.php?search={q}") == 0 &&
                       strcmp(arch_site->home, "https://wiki.archlinux.org/") ==
                           0,
                   "bangs: the ones named, http(s) ones only");
  ctui_wm_sites_free(&sites);

  char key_text[64];
  ctui_wm_siteimport_key("ArchWiki (en)", "https://wiki.archlinux.org",
                         key_text, sizeof key_text);
  CTUI_TEST_ASSERT(strcmp(key_text, "archwiki") == 0, "a key from the name");
  ctui_wm_siteimport_key("", "https://www.GitHub.com:443/x", key_text,
                         sizeof key_text);
  CTUI_TEST_ASSERT(strcmp(key_text, "github") == 0,
                   "... else from the host (%s)", key_text);
}

static void test_file(void) {
  CTUI_WM_SITE site = {.key = "ex", .name = "Ex \"1\"", .url = "https://x/{q}"};
  char err[256];
  char *text = ctui_wm_siteimport_set(NULL, &site, err, sizeof err);
  CTUI_WM_SITES sites = {0};
  int rc = text ? ctui_wm_sites_merge(&sites, text, 1, err, sizeof err) : -1;
  const CTUI_WM_SITE *got = ctui_wm_sites_find(&sites, "ex", 2);

  CTUI_TEST_ASSERT(rc == 0 && got && strcmp(got->name, "Ex \"1\"") == 0 &&
                       strstr(text, "// Your site searches"),
                   "a new file: its comment, the site in it");
  ctui_wm_sites_free(&sites);

  static const char MINE[] = "{\n  // mine\n  \"sites\": {\n    \"a\": "
                             "{ \"url\": \"https://a/{q}\" } // keep\n  }\n}\n";
  char *text2 = ctui_wm_siteimport_set(MINE, &site, err, sizeof err);
  CTUI_TEST_ASSERT(text2 && strstr(text2, "// mine") &&
                       strstr(text2, "// keep") && strstr(text2, "\"ex\""),
                   "an existing file: its comments kept, the site added");
  char *text3 = ctui_wm_siteimport_remove(text2, "a", 0, err, sizeof err);
  char *text4 = ctui_wm_siteimport_remove(text3, "gh", 1, err, sizeof err);

  sites = (CTUI_WM_SITES){0};
  ctui_wm_sites_merge(&sites,
                      "{\"sites\":{\"gh\":{\"url\":\"https://g/{q}\"}}}", 0,
                      err, sizeof err);
  rc = text4 ? ctui_wm_sites_merge(&sites, text4, 1, err, sizeof err) : -1;
  CTUI_TEST_ASSERT(rc == 0 && !ctui_wm_sites_find(&sites, "a", 1) &&
                       !ctui_wm_sites_find(&sites, "gh", 2) &&
                       ctui_wm_sites_find(&sites, "ex", 2),
                   "remove: the user's own taken out, a shipped one nulled");
  ctui_wm_sites_free(&sites);
  free(text);
  free(text2);
  free(text3);
  free(text4);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_opensearch();
  test_imports();
  test_file();

  return ctui_test_summary();
}
