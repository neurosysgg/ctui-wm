/* ctui-files as a file chooser (apps/files/chooser.c): the modes, the
 * portal's filters (MIME patterns through a globs2 text), the answer. */
#include "files/chooser.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

static const char GLOBS2[] = "# comment\n"
                             "50:image/png:*.png\n"
                             "50:image/jpeg:*.jpg\n"
                             "50:image/jpeg:*.jpeg\n"
                             "50:text/plain:*.txt\n"
                             "60:application/x-compressed-tar:*.tar.gz:cs\n";

int main(void) {
  ctui_log_init(E_ALL);
  CTUI_TEST_ASSERT(
      ctui_wm_files_choose_mode("open") == CTUI_WM_FILES_CHOOSE_OPEN &&
          ctui_wm_files_choose_mode("save-files") ==
              CTUI_WM_FILES_CHOOSE_SAVE_FILES &&
          ctui_wm_files_choose_mode("nope") == CTUI_WM_FILES_CHOOSE_NONE,
      "modes by name");

  CTUI_WM_FILES_FILTER filter;
  CTUI_TEST_ASSERT(
      ctui_wm_files_filter_parse(&filter, "Images\tmime:image/*\tglob:*.webp",
                                 GLOBS2) == 0 &&
          !strcmp(filter.name, "Images") && filter.nglobs == 4,
      "a MIME glob becomes its globs, plus a glob (%d)", filter.nglobs);
  CTUI_TEST_ASSERT(ctui_wm_files_filter_match(&filter, "a.png") &&
                       ctui_wm_files_filter_match(&filter, "B.JPG") &&
                       ctui_wm_files_filter_match(&filter, "x.webp") &&
                       !ctui_wm_files_filter_match(&filter, "notes.txt") &&
                       !ctui_wm_files_filter_match(&filter, ".hidden.png"),
                   "matching: any case, not dotfiles, not other types");
  ctui_wm_files_filter_free(&filter);
  CTUI_TEST_ASSERT(
      ctui_wm_files_filter_parse(&filter,
                                 "Archives\tmime:application/x-compressed-tar",
                                 GLOBS2) == 0 &&
          filter.nglobs == 1 && ctui_wm_files_filter_match(&filter, "x.tar.gz"),
      "a glob with flags after it");
  ctui_wm_files_filter_free(&filter);
  CTUI_TEST_ASSERT(ctui_wm_files_filter_parse(&filter, "\tglob:*", GLOBS2) ==
                       -1,
                   "a filter needs a name");

  char *paths[] = {"/tmp/a b.txt", "/tmp/\xc3\xbc\"q"};
  char *msg = ctui_wm_files_choose_msg(7, paths, 2);

  CTUI_TEST_ASSERT(!strcmp(msg, "{\"cmd\":\"chooser\",\"id\":7,\"paths\":["
                                "\"/tmp/a b.txt\",\"/tmp/\\u00fc\\\"q\"]}"),
                   "the answer: %s", msg);
  free(msg);
  msg = ctui_wm_files_choose_msg(8, NULL, 0);
  CTUI_TEST_ASSERT(!strcmp(msg, "{\"cmd\":\"chooser\",\"id\":8,\"paths\":[]}"),
                   "a cancel: no paths");
  free(msg);

  return ctui_test_summary();
}
