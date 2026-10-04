/* ctui-web's filter lists (src/web/filter.c): a list read as it is (its
 * bytes not NUL-ended, as a file's may be cut), then addresses matched
 * against it -- a few of ours and one from the input's end -- for every
 * type, with and without a page; a match always names its rule. */
#include "fuzz.h"

#include "web/filter.h"

static const char *const URLS[] = {"https://analytics.example.com/js/script.js",
                                   "https://www.example.com/api/event",
                                   "http://user:pw@ads.example:8080/a/b?c=d#e",
                                   "https://x.test/track/1/2/pixel",
                                   "file:///etc/passwd",
                                   "not a url at all",
                                   ""};
static const char *const PAGES[] = {"https://www.example.com/", NULL,
                                    "https://sports.news.example/x"};

static void check(const CTUI_WM_FILTER *f, const char *url) {
  for (size_t p = 0; p < sizeof PAGES / sizeof *PAGES; p++) {
    for (int t = 1; t <= CTUI_WM_FILTER_OTHER; t <<= 1) {
      char why[160] = "";
      if (ctui_wm_filter_match(f, url, PAGES[p], t, why, sizeof why)) {
        FUZZ_CHECK(why[0] && strlen(why) < sizeof why,
                   "a match without its rule");
      }
    }
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  CTUI_WM_FILTER *f = ctui_wm_filter_new();
  if (!f) {
    return 0;
  }
  /* the list: its own allocation, exactly its bytes */
  char *list = malloc(size ? size : 1);
  memcpy(list, data, size);
  CTUI_WM_FILTER_COUNTS c;
  ctui_wm_filter_add(f, list, size, "fuzz", &c);
  FUZZ_CHECK(c.rules == ctui_wm_filter_count(f), "%d rules counted, %d held",
             c.rules, ctui_wm_filter_count(f));
  for (size_t i = 0; i < sizeof URLS / sizeof *URLS; i++) {
    check(f, URLS[i]);
  }
  /* an address from the input's last bytes */
  size_t k = size > 200 ? size - 200 : 0;
  char *url = malloc(size - k + 1);
  memcpy(url, data + k, size - k);
  url[size - k] = '\0';
  check(f, url);
  free(url);
  free(list);
  ctui_wm_filter_free(f);
  return 0;
}
