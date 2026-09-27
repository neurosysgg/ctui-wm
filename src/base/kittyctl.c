/* sockets/poll are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/kittyctl.h"

#include "base/config.h"

#include "ctui.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

/* the protocol version we speak; kitty rejects clients newer than itself,
 * and every command used here has existed unchanged since 0.26 */
#define CTUI_WM_KITTY_VERSION "[0,26,0]"
#define CTUI_WM_KITTY_TIMEOUT_MS 2000

static const char DCS_OPEN[] = "\x1bP@kitty-cmd";
static const char DCS_CLOSE[] = "\x1b\\";

int ctui_wm_kitty_from_env(CTUI_WM_KITTY *k) {
  memset(k, 0, sizeof(*k));
  const char *listen = getenv("KITTY_LISTEN_ON");
  if (!listen || strncmp(listen, "unix:", 5) != 0 ||
      strlen(listen + 5) >= sizeof k->path) {
    return -1;
  }
  snprintf(k->path, sizeof k->path, "%s", listen + 5);
  const char *id = getenv("KITTY_WINDOW_ID");
  k->self_id = id ? atoi(id) : 0;
  return 0;
}

/* --- transport --- */

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* a wedged kitty (full listen backlog, a full socket buffer nobody
 * drains) must not stall the supervisor's main loop past the reply
 * timeout: SO_SNDTIMEO bounds a unix connect() as well as each send() */
static int connect_to(const CTUI_WM_KITTY *k) {
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    return -1;
  }
  struct timeval tv = {.tv_sec = CTUI_WM_KITTY_TIMEOUT_MS / 1000,
                       .tv_usec = CTUI_WM_KITTY_TIMEOUT_MS % 1000 * 1000};
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  size_t n = strlen(k->path);
  memcpy(addr.sun_path, k->path, n);
  socklen_t len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n);
  if (k->path[0] == '@') {
    addr.sun_path[0] = '\0';
  } else {
    len++;
  }
  if (connect(fd, (struct sockaddr *)&addr, len) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

/* send(), not write(): a kitty exiting while we talk to it must not
 * SIGPIPE us -- the supervisor would take every zone down with it, and a
 * signal death counts as a clean exit to systemd (no restart). Each send
 * is bounded by SO_SNDTIMEO, the whole request by the reply timeout. */
static int write_all(int fd, const char *s, size_t n) {
  long deadline = now_ms() + CTUI_WM_KITTY_TIMEOUT_MS;
  while (n) {
    if (now_ms() > deadline) {
      errno = ETIMEDOUT;
      return -1;
    }
    ssize_t w = send(fd, s, n, MSG_NOSIGNAL);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      return -1;
    }
    s += w;
    n -= (size_t)w;
  }
  return 0;
}

/* reads until a whole ESC P @kitty-cmd ... ESC \ reply has arrived;
 * returns the JSON between the framing (heap, NUL-terminated) or NULL.
 * Each chunk is scanned once (a big `ls` is many chunks): from where the
 * last scan stopped, less a marker's length for one split across reads. */
static char *read_reply(int fd) {
  CTUI_WM_BUF b = {0};
  long deadline = now_ms() + CTUI_WM_KITTY_TIMEOUT_MS;
  size_t open_at = (size_t)-1, scanned = 0;
  for (;;) {
    char *close_ = NULL;
    if (b.s && open_at == (size_t)-1) {
      size_t from = scanned >= sizeof DCS_OPEN ? scanned - sizeof DCS_OPEN : 0;
      char *o = strstr(b.s + from, DCS_OPEN);
      if (o) {
        open_at = (size_t)(o - b.s);
        scanned = open_at + sizeof DCS_OPEN - 1;
      } else {
        scanned = b.len;
      }
    }
    if (open_at != (size_t)-1) {
      size_t from = scanned >= sizeof DCS_CLOSE ? scanned - sizeof DCS_CLOSE : 0;
      if (from < open_at + sizeof DCS_OPEN - 1) {
        from = open_at + sizeof DCS_OPEN - 1;
      }
      close_ = strstr(b.s + from, DCS_CLOSE);
      scanned = b.len;
    }
    if (close_) {
      char *open = b.s + open_at;
      size_t n = (size_t)(close_ - open) - (sizeof DCS_OPEN - 1);
      memmove(b.s, open + sizeof DCS_OPEN - 1, n);
      b.s[n] = '\0';
      return b.s;
    }
    long left = deadline - now_ms();
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    int ready = left > 0 ? poll(&pfd, 1, (int)left) : 0;
    /* a launch/resize we asked for resizes our own window, and the
     * SIGWINCH lands right here */
    if (ready < 0 && errno == EINTR) {
      continue;
    }
    if (ready <= 0) {
      break;
    }
    char chunk[4096];
    ssize_t r = read(fd, chunk, sizeof chunk);
    if (r < 0 && errno == EINTR) {
      continue;
    }
    if (r <= 0) {
      break;
    }
    ctui_wm_buf_add(&b, chunk, (size_t)r);
  }
  free(b.s);
  return NULL;
}

int ctui_wm_kitty_call(const CTUI_WM_KITTY *k, const char *cmd,
                       const char *payload, CTUI_WM_JSON **data) {
  if (data) {
    *data = NULL;
  }
  CTUI_WM_BUF req = {0};
  ctui_wm_buf_add(&req, DCS_OPEN, sizeof DCS_OPEN - 1);
  ctui_wm_buf_printf(&req, "{\"cmd\":\"%s\",\"version\":" CTUI_WM_KITTY_VERSION, cmd);
  if (!data) {
    ctui_wm_buf_printf(&req, ",\"no_response\":true");
  }
  if (k->self_id) {
    ctui_wm_buf_printf(&req, ",\"kitty_window_id\":%d", k->self_id);
  }
  if (payload) {
    ctui_wm_buf_printf(&req, ",\"payload\":");
    ctui_wm_buf_add(&req, payload, strlen(payload));
  }
  ctui_wm_buf_add(&req, "}", 1);
  ctui_wm_buf_add(&req, DCS_CLOSE, sizeof DCS_CLOSE - 1);

  int rc = -1;
  char *reply = NULL;
  CTUI_WM_JSON *doc = NULL;
  int fd = connect_to(k);
  if (fd < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:KITTY] - %s: can't connect to %s: %s\n", cmd,
              k->path, strerror(errno));
    goto out;
  }
  if (write_all(fd, req.s, req.len) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:KITTY] - %s: write failed: %s\n", cmd,
              strerror(errno));
    goto out;
  }
  if (!data) {
    rc = 0;
    goto out;
  }
  reply = read_reply(fd);
  if (!reply) {
    ctui_logf(E_ERR, "[CTUI_WM:KITTY] - %s: no reply within %dms\n", cmd,
              CTUI_WM_KITTY_TIMEOUT_MS);
    goto out;
  }
  ctui_logf(E_DBG, "[CTUI_WM:KITTY] - %s reply: %.200s\n", cmd, reply);
  char err[256];
  doc = ctui_wm_json_parse(reply, err, sizeof err);
  if (!doc) {
    ctui_logf(E_ERR, "[CTUI_WM:KITTY] - %s: unparsable reply (%s)\n", cmd,
              err);
    goto out;
  }
  if (!ctui_wm_json_bool(ctui_wm_json_get(doc, "ok"), 0)) {
    ctui_logf(E_WRN, "[CTUI_WM:KITTY] - %s failed: %s\n", cmd,
              ctui_wm_json_str(ctui_wm_json_get(doc, "error"), "?"));
    goto out;
  }
  CTUI_WM_JSON *d = ctui_wm_json_get(doc, "data");
  if (d) {
    /* detach "data" from the reply so it outlives it */
    *data = malloc(sizeof(**data));
    **data = *d;
    d->type = CTUI_WM_JSON_NULL;
    d->string = NULL;
    d->items = NULL;
    d->keys = NULL;
    d->count = 0;
  }
  rc = 0;
  ctui_logf(E_DBG, "[CTUI_WM:KITTY] - %s ok @ tick %d\n", cmd,
            ctui_tick_advance());
out:
  if (fd >= 0) {
    close(fd);
  }
  ctui_wm_json_free(doc);
  free(reply);
  free(req.s);
  return rc;
}

CTUI_WM_JSON *ctui_wm_kitty_ls(const CTUI_WM_KITTY *k) {
  CTUI_WM_JSON *data;
  if (ctui_wm_kitty_call(k, "ls", "{\"output_format\":\"json\"}", &data) !=
      0) {
    return NULL;
  }
  /* ls answers with its JSON as a string */
  char err[256];
  CTUI_WM_JSON *ls = NULL;
  const char *text = ctui_wm_json_str(data, NULL);
  if (text) {
    ls = ctui_wm_json_parse(text, err, sizeof err);
    if (!ls) {
      ctui_logf(E_ERR, "[CTUI_WM:KITTY] - ls: unparsable output (%s)\n",
                err);
    }
  }
  ctui_wm_json_free(data);
  return ls;
}

/* list's strings into p as a JSON array, each '$' doubled (kitty's escape
 * in expanded values) */
static void quote_list_escaped(CTUI_WM_BUF *p, const char *const *list) {
  ctui_wm_buf_add(p, "[", 1);
  for (int i = 0; list[i]; i++) {
    CTUI_WM_BUF v = {0};
    for (const char *s = list[i]; *s; s++) {
      ctui_wm_buf_add(&v, s, 1);
      if (*s == '$') {
        ctui_wm_buf_add(&v, "$", 1);
      }
    }
    if (i) {
      ctui_wm_buf_add(p, ",", 1);
    }
    ctui_wm_json_quote(p, v.s ? v.s : "");
    free(v.s);
  }
  ctui_wm_buf_add(p, "]", 1);
}

void ctui_wm_kitty_launch_payload(const CTUI_WM_LAUNCH *spec,
                                  CTUI_WM_BUF *p) {
  ctui_wm_buf_printf(p, "{\"type\":");
  ctui_wm_json_quote(p, spec->type ? spec->type : "window");
  if (spec->location) {
    ctui_wm_buf_printf(p, ",\"location\":");
    ctui_wm_json_quote(p, spec->location);
  }
  if (spec->bias) {
    ctui_wm_buf_printf(p, ",\"bias\":%g", spec->bias);
  }
  if (spec->next_to) {
    ctui_wm_buf_printf(p, ",\"next_to\":\"id:%d\"", spec->next_to);
  }
  if (spec->tab) {
    ctui_wm_buf_printf(p, ",\"match\":\"id:%d\"", spec->tab);
  }
  if (spec->keep_focus) {
    ctui_wm_buf_printf(p, ",\"keep_focus\":true");
  }
  /* kitty's --cwd goes through os.path.expandvars, which has no escape:
   * such a cwd is cd'ed into by sh, which then execs the command (the
   * user's shell for none) */
  const char *const *args = spec->args;
  const char *wrapped[64];
  int wrap = spec->cwd && strchr(spec->cwd, '$');
  if (wrap) {
    const char *sh = getenv("SHELL");
    const char *shell[] = {sh && *sh ? sh : "/bin/sh", NULL};
    const char *const *cmd = args ? args : shell;
    int n = 0;
    wrapped[n++] = "/bin/sh";
    wrapped[n++] = "-c";
    wrapped[n++] = "cd -- \"$1\" || exit; shift; exec \"$@\"";
    wrapped[n++] = "sh";
    wrapped[n++] = spec->cwd;
    for (int i = 0; cmd[i] && n < 63; i++) {
      wrapped[n++] = cmd[i];
    }
    wrapped[n] = NULL;
    args = wrapped;
  } else if (spec->cwd) {
    ctui_wm_buf_printf(p, ",\"cwd\":");
    ctui_wm_json_quote(p, spec->cwd);
  }
  if (spec->var) {
    const char *vars[] = {spec->var, NULL};
    ctui_wm_buf_printf(p, ",\"var\":");
    ctui_wm_json_quote_list(p, vars);
  }
  if (spec->env) {
    ctui_wm_buf_printf(p, ",\"env\":");
    quote_list_escaped(p, spec->env);
  }
  if (args) {
    ctui_wm_buf_printf(p, ",\"args\":");
    ctui_wm_json_quote_list(p, args);
  }
  if (spec->os_window_class) {
    ctui_wm_buf_printf(p, ",\"os_window_class\":");
    ctui_wm_json_quote(p, spec->os_window_class);
  }
  if (spec->os_panel) {
    ctui_wm_buf_printf(p, ",\"os_panel\":");
    ctui_wm_json_quote_list(p, spec->os_panel);
  }
  ctui_wm_buf_add(p, "}", 1);
}

int ctui_wm_kitty_launch(const CTUI_WM_KITTY *k, const CTUI_WM_LAUNCH *spec) {
  CTUI_WM_BUF p = {0};
  ctui_wm_kitty_launch_payload(spec, &p);

  CTUI_WM_JSON *data;
  int id = -1;
  if (ctui_wm_kitty_call(k, "launch", p.s, &data) == 0) {
    id = atoi(ctui_wm_json_str(data, "-1"));
    ctui_wm_json_free(data);
  }
  ctui_logf(E_INF, "[CTUI_WM:KITTY] - launched %s %d @ tick %d\n",
            spec->type ? spec->type : "window", id, ctui_tick_advance());
  free(p.s);
  return id > 0 ? id : -1;
}

static int call_void(const CTUI_WM_KITTY *k, const char *cmd,
                     const char *payload, int wait) {
  CTUI_WM_JSON *data = NULL;
  int rc = ctui_wm_kitty_call(k, cmd, payload, wait ? &data : NULL);
  ctui_wm_json_free(data);
  return rc;
}

int ctui_wm_kitty_match(const CTUI_WM_KITTY *k, const char *cmd,
                        const char *what, int id, int wait) {
  char payload[96];
  snprintf(payload, sizeof payload, "{\"match\":\"%s:%d\"}", what, id);
  return call_void(k, cmd, payload, wait);
}

int ctui_wm_kitty_panel_set(const CTUI_WM_KITTY *k, int window_id,
                            const char *const *settings) {
  CTUI_WM_BUF p = {0};
  ctui_wm_buf_printf(&p,
                     "{\"match\":\"id:%d\",\"action\":\"os-panel\","
                     "\"incremental\":true,\"os_panel\":",
                     window_id);
  ctui_wm_json_quote_list(&p, settings);
  ctui_wm_buf_add(&p, "}", 1);
  int rc = call_void(k, "resize-os-window", p.s, 1);
  free(p.s);
  return rc;
}

int ctui_wm_kitty_resize(const CTUI_WM_KITTY *k, int window_id,
                         const char *axis, int increment) {
  char payload[128];
  snprintf(payload, sizeof payload,
           "{\"match\":\"id:%d\",\"axis\":\"%s\",\"increment\":%d}",
           window_id, axis, increment);
  return call_void(k, "resize-window", payload, 1);
}

int ctui_wm_kitty_action(const CTUI_WM_KITTY *k, int window_id,
                         const char *action) {
  CTUI_WM_BUF p = {0};
  ctui_wm_buf_printf(&p, "{\"match_window\":\"id:%d\",\"action\":", window_id);
  ctui_wm_json_quote(&p, action);
  ctui_wm_buf_add(&p, "}", 1);
  int rc = call_void(k, "action", p.s, 1);
  free(p.s);
  return rc;
}

int ctui_wm_kitty_set_var(const CTUI_WM_KITTY *k, int window_id,
                          const char *var) {
  CTUI_WM_BUF p = {0};
  const char *vars[] = {var, NULL};
  if (window_id > 0) {
    ctui_wm_buf_printf(&p, "{\"match\":\"id:%d\",\"var\":", window_id);
  } else {
    ctui_wm_buf_printf(&p, "{\"match\":\"recent:0\",\"var\":");
  }
  ctui_wm_json_quote_list(&p, vars);
  ctui_wm_buf_add(&p, "}", 1);
  int rc = call_void(k, "set-user-vars", p.s, 1);
  free(p.s);
  return rc;
}

int ctui_wm_kitty_set_padding(const CTUI_WM_KITTY *k, int window_id,
                              const double pad[4]) {
  CTUI_WM_BUF p = {0};
  ctui_wm_buf_printf(&p,
                     "{\"match_window\":\"id:%d\",\"settings\":{"
                     "\"padding-top\":%g,\"padding-right\":%g,"
                     "\"padding-bottom\":%g,\"padding-left\":%g}}",
                     window_id, pad[0], pad[1], pad[2], pad[3]);
  int rc = call_void(k, "set-spacing", p.s, 1);
  free(p.s);
  return rc;
}

int ctui_wm_kitty_color8(unsigned char rgb[3]) {
  CTUI_WM_KITTY k;
  CTUI_WM_JSON *data = NULL;
  if (ctui_wm_kitty_from_env(&k) != 0 ||
      ctui_wm_kitty_call(&k, "get-colors", NULL, &data) != 0) {
    return -1;
  }
  int found = -1;
  const char *text = ctui_wm_json_str(data, "");
  for (const char *line = text; found != 0 && *line;) {
    char hex[16];
    if (sscanf(line, "color8 %15s", hex) == 1) {
      found = ctui_wm_parse_rgb(hex, rgb);
    }
    const char *nl = strchr(line, '\n');
    line = nl ? nl + 1 : line + strlen(line);
  }
  ctui_wm_json_free(data);
  return found;
}
