/* a bookmarks file in Netscape's format (ctui-web's, a browser's export:
 * apps/web/bookmarks.c) read, written back and read again: the same
 * links and folders, at the same depths */
#include "fuzz.h"

#include "web/bookmarks.h"

#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  CTUI_WM_BOOKMARKS bookmarks = {0};
  CTUI_WM_BOOKMARKS again = {0};
  int count = ctui_wm_bookmarks_parse(&bookmarks, (const char *)data, size);

  FUZZ_CHECK(count == bookmarks.n, "%d read, %d kept", count, bookmarks.n);
  for (int i = 0; i < bookmarks.n; i++) {
    FUZZ_CHECK(
        bookmarks.b[i].title &&
            (!bookmarks.b[i].url || bookmarks.b[i].url[0]) &&
            bookmarks.b[i].depth >= 0 &&
            bookmarks.b[i].depth <=
                (i ? bookmarks.b[i - 1].depth + !bookmarks.b[i - 1].url : 0),
        "bookmark %d empty, or deeper than it can be", i);
  }

  size_t len;
  char *text = ctui_wm_bookmarks_format(&bookmarks, &len);

  if (text) {
    ctui_wm_bookmarks_parse(&again, text, len);
    FUZZ_CHECK(again.n == bookmarks.n, "written %d, read back %d", bookmarks.n,
               again.n);

    for (int i = 0; i < bookmarks.n && i < again.n; i++) {
      FUZZ_CHECK(!bookmarks.b[i].url == !again.b[i].url &&
                     (!bookmarks.b[i].url ||
                      !strcmp(bookmarks.b[i].url, again.b[i].url)) &&
                     !strcmp(bookmarks.b[i].title, again.b[i].title) &&
                     bookmarks.b[i].depth == again.b[i].depth,
                 "bookmark %d changed on the way: '%s' '%s'", i,
                 again.b[i].url ? again.b[i].url : "(folder)",
                 again.b[i].title);
    }
  }

  free(text);
  ctui_wm_bookmarks_free(&bookmarks);
  ctui_wm_bookmarks_free(&again);

  return 0;
}
