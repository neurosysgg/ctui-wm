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
  CTUI_WM_SITES sites = {0};
  char err[256];
  int rc = ctui_wm_sites_merge(&sites, SHIPPED, 0, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && sites.n == 4 && strstr(err, "bad"),
                   "shipped: 4 sites, the one without a url skipped with a "
                   "note (rc %d, n %d, \"%s\")",
                   rc, sites.n, err);
  const CTUI_WM_SITE *gh = ctui_wm_sites_find(&sites, "Github", 6);

  CTUI_TEST_ASSERT(gh && strcmp(gh->key, "gh") == 0 && gh->naliases == 1 &&
                       !gh->user,
                   "keys lower case, found by alias in any case, a blank "
                   "alias dropped");
  CTUI_TEST_ASSERT(ctui_wm_sites_find(&sites, "gh ctui", 2) == gh,
                   "a key found by its length inside a line");
  CTUI_TEST_ASSERT(
      ctui_wm_sites_default(&sites) &&
          strcmp(ctui_wm_sites_default(&sites)->name, "DuckDuckGo") == 0,
      "the default site");

  rc = ctui_wm_sites_merge(&sites, "{\"sites\": [1]}", 1, err, sizeof err);
  CTUI_TEST_ASSERT(rc == -1 && sites.n == 4,
                   "\"sites\" not an object: refused");
  rc = ctui_wm_sites_merge(&sites, "{\"sites\": ", 1, err, sizeof err);
  CTUI_TEST_ASSERT(rc == -1 && err[0], "broken JSON: refused with why");

  rc = ctui_wm_sites_merge(&sites, USER, 1, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && sites.n == 4 && !err[0],
                   "user's merged: yt gone, gh replaced, g added (n %d)",
                   sites.n);
  CTUI_TEST_ASSERT(!ctui_wm_sites_find(&sites, "yt", 2), "null removes a site");
  gh = ctui_wm_sites_find(&sites, "gh", 2);
  CTUI_TEST_ASSERT(gh && gh->user && strcmp(gh->name, "Mine") == 0 &&
                       !ctui_wm_sites_find(&sites, "github", 6),
                   "the user's entry replaces the shipped one whole");
  const CTUI_WM_SITE *site = ctui_wm_sites_find(&sites, "ddg", 3);

  CTUI_TEST_ASSERT(site && strcmp(site->key, "g") == 0 &&
                       strcmp(site->name, "g") == 0,
                   "a user's alias wins over a shipped key; no name = key");
  CTUI_TEST_ASSERT(ctui_wm_sites_default(&sites) == gh,
                   "the user's default wins");

  char url[256];
  ctui_wm_sites_url(gh, "a b&c/ü", url, sizeof url);
  CTUI_TEST_ASSERT(
      strcmp(url, "https://gh.example/?s=a%20b%26c%2F%C3%BC&again=a%20b%26c%"
                  "2F%C3%BC") == 0,
      "every {q}, percent-encoded as UTF-8 (%s)", url);
  const CTUI_WM_SITE *reddit_site = ctui_wm_sites_find(&sites, "ru", 2);

  ctui_wm_sites_url(reddit_site,
                    "  \xd0\xbc\xd0\xb8\xd1\x80 \xe2\x82\xac \xf0\x9f\x98\x80 ",
                    url, sizeof url);
  CTUI_TEST_ASSERT(strcmp(url, "https://x.ru/s/%EC%E8%F0%20%88%20%3F/p") == 0,
                   "a charset of the site's, a character it lacks as ?, "
                   "blanks around trimmed (%s)",
                   url);
  ctui_wm_sites_url(reddit_site, " ", url, sizeof url);
  CTUI_TEST_ASSERT(strcmp(url, "https://x.ru/") == 0,
                   "an empty query without a home: the site's root (%s)", url);
  site = ctui_wm_sites_find(&sites, "ddg", 3);
  ctui_wm_sites_url(site, "", url, sizeof url);
  CTUI_TEST_ASSERT(strcmp(url, "https://g.example/") == 0, "(%s)", url);
  char small[20];

  CTUI_TEST_ASSERT(ctui_wm_sites_fill("https://x/?q={q}", NULL,
                                      "long long long", small,
                                      sizeof small) == -1 &&
                       small[0] == '\0',
                   "a URL that doesn't fit: -1, nothing half written");
  ctui_wm_sites_free(&sites);
}

static void test_charset(void) {
  CTUI_BUF buf = {0};
  int rc = ctui_wm_charset_from_utf8("latin1", "caf\xc3\xa9", 5, &buf);

  CTUI_TEST_ASSERT(rc == 0 && buf.len == 4 && (unsigned char)buf.s[3] == 0xe9,
                   "UTF-8 -> latin-1 (as windows-1252)");
  free(buf.s);
  buf = (CTUI_BUF){0};
  rc = ctui_wm_charset_from_utf8("no-such-charset", "x", 1, &buf);
  CTUI_TEST_ASSERT(rc == -1 && buf.len == 1, "unknown: -1, copied");
  free(buf.s);
  buf = (CTUI_BUF){0};
  rc = ctui_wm_charset_from_utf8("", "\xc3", 1, &buf);
  CTUI_TEST_ASSERT(rc == 0 && buf.len == 1, "UTF-8: copied as it is");
  free(buf.s);
  buf = (CTUI_BUF){0};
  rc = ctui_wm_charset_from_utf8("windows-1252", "a\xc3", 2, &buf);
  CTUI_TEST_ASSERT(rc == 0 && buf.len == 2 && strcmp(buf.s, "a?") == 0,
                   "a cut sequence at the end: ? (%s)", buf.s ? buf.s : "");
  free(buf.s);
}

/* data/sites.json: parses, every entry kept, the default there, every
 * url a https one with a {q} */
static void test_shipped(void) {
  setenv("CTUI_WM_SITES_SHIPPED", "data/sites.json", 1);
  setenv("XDG_CONFIG_HOME", "/nonexistent", 1);
  char path[4096];
  CTUI_TEST_ASSERT(ctui_wm_sites_shipped_path(path, sizeof path),
                   "the shipped list is found");
  FILE *file = fopen(path, "rb");
  char *text = calloc(1, 1 << 20);
  size_t got = file ? fread(text, 1, (1 << 20) - 1, file) : 0;

  if (file) {
    fclose(file);
  }

  CTUI_WM_SITES sites = {0};
  char err[256];
  int rc = got ? ctui_wm_sites_merge(&sites, text, 0, err, sizeof err) : -1;
  CTUI_TEST_ASSERT(rc == 0 && !err[0] && sites.n > 20,
                   "data/sites.json reads whole (rc %d, n %d, \"%s\")", rc,
                   sites.n, err);
  int bad = 0;

  for (int i = 0; i < sites.n; i++) {
    const CTUI_WM_SITE *site = &sites.sites[i];
    if (strncmp(site->url, "https://", 8) || !strstr(site->url, "{q}") ||
        (site->home && strncmp(site->home, "https://", 8)) ||
        ctui_wm_sites_find(&sites, site->key, strlen(site->key)) != site) {
      fprintf(stderr, "  %s: %s\n", site->key, site->url);
      bad++;
    }
  }

  CTUI_TEST_ASSERT(bad == 0 && ctui_wm_sites_default(&sites),
                   "every entry https with a {q}, reachable by its key; a "
                   "default");
  ctui_wm_sites_free(&sites);
  ctui_wm_sites_load(&sites);
  CTUI_TEST_ASSERT(sites.n > 20, "loaded through the env's path");
  ctui_wm_sites_free(&sites);
  free(text);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_merge();
  test_charset();
  test_shipped();

  return ctui_test_summary();
}
