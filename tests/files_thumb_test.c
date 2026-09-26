/* ctui-files' previews (apps/files/thumb.c): md5, the cache's names and
 * validity, a thumbnail made by the command (magick) and found again. */
#define _GNU_SOURCE

#include "files/ops.h"
#include "files/thumb.h"

#include "ctui.h"
#include "ctui_test.h"

#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static char g_root[] = "/tmp/ctui-wm-files-thumb-XXXXXX";

static int md5_is(const char *s, const char *want) {
  char out[33];
  ctui_wm_files_md5_hex(s, strlen(s), out);
  return !strcmp(out, want);
}

int main(void) {
  ctui_log_init(E_ALL);
  CTUI_TEST_ASSERT(mkdtemp(g_root) != NULL, "a scratch tree");
  CTUI_TEST_ASSERT(md5_is("", "d41d8cd98f00b204e9800998ecf8427e") &&
                       md5_is("abc", "900150983cd24fb0d6963f7d28e17f72") &&
                       md5_is("The quick brown fox jumps over the lazy dog",
                              "9e107d9d372bb6826bd81d3542a419d6"),
                   "md5: RFC vectors");
  /* 56 bytes: the padding needs a second block */
  CTUI_TEST_ASSERT(
      md5_is("12345678901234567890123456789012345678901234567890123456",
             "49f193adce178490e34d1b3a4ec0064c"),
      "md5: 56 bytes (two padding blocks)");
  CTUI_TEST_ASSERT(ctui_wm_files_thumb_kind("image/jpeg") == 'i' &&
                       ctui_wm_files_thumb_kind("image/svg+xml") == 's' &&
                       ctui_wm_files_thumb_kind("application/pdf") == 'p' &&
                       ctui_wm_files_thumb_kind("video/mp4") == 'v' &&
                       ctui_wm_files_thumb_kind("text/plain") == 0,
                   "kinds");

  /* a source image, made the way the test tree does it */
  char src[PATH_MAX], cache[PATH_MAX], target[PATH_MAX], found[PATH_MAX];
  snprintf(src, sizeof src, "%s/my pic %%1.png", g_root);
  snprintf(cache, sizeof cache, "%s/thumbnails", g_root);
  char cmd[PATH_MAX * 2];
  snprintf(cmd, sizeof cmd, "magick -size 900x300 gradient:red-blue '%s'",
           src);
  if (system(cmd) != 0) {
    fprintf(stderr, "no magick: skipping the round trip\n");
    return ctui_test_summary();
  }
  struct stat st;
  stat(src, &st);
  CTUI_TEST_ASSERT(ctui_wm_files_thumb_find(cache, src, st.st_mtime, found,
                                            sizeof found) == -1,
                   "nothing cached yet");
  CTUI_TEST_ASSERT(ctui_wm_files_thumb_target(cache, src, target,
                                              sizeof target) == 0,
                   "a target, its folder made");
  char uri[PATH_MAX * 3], md5[33], want[PATH_MAX + 64];
  ctui_wm_files_uri(src, uri, sizeof uri);
  ctui_wm_files_md5_hex(uri, strlen(uri), md5);
  snprintf(want, sizeof want, "%s/x-large/%s.png", cache, md5);
  CTUI_TEST_ASSERT(!strcmp(target, want), "named md5(URI).png: %s", target);

  char **argv = ctui_wm_files_thumb_argv(src, 'i', st.st_mtime, target);
  pid_t pid;
  int status = -1;
  if (posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ) == 0) {
    waitpid(pid, &status, 0);
  }
  ctui_wm_files_thumb_argv_free(argv);
  CTUI_TEST_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                   "the command ran");
  char text[PATH_MAX * 3];
  CTUI_TEST_ASSERT(ctui_wm_files_png_text(target, "Thumb::URI", text,
                                          sizeof text) == 0 &&
                       !strcmp(text, uri),
                   "Thumb::URI kept its %%XX (%s)", text);
  CTUI_TEST_ASSERT(ctui_wm_files_thumb_find(cache, src, st.st_mtime, found,
                                            sizeof found) == 0 &&
                       !strcmp(found, target),
                   "found, valid");
  CTUI_TEST_ASSERT(ctui_wm_files_thumb_find(cache, src, st.st_mtime + 1,
                                            found, sizeof found) == -1,
                   "a newer file: stale");
  snprintf(cmd, sizeof cmd, "identify -format %%wx%%h '%s' > '%s/dim'",
           target, g_root);
  CTUI_TEST_ASSERT(system(cmd) == 0, "identify");
  snprintf(cmd, sizeof cmd, "%s/dim", g_root);
  FILE *f = fopen(cmd, "r");
  char dim[32] = "";
  if (f) {
    fgets(dim, sizeof dim, f);
    fclose(f);
  }
  CTUI_TEST_ASSERT(!strcmp(dim, "512x171"), "512 px wide: %s", dim);

  char rm[PATH_MAX + 16];
  snprintf(rm, sizeof rm, "rm -rf '%s'", g_root);
  CTUI_TEST_ASSERT(system(rm) == 0, "cleaned up");
  return ctui_test_summary();
}
