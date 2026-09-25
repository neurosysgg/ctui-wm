/* json.c's writer: ctui_wm_json_write() has to read back into an equal
 * tree, since a re-exec'd supervisor compares zone signatures (content
 * written by it) across binaries. */
#include "json.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_round_trip(void) {
  const char *text =
      "{\"widget\": \"column\", // a comment\n"
      " \"children\": [{\"widget\": \"clock\", \"size\": 3, \"x\": -0.25,"
      " \"on\": true, \"off\": false, \"none\": null},"
      " \"tab\\there \\\"quoted\\\" \\u00e9 \\ud83d\\ude00\", [], {}],"
      " \"big\": 12345678901234,}";
  char err[256];
  CTUI_WM_JSON *a = ctui_wm_json_parse(text, err, sizeof err);
  CTUI_TEST_ASSERT(a != NULL, "the test JSON parses");
  CTUI_WM_BUF b = {0};
  ctui_wm_json_write(&b, a);
  CTUI_WM_JSON *back = b.s ? ctui_wm_json_parse(b.s, err, sizeof err) : NULL;
  CTUI_TEST_ASSERT(back != NULL, "what it writes parses");
  CTUI_TEST_ASSERT(ctui_wm_json_equal(a, back), "into an equal tree");
  int ascii = 1;
  for (size_t i = 0; b.s && i < b.len; i++) {
    ascii &= (unsigned char)b.s[i] >= 0x20 && (unsigned char)b.s[i] < 0x7f;
  }
  CTUI_TEST_ASSERT(ascii, "as one line of printable ASCII");
  ctui_wm_json_free(back);
  ctui_wm_json_free(a);
  free(b.s);

  CTUI_WM_BUF n = {0};
  ctui_wm_json_write(&n, NULL);
  CTUI_TEST_ASSERT(n.s && strcmp(n.s, "null") == 0, "NULL writes null");
  free(n.s);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_round_trip();
  ctui_log_shutdown();
  return ctui_test_summary();
}
