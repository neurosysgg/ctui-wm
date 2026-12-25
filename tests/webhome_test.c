/* ctui-web's home page (apps/web/home.c, recent.c; PLAN.md n7): the
 * made-up elements expanded (the search's sites, the bookmarks nested and
 * one folder alone, the recent pages and how long ago, the counter), the
 * page's own sheet and pictures put in it (nothing outside its folder),
 * a comment left alone, about:search turned into the site's URL, and the
 * recent pages' file: newest first, a URL once, the most kept, written
 * and read back. */
#define _POSIX_C_SOURCE 200809L

#include "web/home.h"
#include "web/recent.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NOW 1800000000LL

static CTUI_WM_SITES g_sites;
static CTUI_WM_BOOKMARK g_bookmarks[] = {
    {"https://lwn.net/", "LWN.net", 0},
    {NULL, "News", 0},
    {"https://news.ycombinator.com/", "Hacker <News>", 1},
    {NULL, "Deep", 1},
    {"https://deep.example/", "Deep one", 2},
    {"https://lobste.rs/", "Lobsters", 1},
    {NULL, "Empty", 0},
    {"https://en.wikipedia.org/", "Wikipedia", 0},
};
static CTUI_WM_WEB_RECENT g_recent;
static CTUI_BUF g_out;

static const char *expand(const char *html, const char *dir) {
  CTUI_WM_WEB_HOME h = {.bookmarks = g_bookmarks,
                        .nbookmarks =
                            (int)(sizeof g_bookmarks / sizeof *g_bookmarks),
                        .sites = &g_sites,
                        .recent = &g_recent,
                        .hits = 42,
                        .now = NOW,
                        .dir = dir};
  free(g_out.s);
  g_out = (CTUI_BUF){0};
  ctui_wm_web_home_expand(html, strlen(html), &h, &g_out);

  return g_out.s ? g_out.s : "";
}

static void test_search(void) {
  const char *out = expand("<p><ctui-search size=20></ctui-search></p>", NULL);
  CTUI_TEST_ASSERT(
      !strcmp(out, "<p><form class=ctui-search action=\"about:search\" "
                   "method=get><select name=site><option value=\"ddg\" "
                   "selected>DDG</option><option value=\"gh\">GitHub &amp; "
                   "co</option></select> <input name=q size=20 "
                   "placeholder=\"Search\"> <input type=submit "
                   "value=\"Search\"></form></p>"),
      "a form of the sites, the default chosen, the closing tag gone: %s", out);
  out = expand("<CTUI-SEARCH site=gh />", NULL);
  CTUI_TEST_ASSERT(strstr(out, "<option value=\"gh\" selected>") &&
                       !strstr(out, "\"ddg\" selected"),
                   "site= chooses another (any case, self-closed)");
  char url[512];

  CTUI_TEST_ASSERT(
      ctui_wm_web_home_search("about:search?site=gh&q=tea+%26+cake", &g_sites,
                              url, sizeof url) == 0 &&
          !strcmp(url, "https://gh.example/?q=tea%20%26%20cake"),
      "about:search: the site's search, the words decoded (%s)", url);
  CTUI_TEST_ASSERT(ctui_wm_web_home_search("about:search?q=x&site=nope",
                                           &g_sites, url, sizeof url) == 0 &&
                       !strcmp(url, "https://d.example/?q=x"),
                   "an unknown site: the default one (%s)", url);
  CTUI_TEST_ASSERT(ctui_wm_web_home_search("about:searching?q=x", &g_sites, url,
                                           sizeof url) == -1 &&
                       ctui_wm_web_home_search("https://x/?q=y", &g_sites, url,
                                               sizeof url) == -1,
                   "not about:search: -1");
}

static void test_bookmarks(void) {
  const char *out = expand("<ctui-bookmarks>", NULL);
  CTUI_TEST_ASSERT(
      !strcmp(out, "<ul class=ctui-bookmarks>"
                   "<li><a href=\"https://lwn.net/\">LWN.net</a></li>"
                   "<li class=folder><b>News</b><ul>"
                   "<li><a href=\"https://news.ycombinator.com/\">Hacker "
                   "&lt;News&gt;</a></li>"
                   "<li class=folder><b>Deep</b><ul>"
                   "<li><a href=\"https://deep.example/\">Deep one</a></li>"
                   "</ul></li>"
                   "<li><a href=\"https://lobste.rs/\">Lobsters</a></li>"
                   "</ul></li>"
                   "<li class=folder><b>Empty</b><ul><li><i>(empty)</i></li>"
                   "</ul></li>"
                   "<li><a href=\"https://en.wikipedia.org/\">Wikipedia</a>"
                   "</li></ul>"),
      "nested as the folders go, titles escaped, an empty folder said: %s",
      out);
  out = expand("<ctui-bookmarks folder=\"Deep\">", NULL);
  CTUI_TEST_ASSERT(!strcmp(out, "<ul class=ctui-bookmarks><li><a "
                                "href=\"https://deep.example/\">Deep one</a>"
                                "</li></ul>"),
                   "folder=: that folder's alone: %s", out);
  out = expand("<ctui-bookmarks folder=nothing>", NULL);
  CTUI_TEST_ASSERT(strstr(out, "No bookmarks yet") != NULL,
                   "no such folder: said so");
}

static void test_recent(void) {
  ctui_wm_web_recent_open(&g_recent, NULL);
  ctui_wm_web_recent_add(&g_recent, "https://a.example/one", "One", NOW - 30);
  ctui_wm_web_recent_add(&g_recent, "about:home", "Home", NOW - 20);
  ctui_wm_web_recent_add(&g_recent, "https://b.example/two#x", "", NOW - 7200);
  const char *out = expand("<ctui-recent n=5>", NULL);

  CTUI_TEST_ASSERT(
      !strcmp(out,
              "<ol class=ctui-recent>"
              "<li><a href=\"https://b.example/two\">https://b.example/two#x"
              "</a> <span class=ctui-when>b.example \xc2\xb7 2 h ago</span>"
              "</li><li><a href=\"https://a.example/one\">One</a> <span "
              "class=ctui-when>a.example \xc2\xb7 just now</span></li></ol>"),
      "newest first, its site and when, the about: one left out, no "
      "fragment: %s",
      out);
  out = expand("<ctui-recent n=1>", NULL);
  CTUI_TEST_ASSERT(strstr(out, "two") && !strstr(out, "One"), "n= of them");
  out = expand("<ctui-counter digits=4> <ctui-counter>", NULL);
  CTUI_TEST_ASSERT(!strcmp(out, "<span class=ctui-counter>0042</span> "
                                "<span class=ctui-counter>000042</span>"),
                   "the counter, zero-padded: %s", out);
  out = expand("<!-- <ctui-counter> --><p>x</p>", NULL);
  CTUI_TEST_ASSERT(!strcmp(out, "<!-- <ctui-counter> --><p>x</p>"),
                   "a comment left as it is");
}

static void test_own_files(void) {
  char dir[] = "/tmp/ctui-webhome-XXXXXX";
  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return;
  }

  char path[128];
  snprintf(path, sizeof path, "%s/home.css", dir);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs("h1{color:red}", file);
    fclose(file);
  }

  snprintf(path, sizeof path, "%s/dot.gif", dir);
  file = fopen(path, "w");

  if (file) {
    fputs("GIF89a", file);
    fclose(file);
  }

  const char *out = expand("<link rel=stylesheet href=home.css>"
                           "<link rel=stylesheet href=../etc/passwd>"
                           "<link rel=icon href=home.css>"
                           "<img alt=dot src='dot.gif' width=8>"
                           "<img src=missing.gif><img src=/etc/x.gif>",
                           dir);
  char base[128];

  snprintf(base, sizeof base, "<base href=\"file://%s/\">", dir);
  CTUI_TEST_ASSERT(!strncmp(out, base, strlen(base)),
                   "a <base> of its folder first: its links go from there: %s",
                   out);
  out += strncmp(out, base, strlen(base)) ? 0 : strlen(base);
  CTUI_TEST_ASSERT(
      !strcmp(out, "<style>h1{color:red}</style>"
                   "<link rel=stylesheet href=../etc/passwd>"
                   "<link rel=icon href=home.css>"
                   "<img alt=dot src='data:image/gif;base64,R0lGODlh' width=8>"
                   "<img src=missing.gif><img src=/etc/x.gif>"),
      "its sheet a <style>, its picture a data: URI; outside its folder, "
      "missing, not a sheet: left as written: %s",
      out);
  out = expand("<p><BASE href=\"https://x.test/\">", dir);
  CTUI_TEST_ASSERT(!strcmp(out, "<p><BASE href=\"https://x.test/\">"),
                   "a page with a <base> of its own: kept, none added: %s",
                   out);
  out = expand("<link rel=stylesheet href=home.css>", NULL);
  CTUI_TEST_ASSERT(!strcmp(out, "<link rel=stylesheet href=home.css>"),
                   "the shipped page (no folder): nothing read");
  snprintf(path, sizeof path, "%s/home.css", dir);
  unlink(path);
  snprintf(path, sizeof path, "%s/dot.gif", dir);
  unlink(path);
  rmdir(dir);
}

static void test_recent_file(void) {
  char dir[] = "/tmp/ctui-recent-XXXXXX";
  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return;
  }

  char path[128];
  snprintf(path, sizeof path, "%s/s/recent", dir);
  CTUI_WM_WEB_RECENT recent;
  ctui_wm_web_recent_open(&recent, path);

  char url[64];
  for (int i = 0; i < CTUI_WM_WEB_RECENT_MAX + 5; i++) {
    snprintf(url, sizeof url, "https://x.example/%d", i);
    ctui_wm_web_recent_add(&recent, url, "a\ttab\nand a line", NOW + i);
  }

  ctui_wm_web_recent_add(&recent, "https://x.example/50", "again", NOW + 500);
  CTUI_TEST_ASSERT(
      recent.n == CTUI_WM_WEB_RECENT_MAX &&
          !strcmp(recent.p[0].url, "https://x.example/50") &&
          !strcmp(recent.p[0].title, "again") &&
          !strcmp(recent.p[1].url, "https://x.example/104") &&
          !strcmp(recent.p[recent.n - 1].url, "https://x.example/5"),
      "the most kept, the oldest gone, a URL again on top once");
  CTUI_TEST_ASSERT(!strcmp(recent.p[1].title, "a tab and a line"),
                   "tabs and line breaks in a title as spaces");
  struct stat file_info;
  CTUI_TEST_ASSERT(stat(path, &file_info) == 0 &&
                       (file_info.st_mode & 0777) == 0600,
                   "written, the user's alone");

  CTUI_WM_WEB_RECENT web_recent;
  ctui_wm_web_recent_open(&web_recent, path);
  CTUI_TEST_ASSERT(web_recent.n == recent.n &&
                       !strcmp(web_recent.p[0].url, recent.p[0].url) &&
                       web_recent.p[0].when == NOW + 500,
                   "read back the same");
  /* another ctui-web's add meanwhile is kept */
  ctui_wm_web_recent_add(&web_recent, "https://other.example/", "Other",
                         NOW + 600);
  ctui_wm_web_recent_add(&recent, "https://mine.example/", "Mine", NOW + 700);
  CTUI_TEST_ASSERT(!strcmp(recent.p[0].url, "https://mine.example/") &&
                       !strcmp(recent.p[1].url, "https://other.example/"),
                   "another one's add since: kept");
  ctui_wm_web_recent_parse(&web_recent,
                           "junk\n1\tonly\n\t\tx\n5\thttps://a/\tA\n", 30);
  CTUI_TEST_ASSERT(web_recent.n == 1 && web_recent.p[0].when == 5 &&
                       !strcmp(web_recent.p[0].title, "A"),
                   "broken lines skipped");
  /* a buffer of blanks to its very end (not a string): strtoll() skipped
   * the tabs and read on past it (fuzz; SAN catches it) */
  char *blank = malloc(3);

  if (blank) {
    memcpy(blank, " \t\t", 3);
    ctui_wm_web_recent_parse(&web_recent, blank, 3);
    free(blank);
  }

  CTUI_TEST_ASSERT(web_recent.n == 0,
                   "a line of blanks: nothing, nothing read past it");
  ctui_wm_web_recent_free(&web_recent);
  ctui_wm_web_recent_free(&recent);
  unlink(path);
  snprintf(path, sizeof path, "%s/s", dir);
  rmdir(path);
  rmdir(dir);
}

int main(void) {
  ctui_log_init(E_ERR);
  char err[128];

  ctui_wm_sites_merge(
      &g_sites,
      "{\"default\": \"ddg\", \"sites\": {"
      "\"ddg\": {\"name\": \"DDG\", \"url\": \"https://d.example/?q={q}\"},"
      "\"gh\": {\"name\": \"GitHub & co\", \"url\": "
      "\"https://gh.example/?q={q}\"}}}",
      0, err, sizeof err);
  test_search();
  test_bookmarks();
  test_recent();
  test_own_files();
  test_recent_file();
  ctui_wm_web_recent_free(&g_recent);
  ctui_wm_sites_free(&g_sites);
  free(g_out.s);

  return ctui_test_summary();
}
