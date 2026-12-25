/* sockets are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/hubconn.h"

#include "base/config.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define CTUI_WM_HUBCONN_RETRY_MS 2000
/* hub-backed widgets in one zone process (the example's widget column has
 * 9); a connection that isn't in g_conns would never be read. A global:
 * ctui's fd watches and timers hand their handlers only the widget */
#define CTUI_WM_HUBCONN_MAX 32

static CTUI_WM_HUBCONN *g_conns[CTUI_WM_HUBCONN_MAX];

static CTUI_WM_HUBCONN *conn_of(CTUI_WIDGET *widget) {
  for (int i = 0; i < CTUI_WM_HUBCONN_MAX; i++) {
    if (g_conns[i] && g_conns[i]->widget == widget) {
      return g_conns[i];
    }
  }

  return NULL;
}

static int handle_retry(CTUI_WIDGET *self, CTUI_EVENT *event);

static int disconnect(CTUI_WM_HUBCONN *conn) {
  ctui_logf(E_INF, "[CTUI_WM:HUBCONN] - %s: lost the hub @ tick %d\n",
            conn->role, ctui_tick_advance());
  ctui_io_unwatch(conn->watch);
  conn->watch = NULL;
  close(conn->fd);
  conn->fd = -1;
  conn->len = 0;

  if (!conn->retry) {
    conn->retry = ctui_timer_register(CTUI_WM_HUBCONN_RETRY_MS, conn->widget,
                                      handle_retry);
  }

  return conn->on_message(conn, NULL);
}

static int handle_readable(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_HUBCONN *conn = conn_of(self);

  if (!conn || conn->fd < 0) {
    return 0;
  }

  char buf[16384];
  ssize_t got = read(conn->fd, buf, sizeof buf);

  if (got <= 0) {
    if (got < 0 && (errno == EINTR || errno == EAGAIN)) {
      return 0;
    }

    return disconnect(conn);
  }

  if (conn->len + (size_t)got + 1 > conn->cap) {
    conn->cap = (conn->len + (size_t)got + 1) * 2;
    conn->in = realloc(conn->in, conn->cap);
  }

  memcpy(conn->in + conn->len, buf, (size_t)got);
  conn->len += (size_t)got;
  conn->in[conn->len] = '\0';

  int visible = 0;
  char *start = conn->in;
  char *newline;

  while (
      (newline = memchr(start, '\n', conn->len - (size_t)(start - conn->in)))) {
    *newline = '\0';
    char err[128];
    CTUI_JSON *msg = ctui_json_parse(start, err, sizeof err);

    if (msg) {
      visible |= conn->on_message(conn, msg);
      ctui_json_free(msg);

      /* a send from the handler that failed disconnected us, emptying
       * the buffer start points into */
      if (conn->fd < 0) {
        return visible;
      }
    }

    else {
      ctui_logf(E_WRN, "[CTUI_WM:HUBCONN] - %s: bad message (%s)\n", conn->role,
                err);
    }

    start = newline + 1;
  }

  conn->len -= (size_t)(start - conn->in);
  memmove(conn->in, start, conn->len);
  return visible;
}

static int try_connect(CTUI_WM_HUBCONN *conn) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", ctui_wm_hub_socket());
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  conn->fd = fd;
  conn->watch = ctui_io_watch(fd, CTUI_IO_READ, conn->widget, handle_readable);
  char hello[96];

  snprintf(hello, sizeof hello, "{\"hello\":\"%s\"}", conn->role);
  ctui_logf(E_INF, "[CTUI_WM:HUBCONN] - %s: connected @ tick %d\n", conn->role,
            ctui_tick_advance());
  return ctui_wm_hubconn_send(conn, hello);
}

static int handle_retry(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_HUBCONN *conn = conn_of(self);

  if (conn && conn->fd < 0 && try_connect(conn) == 0) {
    ctui_timer_cancel(conn->retry);
    conn->retry = NULL;
  }

  return 0;
}

void ctui_wm_hubconn_start(CTUI_WM_HUBCONN *conn) {
  conn->fd = -1;
  int slot = 0;

  while (slot < CTUI_WM_HUBCONN_MAX && g_conns[slot]) {
    slot++;
  }

  if (slot == CTUI_WM_HUBCONN_MAX) {
    /* unregistered, its fd would never be read (and poll as readable
     * forever): stay offline instead */
    ctui_logf(E_ERR,
              "[CTUI_WM:HUBCONN] - %s: more than %d hub widgets in one zone, "
              "this one stays offline\n",
              conn->role, CTUI_WM_HUBCONN_MAX);
    return;
  }

  g_conns[slot] = conn;
  if (try_connect(conn) != 0) {
    ctui_logf(E_INF, "[CTUI_WM:HUBCONN] - %s: no hub yet, retrying\n",
              conn->role);
    conn->retry = ctui_timer_register(CTUI_WM_HUBCONN_RETRY_MS, conn->widget,
                                      handle_retry);
  }
}

int ctui_wm_hubconn_send(CTUI_WM_HUBCONN *conn, const char *line) {
  if (conn->fd < 0 || !line[0]) {
    return -1;
  }

  size_t len = strlen(line);
  char msg[len + 1];

  memcpy(msg, line, len);
  msg[len] = '\n';

  /* commands are tiny and the supervisor reads promptly; a short write
   * here means the hub is gone */
  if (send(conn->fd, msg, len + 1, MSG_NOSIGNAL) != (ssize_t)(len + 1)) {
    disconnect(conn);
    return -1;
  }

  return 0;
}

int ctui_wm_hubconn_connected(const CTUI_WM_HUBCONN *conn) {
  return conn->fd >= 0;
}
