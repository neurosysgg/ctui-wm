/* pipe2 is Linux */
#define _GNU_SOURCE

#include "compositor/wlsel.h"

#include "ext-data-control-v1-client-protocol.h"

#include "base/spawn.h"
#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

#define WLSEL_MAX_READ (16 << 20)
#define WLSEL_MAX_MIMES 32
#define WLSEL_MAX_OFFERS 8
#define WLSEL_READY_MS 2000

typedef struct {
  struct ext_data_control_offer_v1 *offer;
  char *mimes[WLSEL_MAX_MIMES];
  int count;
} OFFER;

typedef struct {
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_seat *seat;
  struct ext_data_control_manager_v1 *manager;
  struct ext_data_control_device_v1 *device;
  OFFER offers[WLSEL_MAX_OFFERS];
  int noffers;
  struct ext_data_control_offer_v1 *selection;
  /* serving */
  const CTUI_WM_WLSEL_ITEM *items;
  int nitems;
  int cancelled;
} CONN;

static long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* --- the connection --- */

static void offer_mime(void *data, struct ext_data_control_offer_v1 *offer,
                       const char *mime) {
  (void)offer;
  OFFER *offer_at = data;

  if (offer_at->count < WLSEL_MAX_MIMES) {
    offer_at->mimes[offer_at->count++] = strdup(mime);
  }
}

static const struct ext_data_control_offer_v1_listener OFFER_LISTENER = {
    .offer = offer_mime};

static void device_offer(void *data, struct ext_data_control_device_v1 *dev,
                         struct ext_data_control_offer_v1 *id) {
  (void)dev;
  CONN *conn = data;

  if (conn->noffers == WLSEL_MAX_OFFERS) {
    ext_data_control_offer_v1_destroy(id);
    return;
  }

  OFFER *offer_at = &conn->offers[conn->noffers++];
  *offer_at = (OFFER){.offer = id};
  ext_data_control_offer_v1_add_listener(id, &OFFER_LISTENER, offer_at);
}

static void device_selection(void *data, struct ext_data_control_device_v1 *dev,
                             struct ext_data_control_offer_v1 *id) {
  (void)dev;
  ((CONN *)data)->selection = id;
}

static void device_primary(void *data, struct ext_data_control_device_v1 *dev,
                           struct ext_data_control_offer_v1 *id) {
  (void)data;
  (void)dev;
  (void)id;
}

static void device_finished(void *data,
                            struct ext_data_control_device_v1 *dev) {
  (void)dev;
  ((CONN *)data)->cancelled = 1;
}

static const struct ext_data_control_device_v1_listener DEVICE_LISTENER = {
    .data_offer = device_offer,
    .selection = device_selection,
    .finished = device_finished,
    .primary_selection = device_primary};

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *iface,
                            uint32_t version) {
  (void)version;
  CONN *conn = data;

  if (!conn->seat && strcmp(iface, wl_seat_interface.name) == 0) {
    conn->seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
  }

  else if (strcmp(iface, ext_data_control_manager_v1_interface.name) == 0) {
    conn->manager = wl_registry_bind(registry, name,
                                     &ext_data_control_manager_v1_interface, 1);
  }
}

static void registry_remove(void *data, struct wl_registry *registry,
                            uint32_t name) {
  (void)data;
  (void)registry;
  (void)name;
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = registry_global, .global_remove = registry_remove};

static void conn_close(CONN *conn) {
  for (int i = 0; i < conn->noffers; i++) {
    ext_data_control_offer_v1_destroy(conn->offers[i].offer);
    for (int mime_at = 0; mime_at < conn->offers[i].count; mime_at++) {
      free(conn->offers[i].mimes[mime_at]);
    }
  }

  if (conn->device) {
    ext_data_control_device_v1_destroy(conn->device);
  }

  if (conn->manager) {
    ext_data_control_manager_v1_destroy(conn->manager);
  }

  if (conn->seat) {
    wl_seat_destroy(conn->seat);
  }

  if (conn->registry) {
    wl_registry_destroy(conn->registry);
  }

  if (conn->display) {
    wl_display_disconnect(conn->display);
  }

  *conn = (CONN){0};
}

/* connected, with the data device and the current selection known */
static int conn_open(CONN *conn) {
  *conn = (CONN){0};
  conn->display = wl_display_connect(NULL);

  if (!conn->display) {
    return -1;
  }

  conn->registry = wl_display_get_registry(conn->display);
  wl_registry_add_listener(conn->registry, &REGISTRY_LISTENER, conn);

  if (wl_display_roundtrip(conn->display) < 0 || !conn->seat ||
      !conn->manager) {
    conn_close(conn);
    return -1;
  }

  conn->device =
      ext_data_control_manager_v1_get_data_device(conn->manager, conn->seat);
  ext_data_control_device_v1_add_listener(conn->device, &DEVICE_LISTENER, conn);

  if (wl_display_roundtrip(conn->display) < 0) {
    conn_close(conn);
    return -1;
  }

  return 0;
}

/* --- reading --- */

int ctui_wm_wlsel_get(const char *const *want, int nwant, int timeout_ms,
                      char **out, size_t *len, int *which) {
  CONN conn;
  if (conn_open(&conn) != 0) {
    ctui_log(E_WRN, "[CTUI_WM:CLIP] - no clipboard to read (no compositor "
                    "or no ext-data-control-v1)\n");
    return -1;
  }

  const OFFER *sel = NULL;
  for (int i = 0; i < conn.noffers; i++) {
    if (conn.offers[i].offer == conn.selection) {
      sel = &conn.offers[i];
    }
  }

  int pick = -1;
  for (int w = 0; sel && pick < 0 && w < nwant; w++) {
    for (int mime_at = 0; mime_at < sel->count; mime_at++) {
      if (!strcmp(sel->mimes[mime_at], want[w])) {
        pick = w;
        break;
      }
    }
  }

  int pipe_fds[2];
  if (pick < 0 || pipe2(pipe_fds, O_CLOEXEC) != 0) {
    conn_close(&conn);
    return -1;
  }

  ext_data_control_offer_v1_receive(sel->offer, want[pick], pipe_fds[1]);
  wl_display_flush(conn.display);
  close(pipe_fds[1]);
  size_t size = 0;
  size_t cap = 4096;
  char *buf = malloc(cap);
  long deadline = mono_ms() + timeout_ms;
  int rc = -1;

  for (;;) {
    long left = deadline - mono_ms();
    struct pollfd poll_fd = {.fd = pipe_fds[0], .events = POLLIN};

    if (left <= 0 || poll(&poll_fd, 1, (int)left) <= 0) {
      break;
    }

    if (size + 4096 > cap) {
      cap *= 2;
      buf = realloc(buf, cap);
    }

    ssize_t got = read(pipe_fds[0], buf + size, cap - size - 1);
    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got <= 0) {
      rc = got == 0 ? 0 : -1;
      break;
    }

    size += (size_t)got;
    if (size > WLSEL_MAX_READ) {
      break;
    }
  }

  close(pipe_fds[0]);
  conn_close(&conn);

  if (rc != 0) {
    free(buf);
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - reading the clipboard as %s failed\n",
              want[pick]);
    return -1;
  }

  buf[size] = '\0';
  *out = buf;
  *len = size;
  *which = pick;

  return 0;
}

/* --- serving --- */

static void source_send(void *data, struct ext_data_control_source_v1 *src,
                        const char *mime, int fd) {
  (void)src;
  CONN *conn = data;

  for (int i = 0; i < conn->nitems; i++) {
    if (!strcmp(conn->items[i].mime, mime)) {
      size_t off = 0;
      while (off < conn->items[i].len) {
        ssize_t w =
            write(fd, conn->items[i].data + off, conn->items[i].len - off);
        if (w < 0 && errno == EINTR) {
          continue;
        }

        if (w <= 0) {
          break;
        }

        off += (size_t)w;
      }

      break;
    }
  }

  close(fd);
}

static void source_cancelled(void *data,
                             struct ext_data_control_source_v1 *src) {
  (void)src;
  ((CONN *)data)->cancelled = 1;
}

static const struct ext_data_control_source_v1_listener SOURCE_LISTENER = {
    .send = source_send, .cancelled = source_cancelled};

/* the detached child: holds the selection, answers pastes, exits when
 * it's taken (or the compositor goes) */
static _Noreturn void serve(const CTUI_WM_WLSEL_ITEM *items, int count,
                            int ready) {
  signal(SIGPIPE, SIG_IGN);
  signal(SIGHUP, SIG_IGN);
  CONN conn;

  if (conn_open(&conn) != 0) {
    _exit(1);
  }

  conn.items = items;
  conn.nitems = count;
  struct ext_data_control_source_v1 *src =
      ext_data_control_manager_v1_create_data_source(conn.manager);

  ext_data_control_source_v1_add_listener(src, &SOURCE_LISTENER, &conn);
  for (int i = 0; i < count; i++) {
    ext_data_control_source_v1_offer(src, items[i].mime);
  }

  ext_data_control_device_v1_set_selection(conn.device, src);
  if (wl_display_roundtrip(conn.display) < 0) {
    _exit(1);
  }

  (void)!write(ready, "1", 1);
  close(ready);

  while (!conn.cancelled && wl_display_dispatch(conn.display) >= 0) {
  }

  _exit(0);
}

typedef struct {
  const CTUI_WM_WLSEL_ITEM *items;
  int n;
} SERVE;

static int serve_child(void *arg) {
  const SERVE *to_serve = arg;
  serve(to_serve->items, to_serve->n, 3);
}

int ctui_wm_wlsel_serve(const CTUI_WM_WLSEL_ITEM *items, int count) {
  int pipe_fds[2];
  if (pipe2(pipe_fds, O_CLOEXEC) != 0) {
    return -1;
  }

  /* a grandchild nobody waits for, out of the terminal's session; the
   * pipe's write end its fd 3 */
  SERVE serve = {items, count};
  CTUI_WM_SPAWN spawn = {.fn = serve_child,
                         .arg = &serve,
                         .pass_fd = pipe_fds[1],
                         .flags = CTUI_WM_SPAWN_DETACH};
  CTUI_WM_PROC proc;
  int started = ctui_wm_spawn(&spawn, &proc) == 0;
  close(pipe_fds[1]);
  struct pollfd poll_fd = {.fd = pipe_fds[0], .events = POLLIN};
  char ok = 0;
  int rc = started && poll(&poll_fd, 1, WLSEL_READY_MS) > 0 &&
                   read(pipe_fds[0], &ok, 1) == 1 && ok == '1'
               ? 0
               : -1;

  close(pipe_fds[0]);
  ctui_logf(rc == 0 ? E_INF : E_WRN, "[CTUI_WM:CLIP] - serving %d type%s: %s\n",
            count, count == 1 ? "" : "s", rc == 0 ? "ok" : "failed");
  return rc;
}

int ctui_wm_wlsel_clear(void) {
  CONN conn;
  if (conn_open(&conn) != 0) {
    return -1;
  }

  ext_data_control_device_v1_set_selection(conn.device, NULL);
  int rc = wl_display_roundtrip(conn.display) < 0 ? -1 : 0;

  conn_close(&conn);
  return rc;
}
