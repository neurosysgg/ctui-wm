/* ctui-term's drag and drop (apps/term/termdnd.c, osc72.c): kitty's OSC 72
 * taken out of a pane's output, and the protocol between the panes and a
 * fake host -- a drag over the window and dropped, data read from a pipe
 * to the pane in chunks; a pane's drag from the gesture to the data
 * written into the host's pipes; the queue when a pty is full. No
 * libghostty, no window. */
#define _GNU_SOURCE /* pipe2 */

#include "term/osc72.h"
#include "term/termdnd.h"

#include "ctui.h"
#include "ctui_test.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --- the filter --- */

static char rest[1024], codes[4][256];
static size_t nrest;
static int ncodes;

static void f_out(void *ctx, const uint8_t *bytes, size_t len) {
  (void)ctx;
  memcpy(rest + nrest, bytes, len);
  nrest += len;
  rest[nrest] = '\0';
}

static void f_code(void *ctx, const char *body, size_t len) {
  (void)ctx;
  if (ncodes < 4) {
    snprintf(codes[ncodes], sizeof codes[0], "%.*s", (int)len, body);
  }

  ncodes++;
}

static void filter(const char *text, size_t cut) {
  static CTUI_WM_TERM_OSC72 st;
  memset(&st, 0, sizeof st);
  nrest = 0;
  rest[0] = '\0';
  ncodes = 0;
  size_t len = strlen(text);

  /* fed in pieces of cut bytes (0: whole) */
  for (size_t at = 0; at < len;) {
    size_t chunk_len = cut && len - at > cut ? cut : len - at;
    ctui_wm_term_osc72(&st, (const uint8_t *)text + at, chunk_len, f_out,
                       f_code, NULL);
    at += chunk_len;
  }
}

static void test_filter(void) {
  const char *in = "a\x1b[31mb\x1b]72;t=a;text/uri-list\x1b\\c\x1b]7;file:"
                   "//x\x07"
                   "d\x1b]72;t=q:i=3\x07"
                   "e\x1b]2;title\x1b\\";
  const char *want_rest = "a\x1b[31mbc\x1b]7;file://x\x07"
                          "de\x1b]2;title\x1b\\";
  int ok = 1;

  for (size_t cut = 0; cut < 9; cut++) {
    filter(in, cut);
    ok &= !strcmp(rest, want_rest) && ncodes == 2 &&
          !strcmp(codes[0], "t=a;text/uri-list") &&
          !strcmp(codes[1], "t=q:i=3");
  }

  CTUI_TEST_ASSERT(ok,
                   "OSC 72 taken out whole (ST or BEL), the rest as it was, "
                   "cut anywhere (%s | %s)",
                   rest, codes[0]);
  filter("\x1b]7\x1b]72;t=A\x1b\\\x1b]72x", 0);
  CTUI_TEST_ASSERT(!strcmp(rest, "\x1b]7\x1b]72x") && ncodes == 1 &&
                       !strcmp(codes[0], "t=A"),
                   "a lead that stops matching goes on as it was");
  filter("\x1b]72;t=m\x1b[1m", 0);
  CTUI_TEST_ASSERT(ncodes == 1 && !strcmp(codes[0], "t=m") &&
                       !strcmp(rest, "\x1b[1m"),
                   "an ESC that isn't ST ends the code and starts its own");
  char big[CTUI_WM_TERM_OSC72_MAX + 64];

  memcpy(big, "\x1b]72;", 5);
  memset(big + 5, 'x', sizeof big - 5 - 8);
  memcpy(big + sizeof big - 8, "\x1b\\ok", 5);
  filter(big, 1000);
  CTUI_TEST_ASSERT(ncodes == 0 && !strcmp(rest, "ok"),
                   "a code past the limit: dropped, the rest kept");
}

/* --- the protocol against a fake host --- */

#define PANES 3
static char pane_out[PANES][16384];
static size_t pane_len[PANES];
static long pty_room[PANES]; /* bytes a pty takes before it's full; -1 all */
static int writable[PANES];
static CTUI_LINK_DND host_m[32];
static char host_mimes[32][256];
static int nhost;
static int watched_fd = -1;
static unsigned watched_ev;
static int lost;

static long t_to_pane(void *ctx, int pane, const char *buf, size_t len) {
  (void)ctx;
  long take = pty_room[pane] < 0             ? (long)len
              : (size_t)pty_room[pane] < len ? pty_room[pane]
                                             : (long)len;

  if (pty_room[pane] >= 0) {
    pty_room[pane] -= take;
  }

  memcpy(pane_out[pane] + pane_len[pane], buf, (size_t)take);
  pane_len[pane] += (size_t)take;
  pane_out[pane][pane_len[pane]] = '\0';

  return take;
}

static void t_writable(void *ctx, int pane, int on) {
  (void)ctx;
  writable[pane] = on;
}

static int t_host(void *ctx, const CTUI_LINK_DND *dnd, const char *mimes) {
  (void)ctx;
  if (nhost < 32) {
    host_m[nhost] = *dnd;
    snprintf(host_mimes[nhost], sizeof host_mimes[0], "%s", mimes);
  }

  nhost++;
  return 0;
}

/* pane 1 the cols 0-39, pane 2 40-79, both from row 1 (a strip above) */
static int t_locate(void *ctx, int row, int col, int px, int py,
                    CTUI_WM_TERM_DND_AT *at) {
  (void)ctx;
  if (row < 1 || col < 0 || col >= 80) {
    return -1;
  }

  at->pane = col < 40 ? 1 : 2;
  at->row = row - 1;
  at->col = col % 40;
  at->px = px - (col < 40 ? 0 : 400);
  at->py = py - 20;

  return 0;
}

static void t_watch(void *ctx, int fd, unsigned events) {
  (void)ctx;
  watched_fd = events ? fd : -1;
  watched_ev = events;
}

static void t_lost(void *ctx) {
  (void)ctx;
  lost++;
}

static const CTUI_WM_TERM_DND_OPS OPS = {.to_pane = t_to_pane,
                                         .pane_writable = t_writable,
                                         .host = t_host,
                                         .locate = t_locate,
                                         .watch = t_watch,
                                         .grab_lost = t_lost};

static void clear_out(void) {
  for (int i = 0; i < PANES; i++) {
    pane_len[i] = 0;
    pane_out[i][0] = '\0';
    pty_room[i] = -1;
  }

  nhost = 0;
}

static void say(CTUI_WM_TERM_DND *dnd, int pane, const char *body) {
  ctui_wm_term_dnd_code(dnd, pane, body, strlen(body));
}

static void host(CTUI_WM_TERM_DND *dnd, uint32_t kind, int row, int col,
                 const char *mimes, int fd) {
  CTUI_LINK_DND link_dnd = {.kind = kind,
                            .actions = 3,
                            .row = row,
                            .col = col,
                            .px = col * 10 + 3,
                            .py = row * 20 + 5};
  ctui_wm_term_dnd_host(dnd, &link_dnd, mimes ? mimes : "", fd);
}

/* the payloads of pane's t=r:x=idx codes, base64-decoded, joined */
static size_t decoded(const char *out, const char *lead, char *got,
                      size_t cap) {
  size_t count = 0;
  unsigned acc = 0;
  int bits = 0;
  size_t len = strlen(lead);

  for (const char *cur = out; (cur = strstr(cur, lead));) {
    cur += len;
    const char *end = strstr(cur, "\x1b\\");
    const char *semi = memchr(cur, ';', (size_t)(end - cur));

    for (const char *c = semi ? semi + 1 : end; c < end; c++) {
      const char *ALPHABET =
          "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
      const char *found_at = strchr(ALPHABET, *c);

      if (!found_at || *c == '\0') {
        continue;
      }

      acc = acc << 6 | (unsigned)(found_at - ALPHABET);
      bits += 6;

      if (bits >= 8 && count < cap - 1) {
        bits -= 8;
        got[count++] = (char)(acc >> bits & 0xff);
      }
    }

    cur = end;
  }

  got[count] = '\0';
  return count;
}

static void test_drop(void) {
  clear_out();
  CTUI_WM_TERM_DND *dnd = ctui_wm_term_dnd_new(&OPS);

  say(dnd, 1, "t=a:i=4;text/uri-list");
  host(dnd, CTUI_LINK_DND_CAN, 0, 0, NULL, -1);
  CTUI_TEST_ASSERT(ctui_wm_term_dnd_accepts(dnd, 1) &&
                       !ctui_wm_term_dnd_accepts(dnd, 2),
                   "t=a: pane 1 takes drops");
  host(dnd, CTUI_LINK_DND_ENTER, 3, 5, "text/uri-list text/plain", -1);
  CTUI_TEST_ASSERT(!strcmp(pane_out[1], "\x1b]72;t=m:x=5:y=2:X=53:Y=45:o=3:"
                                        "i=4;text/uri-list text/plain\x1b\\"),
                   "the drag over pane 1: its cell, pixels, actions, types, "
                   "its i (%s)",
                   pane_out[1] + 1);
  CTUI_TEST_ASSERT(nhost == 1 && host_m[0].kind == CTUI_LINK_DND_ACCEPT &&
                       host_m[0].action == 0,
                   "the host told it's not taken until the pane says");
  say(dnd, 1, "t=m:o=1;text/uri-list");
  CTUI_TEST_ASSERT(nhost == 2 && host_m[1].action == 1 &&
                       !strcmp(host_mimes[1], "text/uri-list"),
                   "the pane's answer: the host's accept (%s)", host_mimes[1]);
  clear_out();
  host(dnd, CTUI_LINK_DND_MOTION, 3, 5, NULL, -1);
  host(dnd, CTUI_LINK_DND_MOTION, 3, 6, NULL, -1);
  CTUI_TEST_ASSERT(
      !strcmp(pane_out[1], "\x1b]72;t=m:x=6:y=2:X=63:Y=45:o=3:i=4\x1b\\"),
      "a motion in the same cell: nothing; another: no types");
  clear_out();
  host(dnd, CTUI_LINK_DND_MOTION, 3, 45, NULL, -1);
  CTUI_TEST_ASSERT(strstr(pane_out[1], "t=m:x=-1:y=-1") && !pane_len[2] &&
                       nhost == 1 && host_m[0].action == 0,
                   "over pane 2 (no t=a): pane 1 told it left, the host "
                   "refused");
  say(dnd, 1, "t=r:x=1");
  CTUI_TEST_ASSERT(strstr(pane_out[1], "t=R:x=1:i=4;EPERM"),
                   "data asked before a drop: EPERM");
  clear_out();
  host(dnd, CTUI_LINK_DND_MOTION, 3, 7, NULL, -1);
  CTUI_TEST_ASSERT(strstr(pane_out[1], ";text/uri-list text/plain"),
                   "back over pane 1: its types again");
  say(dnd, 1, "t=m:o=1;text/uri-list");
  clear_out();
  host(dnd, CTUI_LINK_DND_DROP, 3, 7, "text/uri-list text/plain", -1);
  CTUI_TEST_ASSERT(!strcmp(pane_out[1], "\x1b]72;t=M:x=7:y=2:X=73:Y=45:o=3:"
                                        "i=4;text/uri-list text/plain\x1b\\"),
                   "the drop: t=M with every type (%s)", pane_out[1] + 1);
  say(dnd, 1, "t=r:x=1");
  CTUI_TEST_ASSERT(nhost == 1 && host_m[0].kind == CTUI_LINK_DND_RECEIVE &&
                       host_m[0].tag == 1 &&
                       !strcmp(host_mimes[0], "text/uri-list"),
                   "t=r:x=1: the host asked for text/uri-list");
  int pipe_fds[2];
  CTUI_TEST_ASSERT(pipe2(pipe_fds, O_NONBLOCK) == 0, "a pipe");
  char list[6000];

  for (size_t i = 0; i < sizeof list - 1; i++) {
    list[i] = (char)('a' + i % 26);
  }

  list[sizeof list - 1] = '\0';
  CTUI_TEST_ASSERT(write(pipe_fds[1], list, strlen(list)) == (long)strlen(list),
                   "the data in the pipe");
  close(pipe_fds[1]);
  CTUI_LINK_DND data = {.kind = CTUI_LINK_DND_DATA, .tag = 1};

  ctui_wm_term_dnd_host(dnd, &data, "text/uri-list", pipe_fds[0]);
  CTUI_TEST_ASSERT(watched_fd == pipe_fds[0] && watched_ev == CTUI_IO_READ,
                   "the pipe watched for reading");
  clear_out();

  for (int i = 0; i < 8 && watched_fd >= 0; i++) {
    ctui_wm_term_dnd_ready(dnd, pipe_fds[0]);
  }

  char got[8000];
  size_t got_len = decoded(pane_out[1], "\x1b]72;t=r:x=1", got, sizeof got);
  const char *last = strstr(pane_out[1], "\x1b]72;t=r:x=1:i=4\x1b\\");
  CTUI_TEST_ASSERT(got_len == strlen(list) && !strcmp(got, list) && last &&
                       last[strlen("\x1b]72;t=r:x=1:i=4\x1b\\")] == '\0' &&
                       watched_fd < 0,
                   "the data in m=1 chunks, then the empty m=0 one; the "
                   "pipe let go (%zu of %zu)",
                   got_len, strlen(list));
  long longest = 0;

  for (const char *c = pane_out[1]; (c = strstr(c, "\x1b]72;"));) {
    const char *end = strstr(c, "\x1b\\");
    const char *semi = memchr(c + 5, ';', (size_t)(end - c - 5));

    longest = semi && end - semi - 1 > longest ? end - semi - 1 : longest;
    c = end;
  }

  CTUI_TEST_ASSERT(longest > 0 && longest <= 4096,
                   "no chunk past 4096 bytes encoded (%ld)", longest);
  clear_out();
  say(dnd, 1, "t=r:o=1");
  CTUI_TEST_ASSERT(nhost == 1 && host_m[0].kind == CTUI_LINK_DND_FINISH &&
                       host_m[0].action == 1,
                   "t=r:o=1: the host's finish, copied");
  say(dnd, 1, "t=r:x=1:y=2");
  CTUI_TEST_ASSERT(strstr(pane_out[1], "t=R:x=1:y=2:i=4;EINVAL"),
                   "a remote file's request: EINVAL (local only)");
  clear_out();
  say(dnd, 1, "t=q:i=7");
  CTUI_TEST_ASSERT(!strcmp(pane_out[1], "\x1b]72;t=q:i=7\x1b\\"),
                   "t=q answered, its i echoed");
  ctui_wm_term_dnd_free(dnd);
}

static void test_drag(void) {
  clear_out();
  CTUI_WM_TERM_DND *dnd = ctui_wm_term_dnd_new(&OPS);
  say(dnd, 2, "t=o:x=1");
  CTUI_WM_TERM_DND_AT at = {.pane = 2, .row = 1, .col = 3, .px = 30, .py = 25};

  ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_PRESS, &at, 430, 45);
  CTUI_TEST_ASSERT(
      ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_MOTION, &at, 460, 45) == 0,
      "no host that does it: no gesture");
  host(dnd, CTUI_LINK_DND_CAN, 0, 0, NULL, -1);
  ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_PRESS, &at, 430, 45);
  CTUI_TEST_ASSERT(
      ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_MOTION, &at, 434, 47) == 0,
      "moved less than the threshold: not yet");
  at.col = 4;
  CTUI_TEST_ASSERT(
      ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_MOTION, &at, 445, 45) == 1 &&
          !strcmp(pane_out[2], "\x1b]72;t=o:x=3:y=1:X=30:Y=25"
                               "\x1b\\"),
      "past it: t=o to the pane, where it started (%s)", pane_out[2] + 1);
  CTUI_TEST_ASSERT(
      ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_MOTION, &at, 480, 45) == 0,
      "once a press");
  clear_out();
  say(dnd, 2, "t=o:o=1;text/uri-list text/plain");
  say(dnd, 2, "t=p:x=0:m=1;ZmlsZTovLy9h");
  say(dnd, 2, "t=p:x=0");
  say(dnd, 2, "t=p:x=-1:X=1:Y=1:o=1024:m=1;8J+ThCBh");
  say(dnd, 2, "t=p:x=-1");
  say(dnd, 2, "t=P:x=-1");
  CTUI_TEST_ASSERT(nhost == 1 && host_m[0].kind == CTUI_LINK_DND_START &&
                       host_m[0].actions == 1 &&
                       !strcmp(host_mimes[0], "text/uri-list text/plain") &&
                       !pane_len[2],
                   "types, data ahead, a picture, t=P:x=-1: the host's START "
                   "(%s)",
                   host_mimes[0]);
  host(dnd, CTUI_LINK_DND_S_STARTED, 0, 0, NULL, -1);
  CTUI_TEST_ASSERT(!strcmp(pane_out[2], "\x1b]72;t=E;OK\x1b\\") && lost == 1,
                   "on: t=E OK, the window's press let go");
  int pipe_fds[2];

  pipe2(pipe_fds, O_NONBLOCK);
  host(dnd, CTUI_LINK_DND_SEND, 0, 0, "text/uri-list", pipe_fds[1]);
  CTUI_TEST_ASSERT(watched_fd == pipe_fds[1] && watched_ev == CTUI_IO_WRITE,
                   "sent ahead: the pipe watched for writing");
  ctui_wm_term_dnd_ready(dnd, pipe_fds[1]);
  char got[64] = "";
  long got_len = read(pipe_fds[0], got, sizeof got - 1);

  got[got_len > 0 ? got_len : 0] = '\0';
  CTUI_TEST_ASSERT(!strcmp(got, "file:///a") && watched_fd < 0 &&
                       read(pipe_fds[0], got, 1) == 0,
                   "the data written, the pipe closed (%s)", got);
  close(pipe_fds[0]);
  clear_out();
  pipe2(pipe_fds, O_NONBLOCK);
  host(dnd, CTUI_LINK_DND_SEND, 0, 0, "text/plain", pipe_fds[1]);
  CTUI_TEST_ASSERT(!strcmp(pane_out[2], "\x1b]72;t=e:x=5:y=1\x1b\\"),
                   "not sent ahead: asked of the program");
  say(dnd, 2, "t=e:y=1:m=1;L2E");
  say(dnd, 2, "t=e:y=1");
  ctui_wm_term_dnd_ready(dnd, pipe_fds[1]);
  got_len = read(pipe_fds[0], got, sizeof got - 1);
  got[got_len > 0 ? got_len : 0] = '\0';
  CTUI_TEST_ASSERT(!strcmp(got, "/a"), "its answer into the pipe (%s)", got);
  close(pipe_fds[0]);
  clear_out();
  host(dnd, CTUI_LINK_DND_S_TARGET, 0, 0, "text/plain", -1);
  host(dnd, CTUI_LINK_DND_S_ACTION, 0, 0, NULL, -1);
  host(dnd, CTUI_LINK_DND_S_DROPPED, 0, 0, NULL, -1);
  host(dnd, CTUI_LINK_DND_S_FINISHED, 0, 0, NULL, -1);
  CTUI_TEST_ASSERT(!strcmp(pane_out[2], "\x1b]72;t=e:x=1:y=1\x1b\\"
                                        "\x1b]72;t=e:x=2:o=3\x1b\\"
                                        "\x1b]72;t=e:x=3\x1b\\"
                                        "\x1b]72;t=e:x=4:y=0\x1b\\"),
                   "its events: taken as text/plain, the action, dropped, "
                   "finished");
  /* the button up before the drag could start: EPERM */
  clear_out();
  ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_PRESS, &at, 430, 45);
  ctui_wm_term_dnd_mouse(dnd, CTUI_MOUSE_MOTION, &at, 460, 45);
  say(dnd, 2, "t=o:o=1;text/plain");
  say(dnd, 2, "t=P:x=-1");
  host(dnd, CTUI_LINK_DND_S_CANCELLED, 0, 0, NULL, -1);
  CTUI_TEST_ASSERT(strstr(pane_out[2], "\x1b]72;t=E;EPERM\x1b\\"),
                   "a START the host couldn't: t=E EPERM");
  clear_out();
  say(dnd, 2, "t=P:x=-1");
  CTUI_TEST_ASSERT(strstr(pane_out[2], "t=E;EINVAL"),
                   "t=P with no drag being built: EINVAL");
  ctui_wm_term_dnd_free(dnd);
}

static void test_queue(void) {
  clear_out();
  CTUI_WM_TERM_DND *dnd = ctui_wm_term_dnd_new(&OPS);

  say(dnd, 1, "t=a");
  host(dnd, CTUI_LINK_DND_CAN, 0, 0, NULL, -1);
  pty_room[1] = 10;
  host(dnd, CTUI_LINK_DND_ENTER, 3, 5, "text/plain", -1);
  CTUI_TEST_ASSERT(pane_len[1] == 10 && writable[1] &&
                       ctui_wm_term_dnd_pending(dnd, 1) > 0,
                   "a full pty: the rest queued, its pty watched");
  CTUI_TEST_ASSERT(ctui_wm_term_dnd_write(dnd, 1, "key", 3) == 1 &&
                       ctui_wm_term_dnd_write(dnd, 2, "key", 3) == 0,
                   "the pane's keys behind the queue; another pane's not");
  pty_room[1] = -1;
  ctui_wm_term_dnd_pane_writable(dnd, 1);
  CTUI_TEST_ASSERT(!writable[1] && ctui_wm_term_dnd_pending(dnd, 1) == 0 &&
                       !strcmp(pane_out[1], "\x1b]72;t=m:x=5:y=2:X=53:Y=45:"
                                            "o=3;text/plain\x1b\\key"),
                   "writable: the code whole, then the keys (%s)",
                   pane_out[1] + 1);
  host(dnd, CTUI_LINK_DND_DROP, 3, 5, "text/plain", -1);
  CTUI_TEST_ASSERT(host_m[nhost - 1].kind == CTUI_LINK_DND_FINISH &&
                       host_m[nhost - 1].action == 0,
                   "dropped on a pane that never answered: refused");
  ctui_wm_term_dnd_pane_gone(dnd, 1);
  CTUI_TEST_ASSERT(!ctui_wm_term_dnd_accepts(dnd, 1), "a pane gone: forgotten");
  ctui_wm_term_dnd_free(dnd);
}

int main(void) {
  test_filter();
  test_drop();
  test_drag();
  test_queue();

  return ctui_test_summary();
}
