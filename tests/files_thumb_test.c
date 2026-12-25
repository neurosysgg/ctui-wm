/* ctui-files' previews (apps/files/thumb.c): md5, the cache's names and
 * validity, a thumbnail made by the command (magick) and found again. */
#define _GNU_SOURCE

#include "files/ops.h"
#include "files/thumb.h"

#include "base/md5.h"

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

static int md5_is(const char *text, const char *want) {
  char out[33];
  ctui_wm_md5_hex(text, strlen(text), out);
  return !strcmp(out, want);
}

/* a fake pix: "PIC" files are 6 x 3, the rest refused; the PNG is its
 * tEXt pairs as "k=v;" (what was asked for shows) */
static int fake_thumb(const void *data, size_t len, int max,
                      unsigned char **rgba, int *w, int *h, int *new_w,
                      int *new_h, char *err, size_t err_cap) {
  (void)new_w;
  (void)new_h;

  if (len < 3 || memcmp(data, "PIC", 3) || max != CTUI_WM_FILES_THUMB_PX) {
    snprintf(err, err_cap, "not a picture");
    return -1;
  }

  *w = 6;
  *h = 3;
  *rgba = calloc(6 * 3, 4);

  return 0;
}

static int fake_png(const unsigned char *rgba, int w, int h,
                    const char *const *text, unsigned char **png,
                    size_t *png_len, char *err, size_t err_cap) {
  (void)rgba;
  (void)err;
  (void)err_cap;
  char buf[PATH_MAX * 4];
  size_t written = (size_t)snprintf(buf, sizeof buf, "%dx%d;", w, h);

  for (int i = 0; text[i] && text[i + 1] && written < sizeof buf; i += 2) {
    written += (size_t)snprintf(buf + written, sizeof buf - written, "%s=%s;",
                                text[i], text[i + 1]);
  }

  *png = (unsigned char *)strdup(buf);
  *png_len = strlen(buf);
  return 0;
}

static const CTUI_WM_PIX_OPS PIX = {.thumb = fake_thumb, .png = fake_png};

static void test_make(void) {
  char src[PATH_MAX];
  char target[PATH_MAX];
  char err[256] = "";
  char got[PATH_MAX * 4] = "";

  snprintf(src, sizeof src, "%s/a pic.raw", g_root);
  snprintf(target, sizeof target, "%s/made.png", g_root);
  FILE *file = fopen(src, "w");

  if (file) {
    fputs("PIC", file);
    fclose(file);
  }

  CTUI_TEST_ASSERT(
      ctui_wm_files_thumb_make(&PIX, src, 1234, target, err, sizeof err) == 0,
      "made through pix (%s)", err);
  file = fopen(target, "r");

  if (file) {
    if (!fgets(got, sizeof got, file)) {
      got[0] = '\0';
    }

    fclose(file);
  }

  CTUI_TEST_ASSERT(strstr(got, "6x3;Thumb::URI=file://") &&
                       strstr(got, "a%20pic.raw;Thumb::MTime=1234;") &&
                       strstr(got, "Software=ctui-files;"),
                   "tagged: %s", got);
  struct stat file_info;
  CTUI_TEST_ASSERT(stat(target, &file_info) == 0 &&
                       (file_info.st_mode & 0777) == 0600,
                   "0600, as the spec says");
  /* refused: nothing left behind, the reason said */
  file = fopen(src, "w");

  if (file) {
    fputs("NOPE", file);
    fclose(file);
  }

  unlink(target);
  CTUI_TEST_ASSERT(
      ctui_wm_files_thumb_make(&PIX, src, 1, target, err, sizeof err) == -1 &&
          strstr(err, "not a picture") && stat(target, &file_info) != 0,
      "refused, nothing made (%s)", err);
  snprintf(src, sizeof src, "%s/missing", g_root);
  CTUI_TEST_ASSERT(
      ctui_wm_files_thumb_make(&PIX, src, 1, target, err, sizeof err) == -1 &&
          strstr(err, "missing"),
      "a missing file: %s", err);
  char cmd[PATH_MAX + 64];

  snprintf(cmd, sizeof cmd, "ls '%s' | grep -c tmp > /dev/null", g_root);
  CTUI_TEST_ASSERT(system(cmd) != 0, "no temp files left");
  char **argv =
      ctui_wm_files_thumb_argv_self("/bin/ctui-files", "/a b", 77, "/c/t.png");

  CTUI_TEST_ASSERT(
      argv && !strcmp(argv[0], "/bin/ctui-files") &&
          !strcmp(argv[1], "--thumb") && !strcmp(argv[2], "/a b") &&
          !strcmp(argv[3], "/c/t.png") && !strcmp(argv[4], "77") && !argv[5],
      "SELF --thumb PATH TARGET MTIME");
  ctui_wm_files_thumb_argv_free(argv);
}

static void test_photo_line(void) {
  char out[256];
  CTUI_TEST_ASSERT(
      ctui_wm_files_photo_line(
          "{\"format\":\"jpg\",\"summary\":{\"make\":\"NIKON "
          "CORPORATION\",\"model\":\"Z 6\",\"lens_model\":\"NIKKOR Z 24-70mm "
          "f/4 S\",\"exposure_time\":0.004,\"f_number\":4.0,\"iso\":200,"
          "\"focal_length\":50.0,\"capture_time\":{\"year\":2024,\"month\":5,"
          "\"day\":1,\"hour\":14,\"minute\":32,\"second\":7}},\"tags\":[]}",
          out, sizeof out) == 0 &&
          !strcmp(out, "NIKON Z 6  NIKKOR Z 24-70mm f/4 S  1/250 s  f/4  ISO "
                       "200  50 mm  2024-05-01 14:32"),
      "a photo: %s", out);
  CTUI_TEST_ASSERT(ctui_wm_files_photo_line(
                       "{\"summary\":{\"make\":\"Canon\",\"model\":\"Canon "
                       "EOS R5\",\"exposure_time\":2.5,\"f_number\":5.6}}",
                       out, sizeof out) == 0 &&
                       !strcmp(out, "Canon EOS R5  2.5 s  f/5.6"),
                   "the maker once, long and odd values: %s", out);
  CTUI_TEST_ASSERT(ctui_wm_files_photo_line("{\"summary\":{\"make\":null,"
                                            "\"keywords\":[]}}",
                                            out, sizeof out) == -1 &&
                       ctui_wm_files_photo_line("not json", out, sizeof out) ==
                           -1,
                   "nothing to say, or junk: none");
  char small[12];

  CTUI_TEST_ASSERT(
      ctui_wm_files_photo_line(
          "{\"summary\":{\"model\":\"A long model name\",\"iso\":100}}", small,
          sizeof small) == 0 &&
          strlen(small) == 11,
      "cut to fit: %s", small);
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
  char src[PATH_MAX];
  char cache[PATH_MAX];
  char target[PATH_MAX];
  char found[PATH_MAX];

  snprintf(src, sizeof src, "%s/my pic %%1.png", g_root);
  snprintf(cache, sizeof cache, "%s/thumbnails", g_root);
  char cmd[PATH_MAX * 2];

  snprintf(cmd, sizeof cmd, "magick -size 900x300 gradient:red-blue '%s'", src);
  if (system(cmd) != 0) {
    fprintf(stderr, "no magick: skipping the round trip\n");
    return ctui_test_summary();
  }

  struct stat file_info;
  stat(src, &file_info);
  CTUI_TEST_ASSERT(ctui_wm_files_thumb_find(cache, src, file_info.st_mtime,
                                            found, sizeof found) == -1,
                   "nothing cached yet");
  CTUI_TEST_ASSERT(
      ctui_wm_files_thumb_target(cache, src, target, sizeof target) == 0,
      "a target, its folder made");
  char uri[PATH_MAX * 3];
  char md5[33];
  char want[PATH_MAX + 64];

  ctui_wm_files_uri(src, uri, sizeof uri);
  ctui_wm_md5_hex(uri, strlen(uri), md5);
  snprintf(want, sizeof want, "%s/x-large/%s.png", cache, md5);
  CTUI_TEST_ASSERT(!strcmp(target, want), "named md5(URI).png: %s", target);

  char **argv = ctui_wm_files_thumb_argv(src, 'i', file_info.st_mtime, target);
  pid_t pid;
  int status = -1;

  if (posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ) == 0) {
    waitpid(pid, &status, 0);
  }

  ctui_wm_files_thumb_argv_free(argv);
  CTUI_TEST_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                   "the command ran");
  char text[PATH_MAX * 3];

  CTUI_TEST_ASSERT(
      ctui_wm_files_png_text(target, "Thumb::URI", text, sizeof text) == 0 &&
          !strcmp(text, uri),
      "Thumb::URI kept its %%XX (%s)", text);
  CTUI_TEST_ASSERT(ctui_wm_files_thumb_find(cache, src, file_info.st_mtime,
                                            found, sizeof found) == 0 &&
                       !strcmp(found, target),
                   "found, valid");
  CTUI_TEST_ASSERT(ctui_wm_files_thumb_find(cache, src, file_info.st_mtime + 1,
                                            found, sizeof found) == -1,
                   "a newer file: stale");
  snprintf(cmd, sizeof cmd, "identify -format %%wx%%h '%s' > '%s/dim'", target,
           g_root);
  CTUI_TEST_ASSERT(system(cmd) == 0, "identify");
  snprintf(cmd, sizeof cmd, "%s/dim", g_root);
  FILE *file = fopen(cmd, "r");
  char dim[32] = "";

  if (file) {
    fgets(dim, sizeof dim, file);
    fclose(file);
  }

  CTUI_TEST_ASSERT(!strcmp(dim, "512x171"), "512 px wide: %s", dim);

  test_make();
  test_photo_line();

  char remove_cmd[PATH_MAX + 16];
  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf '%s'", g_root);
  CTUI_TEST_ASSERT(system(remove_cmd) == 0, "cleaned up");

  return ctui_test_summary();
}
