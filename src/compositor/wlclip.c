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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

int ctui_wm_wlclip_text_mime(const char *const *mimes, int count) {
  /* best first */
  static const char *const prefs[] = {"text/plain;charset=utf-8", "UTF8_STRING",
                                      "text/plain", "STRING", "TEXT"};
  for (size_t pos = 0; pos < sizeof prefs / sizeof *prefs; pos++) {
    for (int i = 0; i < count; i++) {
      if (strcasecmp(mimes[i], prefs[pos]) == 0) {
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

static void offer_free(OFFER *offer) {
  if (!offer) {
    return;
  }

  ext_data_control_offer_v1_destroy(offer->offer);
  for (int i = 0; i < offer->count; i++) {
    free(offer->mimes[i]);
  }

  free(offer);
}

static void offer_mime(void *data, struct ext_data_control_offer_v1 *offer,
                       const char *mime) {
  (void)offer;
  OFFER *offer_at = data;

  if (strcmp(mime, CTUI_WM_WLCLIP_OURS) == 0) {
    offer_at->ours = 1;
  }

  else if (strcmp(mime, CTUI_WM_WLCLIP_SECRET) == 0) {
    offer_at->secret = 1;
  }

  else if (offer_at->count < CTUI_WM_WLCLIP_MAX_MIMES) {
    offer_at->mimes[offer_at->count++] = strdup(mime);
  }
}

static const struct ext_data_control_offer_v1_listener OFFER_LISTENER = {
    .offer = offer_mime};

/* --- reading a selection --- */

static void read_stop(CTUI_WM_WLCLIP *clip) {
  if (clip->read_fd >= 0) {
    close(clip->read_fd);
  }

  clip->read_fd = -1;
  clip->in_len = 0;
  clip->read_deadline = 0;
}

static void read_start(CTUI_WM_WLCLIP *clip, OFFER *offer, const char *mime) {
  int pipe_fds[2];
  if (pipe2(pipe_fds, O_CLOEXEC) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - pipe: %s\n", strerror(errno));
    return;
  }

  fcntl(pipe_fds[0], F_SETFL, O_NONBLOCK);
  ext_data_control_offer_v1_receive(offer->offer, mime, pipe_fds[1]);
  wl_display_flush(clip->display);
  close(pipe_fds[1]);
  clip->read_fd = pipe_fds[0];
  clip->in_len = 0;
  clip->read_deadline = mono_ms() + CTUI_WM_WLCLIP_READ_MS;
}

static void read_some(CTUI_WM_WLCLIP *clip) {
  for (;;) {
    if (clip->in_len + 65536 > clip->in_cap) {
      clip->in_cap = (clip->in_len + 65536) * 2;
      clip->in = realloc(clip->in, clip->in_cap);
    }

    ssize_t got_len = read(clip->read_fd, clip->in + clip->in_len,
                           clip->in_cap - clip->in_len - 1);
    if (got_len < 0 && errno == EINTR) {
      continue;
    }

    if (got_len < 0 && errno == EAGAIN) {
      return;
    }

    if (got_len < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:CLIP] - reading the selection: %s\n",
                strerror(errno));
      read_stop(clip);
      return;
    }

    if (got_len == 0) {
      size_t len = clip->in_len;
      clip->in[len] = '\0';
      read_stop(clip);

      if (clip->got) {
        clip->got(clip, clip->in, len, clip->userdata);
      }

      return;
    }

    clip->in_len += (size_t)got_len;
    if (clip->in_len > CTUI_WM_WLCLIP_MAX_READ) {
      ctui_logf(E_INF, "[CTUI_WM:CLIP] - selection over %d bytes, not read\n",
                CTUI_WM_WLCLIP_MAX_READ);
      read_stop(clip);
      return;
    }
  }
}

/* --- the data device --- */

static void device_offer(void *data, struct ext_data_control_device_v1 *dev,
                         struct ext_data_control_offer_v1 *offer) {
  (void)dev;
  CTUI_WM_WLCLIP *clip = data;
  OFFER *offer_at = calloc(1, sizeof *offer_at);

  offer_at->w = clip;
  offer_at->offer = offer;
  ext_data_control_offer_v1_add_listener(offer, &OFFER_LISTENER, offer_at);
  /* one that never became a selection is replaced by the next */
  offer_free(clip->pending);
  clip->pending = offer_at;
}

/* the OFFER behind a selection event's offer: the one introduced just
 * before it (NULL if it's some other one, which the protocol rules out) */
static OFFER *claim(CTUI_WM_WLCLIP *clip,
                    struct ext_data_control_offer_v1 *id) {
  OFFER *offer = clip->pending;
  if (!id || !offer || offer->offer != id) {
    return NULL;
  }

  clip->pending = NULL;
  return offer;
}

static void device_selection(void *data, struct ext_data_control_device_v1 *dev,
                             struct ext_data_control_offer_v1 *id) {
  (void)dev;
  CTUI_WM_WLCLIP *clip = data;

  read_stop(clip);
  offer_free(clip->selection);
  clip->selection = claim(clip, id);
  OFFER *offer = clip->selection;

  if (!offer && id) {
    clip->empty_at = 0;
    if (clip->got) {
      clip->got(clip, NULL, 0, clip->userdata);
    }

    return;
  }

  if (!offer) {
    if (clip->self_cleared) {
      clip->self_cleared = 0;
    }

    else {
      clip->empty_at = mono_ms() + CTUI_WM_WLCLIP_EMPTY_MS;
    }

    return;
  }

  clip->self_cleared = 0;
  clip->empty_at = 0;

  if (offer->ours) {
    return;
  }

  int mime = offer->secret
                 ? -1
                 : ctui_wm_wlclip_text_mime((const char *const *)offer->mimes,
                                            offer->count);
  if (mime < 0) {
    if (offer->secret) {
      ctui_log(E_INF, "[CTUI_WM:CLIP] - a password was copied: not kept\n");
    }

    if (clip->got) {
      clip->got(clip, NULL, 0, clip->userdata);
    }

    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:CLIP] - new selection, reading %s @ tick %d\n",
            offer->mimes[mime], ctui_tick_advance());
  read_start(clip, offer, offer->mimes[mime]);
}

static void device_primary(void *data, struct ext_data_control_device_v1 *dev,
                           struct ext_data_control_offer_v1 *id) {
  (void)dev;
  CTUI_WM_WLCLIP *clip = data;

  offer_free(clip->primary);
  clip->primary = claim(clip, id);
}

static void device_finished(void *data,
                            struct ext_data_control_device_v1 *dev) {
  CTUI_WM_WLCLIP *clip = data;
  ctui_log(E_WRN, "[CTUI_WM:CLIP] - the data device went away\n");
  ext_data_control_device_v1_destroy(dev);
  clip->device = NULL;
}

static const struct ext_data_control_device_v1_listener DEVICE_LISTENER = {
    .data_offer = device_offer,
    .selection = device_selection,
    .finished = device_finished,
    .primary_selection = device_primary};

/* --- our own selection --- */

/* write() without dying of SIGPIPE when the paster went away */
static ssize_t write_nosigpipe(int fd, const char *buf, size_t len) {
  sigset_t pipe_set;
  sigset_t old;

  sigemptyset(&pipe_set);
  sigaddset(&pipe_set, SIGPIPE);
  sigprocmask(SIG_BLOCK, &pipe_set, &old);
  ssize_t sent = write(fd, buf, len);
  int err = errno;

  if (sent < 0 && err == EPIPE) {
    struct timespec zero = {0, 0};
    sigtimedwait(&pipe_set, NULL, &zero);
  }

  sigprocmask(SIG_SETMASK, &old, NULL);
  errno = err;
  return sent;
}

static void write_drop(CTUI_WM_WLCLIP *clip, int i) {
  close(clip->writes[i].fd);
  free(clip->writes[i].data);
  clip->writes[i] = clip->writes[--clip->nwrites];
}

static void write_some(CTUI_WM_WLCLIP *clip, int i) {
  while (clip->writes[i].off < clip->writes[i].len) {
    ssize_t sent = write_nosigpipe(clip->writes[i].fd,
                                   clip->writes[i].data + clip->writes[i].off,
                                   clip->writes[i].len - clip->writes[i].off);
    if (sent < 0 && errno == EINTR) {
      continue;
    }

    if (sent < 0 && errno == EAGAIN) {
      return;
    }

    if (sent <= 0) {
      break;
    }

    clip->writes[i].off += (size_t)sent;
  }

  write_drop(clip, i);
}

static void source_send(void *data, struct ext_data_control_source_v1 *src,
                        const char *mime, int fd) {
  (void)mime;
  CTUI_WM_WLCLIP *clip = data;

  if (src != clip->source || clip->nwrites == CTUI_WM_WLCLIP_MAX_WRITES) {
    close(fd);
    return;
  }

  fcntl(fd, F_SETFL, O_NONBLOCK);
  int i = clip->nwrites++;

  clip->writes[i].fd = fd;
  /* binary-safe: an image's bytes hold NULs */
  clip->writes[i].data = malloc(clip->len ? clip->len : 1);
  memcpy(clip->writes[i].data, clip->text, clip->len);
  clip->writes[i].len = clip->len;
  clip->writes[i].off = 0;
  write_some(clip, i);
}

static void source_cancelled(void *data,
                             struct ext_data_control_source_v1 *src) {
  CTUI_WM_WLCLIP *clip = data;
  if (src == clip->source) {
    clip->source = NULL;
  }

  ext_data_control_source_v1_destroy(src);
}

static const struct ext_data_control_source_v1_listener SOURCE_LISTENER = {
    .send = source_send, .cancelled = source_cancelled};

void ctui_wm_wlclip_set(CTUI_WM_WLCLIP *clip, const char *text, size_t len) {
  ctui_wm_wlclip_set_data(clip, text, len, NULL);
}

void ctui_wm_wlclip_set_data(CTUI_WM_WLCLIP *clip, const char *text, size_t len,
                             const char *mime) {
  if (!clip->display || !clip->device) {
    return;
  }

  struct ext_data_control_source_v1 *old = clip->source;
  clip->source = NULL;
  clip->empty_at = 0;

  if (!text) {
    clip->self_cleared = 1;
    ext_data_control_device_v1_set_selection(clip->device, NULL);
  }

  else {
    free(clip->text);
    clip->text = malloc(len + 1);
    memcpy(clip->text, text, len);
    clip->text[len] = '\0';
    clip->len = len;
    clip->source =
        ext_data_control_manager_v1_create_data_source(clip->manager);
    ext_data_control_source_v1_add_listener(clip->source, &SOURCE_LISTENER,
                                            clip);
    static const char *const mimes[] = {"text/plain;charset=utf-8",
                                        "text/plain", "UTF8_STRING", "STRING",
                                        "TEXT"};

    if (mime) {
      ext_data_control_source_v1_offer(clip->source, mime);
    }

    for (size_t i = 0; !mime && i < sizeof mimes / sizeof *mimes; i++) {
      ext_data_control_source_v1_offer(clip->source, mimes[i]);
    }

    ext_data_control_source_v1_offer(clip->source, CTUI_WM_WLCLIP_OURS);
    ext_data_control_device_v1_set_selection(clip->device, clip->source);
  }

  /* the old one's cancelled event would find nobody: drop it now */
  if (old) {
    ext_data_control_source_v1_destroy(old);
  }

  wl_display_flush(clip->display);
}

/* --- the connection --- */

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *iface,
                            uint32_t version) {
  (void)version;
  CTUI_WM_WLCLIP *clip = data;

  if (!clip->seat && strcmp(iface, wl_seat_interface.name) == 0) {
    clip->seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
  }

  else if (strcmp(iface, ext_data_control_manager_v1_interface.name) == 0) {
    clip->manager = wl_registry_bind(registry, name,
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

int ctui_wm_wlclip_open(CTUI_WM_WLCLIP *clip) {
  void (*got)(CTUI_WM_WLCLIP *, const char *, size_t, void *) = clip->got;
  void (*emptied)(CTUI_WM_WLCLIP *, void *) = clip->emptied;
  void *userdata = clip->userdata;

  *clip = (CTUI_WM_WLCLIP){
      .got = got, .emptied = emptied, .userdata = userdata, .read_fd = -1};

  clip->display = wl_display_connect(NULL);
  if (!clip->display) {
    ctui_log(E_WRN, "[CTUI_WM:CLIP] - no Wayland compositor to talk to\n");
    return -1;
  }

  clip->registry = wl_display_get_registry(clip->display);
  wl_registry_add_listener(clip->registry, &REGISTRY_LISTENER, clip);
  wl_display_roundtrip(clip->display);

  if (!clip->seat || !clip->manager) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - the compositor has no %s\n",
              clip->seat ? "ext-data-control-v1" : "seat");
    ctui_wm_wlclip_close(clip);
    return -1;
  }

  clip->device =
      ext_data_control_manager_v1_get_data_device(clip->manager, clip->seat);
  ext_data_control_device_v1_add_listener(clip->device, &DEVICE_LISTENER, clip);
  wl_display_flush(clip->display);
  ctui_logf(E_INF, "[CTUI_WM:CLIP] - following the clipboard @ tick %d\n",
            ctui_tick_advance());

  return 0;
}

int ctui_wm_wlclip_connected(const CTUI_WM_WLCLIP *clip) {
  return clip->display != NULL;
}

void ctui_wm_wlclip_close(CTUI_WM_WLCLIP *clip) {
  read_stop(clip);
  while (clip->nwrites > 0) {
    write_drop(clip, 0);
  }

  if (clip->display) {
    if (clip->reading_events) {
      wl_display_cancel_read(clip->display);
    }

    offer_free(clip->pending);
    offer_free(clip->selection);
    offer_free(clip->primary);

    if (clip->source) {
      ext_data_control_source_v1_destroy(clip->source);
    }

    if (clip->device) {
      ext_data_control_device_v1_destroy(clip->device);
    }

    if (clip->manager) {
      ext_data_control_manager_v1_destroy(clip->manager);
    }

    if (clip->seat) {
      wl_seat_destroy(clip->seat);
    }

    wl_registry_destroy(clip->registry);
    wl_display_disconnect(clip->display);
  }

  free(clip->in);
  free(clip->text);
  *clip = (CTUI_WM_WLCLIP){.got = clip->got,
                           .emptied = clip->emptied,
                           .userdata = clip->userdata,
                           .read_fd = -1};
}

int ctui_wm_wlclip_prepare(CTUI_WM_WLCLIP *clip, struct pollfd *pfds, int cap) {
  if (!clip->display || cap < 1) {
    return 0;
  }

  while (wl_display_prepare_read(clip->display) != 0) {
    if (wl_display_dispatch_pending(clip->display) < 0) {
      ctui_logf(E_ERR, "[CTUI_WM:CLIP] - lost the compositor: %s\n",
                strerror(wl_display_get_error(clip->display)));
      ctui_wm_wlclip_close(clip);
      return 0;
    }
  }

  clip->reading_events = 1;
  wl_display_flush(clip->display);
  int count = 0;

  pfds[count++] =
      (struct pollfd){.fd = wl_display_get_fd(clip->display), .events = POLLIN};
  if (clip->read_fd >= 0 && count < cap) {
    pfds[count++] = (struct pollfd){.fd = clip->read_fd, .events = POLLIN};
  }

  for (int i = 0; i < clip->nwrites && count < cap; i++) {
    pfds[count++] =
        (struct pollfd){.fd = clip->writes[i].fd, .events = POLLOUT};
  }

  return count;
}

void ctui_wm_wlclip_dispatch(CTUI_WM_WLCLIP *clip, const struct pollfd *pfds,
                             int count, long now_ms) {
  (void)now_ms;
  if (!clip->display) {
    return;
  }

  int display_fd = wl_display_get_fd(clip->display);
  int ok = 1;

  for (int poll_at = 0; poll_at < count; poll_at++) {
    if (!pfds[poll_at].revents) {
      continue;
    }

    if (pfds[poll_at].fd == display_fd && clip->reading_events) {
      clip->reading_events = 0;
      ok = wl_display_read_events(clip->display) == 0;
    }

    else if (pfds[poll_at].fd == clip->read_fd) {
      read_some(clip);
    }

    else {
      for (int i = 0; i < clip->nwrites; i++) {
        if (clip->writes[i].fd == pfds[poll_at].fd) {
          write_some(clip, i);
          break;
        }
      }
    }
  }

  if (clip->reading_events) {
    clip->reading_events = 0;
    wl_display_cancel_read(clip->display);
  }

  if (ok) {
    ok = wl_display_dispatch_pending(clip->display) >= 0;
  }

  if (!ok) {
    ctui_logf(E_ERR, "[CTUI_WM:CLIP] - lost the compositor: %s\n",
              strerror(wl_display_get_error(clip->display)));
    ctui_wm_wlclip_close(clip);
  }
}

long ctui_wm_wlclip_next_ms(const CTUI_WM_WLCLIP *clip, long now_ms) {
  long next = -1;
  if (clip->read_fd >= 0) {
    next = clip->read_deadline > now_ms ? clip->read_deadline - now_ms : 0;
  }

  if (clip->empty_at) {
    long in = clip->empty_at > now_ms ? clip->empty_at - now_ms : 0;
    next = next < 0 || in < next ? in : next;
  }

  return next;
}

void ctui_wm_wlclip_tick(CTUI_WM_WLCLIP *clip, long now_ms) {
  if (clip->empty_at && now_ms >= clip->empty_at) {
    clip->empty_at = 0;
    if (clip->emptied) {
      clip->emptied(clip, clip->userdata);
    }
  }

  if (clip->read_fd >= 0 && now_ms >= clip->read_deadline) {
    ctui_log(E_INF, "[CTUI_WM:CLIP] - the selection's owner is too slow; "
                    "not read\n");
    read_stop(clip);
  }
}
