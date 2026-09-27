/* sockets/accept4 are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "base/hub.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* a client line longer than this is garbage, not a command */
#define CTUI_WM_HUB_MAX_LINE 65536
/* what may wait for a slow client (a snapshot can outgrow the socket
 * buffer: a long notification history); past this it's dropped */
#define CTUI_WM_HUB_MAX_PENDING (8u << 20)

typedef struct {
  int fd; /* -1 = free slot */
  char role[32];
  char *in; /* partial line */
  size_t len, cap;
  char *out; /* what the socket hasn't taken yet, sent on POLLOUT */
  size_t out_len, out_cap;
} CLIENT;

struct CTUI_WM_HUB {
  int listen_fd;
  char path[108];
  CTUI_WM_HUB_FN fn;
  void *userdata;
  CLIENT clients[CTUI_WM_HUB_MAX_CLIENTS];
};

int ctui_wm_hub_alive(const char *path) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof addr.sun_path) {
    return 0;
  }
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    return 0;
  }
  int alive = connect(fd, (struct sockaddr *)&addr, sizeof addr) == 0;
  close(fd);
  return alive;
}

CTUI_WM_HUB *ctui_wm_hub_open(const char *path, CTUI_WM_HUB_FN fn,
                              void *userdata) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof addr.sun_path) {
    ctui_logf(E_ERR, "[CTUI_WM:HUB] - socket path too long: %s\n", path);
    return NULL;
  }
  snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  unlink(path);
  if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
      listen(fd, SOMAXCONN) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HUB] - can't listen on %s: %s\n", path,
              strerror(errno));
    if (fd >= 0) {
      close(fd);
    }
    return NULL;
  }
  CTUI_WM_HUB *hub = calloc(1, sizeof(*hub));
  hub->listen_fd = fd;
  snprintf(hub->path, sizeof hub->path, "%s", path);
  hub->fn = fn;
  hub->userdata = userdata;
  for (int i = 0; i < CTUI_WM_HUB_MAX_CLIENTS; i++) {
    hub->clients[i].fd = -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:HUB] - listening on %s @ tick %d\n", path,
            ctui_tick_advance());
  return hub;
}

static void drop(CTUI_WM_HUB *hub, int i, const char *why) {
  CLIENT *c = &hub->clients[i];
  ctui_logf(E_INF, "[CTUI_WM:HUB] - client %d (%s) gone: %s @ tick %d\n", i,
            c->role[0] ? c->role : "no hello", why, ctui_tick_advance());
  close(c->fd);
  c->fd = -1;
  free(c->in);
  c->in = NULL;
  c->len = c->cap = 0;
  free(c->out);
  c->out = NULL;
  c->out_len = c->out_cap = 0;
  /* the callback sees the role one last time, then it's cleared */
  if (hub->fn) {
    hub->fn(hub, i, NULL, hub->userdata);
  }
  c->role[0] = '\0';
}

void ctui_wm_hub_close(CTUI_WM_HUB *hub) {
  if (!hub) {
    return;
  }
  for (int i = 0; i < CTUI_WM_HUB_MAX_CLIENTS; i++) {
    if (hub->clients[i].fd >= 0) {
      close(hub->clients[i].fd);
      free(hub->clients[i].in);
      free(hub->clients[i].out);
    }
  }
  close(hub->listen_fd);
  unlink(hub->path);
  free(hub);
}

int ctui_wm_hub_prepare(CTUI_WM_HUB *hub, struct pollfd *pfds, int cap) {
  int n = 0;
  if (n < cap) {
    pfds[n++] = (struct pollfd){.fd = hub->listen_fd, .events = POLLIN};
  }
  for (int i = 0; i < CTUI_WM_HUB_MAX_CLIENTS && n < cap; i++) {
    if (hub->clients[i].fd >= 0) {
      short out = hub->clients[i].out_len ? POLLOUT : 0;
      pfds[n++] =
          (struct pollfd){.fd = hub->clients[i].fd, .events = POLLIN | out};
    }
  }
  return n;
}

static void accept_one(CTUI_WM_HUB *hub) {
  int fd = accept4(hub->listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
  if (fd < 0) {
    return;
  }
  for (int i = 0; i < CTUI_WM_HUB_MAX_CLIENTS; i++) {
    if (hub->clients[i].fd < 0) {
      hub->clients[i].fd = fd;
      ctui_logf(E_INF, "[CTUI_WM:HUB] - client %d connected @ tick %d\n", i,
                ctui_tick_advance());
      return;
    }
  }
  ctui_log(E_WRN, "[CTUI_WM:HUB] - too many clients, refusing one\n");
  close(fd);
}

static void handle_line(CTUI_WM_HUB *hub, int i, const char *line) {
  char err[128];
  CTUI_WM_JSON *msg = ctui_wm_json_parse(line, err, sizeof err);
  if (!msg || msg->type != CTUI_WM_JSON_OBJECT) {
    ctui_logf(E_WRN, "[CTUI_WM:HUB] - client %d sent junk (%s)\n", i,
              msg ? "not an object" : err);
    ctui_wm_json_free(msg);
    return;
  }
  const char *hello = ctui_wm_json_str(ctui_wm_json_get(msg, "hello"), NULL);
  if (hello) {
    snprintf(hub->clients[i].role, sizeof hub->clients[i].role, "%s", hello);
    ctui_logf(E_INF, "[CTUI_WM:HUB] - client %d is \"%s\" @ tick %d\n", i,
              hello, ctui_tick_advance());
  }
  if (hub->fn) {
    hub->fn(hub, i, msg, hub->userdata);
  }
  ctui_wm_json_free(msg);
}

static void read_client(CTUI_WM_HUB *hub, int i) {
  CLIENT *c = &hub->clients[i];
  char buf[4096];
  for (;;) {
    ssize_t got = read(c->fd, buf, sizeof buf);
    if (got == 0) {
      drop(hub, i, "closed");
      return;
    }
    if (got < 0) {
      if (errno == EINTR) {
        continue;
      }
      if (errno != EAGAIN) {
        drop(hub, i, strerror(errno));
      }
      return;
    }
    if (c->len + (size_t)got + 1 > c->cap) {
      c->cap = (c->len + (size_t)got + 1) * 2;
      c->in = realloc(c->in, c->cap);
    }
    memcpy(c->in + c->len, buf, (size_t)got);
    explicit_bzero(buf, (size_t)got);
    c->len += (size_t)got;
    c->in[c->len] = '\0';

    char *start = c->in, *nl;
    while ((nl = memchr(start, '\n', c->len - (size_t)(start - c->in)))) {
      *nl = '\0';
      handle_line(hub, i, start);
      /* the callback may have sent to (and dropped) this very client */
      if (c->fd < 0) {
        return;
      }
      start = nl + 1;
    }
    /* handled lines are wiped, not just dropped: a prompt's answer
     * (prompt.h) carries a password */
    size_t used = (size_t)(start - c->in);
    c->len -= used;
    memmove(c->in, start, c->len);
    explicit_bzero(c->in + c->len, used);
    if (c->len > CTUI_WM_HUB_MAX_LINE) {
      drop(hub, i, "line too long");
      return;
    }
  }
}

/* as much of c's pending output as the socket takes now; 0, or -1 if it
 * was dropped */
static int flush(CTUI_WM_HUB *hub, int i) {
  CLIENT *c = &hub->clients[i];
  size_t done = 0;
  while (done < c->out_len) {
    ssize_t sent = send(c->fd, c->out + done, c->out_len - done,
                        MSG_NOSIGNAL | MSG_DONTWAIT);
    if (sent < 0 && errno == EINTR) {
      continue;
    }
    if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      break;
    }
    if (sent <= 0) {
      drop(hub, i, sent < 0 ? strerror(errno) : "closed");
      return -1;
    }
    done += (size_t)sent;
  }
  c->out_len -= done;
  memmove(c->out, c->out + done, c->out_len);
  return 0;
}

void ctui_wm_hub_dispatch(CTUI_WM_HUB *hub, const struct pollfd *pfds, int n) {
  for (int p = 0; p < n; p++) {
    if (!pfds[p].revents) {
      continue;
    }
    if (pfds[p].fd == hub->listen_fd) {
      accept_one(hub);
      continue;
    }
    /* a client dropped earlier in this pass may have had its slot reused
     * by an accept above: matching on the fd keeps that straight */
    for (int i = 0; i < CTUI_WM_HUB_MAX_CLIENTS; i++) {
      if (hub->clients[i].fd == pfds[p].fd) {
        if (pfds[p].revents & POLLOUT) {
          flush(hub, i);
        }
        if (hub->clients[i].fd >= 0 && (pfds[p].revents & ~POLLOUT)) {
          read_client(hub, i);
        }
        break;
      }
    }
  }
}

void ctui_wm_hub_send(CTUI_WM_HUB *hub, int client, const char *line) {
  if (!hub) {
    return;
  }
  CLIENT *c = &hub->clients[client];
  if (c->fd < 0) {
    return;
  }
  /* queued behind what's pending, then as much sent as goes now; the
   * rest goes out on POLLOUT (a client this far behind is dropped: it
   * reconnects and gets a fresh snapshot) */
  size_t len = strlen(line);
  if (c->out_len + len + 1 > CTUI_WM_HUB_MAX_PENDING) {
    drop(hub, client, "can't keep up");
    return;
  }
  if (c->out_len + len + 1 > c->out_cap) {
    c->out_cap = (c->out_len + len + 1) * 2;
    c->out = realloc(c->out, c->out_cap);
  }
  memcpy(c->out + c->out_len, line, len);
  c->out[c->out_len + len] = '\n';
  c->out_len += len + 1;
  flush(hub, client);
}

void ctui_wm_hub_broadcast(CTUI_WM_HUB *hub, const char *role,
                           const char *line) {
  for (int i = 0; hub && i < CTUI_WM_HUB_MAX_CLIENTS; i++) {
    CLIENT *c = &hub->clients[i];
    if (c->fd >= 0 && c->role[0] && (!role || strcmp(c->role, role) == 0)) {
      ctui_wm_hub_send(hub, i, line);
    }
  }
}

int ctui_wm_hub_count(const CTUI_WM_HUB *hub, const char *role) {
  int n = 0;
  for (int i = 0; hub && i < CTUI_WM_HUB_MAX_CLIENTS; i++) {
    n += hub->clients[i].fd >= 0 && strcmp(hub->clients[i].role, role) == 0;
  }
  return n;
}

const char *ctui_wm_hub_role(const CTUI_WM_HUB *hub, int client) {
  return hub->clients[client].role;
}

int ctui_wm_hub_tell(const char *path, const char *line) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof addr.sun_path) {
    return -1;
  }
  strcpy(addr.sun_path, path);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    if (fd >= 0) {
      close(fd);
    }
    return -1;
  }
  size_t len = strlen(line);
  char *msg = malloc(len + 1);
  memcpy(msg, line, len);
  msg[len] = '\n';
  ssize_t sent = send(fd, msg, len + 1, MSG_NOSIGNAL);
  free(msg);
  close(fd);
  return sent == (ssize_t)(len + 1) ? 0 : -1;
}
