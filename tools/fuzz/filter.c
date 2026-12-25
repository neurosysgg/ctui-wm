/* ctui-web's filter lists (src/web/filter*.c): a list read as it is (its
 * bytes not NUL-ended, as a file's may be cut), then addresses matched
 * against it -- a few of ours and one from the input's end -- for every
 * type, with and without a page; a match always names its rule, and the
 * index finds what every rule in turn does (the same rule). */
#include "fuzz.h"

#include "web/filter_internal.h"

static const char *const URLS[] = {
    "https://analytics.example.com/js/script.js",
    "https://www.example.com/p?utm_source=a&id=1&fbclid=x&ref=y#frag",
    "https://www.example.com/api/event",
    "http://user:pw@ads.example:8080/a/b?c=d#e",
    "https://x.test/track/1/2/pixel",
    "file:///etc/passwd",
    "not a url at all",
    ""};
static const char *const PAGES[] = {"https://www.example.com/", NULL,
                                    "https://sports.news.example/x",
                                    "https://www.google.co.uk/"};

static void check(const CTUI_WM_FILTER *filter, const char *url) {
  char out[512] = "-";
  char said[64];
  size_t len = strcspn(url, "?");

  if (ctui_wm_filter_clean(filter, url, NULL, CTUI_WM_FILTER_DOCUMENT, out,
                           sizeof out, said, sizeof said) > 0) {
    FUZZ_CHECK(strlen(out) < strlen(url) && !strncmp(out, url, len) &&
                   strlen(said) < sizeof said,
               "cleaned %s into %s", url, out);
  }

  else {
    FUZZ_CHECK(!strcmp(out, "-"), "nothing taken off, yet %s written", out);
  }

  char why[160];
  const char *res = ctui_wm_filter_redirect(
      filter, url, PAGES[0], CTUI_WM_FILTER_SCRIPT, why, sizeof why);

  FUZZ_CHECK(!res || ctui_wm_filter_match(filter, url, PAGES[0],
                                          CTUI_WM_FILTER_SCRIPT, NULL, 0),
             "a stand-in for %s, not blocked", url);
  for (size_t pos = 0; pos < sizeof PAGES / sizeof *PAGES; pos++) {
    for (int table_at = 1; table_at <= CTUI_WM_FILTER_POPUP; table_at <<= 1) {
      char one[160] = "";
      char all[160] = "";
      int a = ctui_wm_filter_match(filter, url, PAGES[pos], table_at, one,
                                   sizeof one);
      int b = ctui_wm_filter_match_all(filter, url, PAGES[pos], table_at, all,
                                       sizeof all);

      FUZZ_CHECK(a == b && !strcmp(one, all),
                 "the index: %d (%s), every rule: %d (%s)", a, one, b, all);
      if (a) {
        FUZZ_CHECK(one[0] && strlen(one) < sizeof one,
                   "a match without its rule");
      }
    }
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  CTUI_WM_FILTER *filter = ctui_wm_filter_new();
  if (!filter) {
    return 0;
  }

  /* the list: its own allocation, exactly its bytes */
  char *list = malloc(size ? size : 1);
  memcpy(list, data, size);
  CTUI_WM_FILTER_COUNTS counts;
  ctui_wm_filter_add(filter, list, size, "fuzz", &counts);
  FUZZ_CHECK(counts.rules == ctui_wm_filter_count(filter),
             "%d rules counted, %d held", counts.rules,
             ctui_wm_filter_count(filter));

  for (size_t i = 0; i < sizeof URLS / sizeof *URLS; i++) {
    check(filter, URLS[i]);
  }

  /* element hiding: each line one rule hiding one selector, nothing in it
   * that could end the rule or start another */
  static const char *const NAMES[] = {".ad", "#top", ".banner", ".x"};
  for (size_t pos = 0; pos < sizeof PAGES / sizeof *PAGES; pos++) {
    CTUI_BUF css = {0};
    int hidden = ctui_wm_filter_hide(filter, PAGES[pos], NAMES, 4, &css);
    int lines = 0;

    for (char *line = css.s; line && *line;) {
      char *end = strchr(line, '\n');
      FUZZ_CHECK(end, "a rule not ended");
      *end = '\0';
      size_t len = strlen(line);
      static const char TAIL[] = "{display:none!important}";
      int whole = len > sizeof TAIL - 1 &&
                  !strcmp(line + len - (sizeof TAIL - 1), TAIL);

      if (whole) {
        line[len - (sizeof TAIL - 1)] = '\0'; /* the selector */
      }

      FUZZ_CHECK(whole && !strpbrk(line, "{};"),
                 "a hiding rule that's more than one: %s", line);
      lines++;
      line = end + 1;
    }

    FUZZ_CHECK(lines == hidden, "%d rules said, %d written", hidden, lines);
    free(css.s);
  }

  /* an address from the input's last bytes */
  size_t tail_from = size > 200 ? size - 200 : 0;
  char *url = malloc(size - tail_from + 1);

  memcpy(url, data + tail_from, size - tail_from);
  url[size - tail_from] = '\0';
  check(filter, url);
  free(url);
  free(list);
  ctui_wm_filter_free(filter);

  return 0;
}
