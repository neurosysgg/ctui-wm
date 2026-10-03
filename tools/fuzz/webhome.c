/* ctui-web's home page (apps/web/home.c, recent.c): a page's made-up
 * elements expanded (the output ends where it says, and holds every byte
 * outside the tags it changed), an about:search address read, the recent
 * pages' file parsed (a URL once, no tab or line break in a field). */
#include "fuzz.h"

#include "web/home.h"
#include "web/recent.h"

#include <stdlib.h>
#include <string.h>

static CTUI_WM_BOOKMARK g_bm[] = {{"https://a/", "A", 0},  {NULL, "F", 0},
                                  {"https://b/", "B&", 1}, {NULL, "G", 1},
                                  {"https://c/", "C", 3},  {NULL, "E", 0}};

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
  CTUI_WM_WEB_RECENT r;
  ctui_wm_web_recent_open(&r, NULL);
  ctui_wm_web_recent_parse(&r, (const char *)data, size);
  FUZZ_CHECK(r.n <= CTUI_WM_WEB_RECENT_MAX, "%d recent", r.n);
  for (int i = 0; i < r.n; i++) {
    FUZZ_CHECK(!strpbrk(r.p[i].url, "\t\n") && !strpbrk(r.p[i].title, "\t\n"),
               "a field with a tab or line break");
    for (int j = 0; j < i; j++) {
      FUZZ_CHECK(strcmp(r.p[i].url, r.p[j].url), "a URL twice");
    }
  }
  CTUI_WM_WEB_HOME h = {.bookmarks = g_bm,
                        .nbookmarks = (int)(sizeof g_bm / sizeof *g_bm),
                        .sites = &sites,
                        .recent = &r,
                        .hits = 7,
                        .now = 1800000000LL};
  CTUI_WM_BUF out = {0};
  ctui_wm_web_home_expand((const char *)data, size, &h, &out);
  FUZZ_CHECK(out.s && strlen(out.s) <= out.len, "the page's end");
  free(out.s);
  char *s = malloc(size + 1);
  if (s) {
    memcpy(s, data, size);
    s[size] = '\0';
    char url[512];
    if (ctui_wm_web_home_search(s, &sites, url, sizeof url) == 0) {
      FUZZ_CHECK(!strncmp(url, "https://d/", 10), "search to %s", url);
    }
    free(s);
  }
  ctui_wm_web_recent_free(&r);
  return 0;
}
