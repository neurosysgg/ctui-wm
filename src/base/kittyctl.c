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

int ctui_wm_kitty_from_env(CTUI_WM_KITTY *kitty) {
  memset(kitty, 0, sizeof(*kitty));
  const char *listen = getenv("KITTY_LISTEN_ON");

  if (!listen || strncmp(listen, "unix:", 5) != 0 ||
      strlen(listen + 5) >= sizeof kitty->path) {
    return -1;
  }

  snprintf(kitty->path, sizeof kitty->path, "%s", listen + 5);
  const char *id = getenv("KITTY_WINDOW_ID");

  kitty->self_id = id ? atoi(id) : 0;
  return 0;
}

/* --- transport --- */

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* a wedged kitty (full listen backlog, a full socket buffer nobody
 * drains) must not stall the supervisor's main loop past the reply
 * timeout: SO_SNDTIMEO bounds a unix connect() as well as each send() */
static int connect_to(const CTUI_WM_KITTY *kitty) {
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    return -1;
  }

  struct timeval timeout = {.tv_sec = CTUI_WM_KITTY_TIMEOUT_MS / 1000,
                            .tv_usec = CTUI_WM_KITTY_TIMEOUT_MS % 1000 * 1000};
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  size_t text_len = strlen(kitty->path);
  memcpy(addr.sun_path, kitty->path, text_len);
  socklen_t len =
      (socklen_t)(offsetof(struct sockaddr_un, sun_path) + text_len);

  if (kitty->path[0] == '@') {
    addr.sun_path[0] = '\0';
  }

  else {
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
static int write_all(int fd, const char *text, size_t len) {
  long deadline = now_ms() + CTUI_WM_KITTY_TIMEOUT_MS;
  while (len) {
    if (now_ms() > deadline) {
      errno = ETIMEDOUT;
      return -1;
    }

    ssize_t w = send(fd, text, len, MSG_NOSIGNAL);
    if (w < 0 && errno == EINTR) {
      continue;
    }

    if (w <= 0) {
      return -1;
    }

    text += w;
    len -= (size_t)w;
  }

  return 0;
}

/* reads until a whole ESC P @kitty-cmd ... ESC \ reply has arrived;
 * returns the JSON between the framing (heap, NUL-terminated) or NULL.
 * Each chunk is scanned once (a big `ls` is many chunks): from where the
 * last scan stopped, less a marker's length for one split across reads. */
static char *read_reply(int fd) {
  CTUI_BUF buf = {0};
  long deadline = now_ms() + CTUI_WM_KITTY_TIMEOUT_MS;
  size_t open_at = (size_t)-1;
  size_t scanned = 0;

  for (;;) {
    char *close_ = NULL;
    if (buf.s && open_at == (size_t)-1) {
      size_t from = scanned >= sizeof DCS_OPEN ? scanned - sizeof DCS_OPEN : 0;
      char *found = strstr(buf.s + from, DCS_OPEN);

      if (found) {
        open_at = (size_t)(found - buf.s);
        scanned = open_at + sizeof DCS_OPEN - 1;
      }

      else {
        scanned = buf.len;
      }
    }

    if (open_at != (size_t)-1 && buf.s) {
      size_t from =
          scanned >= sizeof DCS_CLOSE ? scanned - sizeof DCS_CLOSE : 0;
      if (from < open_at + sizeof DCS_OPEN - 1) {
        from = open_at + sizeof DCS_OPEN - 1;
      }

      close_ = strstr(buf.s + from, DCS_CLOSE);
      scanned = buf.len;
    }

    if (close_) {
      char *open = buf.s + open_at;
      size_t size = (size_t)(close_ - open) - (sizeof DCS_OPEN - 1);

      memmove(buf.s, open + sizeof DCS_OPEN - 1, size);
      buf.s[size] = '\0';
      return buf.s;
    }

    long left = deadline - now_ms();
    struct pollfd poll_fd = {.fd = fd, .events = POLLIN};
    int ready = left > 0 ? poll(&poll_fd, 1, (int)left) : 0;

    /* a launch/resize we asked for resizes our own window, and the
     * SIGWINCH lands right here */
    if (ready < 0 && errno == EINTR) {
      continue;
    }

    if (ready <= 0) {
      break;
    }

    char chunk[4096];
    ssize_t got = read(fd, chunk, sizeof chunk);

    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got <= 0) {
      break;
    }

    ctui_buf_add(&buf, chunk, (size_t)got);
  }

  free(buf.s);
  return NULL;
}

int ctui_wm_kitty_call(const CTUI_WM_KITTY *kitty, const char *cmd,
                       const char *payload, CTUI_JSON **data) {
  if (data) {
    *data = NULL;
  }

  CTUI_BUF req = {0};
  ctui_buf_add(&req, DCS_OPEN, sizeof DCS_OPEN - 1);
  ctui_buf_printf(&req, "{\"cmd\":\"%s\",\"version\":" CTUI_WM_KITTY_VERSION,
                  cmd);

  if (!data) {
    ctui_buf_printf(&req, ",\"no_response\":true");
  }

  if (kitty->self_id) {
    ctui_buf_printf(&req, ",\"kitty_window_id\":%d", kitty->self_id);
  }

  if (payload) {
    ctui_buf_printf(&req, ",\"payload\":");
    ctui_buf_add(&req, payload, strlen(payload));
  }

  ctui_buf_add(&req, "}", 1);
  ctui_buf_add(&req, DCS_CLOSE, sizeof DCS_CLOSE - 1);

  int rc = -1;
  char *reply = NULL;
  CTUI_JSON *doc = NULL;
  int fd = connect_to(kitty);

  if (fd < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:KITTY] - %s: can't connect to %s: %s\n", cmd,
              kitty->path, strerror(errno));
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

  doc = ctui_json_parse(reply, err, sizeof err);
  if (!doc) {
    ctui_logf(E_ERR, "[CTUI_WM:KITTY] - %s: unparsable reply (%s)\n", cmd, err);
    goto out;
  }

  if (!ctui_json_bool(ctui_json_get(doc, "ok"), 0)) {
    ctui_logf(E_WRN, "[CTUI_WM:KITTY] - %s failed: %s\n", cmd,
              ctui_json_str(ctui_json_get(doc, "error"), "?"));
    goto out;
  }

  CTUI_JSON *reply_data = ctui_json_get(doc, "data");
  if (reply_data) {
    /* detach "data" from the reply so it outlives it */
    *data = malloc(sizeof(**data));
    **data = *reply_data;
    reply_data->type = CTUI_JSON_NULL;
    reply_data->string = NULL;
    reply_data->items = NULL;
    reply_data->keys = NULL;
    reply_data->count = 0;
  }

  rc = 0;
  ctui_logf(E_DBG, "[CTUI_WM:KITTY] - %s ok @ tick %d\n", cmd,
            ctui_tick_advance());

out:
  if (fd >= 0) {
    close(fd);
  }

  ctui_json_free(doc);
  free(reply);
  free(req.s);

  return rc;
}

/* kitty's protocol_spec lines (kitty/rc/, one file per command) for the
 * fields ctui-wm sends, verbatim: name, '+' when required, '/', the type
 * -- str, bool, int, float, list.str, dict.spacing, choices.A.B.C. One
 * exception, in
 * resize-os-window: "all", which kitty's RemoteCommand base reads for
 * every command (windows_for_match_payload) without a spec line.
 * tools/check_kitty_rc.py checks each line against the kitty installed. */
const char *const ctui_wm_kitty_rc_specs[] = {
    "ls",
    "output_format/str",
    "launch",
    "args+/list.str match/str next_to/str cwd/str env/list.str var/list.str "
    "os_panel/list.str type/choices.window.window-dock.tab.tab-dock."
    "os-window-dock.os-window.os-panel.overlay.overlay-main.background."
    "clipboard.primary keep_focus/bool "
    "location/choices.first.after.before.neighbor.last.vsplit.hsplit.split."
    "by-title.default os_window_class/str bias/float",
    "focus-window",
    "match/str",
    "focus-tab",
    "match/str",
    "close-window",
    "match/str",
    "close-tab",
    "match/str",
    "resize-os-window",
    "match/str incremental/bool action/choices.resize.toggle-fullscreen."
    "toggle-maximized.toggle-visibility.hide.show.os-panel os_panel/list.str "
    "all/bool",
    "resize-window",
    "match/str increment/int "
    "axis/choices.horizontal.vertical.reset",
    "action",
    "action+/str match_window/str",
    "set-user-vars",
    "var/list.str match/str",
    "set-spacing",
    "settings+/dict.spacing match_window/str",
    "get-colors",
    "",
    "set-window-title",
    "title/str match/str temporary/bool",
    "detach-window",
    "match/str target_tab/str stay_in_tab/bool",
    "set-background-opacity",
    "opacity+/float match_window/str",
    "set-background-image",
    "data+/str match/str "
    "layout/choices.tiled.scaled.mirror-tiled.clamped.centered.cscaled."
    "configured",
    "signal-child",
    "signals+/list.str match/str",
    NULL,
};

/* the type in cmd's spec of field name ("str", "choices.a.b", ...) into
 * type; 0, or -1 when cmd or the field isn't there */
static int spec_type(const char *cmd, const char *name, char *type,
                     size_t cap) {
  for (int i = 0; ctui_wm_kitty_rc_specs[i]; i += 2) {
    if (strcmp(ctui_wm_kitty_rc_specs[i], cmd) != 0) {
      continue;
    }

    size_t nl = strlen(name);
    for (const char *ctui_wm_kitty_rc_spec = ctui_wm_kitty_rc_specs[i + 1];
         *ctui_wm_kitty_rc_spec;) {
      size_t len = strcspn(ctui_wm_kitty_rc_spec, " ");
      const char *slash = memchr(ctui_wm_kitty_rc_spec, '/', len);
      size_t file_len = slash ? (size_t)(slash - ctui_wm_kitty_rc_spec) : len;

      if (file_len && ctui_wm_kitty_rc_spec[file_len - 1] == '+') {
        file_len--;
      }

      if (slash && file_len == nl &&
          strncmp(ctui_wm_kitty_rc_spec, name, nl) == 0) {
        snprintf(type, cap, "%.*s",
                 (int)(len - file_len - 1 -
                       (ctui_wm_kitty_rc_spec[file_len] == '+')),
                 slash + 1);
        return 0;
      }

      ctui_wm_kitty_rc_spec += len + (ctui_wm_kitty_rc_spec[len] == ' ');
    }

    return -1;
  }

  return -1;
}

/* is `value` one of choices ("choices.a.b-c.d")? */
static int in_choices(const char *type, const char *value) {
  size_t text_len = strlen(value);
  for (const char *cur = type + strlen("choices."); *cur;) {
    size_t len = strcspn(cur, ".");
    if (len == text_len && strncmp(cur, value, text_len) == 0) {
      return 1;
    }

    cur += len + (cur[len] == '.');
  }

  return 0;
}

/* a CTUI_WM_KITTY_FIELD type as protocol_spec names it */
static const char *field_type(char type) {
  switch (type) {
  case 's':
    return "str";
  case 'b':
    return "bool";
  case 'i':
    return "int";
  case 'f':
    return "float";
  case 'l':
    return "list.str";
  case 'd':
    return "dict.spacing";
  default:
    return "?";
  }
}

int ctui_wm_kitty_payload(const char *cmd, const CTUI_WM_KITTY_FIELD *field,
                          int count, CTUI_BUF *out) {
  static const char *const sides[] = {"top", "right", "bottom", "left"};
  char type[256];

  ctui_buf_add(out, "{", 1);
  for (int i = 0; i < count; i++) {
    const char *why = NULL;
    if (spec_type(cmd, field[i].name, type, sizeof type) != 0) {
      snprintf(type, sizeof type, "-");
      why = "no such field";
    }

    else if (field[i].type == 's' && !strncmp(type, "choices.", 8)) {
      why = field[i].s && in_choices(type, field[i].s)
                ? NULL
                : "not one of its choices";
    }

    else if (strcmp(type, field_type(field[i].type)) == 0) {
      why = (field[i].type == 's' && !field[i].s) ||
                    (field[i].type == 'l' && !field[i].l) ||
                    (field[i].type == 'd' && !field[i].d)
                ? "no value"
                : NULL;
    }

    else {
      why = "another type";
    }

    if (why) {
      ctui_logf(E_ERR, "[CTUI_WM:KITTY] - %s payload: %s: %s (kitty: %s)\n",
                cmd, field[i].name, why, type);
      return -1;
    }

    ctui_buf_printf(out, "%s\"%s\":", i ? "," : "", field[i].name);
    switch (field[i].type) {
    case 's':
      ctui_json_quote(out, field[i].s);
      break;
    case 'b':
      ctui_buf_printf(out, field[i].i ? "true" : "false");
      break;
    case 'i':
      ctui_buf_printf(out, "%ld", field[i].i);
      break;
    case 'f':
      ctui_buf_printf(out, "%g", field[i].f);
      break;
    case 'l':
      ctui_json_quote_list(out, field[i].l);
      break;
    default: /* 'd': the four paddings */
      ctui_buf_add(out, "{", 1);
      for (int k = 0; k < 4; k++) {
        ctui_buf_printf(out, "%s\"padding-%s\":%g", k ? "," : "", sides[k],
                        field[i].d[k]);
      }

      ctui_buf_add(out, "}", 1);
    }
  }

  ctui_buf_add(out, "}", 1);
  return 0;
}

int ctui_wm_kitty_send(const CTUI_WM_KITTY *kitty, const char *cmd,
                       const CTUI_WM_KITTY_FIELD *field, int count,
                       CTUI_JSON **data) {
  CTUI_BUF buf = {0};
  if (count > 0 && ctui_wm_kitty_payload(cmd, field, count, &buf) != 0) {
    free(buf.s);
    if (data) {
      *data = NULL;
    }

    return -1;
  }

  int rc = ctui_wm_kitty_call(kitty, cmd, count > 0 ? buf.s : NULL, data);
  free(buf.s);
  return rc;
}

CTUI_JSON *ctui_wm_kitty_ls(const CTUI_WM_KITTY *kitty) {
  CTUI_JSON *data;
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_STR("output_format", "json")};

  if (ctui_wm_kitty_send(kitty, "ls", fields, 1, &data) != 0) {
    return NULL;
  }

  /* `listing` answers with its JSON as a string */
  char err[256];
  CTUI_JSON *listing = NULL;
  const char *text = ctui_json_str(data, NULL);

  if (text) {
    listing = ctui_json_parse(text, err, sizeof err);
    if (!listing) {
      ctui_logf(E_ERR, "[CTUI_WM:KITTY] - ls: unparsable output (%s)\n", err);
    }
  }

  ctui_json_free(data);
  return listing;
}

/* list's strings with each '$' doubled (kitty's escape in expanded
 * values), NULL-terminated; free with free_list() */
static char **escape_list(const char *const *list) {
  int count = 0;
  while (list[count]) {
    count++;
  }

  char **out = calloc((size_t)count + 1, sizeof *out);
  for (int i = 0; out && i < count; i++) {
    CTUI_BUF buf = {0};
    for (const char *c = list[i]; *c; c++) {
      ctui_buf_add(&buf, c, 1);
      if (*c == '$') {
        ctui_buf_add(&buf, "$", 1);
      }
    }

    out[i] = buf.s ? buf.s : strdup("");
  }

  return out;
}

static void free_list(char **list) {
  for (int i = 0; list && list[i]; i++) {
    free(list[i]);
  }

  free(list);
}

int ctui_wm_kitty_launch_payload(const CTUI_WM_LAUNCH *spec, CTUI_BUF *buf) {
  CTUI_WM_KITTY_FIELD fields[16];
  int count = 0;

  fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_STR(
      "type", spec->type ? spec->type : "window");
  if (spec->location) {
    fields[count++] =
        (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_STR("location", spec->location);
  }

  if (spec->bias) {
    fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_FLOAT("bias", spec->bias);
  }

  char next_to[32];
  char tab[32];

  if (spec->next_to) {
    snprintf(next_to, sizeof next_to, "id:%d", spec->next_to);
    fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_STR("next_to", next_to);
  }

  if (spec->tab) {
    snprintf(tab, sizeof tab, "id:%d", spec->tab);
    fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_STR("match", tab);
  }

  if (spec->keep_focus) {
    fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_BOOL("keep_focus", 1);
  }

  /* kitty's --cwd goes through os.path.expandvars, which has no escape:
   * such a cwd is cd'ed into by `value`, which then execs the command (the
   * user's shell for none) */
  const char *const *args = spec->args;
  const char *wrapped[64];
  int wrap = spec->cwd && strchr(spec->cwd, '$');

  if (wrap) {
    const char *value = getenv("SHELL");
    const char *shell[] = {value && *value ? value : "/bin/sh", NULL};
    const char *const *cmd = args ? args : shell;
    int w = 0;

    wrapped[w++] = "/bin/sh";
    wrapped[w++] = "-c";
    wrapped[w++] = "cd -- \"$1\" || exit; shift; exec \"$@\"";
    wrapped[w++] = "sh";
    wrapped[w++] = spec->cwd;

    for (int i = 0; cmd[i] && w < 63; i++) {
      wrapped[w++] = cmd[i];
    }

    wrapped[w] = NULL;
    args = wrapped;
  }

  else if (spec->cwd) {
    fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_STR("cwd", spec->cwd);
  }

  const char *vars[] = {spec->var, NULL};
  if (spec->var) {
    fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_LIST("var", vars);
  }

  char **env = spec->env ? escape_list(spec->env) : NULL;
  if (env) {
    fields[count++] =
        (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_LIST("env", (const char *const *)env);
  }

  if (args) {
    fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_LIST("args", args);
  }

  if (spec->os_window_class) {
    fields[count++] = (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_STR(
        "os_window_class", spec->os_window_class);
  }

  if (spec->os_panel) {
    fields[count++] =
        (CTUI_WM_KITTY_FIELD)CTUI_WM_KF_LIST("os_panel", spec->os_panel);
  }

  int rc = ctui_wm_kitty_payload("launch", fields, count, buf);
  free_list(env);
  return rc;
}

int ctui_wm_kitty_launch(const CTUI_WM_KITTY *kitty,
                         const CTUI_WM_LAUNCH *spec) {
  CTUI_BUF buf = {0};
  CTUI_JSON *data;
  int id = -1;

  if (ctui_wm_kitty_launch_payload(spec, &buf) == 0 &&
      ctui_wm_kitty_call(kitty, "launch", buf.s, &data) == 0) {
    id = atoi(ctui_json_str(data, "-1"));
    ctui_json_free(data);
  }

  ctui_logf(E_INF, "[CTUI_WM:KITTY] - launched %s %d @ tick %d\n",
            spec->type ? spec->type : "window", id, ctui_tick_advance());
  free(buf.s);
  return id > 0 ? id : -1;
}

static int send_void(const CTUI_WM_KITTY *kitty, const char *cmd,
                     const CTUI_WM_KITTY_FIELD *field, int count, int wait) {
  CTUI_JSON *data = NULL;
  int rc = ctui_wm_kitty_send(kitty, cmd, field, count, wait ? &data : NULL);

  ctui_json_free(data);
  return rc;
}

int ctui_wm_kitty_match(const CTUI_WM_KITTY *kitty, const char *cmd,
                        const char *what, int id, int wait) {
  char match[64];
  snprintf(match, sizeof match, "%s:%d", what, id);
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_STR("match", match)};

  return send_void(kitty, cmd, fields, 1, wait);
}

int ctui_wm_kitty_panel_set(const CTUI_WM_KITTY *kitty, int window_id,
                            const char *const *settings) {
  char match[32];
  snprintf(match, sizeof match, "id:%d", window_id);
  CTUI_WM_KITTY_FIELD fields[] = {
      CTUI_WM_KF_STR("match", match), CTUI_WM_KF_STR("action", "os-panel"),
      CTUI_WM_KF_BOOL("incremental", 1), CTUI_WM_KF_LIST("os_panel", settings)};

  return send_void(kitty, "resize-os-window", fields, 4, 1);
}

static CTUI_WM_PANEL_FN g_panel_hook;

void ctui_wm_panel_hook(CTUI_WM_PANEL_FN fn) { g_panel_hook = fn; }

int ctui_wm_panel_mine(const CTUI_WM_KITTY *kitty) {
  return g_panel_hook || (kitty && kitty->self_id > 0);
}

int ctui_wm_panel_set(const CTUI_WM_KITTY *kitty, const char *const *settings) {
  if (g_panel_hook) {
    return g_panel_hook(settings);
  }

  return kitty && kitty->self_id > 0
             ? ctui_wm_kitty_panel_set(kitty, kitty->self_id, settings)
             : -1;
}

int ctui_wm_kitty_resize(const CTUI_WM_KITTY *kitty, int window_id,
                         const char *axis, int increment) {
  char match[32];
  snprintf(match, sizeof match, "id:%d", window_id);
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_STR("match", match),
                                  CTUI_WM_KF_STR("axis", axis),
                                  CTUI_WM_KF_INT("increment", increment)};

  return send_void(kitty, "resize-window", fields, 3, 1);
}

int ctui_wm_kitty_action(const CTUI_WM_KITTY *kitty, int window_id,
                         const char *action) {
  char match[32];
  snprintf(match, sizeof match, "id:%d", window_id);
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_STR("match_window", match),
                                  CTUI_WM_KF_STR("action", action)};

  return send_void(kitty, "action", fields, 2, 1);
}

int ctui_wm_kitty_set_var(const CTUI_WM_KITTY *kitty, int window_id,
                          const char *var) {
  char match[32];
  if (window_id > 0) {
    snprintf(match, sizeof match, "id:%d", window_id);
  }

  else {
    snprintf(match, sizeof match, "recent:0");
  }

  const char *vars[] = {var, NULL};
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_STR("match", match),
                                  CTUI_WM_KF_LIST("var", vars)};
  return send_void(kitty, "set-user-vars", fields, 2, 1);
}

int ctui_wm_kitty_set_padding(const CTUI_WM_KITTY *kitty, int window_id,
                              const double pad[4]) {
  char match[32];
  snprintf(match, sizeof match, "id:%d", window_id);
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_STR("match_window", match),
                                  CTUI_WM_KF_SPACING("settings", pad)};

  return send_void(kitty, "set-spacing", fields, 2, 1);
}

/* one set-background-image request of the stream, appended to req: data
 * (base64, "" ends the image) for window_id's OS window */
static int background_frame(const CTUI_WM_KITTY *kitty, int window_id,
                            const char *layout, const char *stream,
                            const char *data, int wait, CTUI_BUF *req) {
  char match[32];
  snprintf(match, sizeof match, "id:%d", window_id);
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_STR("data", data),
                                  CTUI_WM_KF_STR("match", match),
                                  CTUI_WM_KF_STR("layout", layout)};
  CTUI_BUF buf = {0};

  if (ctui_wm_kitty_payload("set-background-image", fields, 3, &buf) != 0) {
    free(buf.s);
    return -1;
  }

  ctui_buf_add(req, DCS_OPEN, sizeof DCS_OPEN - 1);
  ctui_buf_printf(
      req,
      "{\"cmd\":\"set-background-image\",\"version\":" CTUI_WM_KITTY_VERSION
      ",\"stream_id\":\"%s\"%s",
      stream, wait ? "" : ",\"no_response\":true");

  if (kitty->self_id) {
    ctui_buf_printf(req, ",\"kitty_window_id\":%d", kitty->self_id);
  }

  ctui_buf_printf(req, ",\"payload\":");
  ctui_buf_add(req, buf.s, buf.len);
  ctui_buf_add(req, "}", 1);
  ctui_buf_add(req, DCS_CLOSE, sizeof DCS_CLOSE - 1);
  free(buf.s);

  return 0;
}

int ctui_wm_kitty_set_background(const CTUI_WM_KITTY *kitty, int window_id,
                                 const unsigned char *png, size_t len,
                                 const char *layout) {
  /* kitty takes the PNG 512 bytes at a time, an empty chunk last, all
   * under one stream id; one connection keeps them in order */
  static unsigned serial; /* the process's streams: unique with the pid */
  char stream[48];
  snprintf(stream, sizeof stream, "ctui-wm-%ld-%u", (long)getpid(), ++serial);
  CTUI_BUF req = {0};
  char b64[1024];
  int rc = 0;

  for (size_t at = 0; rc == 0 && at < len; at += 512) {
    size_t size = len - at < 512 ? len - at : 512;
    ctui_util_base64_encode(png + at, size, b64, sizeof b64);
    rc = background_frame(kitty, window_id, layout, stream, b64, 0, &req);
  }

  if (rc == 0) {
    rc = background_frame(kitty, window_id, layout, stream, "", 1, &req);
  }

  int fd = rc == 0 ? connect_to(kitty) : -1;
  char *reply = NULL;
  CTUI_JSON *doc = NULL;

  rc = -1;
  if (fd < 0 || write_all(fd, req.s, req.len) != 0 ||
      !(reply = read_reply(fd))) {
    ctui_logf(E_ERR, "[CTUI_WM:KITTY] - set-background-image: no answer\n");
  }

  else if (!(doc = ctui_json_parse(reply, NULL, 0)) ||
           !ctui_json_bool(ctui_json_get(doc, "ok"), 0)) {
    ctui_logf(E_WRN, "[CTUI_WM:KITTY] - set-background-image failed: %s\n",
              ctui_json_str(ctui_json_get(doc, "error"), "?"));
  }

  else {
    rc = 0;
  }

  if (fd >= 0) {
    close(fd);
  }

  ctui_json_free(doc);
  free(reply);
  free(req.s);

  return rc;
}

int ctui_wm_kitty_color8(unsigned char rgb[3]) {
  CTUI_WM_KITTY kitty;
  CTUI_JSON *data = NULL;

  if (ctui_wm_kitty_from_env(&kitty) != 0 ||
      ctui_wm_kitty_call(&kitty, "get-colors", NULL, &data) != 0) {
    return -1;
  }

  int found = -1;
  const char *text = ctui_json_str(data, "");

  for (const char *line = text; found != 0 && *line;) {
    char hex[16];
    if (sscanf(line, "color8 %15s", hex) == 1) {
      found = ctui_wm_parse_rgb(hex, rgb);
    }

    const char *newline = strchr(line, '\n');
    line = newline ? newline + 1 : line + strlen(line);
  }

  ctui_json_free(data);
  return found;
}
