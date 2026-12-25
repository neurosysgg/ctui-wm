/* poll is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/kittyconf.h"

#include "base/spawn.h"
#include "json/json.h"

#include "ctui.h"

#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define KITTY_CONF_TIMEOUT_MS 5000

/* the lines as a JSON array on stdin; out, per line, kitty's complaints:
 * the exceptions parse_config() collects in accumulate_bad_lines, and
 * what parse_line() only logs ("Ignoring unknown config key") */
static const char SCRIPT[] =
    "import sys, json\n"
    "import kitty.conf.utils as cu\n"
    "from kitty.config import parse_config\n"
    "out = []\n"
    "for line in json.load(sys.stdin):\n"
    "    msgs = []\n"
    "    cu.log_error = lambda *a, m=msgs, **k: m.append(' '.join(map(str, "
    "a)))\n"
    "    bad = []\n"
    "    parse_config([line], accumulate_bad_lines=bad)\n"
    "    out.append([str(b.exception) for b in bad] + msgs)\n"
    "print(json.dumps(out))\n";

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

/* everything p writes to its stdout, until EOF or the deadline; 0 on EOF */
static int read_all(int fd, CTUI_BUF *out_buf, long deadline) {
  char buf[4096];
  for (;;) {
    long left = deadline - now_ms();
    if (left <= 0) {
      return -1;
    }

    struct pollfd poll_fd = {.fd = fd, .events = POLLIN};
    int ready = poll(&poll_fd, 1, (int)left);

    if (ready < 0 && errno == EINTR) {
      continue;
    }

    if (ready <= 0) {
      return -1;
    }

    ssize_t got = read(fd, buf, sizeof buf);
    if (got == 0) {
      return 0;
    }

    if (got < 0 && errno != EINTR && errno != EAGAIN) {
      return -1;
    }

    if (got > 0) {
      ctui_buf_add(out_buf, buf, (size_t)got);
    }
  }
}

int ctui_wm_kitty_conf_check(const char *const *lines, int total, char **why) {
  for (int i = 0; i < total; i++) {
    why[i] = NULL;
  }

  CTUI_BUF in = {0};
  ctui_buf_add(&in, "[", 1);

  for (int i = 0; i < total; i++) {
    if (i) {
      ctui_buf_add(&in, ",", 1);
    }

    ctui_json_quote(&in, lines[i]);
  }

  ctui_buf_add(&in, "]", 1);

  const char *argv[] = {"kitty", "+runpy", SCRIPT, NULL};
  CTUI_WM_SPAWN spawn = {.argv = argv,
                         .in = CTUI_WM_SPAWN_PIPE,
                         .out = CTUI_WM_SPAWN_PIPE,
                         .flags = CTUI_WM_SPAWN_GROUP};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:KITTY] - can't run kitty to check options: %s\n",
              strerror(errno));
    free(in.s);
    return -1;
  }

  /* a few hundred bytes: the pipe takes them without blocking */
  ssize_t w = write(proc.in, in.s, in.len);
  close(proc.in);
  proc.in = -1;
  free(in.s);

  CTUI_BUF out = {0};
  int rc = w == (ssize_t)in.len
               ? read_all(proc.out, &out, now_ms() + KITTY_CONF_TIMEOUT_MS)
               : -1;
  int status = ctui_wm_spawn_wait(&proc, 0);
  CTUI_JSON *doc = NULL;
  char err[128];

  if (rc == 0 && status == 0 && out.s) {
    doc = ctui_json_parse(out.s, err, sizeof err);
  }

  if (doc == NULL || doc->type != CTUI_JSON_ARRAY || doc->count != total) {
    ctui_logf(E_WRN,
              "[CTUI_WM:KITTY] - kitty didn't check the options (exit %d): "
              "%.200s\n",
              status, out.s ? out.s : "no output");
    ctui_json_free(doc);
    free(out.s);

    return -1;
  }

  for (int i = 0; i < total; i++) {
    const CTUI_JSON *msgs = &doc->items[i];
    if (msgs->type == CTUI_JSON_ARRAY && msgs->count > 0) {
      const char *value = ctui_json_str(&msgs->items[0], "?");
      why[i] = strdup(value);
    }
  }

  ctui_json_free(doc);
  free(out.s);
  return 0;
}

/* --- the theme's colours --- */

static const char PALETTE_PY[] =
    "from kitty.cli import create_default_opts\n"
    "o = create_default_opts()\n"
    "for n in ['color%d' % i for i in range(16)] + ['foreground', "
    "'background']:\n"
    "    c = getattr(o, n)\n"
    "    print('#%02x%02x%02x' % (c.red, c.green, c.blue))\n";

static int hex(char ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

int ctui_wm_kitty_palette_parse(const char *out, size_t len,
                                uint32_t pal[CTUI_WM_KITTY_COLOURS]) {
  uint32_t palette[CTUI_WM_KITTY_COLOURS];
  size_t at = 0;

  for (int i = 0; i < CTUI_WM_KITTY_COLOURS; i++) {
    if (len - at < 8 || out[at] != '#' || out[at + 7] != '\n') {
      return -1;
    }

    uint32_t value = 0;
    for (int k = 1; k <= 6; k++) {
      int number = hex(out[at + k]);
      if (number < 0) {
        return -1;
      }

      value = value << 4 | (uint32_t)number;
    }

    palette[i] = value;
    at += 8;
  }

  if (at != len) {
    return -1;
  }

  memcpy(pal, palette, sizeof palette);
  return 0;
}

int ctui_wm_kitty_palette(uint32_t pal[CTUI_WM_KITTY_COLOURS]) {
  const char *argv[] = {"kitty", "+runpy", PALETTE_PY, NULL};
  CTUI_WM_SPAWN spawn = {
      .argv = argv, .out = CTUI_WM_SPAWN_PIPE, .flags = CTUI_WM_SPAWN_GROUP};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:KITTY] - can't run kitty for its colours: %s\n",
              strerror(errno));
    return -1;
  }

  CTUI_BUF out = {0};
  int rc = read_all(proc.out, &out, now_ms() + KITTY_CONF_TIMEOUT_MS);
  /* its stdout closed is not quite its exit: a moment for that */
  int status = ctui_wm_spawn_wait(&proc, rc == 0 ? 1000 : 0);

  rc = rc == 0 && status == 0 && out.s
           ? ctui_wm_kitty_palette_parse(out.s, out.len, pal)
           : -1;
  if (rc != 0) {
    ctui_logf(E_WRN,
              "[CTUI_WM:KITTY] - no colours from kitty (exit %d): %.200s\n",
              status, out.s ? out.s : "no output");
  }

  free(out.s);
  return rc;
}
