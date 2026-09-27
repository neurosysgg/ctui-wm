/* poll is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/kittyconf.h"

#include "base/json.h"
#include "base/spawn.h"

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
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* everything p writes to its stdout, until EOF or the deadline; 0 on EOF */
static int read_all(int fd, CTUI_WM_BUF *b, long deadline) {
  char buf[4096];
  for (;;) {
    long left = deadline - now_ms();
    if (left <= 0) {
      return -1;
    }
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    int r = poll(&pfd, 1, (int)left);
    if (r < 0 && errno == EINTR) {
      continue;
    }
    if (r <= 0) {
      return -1;
    }
    ssize_t n = read(fd, buf, sizeof buf);
    if (n == 0) {
      return 0;
    }
    if (n < 0 && errno != EINTR && errno != EAGAIN) {
      return -1;
    }
    if (n > 0) {
      ctui_wm_buf_add(b, buf, (size_t)n);
    }
  }
}

int ctui_wm_kitty_conf_check(const char *const *lines, int n, char **why) {
  for (int i = 0; i < n; i++) {
    why[i] = NULL;
  }
  CTUI_WM_BUF in = {0};
  ctui_wm_buf_add(&in, "[", 1);
  for (int i = 0; i < n; i++) {
    if (i) {
      ctui_wm_buf_add(&in, ",", 1);
    }
    ctui_wm_json_quote(&in, lines[i]);
  }
  ctui_wm_buf_add(&in, "]", 1);

  const char *argv[] = {"kitty", "+runpy", SCRIPT, NULL};
  CTUI_WM_SPAWN s = {.argv = argv,
                     .in = CTUI_WM_SPAWN_PIPE,
                     .out = CTUI_WM_SPAWN_PIPE,
                     .flags = CTUI_WM_SPAWN_GROUP};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:KITTY] - can't run kitty to check options: %s\n",
              strerror(errno));
    free(in.s);
    return -1;
  }
  /* a few hundred bytes: the pipe takes them without blocking */
  ssize_t w = write(p.in, in.s, in.len);
  close(p.in);
  p.in = -1;
  free(in.s);

  CTUI_WM_BUF out = {0};
  int rc = w == (ssize_t)in.len
               ? read_all(p.out, &out, now_ms() + KITTY_CONF_TIMEOUT_MS)
               : -1;
  int status = ctui_wm_spawn_wait(&p, 0);
  CTUI_WM_JSON *doc = NULL;
  char err[128];
  if (rc == 0 && status == 0 && out.s) {
    doc = ctui_wm_json_parse(out.s, err, sizeof err);
  }
  if (doc == NULL || doc->type != CTUI_WM_JSON_ARRAY || doc->count != n) {
    ctui_logf(E_WRN,
              "[CTUI_WM:KITTY] - kitty didn't check the options (exit %d): "
              "%.200s\n",
              status, out.s ? out.s : "no output");
    ctui_wm_json_free(doc);
    free(out.s);
    return -1;
  }
  for (int i = 0; i < n; i++) {
    const CTUI_WM_JSON *msgs = &doc->items[i];
    if (msgs->type == CTUI_WM_JSON_ARRAY && msgs->count > 0) {
      const char *m = ctui_wm_json_str(&msgs->items[0], "?");
      why[i] = strdup(m);
    }
  }
  ctui_wm_json_free(doc);
  free(out.s);
  return 0;
}
