/* pipe2 is Linux, close_range glibc 2.34 */
#define _GNU_SOURCE

#include "compositor/wlsel.h"

#include "ext-data-control-v1-client-protocol.h"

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
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* --- the connection --- */

static void offer_mime(void *data, struct ext_data_control_offer_v1 *offer,
                       const char *mime) {
  (void)offer;
  OFFER *o = data;
  if (o->count < WLSEL_MAX_MIMES) {
    o->mimes[o->count++] = strdup(mime);
  }
}

static const struct ext_data_control_offer_v1_listener OFFER_LISTENER = {
    .offer = offer_mime};

static void device_offer(void *data, struct ext_data_control_device_v1 *dev,
                         struct ext_data_control_offer_v1 *id) {
  (void)dev;
  CONN *c = data;
  if (c->noffers == WLSEL_MAX_OFFERS) {
    ext_data_control_offer_v1_destroy(id);
    return;
  }
  OFFER *o = &c->offers[c->noffers++];
  *o = (OFFER){.offer = id};
  ext_data_control_offer_v1_add_listener(id, &OFFER_LISTENER, o);
}

static void device_selection(void *data,
                             struct ext_data_control_device_v1 *dev,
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

static void registry_global(void *data, struct wl_registry *reg,
                            uint32_t name, const char *iface,
                            uint32_t version) {
  (void)version;
  CONN *c = data;
  if (!c->seat && strcmp(iface, wl_seat_interface.name) == 0) {
    c->seat = wl_registry_bind(reg, name, &wl_seat_interface, 1);
  } else if (strcmp(iface, ext_data_control_manager_v1_interface.name) ==
             0) {
    c->manager =
        wl_registry_bind(reg, name, &ext_data_control_manager_v1_interface, 1);
  }
}

static void registry_remove(void *data, struct wl_registry *reg,
                            uint32_t name) {
  (void)data;
  (void)reg;
  (void)name;
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = registry_global, .global_remove = registry_remove};

static void conn_close(CONN *c) {
  for (int i = 0; i < c->noffers; i++) {
    ext_data_control_offer_v1_destroy(c->offers[i].offer);
    for (int m = 0; m < c->offers[i].count; m++) {
      free(c->offers[i].mimes[m]);
    }
  }
  if (c->device) {
    ext_data_control_device_v1_destroy(c->device);
  }
  if (c->manager) {
    ext_data_control_manager_v1_destroy(c->manager);
  }
  if (c->seat) {
    wl_seat_destroy(c->seat);
  }
  if (c->registry) {
    wl_registry_destroy(c->registry);
  }
  if (c->display) {
    wl_display_disconnect(c->display);
  }
  *c = (CONN){0};
}

/* connected, with the data device and the current selection known */
static int conn_open(CONN *c) {
  *c = (CONN){0};
  c->display = wl_display_connect(NULL);
  if (!c->display) {
    return -1;
  }
  c->registry = wl_display_get_registry(c->display);
  wl_registry_add_listener(c->registry, &REGISTRY_LISTENER, c);
  if (wl_display_roundtrip(c->display) < 0 || !c->seat || !c->manager) {
    conn_close(c);
    return -1;
  }
  c->device = ext_data_control_manager_v1_get_data_device(c->manager, c->seat);
  ext_data_control_device_v1_add_listener(c->device, &DEVICE_LISTENER, c);
  if (wl_display_roundtrip(c->display) < 0) {
    conn_close(c);
    return -1;
  }
  return 0;
}

/* --- reading --- */

int ctui_wm_wlsel_get(const char *const *want, int nwant, int timeout_ms,
                      char **out, size_t *len, int *which) {
  CONN c;
  if (conn_open(&c) != 0) {
    ctui_log(E_WRN, "[CTUI_WM:CLIP] - no clipboard to read (no compositor "
                    "or no ext-data-control-v1)\n");
    return -1;
  }
  const OFFER *sel = NULL;
  for (int i = 0; i < c.noffers; i++) {
    if (c.offers[i].offer == c.selection) {
      sel = &c.offers[i];
    }
  }
  int pick = -1;
  for (int w = 0; sel && pick < 0 && w < nwant; w++) {
    for (int m = 0; m < sel->count; m++) {
      if (!strcmp(sel->mimes[m], want[w])) {
        pick = w;
        break;
      }
    }
  }
  int p[2];
  if (pick < 0 || pipe2(p, O_CLOEXEC) != 0) {
    conn_close(&c);
    return -1;
  }
  ext_data_control_offer_v1_receive(sel->offer, want[pick], p[1]);
  wl_display_flush(c.display);
  close(p[1]);
  size_t n = 0, cap = 4096;
  char *buf = malloc(cap);
  long deadline = mono_ms() + timeout_ms;
  int rc = -1;
  for (;;) {
    long left = deadline - mono_ms();
    struct pollfd pfd = {.fd = p[0], .events = POLLIN};
    if (left <= 0 || poll(&pfd, 1, (int)left) <= 0) {
      break;
    }
    if (n + 4096 > cap) {
      cap *= 2;
      buf = realloc(buf, cap);
    }
    ssize_t r = read(p[0], buf + n, cap - n - 1);
    if (r < 0 && errno == EINTR) {
      continue;
    }
    if (r <= 0) {
      rc = r == 0 ? 0 : -1;
      break;
    }
    n += (size_t)r;
    if (n > WLSEL_MAX_READ) {
      break;
    }
  }
  close(p[0]);
  conn_close(&c);
  if (rc != 0) {
    free(buf);
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - reading the clipboard as %s failed\n",
              want[pick]);
    return -1;
  }
  buf[n] = '\0';
  *out = buf;
  *len = n;
  *which = pick;
  return 0;
}

/* --- serving --- */

static void source_send(void *data, struct ext_data_control_source_v1 *src,
                        const char *mime, int fd) {
  (void)src;
  CONN *c = data;
  for (int i = 0; i < c->nitems; i++) {
    if (!strcmp(c->items[i].mime, mime)) {
      size_t off = 0;
      while (off < c->items[i].len) {
        ssize_t w = write(fd, c->items[i].data + off, c->items[i].len - off);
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
static void serve(const CTUI_WM_WLSEL_ITEM *items, int n, int ready) {
  signal(SIGPIPE, SIG_IGN);
  signal(SIGHUP, SIG_IGN);
  CONN c;
  if (conn_open(&c) != 0) {
    _exit(1);
  }
  c.items = items;
  c.nitems = n;
  struct ext_data_control_source_v1 *src =
      ext_data_control_manager_v1_create_data_source(c.manager);
  ext_data_control_source_v1_add_listener(src, &SOURCE_LISTENER, &c);
  for (int i = 0; i < n; i++) {
    ext_data_control_source_v1_offer(src, items[i].mime);
  }
  ext_data_control_device_v1_set_selection(c.device, src);
  if (wl_display_roundtrip(c.display) < 0) {
    _exit(1);
  }
  (void)!write(ready, "1", 1);
  close(ready);
  while (!c.cancelled && wl_display_dispatch(c.display) >= 0) {
  }
  _exit(0);
}

int ctui_wm_wlsel_serve(const CTUI_WM_WLSEL_ITEM *items, int n) {
  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) {
    return -1;
  }
  pid_t pid = fork();
  if (pid == 0) {
    /* a grandchild nobody waits for; out of the terminal's session */
    if (fork() != 0) {
      _exit(0);
    }
    setsid();
    int null = open("/dev/null", O_RDWR);
    if (null >= 0) {
      dup2(null, 0);
      dup2(null, 1);
      dup2(null, 2);
    }
    dup2(p[1], 3);
    close_range(4, ~0U, 0);
    serve(items, n, 3);
  }
  close(p[1]);
  if (pid > 0) {
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {
    }
  }
  struct pollfd pfd = {.fd = p[0], .events = POLLIN};
  char ok = 0;
  int rc = pid > 0 && poll(&pfd, 1, WLSEL_READY_MS) > 0 &&
                   read(p[0], &ok, 1) == 1 && ok == '1'
               ? 0
               : -1;
  close(p[0]);
  ctui_logf(rc == 0 ? E_INF : E_WRN,
            "[CTUI_WM:CLIP] - serving %d type%s: %s\n", n, n == 1 ? "" : "s",
            rc == 0 ? "ok" : "failed");
  return rc;
}

int ctui_wm_wlsel_clear(void) {
  CONN c;
  if (conn_open(&c) != 0) {
    return -1;
  }
  ext_data_control_device_v1_set_selection(c.device, NULL);
  int rc = wl_display_roundtrip(c.display) < 0 ? -1 : 0;
  conn_close(&c);
  return rc;
}
