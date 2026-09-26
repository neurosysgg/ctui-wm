/* SOCK_CLOEXEC */
#define _GNU_SOURCE

#include "compositor/sway.h"

#include "ctui.h"

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define IPC_MAGIC "i3-ipc"
#define IPC_HEADER (6 + 4 + 4)
#define IPC_RUN_COMMAND 0
#define IPC_GET_OUTPUTS 3
#define IPC_GET_TREE 4

/* --- the tree --- */

static const char *app_of(const CTUI_WM_JSON *node) {
  const char *app = ctui_wm_json_str(ctui_wm_json_get(node, "app_id"), NULL);
  if (!app) {
    app = ctui_wm_json_str(
        ctui_wm_json_get(ctui_wm_json_get(node, "window_properties"),
                         "class"),
        NULL);
  }
  return app;
}

static void find_in(const CTUI_WM_JSON *node, const char *app_id,
                    const char *title, long *best, int *best_titled) {
  const char *app = app_of(node);
  if (app && strcmp(app, app_id) == 0) {
    long id = (long)ctui_wm_json_num(ctui_wm_json_get(node, "id"), -1);
    int titled = strcmp(ctui_wm_json_str(ctui_wm_json_get(node, "name"), ""),
                        title) == 0;
    if (titled > *best_titled || (titled == *best_titled && id > *best)) {
      *best = id;
      *best_titled = titled;
    }
  }
  static const char *const kids[] = {"nodes", "floating_nodes"};
  for (int k = 0; k < 2; k++) {
    const CTUI_WM_JSON *list = ctui_wm_json_get(node, kids[k]);
    for (int i = 0; list && list->type == CTUI_WM_JSON_ARRAY &&
                    i < list->count;
         i++) {
      find_in(&list->items[i], app_id, title, best, best_titled);
    }
  }
}

long ctui_wm_sway_find(const CTUI_WM_JSON *tree, const char *app_id,
                       const char *title) {
  long best = -1;
  int best_titled = -1;
  find_in(tree, app_id, title, &best, &best_titled);
  return best;
}

int ctui_wm_sway_output_origin(const CTUI_WM_JSON *outputs,
                               const char *output, int *x, int *y) {
  for (int i = 0; outputs && outputs->type == CTUI_WM_JSON_ARRAY &&
                  i < outputs->count;
       i++) {
    const CTUI_WM_JSON *o = &outputs->items[i];
    if (strcmp(ctui_wm_json_str(ctui_wm_json_get(o, "name"), ""), output) ==
        0) {
      const CTUI_WM_JSON *rect = ctui_wm_json_get(o, "rect");
      *x = (int)ctui_wm_json_num(ctui_wm_json_get(rect, "x"), 0);
      *y = (int)ctui_wm_json_num(ctui_wm_json_get(rect, "y"), 0);
      return 0;
    }
  }
  return -1;
}

void ctui_wm_sway_place_cmd(CTUI_WM_BUF *out, long con, int x, int y, int w,
                            int h) {
  ctui_wm_buf_printf(out,
                     "[con_id=%ld] floating enable, resize set width %d px "
                     "height %d px, move absolute position %d px %d px, "
                     "focus",
                     con, w, h, x, y);
}

/* --- the socket --- */

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* moves n bytes over fd (reading if in), within the deadline: 0 or -1 */
static int io_all(int fd, char *buf, size_t n, int in, long deadline) {
  size_t off = 0;
  while (off < n) {
    long left = deadline - mono_ms();
    struct pollfd pfd = {.fd = fd, .events = in ? POLLIN : POLLOUT};
    if (left <= 0 || poll(&pfd, 1, (int)left) <= 0) {
      return -1;
    }
    /* send(): sway going away mustn't SIGPIPE the supervisor */
    ssize_t r = in ? read(fd, buf + off, n - off)
                   : send(fd, buf + off, n - off, MSG_NOSIGNAL);
    if (r < 0 && errno == EINTR) {
      continue;
    }
    if (r <= 0) {
      return -1;
    }
    off += (size_t)r;
  }
  return 0;
}

/* one request and its reply (parsed): NULL (logged) if that fails */
static CTUI_WM_JSON *ipc(int fd, uint32_t type, const char *payload) {
  long deadline = mono_ms() + CTUI_WM_SWAY_TIMEOUT_MS;
  uint32_t len = (uint32_t)strlen(payload);
  char head[IPC_HEADER];
  memcpy(head, IPC_MAGIC, 6);
  memcpy(head + 6, &len, 4);
  memcpy(head + 10, &type, 4);
  if (io_all(fd, head, sizeof head, 0, deadline) != 0 ||
      io_all(fd, (char *)payload, len, 0, deadline) != 0 ||
      io_all(fd, head, sizeof head, 1, deadline) != 0 ||
      memcmp(head, IPC_MAGIC, 6) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SWAY] - no answer to request %u\n",
              (unsigned)type);
    return NULL;
  }
  memcpy(&len, head + 6, 4);
  char *body = malloc((size_t)len + 1);
  if (io_all(fd, body, len, 1, deadline) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SWAY] - short answer to request %u\n",
              (unsigned)type);
    free(body);
    return NULL;
  }
  body[len] = '\0';
  char err[128];
  CTUI_WM_JSON *v = ctui_wm_json_parse(body, err, sizeof err);
  if (!v) {
    ctui_logf(E_WRN, "[CTUI_WM:SWAY] - bad answer to request %u: %s\n",
              (unsigned)type, err);
  }
  free(body);
  return v;
}

static int ipc_connect(const char *sock) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(sock) >= sizeof addr.sun_path) {
    return -1;
  }
  strcpy(addr.sun_path, sock);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd >= 0 && connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    close(fd);
    fd = -1;
  }
  return fd;
}

int ctui_wm_sway_place(const char *sock, const char *app_id,
                       const char *title, const char *output, int x, int y,
                       int w, int h) {
  int fd = ipc_connect(sock);
  if (fd < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SWAY] - can't reach %s: %s\n", sock,
              strerror(errno));
    return -1;
  }
  int rc = -1;
  CTUI_WM_JSON *outputs = ipc(fd, IPC_GET_OUTPUTS, "");
  CTUI_WM_JSON *tree = outputs ? ipc(fd, IPC_GET_TREE, "") : NULL;
  int ox, oy;
  long con = tree ? ctui_wm_sway_find(tree, app_id, title) : -1;
  if (!tree) {
    /* logged */
  } else if (ctui_wm_sway_output_origin(outputs, output, &ox, &oy) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SWAY] - no output %s\n", output);
  } else if (con < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SWAY] - no window of %s in the tree\n",
              app_id);
  } else {
    CTUI_WM_BUF cmd = {0};
    ctui_wm_sway_place_cmd(&cmd, con, ox + x, oy + y, w, h);
    CTUI_WM_JSON *reply = ipc(fd, IPC_RUN_COMMAND, cmd.s);
    rc = reply ? 0 : -1;
    for (int i = 0; reply && reply->type == CTUI_WM_JSON_ARRAY &&
                    i < reply->count;
         i++) {
      if (!ctui_wm_json_bool(ctui_wm_json_get(&reply->items[i], "success"),
                             0)) {
        ctui_logf(E_WRN, "[CTUI_WM:SWAY] - \"%s\" failed: %s\n", cmd.s,
                  ctui_wm_json_str(
                      ctui_wm_json_get(&reply->items[i], "error"), "?"));
        rc = -1;
      }
    }
    ctui_logf(rc == 0 ? E_INF : E_WRN,
              "[CTUI_WM:SWAY] - place con %ld (%s) at %s %dx%d+%d+%d: %s "
              "@ tick %d\n",
              con, app_id, output, w, h, x, y, rc == 0 ? "ok" : "failed",
              ctui_tick_advance());
    ctui_wm_json_free(reply);
    free(cmd.s);
  }
  ctui_wm_json_free(tree);
  ctui_wm_json_free(outputs);
  close(fd);
  return rc;
}
