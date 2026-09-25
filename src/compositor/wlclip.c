/* pipe2/sigtimedwait/strndup are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "compositor/wlclip.h"

#include "ext-data-control-v1-client-protocol.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

/* what our own offers carry, to recognize them when they come back */
#define CTUI_WM_WLCLIP_OURS "application/x-ctui-wm-clipboard"
/* KDE's "don't keep this in the history" hint (KeePassXC, ...) */
#define CTUI_WM_WLCLIP_SECRET "x-kde-passwordManagerHint"
/* a selection bigger than this, or slower than this, isn't read */
#define CTUI_WM_WLCLIP_MAX_READ (4 << 20)
#define CTUI_WM_WLCLIP_READ_MS 2000
#define CTUI_WM_WLCLIP_MAX_MIMES 32

typedef struct OFFER {
  CTUI_WM_WLCLIP *w;
  struct ext_data_control_offer_v1 *offer;
  char *mimes[CTUI_WM_WLCLIP_MAX_MIMES];
  int count;
  int ours, secret;
} OFFER;

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int ctui_wm_wlclip_text_mime(const char *const *mimes, int count) {
  /* best first */
  static const char *const prefs[] = {"text/plain;charset=utf-8",
                                      "UTF8_STRING", "text/plain", "STRING",
                                      "TEXT"};
  for (size_t p = 0; p < sizeof prefs / sizeof *prefs; p++) {
    for (int i = 0; i < count; i++) {
      if (strcasecmp(mimes[i], prefs[p]) == 0) {
        return i;
      }
    }
  }
  /* text/plain in some other charset: better than nothing */
  for (int i = 0; i < count; i++) {
    if (strncasecmp(mimes[i], "text/plain", 10) == 0) {
      return i;
    }
  }
  return -1;
}

/* --- offers --- */

static void offer_free(OFFER *o) {
  if (!o) {
    return;
  }
  ext_data_control_offer_v1_destroy(o->offer);
  for (int i = 0; i < o->count; i++) {
    free(o->mimes[i]);
  }
  free(o);
}

static void offer_mime(void *data, struct ext_data_control_offer_v1 *offer,
                       const char *mime) {
  (void)offer;
  OFFER *o = data;
  if (strcmp(mime, CTUI_WM_WLCLIP_OURS) == 0) {
    o->ours = 1;
  } else if (strcmp(mime, CTUI_WM_WLCLIP_SECRET) == 0) {
    o->secret = 1;
  } else if (o->count < CTUI_WM_WLCLIP_MAX_MIMES) {
    o->mimes[o->count++] = strdup(mime);
  }
}

static const struct ext_data_control_offer_v1_listener OFFER_LISTENER = {
    .offer = offer_mime};

/* --- reading a selection --- */

static void read_stop(CTUI_WM_WLCLIP *w) {
  if (w->read_fd >= 0) {
    close(w->read_fd);
  }
  w->read_fd = -1;
  w->in_len = 0;
  w->read_deadline = 0;
}

static void read_start(CTUI_WM_WLCLIP *w, OFFER *o, const char *mime) {
  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - pipe: %s\n", strerror(errno));
    return;
  }
  fcntl(p[0], F_SETFL, O_NONBLOCK);
  ext_data_control_offer_v1_receive(o->offer, mime, p[1]);
  wl_display_flush(w->display);
  close(p[1]);
  w->read_fd = p[0];
  w->in_len = 0;
  w->read_deadline = mono_ms() + CTUI_WM_WLCLIP_READ_MS;
}

static void read_some(CTUI_WM_WLCLIP *w) {
  for (;;) {
    if (w->in_len + 65536 > w->in_cap) {
      w->in_cap = (w->in_len + 65536) * 2;
      w->in = realloc(w->in, w->in_cap);
    }
    ssize_t n = read(w->read_fd, w->in + w->in_len, w->in_cap - w->in_len - 1);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0 && errno == EAGAIN) {
      return;
    }
    if (n < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:CLIP] - reading the selection: %s\n",
                strerror(errno));
      read_stop(w);
      return;
    }
    if (n == 0) {
      size_t len = w->in_len;
      w->in[len] = '\0';
      read_stop(w);
      if (w->got) {
        w->got(w, w->in, len, w->userdata);
      }
      return;
    }
    w->in_len += (size_t)n;
    if (w->in_len > CTUI_WM_WLCLIP_MAX_READ) {
      ctui_logf(E_INF, "[CTUI_WM:CLIP] - selection over %d bytes, not read\n",
                CTUI_WM_WLCLIP_MAX_READ);
      read_stop(w);
      return;
    }
  }
}

/* --- the data device --- */

static void device_offer(void *data, struct ext_data_control_device_v1 *dev,
                         struct ext_data_control_offer_v1 *offer) {
  (void)dev;
  CTUI_WM_WLCLIP *w = data;
  OFFER *o = calloc(1, sizeof *o);
  o->w = w;
  o->offer = offer;
  ext_data_control_offer_v1_add_listener(offer, &OFFER_LISTENER, o);
  /* one that never became a selection is replaced by the next */
  offer_free(w->pending);
  w->pending = o;
}

/* the OFFER behind a selection event's offer: the one introduced just
 * before it (NULL if it's some other one, which the protocol rules out) */
static OFFER *claim(CTUI_WM_WLCLIP *w, struct ext_data_control_offer_v1 *id) {
  OFFER *o = w->pending;
  if (!id || !o || o->offer != id) {
    return NULL;
  }
  w->pending = NULL;
  return o;
}

static void device_selection(void *data,
                             struct ext_data_control_device_v1 *dev,
                             struct ext_data_control_offer_v1 *id) {
  (void)dev;
  CTUI_WM_WLCLIP *w = data;
  read_stop(w);
  offer_free(w->selection);
  w->selection = claim(w, id);
  OFFER *o = w->selection;
  if (!o && id) {
    w->empty_at = 0;
    if (w->got) {
      w->got(w, NULL, 0, w->userdata);
    }
    return;
  }
  if (!o) {
    if (w->self_cleared) {
      w->self_cleared = 0;
    } else {
      w->empty_at = mono_ms() + CTUI_WM_WLCLIP_EMPTY_MS;
    }
    return;
  }
  w->self_cleared = 0;
  w->empty_at = 0;
  if (o->ours) {
    return;
  }
  int mime = o->secret ? -1
                       : ctui_wm_wlclip_text_mime((const char *const *)o->mimes,
                                                  o->count);
  if (mime < 0) {
    if (o->secret) {
      ctui_log(E_INF, "[CTUI_WM:CLIP] - a password was copied: not kept\n");
    }
    if (w->got) {
      w->got(w, NULL, 0, w->userdata);
    }
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:CLIP] - new selection, reading %s @ tick %d\n",
            o->mimes[mime], ctui_tick_advance());
  read_start(w, o, o->mimes[mime]);
}

static void device_primary(void *data, struct ext_data_control_device_v1 *dev,
                           struct ext_data_control_offer_v1 *id) {
  (void)dev;
  CTUI_WM_WLCLIP *w = data;
  offer_free(w->primary);
  w->primary = claim(w, id);
}

static void device_finished(void *data,
                            struct ext_data_control_device_v1 *dev) {
  CTUI_WM_WLCLIP *w = data;
  ctui_log(E_WRN, "[CTUI_WM:CLIP] - the data device went away\n");
  ext_data_control_device_v1_destroy(dev);
  w->device = NULL;
}

static const struct ext_data_control_device_v1_listener DEVICE_LISTENER = {
    .data_offer = device_offer,
    .selection = device_selection,
    .finished = device_finished,
    .primary_selection = device_primary};

/* --- our own selection --- */

/* write() without dying of SIGPIPE when the paster went away */
static ssize_t write_nosigpipe(int fd, const char *b, size_t n) {
  sigset_t pipe_set, old;
  sigemptyset(&pipe_set);
  sigaddset(&pipe_set, SIGPIPE);
  sigprocmask(SIG_BLOCK, &pipe_set, &old);
  ssize_t r = write(fd, b, n);
  int err = errno;
  if (r < 0 && err == EPIPE) {
    struct timespec zero = {0, 0};
    sigtimedwait(&pipe_set, NULL, &zero);
  }
  sigprocmask(SIG_SETMASK, &old, NULL);
  errno = err;
  return r;
}

static void write_drop(CTUI_WM_WLCLIP *w, int i) {
  close(w->writes[i].fd);
  free(w->writes[i].data);
  w->writes[i] = w->writes[--w->nwrites];
}

static void write_some(CTUI_WM_WLCLIP *w, int i) {
  while (w->writes[i].off < w->writes[i].len) {
    ssize_t n = write_nosigpipe(w->writes[i].fd,
                                w->writes[i].data + w->writes[i].off,
                                w->writes[i].len - w->writes[i].off);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0 && errno == EAGAIN) {
      return;
    }
    if (n <= 0) {
      break;
    }
    w->writes[i].off += (size_t)n;
  }
  write_drop(w, i);
}

static void source_send(void *data, struct ext_data_control_source_v1 *src,
                        const char *mime, int fd) {
  (void)mime;
  CTUI_WM_WLCLIP *w = data;
  if (src != w->source || w->nwrites == CTUI_WM_WLCLIP_MAX_WRITES) {
    close(fd);
    return;
  }
  fcntl(fd, F_SETFL, O_NONBLOCK);
  int i = w->nwrites++;
  w->writes[i].fd = fd;
  /* binary-safe: an image's bytes hold NULs */
  w->writes[i].data = malloc(w->len ? w->len : 1);
  memcpy(w->writes[i].data, w->text, w->len);
  w->writes[i].len = w->len;
  w->writes[i].off = 0;
  write_some(w, i);
}

static void source_cancelled(void *data,
                             struct ext_data_control_source_v1 *src) {
  CTUI_WM_WLCLIP *w = data;
  if (src == w->source) {
    w->source = NULL;
  }
  ext_data_control_source_v1_destroy(src);
}

static const struct ext_data_control_source_v1_listener SOURCE_LISTENER = {
    .send = source_send, .cancelled = source_cancelled};

void ctui_wm_wlclip_set(CTUI_WM_WLCLIP *w, const char *text, size_t len) {
  ctui_wm_wlclip_set_data(w, text, len, NULL);
}

void ctui_wm_wlclip_set_data(CTUI_WM_WLCLIP *w, const char *text, size_t len,
                             const char *mime) {
  if (!w->display || !w->device) {
    return;
  }
  struct ext_data_control_source_v1 *old = w->source;
  w->source = NULL;
  w->empty_at = 0;
  if (!text) {
    w->self_cleared = 1;
    ext_data_control_device_v1_set_selection(w->device, NULL);
  } else {
    free(w->text);
    w->text = malloc(len + 1);
    memcpy(w->text, text, len);
    w->text[len] = '\0';
    w->len = len;
    w->source = ext_data_control_manager_v1_create_data_source(w->manager);
    ext_data_control_source_v1_add_listener(w->source, &SOURCE_LISTENER, w);
    static const char *const mimes[] = {
        "text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "STRING",
        "TEXT"};
    if (mime) {
      ext_data_control_source_v1_offer(w->source, mime);
    }
    for (size_t i = 0; !mime && i < sizeof mimes / sizeof *mimes; i++) {
      ext_data_control_source_v1_offer(w->source, mimes[i]);
    }
    ext_data_control_source_v1_offer(w->source, CTUI_WM_WLCLIP_OURS);
    ext_data_control_device_v1_set_selection(w->device, w->source);
  }
  /* the old one's cancelled event would find nobody: drop it now */
  if (old) {
    ext_data_control_source_v1_destroy(old);
  }
  wl_display_flush(w->display);
}

/* --- the connection --- */

static void registry_global(void *data, struct wl_registry *reg,
                            uint32_t name, const char *iface,
                            uint32_t version) {
  (void)version;
  CTUI_WM_WLCLIP *w = data;
  if (!w->seat && strcmp(iface, wl_seat_interface.name) == 0) {
    w->seat = wl_registry_bind(reg, name, &wl_seat_interface, 1);
  } else if (strcmp(iface, ext_data_control_manager_v1_interface.name) ==
             0) {
    w->manager =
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

int ctui_wm_wlclip_open(CTUI_WM_WLCLIP *w) {
  void (*got)(CTUI_WM_WLCLIP *, const char *, size_t, void *) = w->got;
  void (*emptied)(CTUI_WM_WLCLIP *, void *) = w->emptied;
  void *userdata = w->userdata;
  *w = (CTUI_WM_WLCLIP){
      .got = got, .emptied = emptied, .userdata = userdata, .read_fd = -1};

  w->display = wl_display_connect(NULL);
  if (!w->display) {
    ctui_log(E_WRN, "[CTUI_WM:CLIP] - no Wayland compositor to talk to\n");
    return -1;
  }
  w->registry = wl_display_get_registry(w->display);
  wl_registry_add_listener(w->registry, &REGISTRY_LISTENER, w);
  wl_display_roundtrip(w->display);
  if (!w->seat || !w->manager) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - the compositor has no %s\n",
              w->seat ? "ext-data-control-v1" : "seat");
    ctui_wm_wlclip_close(w);
    return -1;
  }
  w->device = ext_data_control_manager_v1_get_data_device(w->manager, w->seat);
  ext_data_control_device_v1_add_listener(w->device, &DEVICE_LISTENER, w);
  wl_display_flush(w->display);
  ctui_logf(E_INF, "[CTUI_WM:CLIP] - following the clipboard @ tick %d\n",
            ctui_tick_advance());
  return 0;
}

int ctui_wm_wlclip_connected(const CTUI_WM_WLCLIP *w) {
  return w->display != NULL;
}

void ctui_wm_wlclip_close(CTUI_WM_WLCLIP *w) {
  read_stop(w);
  while (w->nwrites > 0) {
    write_drop(w, 0);
  }
  if (w->display) {
    if (w->reading_events) {
      wl_display_cancel_read(w->display);
    }
    offer_free(w->pending);
    offer_free(w->selection);
    offer_free(w->primary);
    if (w->source) {
      ext_data_control_source_v1_destroy(w->source);
    }
    if (w->device) {
      ext_data_control_device_v1_destroy(w->device);
    }
    if (w->manager) {
      ext_data_control_manager_v1_destroy(w->manager);
    }
    if (w->seat) {
      wl_seat_destroy(w->seat);
    }
    wl_registry_destroy(w->registry);
    wl_display_disconnect(w->display);
  }
  free(w->in);
  free(w->text);
  *w = (CTUI_WM_WLCLIP){.got = w->got,
                        .emptied = w->emptied,
                        .userdata = w->userdata,
                        .read_fd = -1};
}

int ctui_wm_wlclip_prepare(CTUI_WM_WLCLIP *w, struct pollfd *pfds, int cap) {
  if (!w->display || cap < 1) {
    return 0;
  }
  while (wl_display_prepare_read(w->display) != 0) {
    if (wl_display_dispatch_pending(w->display) < 0) {
      ctui_logf(E_ERR, "[CTUI_WM:CLIP] - lost the compositor: %s\n",
                strerror(wl_display_get_error(w->display)));
      ctui_wm_wlclip_close(w);
      return 0;
    }
  }
  w->reading_events = 1;
  wl_display_flush(w->display);
  int n = 0;
  pfds[n++] = (struct pollfd){.fd = wl_display_get_fd(w->display),
                              .events = POLLIN};
  if (w->read_fd >= 0 && n < cap) {
    pfds[n++] = (struct pollfd){.fd = w->read_fd, .events = POLLIN};
  }
  for (int i = 0; i < w->nwrites && n < cap; i++) {
    pfds[n++] = (struct pollfd){.fd = w->writes[i].fd, .events = POLLOUT};
  }
  return n;
}

void ctui_wm_wlclip_dispatch(CTUI_WM_WLCLIP *w, const struct pollfd *pfds,
                             int n, long now_ms) {
  (void)now_ms;
  if (!w->display) {
    return;
  }
  int display_fd = wl_display_get_fd(w->display);
  int ok = 1;
  for (int p = 0; p < n; p++) {
    if (!pfds[p].revents) {
      continue;
    }
    if (pfds[p].fd == display_fd && w->reading_events) {
      w->reading_events = 0;
      ok = wl_display_read_events(w->display) == 0;
    } else if (pfds[p].fd == w->read_fd) {
      read_some(w);
    } else {
      for (int i = 0; i < w->nwrites; i++) {
        if (w->writes[i].fd == pfds[p].fd) {
          write_some(w, i);
          break;
        }
      }
    }
  }
  if (w->reading_events) {
    w->reading_events = 0;
    wl_display_cancel_read(w->display);
  }
  if (ok) {
    ok = wl_display_dispatch_pending(w->display) >= 0;
  }
  if (!ok) {
    ctui_logf(E_ERR, "[CTUI_WM:CLIP] - lost the compositor: %s\n",
              strerror(wl_display_get_error(w->display)));
    ctui_wm_wlclip_close(w);
  }
}

long ctui_wm_wlclip_next_ms(const CTUI_WM_WLCLIP *w, long now_ms) {
  long next = -1;
  if (w->read_fd >= 0) {
    next = w->read_deadline > now_ms ? w->read_deadline - now_ms : 0;
  }
  if (w->empty_at) {
    long in = w->empty_at > now_ms ? w->empty_at - now_ms : 0;
    next = next < 0 || in < next ? in : next;
  }
  return next;
}

void ctui_wm_wlclip_tick(CTUI_WM_WLCLIP *w, long now_ms) {
  if (w->empty_at && now_ms >= w->empty_at) {
    w->empty_at = 0;
    if (w->emptied) {
      w->emptied(w, w->userdata);
    }
  }
  if (w->read_fd >= 0 && now_ms >= w->read_deadline) {
    ctui_log(E_INF, "[CTUI_WM:CLIP] - the selection's owner is too slow; "
                    "not read\n");
    read_stop(w);
  }
}
