/* The site-search registry (base/sites.h): the file's shape, the user's
 * file over the shipped one, lookups by key and alias, filling a
 * template (percent-encoding, a charset of the site's), an empty query,
 * and the shipped data/sites.json itself. */
/* setenv is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "base/charset.h"
#include "base/sites.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char SHIPPED[] =
    "// comments are fine\n"
    "{\"default\": \"ddg\", \"sites\": {\n"
    "  \"ddg\": {\"name\": \"DuckDuckGo\", \"url\": "
    "\"https://duckduckgo.com/?q={q}\", \"home\": \"https://duckduckgo.com/\"},\n"
    "  \"GH\": {\"name\": \"GitHub\", \"url\": "
    "\"https://github.com/search?q={q}\", \"aliases\": [\"github\", \"a b\"]},\n"
    "  \"yt\": {\"name\": \"YouTube\", \"url\": "
    "\"https://www.youtube.com/results?search_query={q}\"},\n"
    "  \"ru\": {\"name\": \"Russian\", \"url\": \"https://x.ru/s/{q}/p\", "
    "\"charset\": \"windows-1251\"},\n"
    "  \"bad\": {\"name\": \"no url\"},\n"
    "}}\n";

static const char USER[] = "{\"default\": \"gh\", \"sites\": {\n"
                           "  \"yt\": null,\n"
                           "  \"gh\": {\"name\": \"Mine\", \"url\": "
                           "\"https://gh.example/?s={q}&again={q}\"},\n"
                           "  \"g\": {\"url\": \"https://g.example/{q}\", "
                           "\"aliases\": [\"ddg\"]}\n"
                           "}}";

static void test_merge(void) {
  CTUI_WM_SITES s = {0};
  char err[256];
  int rc = ctui_wm_sites_merge(&s, SHIPPED, 0, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && s.n == 4 && strstr(err, "bad"),
                   "shipped: 4 sites, the one without a url skipped with a "
                   "note (rc %d, n %d, \"%s\")",
                   rc, s.n, err);
  const CTUI_WM_SITE *gh = ctui_wm_sites_find(&s, "Github", 6);
  CTUI_TEST_ASSERT(gh && strcmp(gh->key, "gh") == 0 && gh->naliases == 1 &&
                       !gh->user,
                   "keys lower case, found by alias in any case, a blank "
                   "alias dropped");
  CTUI_TEST_ASSERT(ctui_wm_sites_find(&s, "gh ctui", 2) == gh,
                   "a key found by its length inside a line");
  CTUI_TEST_ASSERT(ctui_wm_sites_default(&s) &&
                       strcmp(ctui_wm_sites_default(&s)->name, "DuckDuckGo") ==
                           0,
                   "the default site");

  rc = ctui_wm_sites_merge(&s, "{\"sites\": [1]}", 1, err, sizeof err);
  CTUI_TEST_ASSERT(rc == -1 && s.n == 4, "\"sites\" not an object: refused");
  rc = ctui_wm_sites_merge(&s, "{\"sites\": ", 1, err, sizeof err);
  CTUI_TEST_ASSERT(rc == -1 && err[0], "broken JSON: refused with why");

  rc = ctui_wm_sites_merge(&s, USER, 1, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && s.n == 4 && !err[0],
                   "user's merged: yt gone, gh replaced, g added (n %d)", s.n);
  CTUI_TEST_ASSERT(!ctui_wm_sites_find(&s, "yt", 2), "null removes a site");
  gh = ctui_wm_sites_find(&s, "gh", 2);
  CTUI_TEST_ASSERT(gh && gh->user && strcmp(gh->name, "Mine") == 0 &&
                       !ctui_wm_sites_find(&s, "github", 6),
                   "the user's entry replaces the shipped one whole");
  const CTUI_WM_SITE *d = ctui_wm_sites_find(&s, "ddg", 3);
  CTUI_TEST_ASSERT(d && strcmp(d->key, "g") == 0 && strcmp(d->name, "g") == 0,
                   "a user's alias wins over a shipped key; no name = key");
  CTUI_TEST_ASSERT(ctui_wm_sites_default(&s) == gh, "the user's default wins");

  char url[256];
  ctui_wm_sites_url(gh, "a b&c/ü", url, sizeof url);
  CTUI_TEST_ASSERT(
      strcmp(url, "https://gh.example/?s=a%20b%26c%2F%C3%BC&again=a%20b%26c%"
                  "2F%C3%BC") == 0,
      "every {q}, percent-encoded as UTF-8 (%s)", url);
  const CTUI_WM_SITE *ru = ctui_wm_sites_find(&s, "ru", 2);
  ctui_wm_sites_url(ru,
                    "  \xd0\xbc\xd0\xb8\xd1\x80 \xe2\x82\xac \xf0\x9f\x98\x80 ",
                    url, sizeof url);
  CTUI_TEST_ASSERT(strcmp(url, "https://x.ru/s/%EC%E8%F0%20%88%20%3F/p") == 0,
                   "a charset of the site's, a character it lacks as ?, "
                   "blanks around trimmed (%s)",
                   url);
  ctui_wm_sites_url(ru, " ", url, sizeof url);
  CTUI_TEST_ASSERT(strcmp(url, "https://x.ru/") == 0,
                   "an empty query without a home: the site's root (%s)", url);
  d = ctui_wm_sites_find(&s, "ddg", 3);
  ctui_wm_sites_url(d, "", url, sizeof url);
  CTUI_TEST_ASSERT(strcmp(url, "https://g.example/") == 0, "(%s)", url);
  char small[20];
  CTUI_TEST_ASSERT(ctui_wm_sites_fill("https://x/?q={q}", NULL,
                                      "long long long", small,
                                      sizeof small) == -1 &&
                       small[0] == '\0',
                   "a URL that doesn't fit: -1, nothing half written");
  ctui_wm_sites_free(&s);
}

static void test_charset(void) {
  CTUI_WM_BUF b = {0};
  int rc = ctui_wm_charset_from_utf8("latin1", "caf\xc3\xa9", 5, &b);
  CTUI_TEST_ASSERT(rc == 0 && b.len == 4 && (unsigned char)b.s[3] == 0xe9,
                   "UTF-8 -> latin-1 (as windows-1252)");
  free(b.s);
  b = (CTUI_WM_BUF){0};
  rc = ctui_wm_charset_from_utf8("no-such-charset", "x", 1, &b);
  CTUI_TEST_ASSERT(rc == -1 && b.len == 1, "unknown: -1, copied");
  free(b.s);
  b = (CTUI_WM_BUF){0};
  rc = ctui_wm_charset_from_utf8("", "\xc3", 1, &b);
  CTUI_TEST_ASSERT(rc == 0 && b.len == 1, "UTF-8: copied as it is");
  free(b.s);
  b = (CTUI_WM_BUF){0};
  rc = ctui_wm_charset_from_utf8("windows-1252", "a\xc3", 2, &b);
  CTUI_TEST_ASSERT(rc == 0 && b.len == 2 && strcmp(b.s, "a?") == 0,
                   "a cut sequence at the end: ? (%s)", b.s ? b.s : "");
  free(b.s);
}

/* data/sites.json: parses, every entry kept, the default there, every
 * url a https one with a {q} */
static void test_shipped(void) {
  setenv("CTUI_WM_SITES_SHIPPED", "data/sites.json", 1);
  setenv("XDG_CONFIG_HOME", "/nonexistent", 1);
  char path[4096];
  CTUI_TEST_ASSERT(ctui_wm_sites_shipped_path(path, sizeof path),
                   "the shipped list is found");
  FILE *f = fopen(path, "rb");
  char *text = calloc(1, 1 << 20);
  size_t n = f ? fread(text, 1, (1 << 20) - 1, f) : 0;
  if (f) {
    fclose(f);
  }
  CTUI_WM_SITES s = {0};
  char err[256];
  int rc = n ? ctui_wm_sites_merge(&s, text, 0, err, sizeof err) : -1;
  CTUI_TEST_ASSERT(rc == 0 && !err[0] && s.n > 20,
                   "data/sites.json reads whole (rc %d, n %d, \"%s\")", rc, s.n,
                   err);
  int bad = 0;
  for (int i = 0; i < s.n; i++) {
    const CTUI_WM_SITE *e = &s.sites[i];
    if (strncmp(e->url, "https://", 8) || !strstr(e->url, "{q}") ||
        (e->home && strncmp(e->home, "https://", 8)) ||
        ctui_wm_sites_find(&s, e->key, strlen(e->key)) != e) {
      fprintf(stderr, "  %s: %s\n", e->key, e->url);
      bad++;
    }
  }
  CTUI_TEST_ASSERT(bad == 0 && ctui_wm_sites_default(&s),
                   "every entry https with a {q}, reachable by its key; a "
                   "default");
  ctui_wm_sites_free(&s);
  ctui_wm_sites_load(&s);
  CTUI_TEST_ASSERT(s.n > 20, "loaded through the env's path");
  ctui_wm_sites_free(&s);
  free(text);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_merge();
  test_charset();
  test_shipped();
  return ctui_test_summary();
}
