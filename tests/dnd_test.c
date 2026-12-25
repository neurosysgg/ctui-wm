/* apps/files/dnd.c: kitty's drag and drop protocol (OSC 72) as ctui-files
 * speaks it -- drops in (hover answers, the drop, the file list's chunks)
 * and drags out (the offer, the data sent ahead, later requests), against
 * a writer that keeps what we send. */
#define _GNU_SOURCE
#include "files/dnd.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

static CTUI_BUF g_out;
static int g_target_ok = 1;
static char **g_got;
static int g_got_n;
static char g_got_dir[256];

static void capture(const char *text, size_t len, void *ctx) {
  (void)ctx;
  ctui_buf_add(&g_out, text, len);
}

static void out_reset(void) {
  free(g_out.s);
  memset(&g_out, 0, sizeof g_out);
}

static int sent(const char *what) {
  return g_out.s && strstr(g_out.s, what) != NULL;
}

static int target(int x, int y, char *out, size_t cap, void *ctx) {
  (void)ctx;
  (void)x;
  snprintf(out, cap, "/home/me/dir%d", y);

  return g_target_ok ? 0 : -1;
}

static int source(int x, int y, char ***paths, void *ctx) {
  (void)ctx;
  (void)x;

  if (y != 4) {
    return 0;
  }

  *paths = calloc(1, sizeof **paths);
  (*paths)[0] = strdup("/tmp/x y");
  return 1;
}

static void dropped(char **paths, int count, const char *dir, void *ctx) {
  (void)ctx;
  g_got = calloc((size_t)count, sizeof *g_got);

  for (int i = 0; i < count; i++) {
    g_got[i] = strdup(paths[i]);
  }

  g_got_n = count;
  snprintf(g_got_dir, sizeof g_got_dir, "%s", dir);
}

/* base64 as we send it: no '=' padding (kitty takes it only at the very
 * end, and our last chunk is an empty one) */
static char *b64(const char *text) {
  size_t text_len = strlen(text);
  char *out = malloc(ctui_util_base64_len(text_len) + 1);
  size_t len = ctui_util_base64_encode((const unsigned char *)text, text_len,
                                       out, ctui_util_base64_len(text_len) + 1);

  while (len && out[len - 1] == '=') {
    out[--len] = '\0';
  }

  return out;
}

int main(void) {
  ctui_log_init(E_ERR);
  CTUI_WM_FILES_DND dnd = {
      .target = target, .source = source, .dropped = dropped, .write = capture};

  CTUI_TEST_ASSERT(
      ctui_wm_files_dnd_osc(&dnd, "t=m:x=1:y=1;text/uri-list") == 0 && !g_out.s,
      "off: nothing is answered");
  ctui_wm_files_dnd_enable(&dnd, 1);
  CTUI_TEST_ASSERT(sent("\x1b]72;t=a;text/uri-list\x1b\\") &&
                       sent("\x1b]72;t=o:x=1\x1b\\"),
                   "on: we take text/uri-list drops and offer drags");

  /* --- a drop --- */
  out_reset();
  ctui_wm_files_dnd_osc(&dnd, "t=m:x=3:y=2:X=30:Y=40:o=3;text/plain "
                              "text/uri-list");
  CTUI_TEST_ASSERT(sent("\x1b]72;t=m:o=1;text/uri-list\x1b\\"),
                   "a drag over a folder: we'd copy its uri-list");
  out_reset();
  ctui_wm_files_dnd_osc(&dnd, "t=m:x=4:y=2:X=40:Y=40:o=3");
  CTUI_TEST_ASSERT(!g_out.s, "moving on, same answer: not repeated");
  g_target_ok = 0;
  ctui_wm_files_dnd_osc(&dnd, "t=m:x=4:y=9:X=40:Y=90:o=3");
  CTUI_TEST_ASSERT(sent("\x1b]72;t=m\x1b\\"),
                   "over something that takes nothing: refused");
  g_target_ok = 1;
  out_reset();
  ctui_wm_files_dnd_osc(&dnd, "t=m:x=-1:y=-1");
  ctui_wm_files_dnd_osc(&dnd, "t=m:x=1:y=1:o=3;text/plain");
  CTUI_TEST_ASSERT(sent("\x1b]72;t=m\x1b\\"),
                   "after leaving, a new drag without a uri-list: refused");

  out_reset();
  ctui_wm_files_dnd_osc(&dnd, "t=M:x=3:y=5:o=3;text/plain text/uri-list");
  CTUI_TEST_ASSERT(sent("\x1b]72;t=r:x=2\x1b\\"),
                   "the drop: its uri-list asked for by 1-based index");
  char *enc = b64("# a comment\r\nfile:///tmp/a%20b\r\nfile:///tmp/c\r\n");
  size_t cut = strlen(enc) / 8 * 4; /* a chunk boundary inside it */
  char chunk[512];

  snprintf(chunk, sizeof chunk, "t=r:x=2:m=1;%.*s", (int)cut, enc);
  ctui_wm_files_dnd_osc(&dnd, chunk);
  snprintf(chunk, sizeof chunk, "t=r:x=2:m=1;%s", enc + cut);
  ctui_wm_files_dnd_osc(&dnd, chunk);
  free(enc);
  CTUI_TEST_ASSERT(!g_got_n, "chunks collect until the end");
  out_reset();
  CTUI_TEST_ASSERT(
      ctui_wm_files_dnd_osc(&dnd, "t=r:x=2:m=0") == 1 && g_got_n == 2 &&
          !strcmp(g_got[0], "/tmp/a b") && !strcmp(g_got[1], "/tmp/c") &&
          !strcmp(g_got_dir, "/home/me/dir5") && sent("\x1b]72;t=r:o=1\x1b\\"),
      "the end: the files (decoded) for the folder under the "
      "drop, and the drop marked done");

  for (int i = 0; i < g_got_n; i++) {
    free(g_got[i]);
  }

  free(g_got);
  g_got_n = 0;
  out_reset();
  ctui_wm_files_dnd_osc(&dnd, "t=r:x=2:m=0");
  CTUI_TEST_ASSERT(!g_got_n && !g_out.s, "a late chunk: ignored");

  g_target_ok = 0;
  ctui_wm_files_dnd_osc(&dnd, "t=M:x=3:y=5:o=3;text/uri-list");
  CTUI_TEST_ASSERT(sent("\x1b]72;t=r\x1b\\") && !sent("t=r:x="),
                   "a drop where nothing goes: declined at once");
  g_target_ok = 1;

  /* --- a drag --- */
  out_reset();
  ctui_wm_files_dnd_osc(&dnd, "t=o:x=2:y=7:X=20:Y=70");
  CTUI_TEST_ASSERT(!g_out.s, "a gesture over no file: no drag");
  ctui_wm_files_dnd_osc(&dnd, "t=o:x=2:y=4:X=20:Y=40");
  char *uri = b64("file:///tmp/x%20y\r\n");
  char *text = b64("/tmp/x y");
  char want[256];
  snprintf(want, sizeof want, "\x1b]72;t=p:m=1;%s\x1b\\", uri);
  int has_uri = sent(want);
  snprintf(want, sizeof want, "\x1b]72;t=p:m=1:x=1;%s\x1b\\", text);
  int has_text = sent(want);

  CTUI_TEST_ASSERT(!strstr(g_out.s, "=\x1b\\"),
                   "no chunk ends in base64 padding");
  CTUI_TEST_ASSERT(sent("\x1b]72;t=o:o=1;text/uri-list text/plain\x1b\\") &&
                       has_uri && sent("\x1b]72;t=p\x1b\\") && has_text &&
                       sent("t=p:m=1:o=1024:x=-1:X=1:Y=1;") &&
                       sent("\x1b]72;t=P:x=-1\x1b\\") &&
                       strstr(g_out.s, "t=o:o=1") < strstr(g_out.s, "t=P:x=-1"),
                   "a gesture on a file: offered (copy), both texts sent "
                   "ahead, a text icon, then started");
  out_reset();
  ctui_wm_files_dnd_osc(&dnd, "t=E;OK");
  ctui_wm_files_dnd_osc(&dnd, "t=e:x=5:y=0");
  snprintf(want, sizeof want, "\x1b]72;t=e:m=1;%s\x1b\\", uri);
  CTUI_TEST_ASSERT(sent(want) && sent("\x1b]72;t=e\x1b\\"),
                   "asked for the uri-list again: sent again");
  out_reset();
  ctui_wm_files_dnd_osc(&dnd, "t=e:x=5:y=7");
  CTUI_TEST_ASSERT(sent("\x1b]72;t=E:y=7;ENOENT\x1b\\"),
                   "a type we never offered: ENOENT");
  ctui_wm_files_dnd_osc(&dnd, "t=e:x=4:y=0");
  out_reset();
  ctui_wm_files_dnd_osc(&dnd, "t=e:x=5:y=0");
  CTUI_TEST_ASSERT(sent("ENOENT"), "after the drag finished: nothing to give");
  free(uri);
  free(text);

  /* --- the pieces --- */
  long value;
  CTUI_TEST_ASSERT(
      ctui_wm_files_dnd_key("t=m:x=12:y=-1", 't', &value) == 0 &&
          value == 'm' &&
          ctui_wm_files_dnd_key("t=m:x=12:y=-1", 'x', &value) == 0 &&
          value == 12 &&
          ctui_wm_files_dnd_key("t=m:x=12:y=-1", 'y', &value) == 0 &&
          value == -1 && ctui_wm_files_dnd_key("t=m:x=12", 'o', &value) == -1,
      "metadata keys: letters, numbers, absent ones");

  char dec[32];
  size_t len = ctui_wm_files_b64_decode("aGVsbG8", 7, dec);

  CTUI_TEST_ASSERT(len == 5 && !memcmp(dec, "hello", 5),
                   "base64 without its padding");
  len = ctui_wm_files_b64_decode("aGVs\nbG8=", 9, dec);
  CTUI_TEST_ASSERT(len == 5 && !memcmp(dec, "hello", 5),
                   "... with padding and a line break");

  out_reset();
  ctui_wm_files_dnd_enable(&dnd, 0);
  CTUI_TEST_ASSERT(sent("\x1b]72;t=A\x1b\\") && sent("\x1b]72;t=o:x=2\x1b\\"),
                   "off again: no drops, no drags");
  out_reset();
  ctui_wm_files_dnd_free(&dnd);
  ctui_log_shutdown();

  return ctui_test_summary();
}
