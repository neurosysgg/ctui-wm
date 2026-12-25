/* docs.c: finding the manual next to the binary, pages by name, and the
 * viewer picked from what's installed. */
#define _POSIX_C_SOURCE 200809L

#include "docs.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char g_dir[4096];

static void touch(const char *path, int mode) {
  FILE *file = fopen(path, "w");
  if (file) {
    fclose(file);
  }

  chmod(path, (mode_t)mode);
}

int main(void) {
  ctui_log_init(E_ALL);
  snprintf(g_dir, sizeof g_dir, "/tmp/ctui-wm-docs-test-XXXXXX");

  if (!mkdtemp(g_dir)) {
    return 1;
  }

  char file_path[4400];
  char out[4400];

  unsetenv("CTUI_WM_DOCS_DIR");

  /* an install: <prefix>/bin/ctui-wm, <prefix>/share/doc/ctui-wm */
  snprintf(file_path, sizeof file_path, "%s/bin", g_dir);
  mkdir(file_path, 0700);
  snprintf(file_path, sizeof file_path, "%s/share", g_dir);
  mkdir(file_path, 0700);
  snprintf(file_path, sizeof file_path, "%s/share/doc", g_dir);
  mkdir(file_path, 0700);
  snprintf(file_path, sizeof file_path, "%s/share/doc/ctui-wm", g_dir);
  mkdir(file_path, 0700);
  char exe[4400];

  snprintf(exe, sizeof exe, "%s/bin/ctui-wm", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_docs_dir(exe, out, sizeof out) == -1,
                   "no index.md: no manual");
  snprintf(file_path, sizeof file_path, "%s/share/doc/ctui-wm/index.md", g_dir);
  touch(file_path, 0644);
  snprintf(file_path, sizeof file_path, "%s/share/doc/ctui-wm/widgets.md",
           g_dir);
  touch(file_path, 0644);
  char want[4400];

  snprintf(want, sizeof want, "%s/share/doc/ctui-wm", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_docs_dir(exe, out, sizeof out) == 0 &&
                       strcmp(out, want) == 0,
                   "installed: <bin>/../share/doc/ctui-wm (%s)", out);

  /* a build in the repo: <repo>/ctui-wm, <repo>/docs */
  snprintf(file_path, sizeof file_path, "%s/docs", g_dir);
  mkdir(file_path, 0700);
  snprintf(file_path, sizeof file_path, "%s/docs/index.md", g_dir);
  touch(file_path, 0644);
  snprintf(exe, sizeof exe, "%s/ctui-wm", g_dir);
  snprintf(want, sizeof want, "%s/docs", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_docs_dir(exe, out, sizeof out) == 0 &&
                       strcmp(out, want) == 0,
                   "in the repo: <bin>/docs (%s)", out);
  setenv("CTUI_WM_DOCS_DIR", "/nonexistent", 1);
  CTUI_TEST_ASSERT(ctui_wm_docs_dir(exe, out, sizeof out) == -1,
                   "$CTUI_WM_DOCS_DIR wins, even when it's wrong");
  unsetenv("CTUI_WM_DOCS_DIR");

  char dir[4200];
  snprintf(dir, sizeof dir, "%s/share/doc/ctui-wm", g_dir);
  snprintf(want, sizeof want, "%s/index.md", dir);
  CTUI_TEST_ASSERT(ctui_wm_docs_page(dir, NULL, out, sizeof out) == 0 &&
                       strcmp(out, want) == 0,
                   "no page: the index");
  snprintf(want, sizeof want, "%s/widgets.md", dir);
  CTUI_TEST_ASSERT(ctui_wm_docs_page(dir, "widgets", out, sizeof out) == 0 &&
                       strcmp(out, want) == 0,
                   "a page by name");
  CTUI_TEST_ASSERT(ctui_wm_docs_page(dir, "widgets.md", out, sizeof out) == 0 &&
                       strcmp(out, want) == 0,
                   "or by file name");
  CTUI_TEST_ASSERT(ctui_wm_docs_page(dir, "nope", out, sizeof out) == -1,
                   "a page that isn't there");
  CTUI_TEST_ASSERT(
      ctui_wm_docs_page(dir, "../../../etc/passwd", out, sizeof out) == -1,
      "a path isn't a page");

  /* viewers: fake programs on a private PATH */
  char bin[4200];
  snprintf(bin, sizeof bin, "%s/bin", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_docs_viewer(NULL, bin) == NULL,
                   "none installed: none");
  snprintf(file_path, sizeof file_path, "%s/less", bin);
  touch(file_path, 0755);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_docs_viewer(NULL, bin), "less") == 0,
                   "the last resort: less");
  snprintf(file_path, sizeof file_path, "%s/glow", bin);
  touch(file_path, 0644);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_docs_viewer(NULL, bin), "less") == 0,
                   "a file that isn't executable isn't installed");
  chmod(file_path, 0755);
  char path[9000];

  snprintf(path, sizeof path, "/nonexistent::%s", bin);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_docs_viewer(NULL, path), "glow -p") == 0,
                   "glow before less, as a pager, found further down PATH");
  snprintf(file_path, sizeof file_path, "%s/frogmouth", bin);
  touch(file_path, 0755);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_docs_viewer(NULL, bin), "frogmouth") == 0,
                   "frogmouth first");
  CTUI_TEST_ASSERT(strcmp(ctui_wm_docs_viewer("nvim -R", bin), "nvim -R") == 0,
                   "a configured one wins, installed or not");

  char cmd[4200];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);

  if (system(cmd) != 0) {
    fprintf(stderr, "couldn't remove %s\n", g_dir);
  }

  ctui_log_shutdown();
  return ctui_test_summary();
}
