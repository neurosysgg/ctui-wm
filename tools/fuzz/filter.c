/* ctui-web's filter lists (src/web/filter*.c): a list read as it is (its
 * bytes not NUL-ended, as a file's may be cut), then addresses matched
 * against it -- a few of ours and one from the input's end -- for every
 * type, with and without a page; a match always names its rule, and the
 * index finds what every rule in turn does (the same rule). */
#include "fuzz.h"

#include "web/filter_internal.h"

static const char *const URLS[] = {"https://analytics.example.com/js/script.js",
                                   "https://www.example.com/p?utm_source=a&"
                                   "id=1&fbclid=x&ref=y#frag",
                                   "https://www.example.com/api/event",
                                   "http://user:pw@ads.example:8080/a/b?c=d#e",
                                   "https://x.test/track/1/2/pixel",
                                   "file:///etc/passwd",
                                   "not a url at all",
                                   ""};
static const char *const PAGES[] = {"https://www.example.com/", NULL,
                                    "https://sports.news.example/x",
                                    "https://www.google.co.uk/"};

static void check(const CTUI_WM_FILTER *f, const char *url) {
  char out[512] = "-", said[64];
  size_t q = strcspn(url, "?");
  if (ctui_wm_filter_clean(f, url, NULL, CTUI_WM_FILTER_DOCUMENT, out,
                           sizeof out, said, sizeof said) > 0) {
    FUZZ_CHECK(strlen(out) < strlen(url) && !strncmp(out, url, q) &&
                   strlen(said) < sizeof said,
               "cleaned %s into %s", url, out);
  } else {
    FUZZ_CHECK(!strcmp(out, "-"), "nothing taken off, yet %s written", out);
  }
  char why[160];
  const char *res = ctui_wm_filter_redirect(
      f, url, PAGES[0], CTUI_WM_FILTER_SCRIPT, why, sizeof why);
  FUZZ_CHECK(!res || ctui_wm_filter_match(f, url, PAGES[0],
                                          CTUI_WM_FILTER_SCRIPT, NULL, 0),
             "a stand-in for %s, not blocked", url);
  for (size_t p = 0; p < sizeof PAGES / sizeof *PAGES; p++) {
    for (int t = 1; t <= CTUI_WM_FILTER_POPUP; t <<= 1) {
      char why[160] = "", all[160] = "";
      int a = ctui_wm_filter_match(f, url, PAGES[p], t, why, sizeof why);
      int b = ctui_wm_filter_match_all(f, url, PAGES[p], t, all, sizeof all);
      FUZZ_CHECK(a == b && !strcmp(why, all),
                 "the index: %d (%s), every rule: %d (%s)", a, why, b, all);
      if (a) {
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
  /* element hiding: each line one rule hiding one selector, nothing in it
   * that could end the rule or start another */
  static const char *const NAMES[] = {".ad", "#top", ".banner", ".x"};
  for (size_t p = 0; p < sizeof PAGES / sizeof *PAGES; p++) {
    CTUI_BUF css = {0};
    int k = ctui_wm_filter_hide(f, PAGES[p], NAMES, 4, &css);
    int lines = 0;
    for (char *l = css.s; l && *l;) {
      char *e = strchr(l, '\n');
      FUZZ_CHECK(e, "a rule not ended");
      *e = '\0';
      size_t ln = strlen(l);
      static const char TAIL[] = "{display:none!important}";
      int whole =
          ln > sizeof TAIL - 1 && !strcmp(l + ln - (sizeof TAIL - 1), TAIL);
      if (whole) {
        l[ln - (sizeof TAIL - 1)] = '\0'; /* the selector */
      }
      FUZZ_CHECK(whole && !strpbrk(l, "{};"),
                 "a hiding rule that's more than one: %s", l);
      lines++;
      l = e + 1;
    }
    FUZZ_CHECK(lines == k, "%d rules said, %d written", k, lines);
    free(css.s);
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
