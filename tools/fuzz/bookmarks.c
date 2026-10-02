/* a bookmarks file in Netscape's format (ctui-web's, a browser's export:
 * apps/web/bookmarks.c) read, written back and read again: the same
 * links and folders, at the same depths */
#include "fuzz.h"

#include "web/bookmarks.h"

#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  CTUI_WM_BOOKMARKS bm = {0}, again = {0};
  int n = ctui_wm_bookmarks_parse(&bm, (const char *)data, size);
  FUZZ_CHECK(n == bm.n, "%d read, %d kept", n, bm.n);
  for (int i = 0; i < bm.n; i++) {
    FUZZ_CHECK(bm.b[i].title && (!bm.b[i].url || bm.b[i].url[0]) &&
                   bm.b[i].depth >= 0 &&
                   bm.b[i].depth <=
                       (i ? bm.b[i - 1].depth + !bm.b[i - 1].url : 0),
               "bookmark %d empty, or deeper than it can be", i);
  }
  size_t len;
  char *s = ctui_wm_bookmarks_format(&bm, &len);
  if (s) {
    ctui_wm_bookmarks_parse(&again, s, len);
    FUZZ_CHECK(again.n == bm.n, "written %d, read back %d", bm.n, again.n);
    for (int i = 0; i < bm.n && i < again.n; i++) {
      FUZZ_CHECK(!bm.b[i].url == !again.b[i].url &&
                     (!bm.b[i].url || !strcmp(bm.b[i].url, again.b[i].url)) &&
                     !strcmp(bm.b[i].title, again.b[i].title) &&
                     bm.b[i].depth == again.b[i].depth,
                 "bookmark %d changed on the way: '%s' '%s'", i,
                 again.b[i].url ? again.b[i].url : "(folder)",
                 again.b[i].title);
    }
  }
  free(s);
  ctui_wm_bookmarks_free(&bm);
  ctui_wm_bookmarks_free(&again);
  return 0;
}
