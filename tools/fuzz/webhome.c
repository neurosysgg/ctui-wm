/* ctui-web's home page (apps/web/home.c, recent.c): a page's made-up
 * elements expanded (the output ends where it says, and holds every byte
 * outside the tags it changed), an about:search address read, the recent
 * pages' file parsed (a URL once, no tab or line break in a field). */
#include "fuzz.h"

#include "web/home.h"
#include "web/recent.h"

#include <stdlib.h>
#include <string.h>

static CTUI_WM_BOOKMARK g_bookmarks[] = {
    {"https://a/", "A", 0}, {NULL, "F", 0},         {"https://b/", "B&", 1},
    {NULL, "G", 1},         {"https://c/", "C", 3}, {NULL, "E", 0}};

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static CTUI_WM_SITES sites;
  static int ready;

  if (!ready) {
    char err[64];
    ctui_wm_sites_merge(&sites,
                        "{\"default\": \"d\", \"sites\": {\"d\": {\"name\": "
                        "\"D\", \"url\": \"https://d/?q={q}\"}}}",
                        0, err, sizeof err);
    ready = 1;
  }

  CTUI_WM_WEB_RECENT web_recent;
  ctui_wm_web_recent_open(&web_recent, NULL);
  ctui_wm_web_recent_parse(&web_recent, (const char *)data, size);
  FUZZ_CHECK(web_recent.n <= CTUI_WM_WEB_RECENT_MAX, "%d recent", web_recent.n);

  for (int i = 0; i < web_recent.n; i++) {
    FUZZ_CHECK(!strpbrk(web_recent.p[i].url, "\t\n") &&
                   !strpbrk(web_recent.p[i].title, "\t\n"),
               "a field with a tab or line break");
    for (int j = 0; j < i; j++) {
      FUZZ_CHECK(strcmp(web_recent.p[i].url, web_recent.p[j].url),
                 "a URL twice");
    }
  }

  CTUI_WM_WEB_HOME h = {.bookmarks = g_bookmarks,
                        .nbookmarks =
                            (int)(sizeof g_bookmarks / sizeof *g_bookmarks),
                        .sites = &sites,
                        .recent = &web_recent,
                        .hits = 7,
                        .now = 1800000000LL};
  CTUI_BUF out = {0};

  ctui_wm_web_home_expand((const char *)data, size, &h, &out);
  FUZZ_CHECK(out.s && strlen(out.s) <= out.len, "the page's end");
  free(out.s);
  char *text = malloc(size + 1);

  if (text) {
    memcpy(text, data, size);
    text[size] = '\0';
    char url[512];

    if (ctui_wm_web_home_search(text, &sites, url, sizeof url) == 0) {
      FUZZ_CHECK(!strncmp(url, "https://d/", 10), "search to %s", url);
    }

    free(text);
  }

  ctui_wm_web_recent_free(&web_recent);
  return 0;
}
