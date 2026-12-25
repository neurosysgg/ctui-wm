/* strdup(), strcasecmp() and the epoll/dirent bits are POSIX/Linux, not C11 */
#define _DEFAULT_SOURCE

#include "hidpp_internal.h"

#include "ctui.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <unistd.h>

enum {
  FEATURE_DPI = 0x2202,
  FEATURE_RATE = 0x8061,
  FEATURE_DPI_V1 = 0x2201,
  FEATURE_RATE_V1 = 0x8060,
  FEATURE_ONBOARD = 0x8100,
  FEATURE_WSTATUS = 0x1d4b,
};

static const int DEFAULT_PRESETS[] = {400, 800, 1600, 3200, 6400};

int ctui_wm_hidpp_init(CTUI_WM_HIDPP *hidpp, const CTUI_JSON *settings,
                       char *err, size_t cap) {
  *hidpp = (CTUI_WM_HIDPP){.epfd = -1, .sysfs = "/sys/class/hidraw"};
  if (settings && settings->type != CTUI_JSON_OBJECT) {
    snprintf(err, cap, "mouse: must be an object");
    return -1;
  }

  const CTUI_JSON *presets = ctui_json_get(settings, "presets");
  if (presets) {
    if (presets->type != CTUI_JSON_ARRAY || presets->count < 1 ||
        presets->count >
            (int)(sizeof hidpp->presets / sizeof *hidpp->presets)) {
      snprintf(err, cap, "mouse: \"presets\" is a list of 1-8 DPI values");
      return -1;
    }

    for (int i = 0; i < presets->count; i++) {
      int value = ctui_json_int(&presets->items[i], 0);
      if (value < 50 || value > 100000) {
        snprintf(err, cap, "mouse: \"presets\": %d isn't a DPI value", value);
        return -1;
      }

      hidpp->presets[hidpp->preset_n++] = value;
    }
  }

  else {
    for (size_t i = 0; i < sizeof DEFAULT_PRESETS / sizeof *DEFAULT_PRESETS;
         i++) {
      hidpp->presets[hidpp->preset_n++] = DEFAULT_PRESETS[i];
    }
  }

  const char *state = ctui_json_str(ctui_json_get(settings, "state"), "");
  const char *st = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");

  if (*state) {
    snprintf(hidpp->state_path, sizeof hidpp->state_path, "%s", state);
  }

  else if (st && *st) {
    snprintf(hidpp->state_path, sizeof hidpp->state_path,
             "%s/ctui-wm/mouse.json", st);
  }

  else {
    snprintf(hidpp->state_path, sizeof hidpp->state_path,
             "%s/.local/state/ctui-wm/mouse.json", home ? home : "/tmp");
  }

  return 0;
}

void ctui_wm_hidpp_free(CTUI_WM_HIDPP *hidpp) {
  for (int i = 0; i < hidpp->count; i++) {
    if (hidpp->devs[i].fd >= 0) {
      close(hidpp->devs[i].fd);
    }
  }

  hidpp->count = 0;
  if (hidpp->epfd >= 0) {
    close(hidpp->epfd);
  }

  hidpp->epfd = -1;
}

CTUI_WM_HIDPP_DEV *ctui_wm_hidpp_find(CTUI_WM_HIDPP *hidpp,
                                      const char *serial) {
  for (int i = 0; i < hidpp->count; i++) {
    if (strcasecmp(hidpp->devs[i].serial, serial) == 0) {
      return &hidpp->devs[i];
    }
  }

  return NULL;
}

/* --- requests --- */

void ctui_wm_hidpp_push(CTUI_WM_HIDPP_DEV *dev, CTUI_WM_HIDPP_KIND kind,
                        unsigned char feature, int func,
                        const unsigned char *params, int len) {
  if (dev->queued >= CTUI_WM_HIDPP_MAX_QUEUE) {
    ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - %s: queue full\n", dev->serial);
    return;
  }

  CTUI_WM_HIDPP_REQ *req = &dev->queue[dev->queued++];
  memset(req, 0, sizeof *req);
  req->kind = kind;
  req->msg[0] = 0x11;
  req->msg[1] = (unsigned char)dev->index;
  req->msg[2] = feature;
  req->msg[3] = (unsigned char)(func << 4 | CTUI_WM_HIDPP_SWID);

  if (len > 0) {
    /* params may be NULL then */
    memcpy(req->msg + 4, params, (size_t)(len > 16 ? 16 : len));
  }
}

void ctui_wm_hidpp_push_feature(CTUI_WM_HIDPP_DEV *dev, CTUI_WM_HIDPP_KIND kind,
                                int code) {
  unsigned char bytes[2] = {(unsigned char)(code >> 8), (unsigned char)code};
  ctui_wm_hidpp_push(dev, kind, 0, 0, bytes, 2);
}

void ctui_wm_hidpp_send_head(CTUI_WM_HIDPP_DEV *dev, long now_ms) {
  if (!dev->queued || dev->sent_at || dev->fd < 0) {
    return;
  }

  dev->sent_at = now_ms > 0 ? now_ms : 1;
  if (write(dev->fd, dev->queue[0].msg, 20) != 20) {
    /* answered as a timeout */
    ctui_logf(E_DBG, "[CTUI_WM:MOUSE] - %s: write: %s\n", dev->serial,
              strerror(errno));
  }
}

static void pop(CTUI_WM_HIDPP_DEV *dev) {
  if (dev->queued) {
    memmove(dev->queue, dev->queue + 1,
            sizeof *dev->queue * (size_t)--dev->queued);
  }

  dev->sent_at = 0;
}

static void probe(CTUI_WM_HIDPP_DEV *dev, long now_ms) {
  dev->queued = 0;
  dev->sent_at = 0;
  dev->probing = 1;
  dev->retry_at = 0;
  dev->dpi_raw_n = 0;
  dev->dpi_v1 = dev->rate_v1 = 0;
  dev->relight_at = 0;
  ctui_wm_hidpp_push_feature(dev, CTUI_WM_HIDPP_FEAT_DPI, FEATURE_DPI);
  ctui_wm_hidpp_push_feature(dev, CTUI_WM_HIDPP_FEAT_RATE, FEATURE_RATE);
  ctui_wm_hidpp_push_feature(dev, CTUI_WM_HIDPP_FEAT_ONBOARD, FEATURE_ONBOARD);
  ctui_wm_hidpp_light_probe(dev); /* a power cycle gave the lights back */
  ctui_wm_hidpp_push_feature(dev, CTUI_WM_HIDPP_FEAT_WSTATUS, FEATURE_WSTATUS);
  ctui_wm_hidpp_send_head(dev, now_ms);
}

CTUI_WM_HIDPP_DEV *ctui_wm_hidpp_add(CTUI_WM_HIDPP *hidpp, int fd, int index,
                                     const char *serial, const char *name,
                                     long now_ms) {
  if (hidpp->count >= CTUI_WM_HIDPP_MAX_DEVS) {
    return NULL;
  }

  CTUI_WM_HIDPP_DEV *dev = &hidpp->devs[hidpp->count++];
  *dev = (CTUI_WM_HIDPP_DEV){.fd = fd,
                             .index = index,
                             .lod = -1,
                             .light = CTUI_WM_HIDPP_LIGHT_PROFILE};

  for (int i = 0; i < CTUI_WM_HIDPP_MAX_LEDS; i++) {
    dev->leds[i] = CTUI_WM_HIDPP_LED_SAME;
  }

  snprintf(dev->serial, sizeof dev->serial, "%s", serial);
  if (strncmp(name, "Logitech ", 9) == 0) {
    name += 9;
  }

  snprintf(dev->name, sizeof dev->name, "%s", name);
  probe(dev, now_ms);
  return dev;
}

void ctui_wm_hidpp_remove(CTUI_WM_HIDPP *hidpp, CTUI_WM_HIDPP_DEV *dev) {
  int i = (int)(dev - hidpp->devs);
  if (i < 0 || i >= hidpp->count) {
    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:MOUSE] - %s (%s) gone\n", dev->name, dev->serial);
  if (dev->fd >= 0) {
    if (hidpp->epfd >= 0) {
      epoll_ctl(hidpp->epfd, EPOLL_CTL_DEL, dev->fd, NULL);
    }

    close(dev->fd);
  }

  memmove(&hidpp->devs[i], &hidpp->devs[i + 1],
          sizeof *hidpp->devs * (size_t)(hidpp->count - i - 1));
  hidpp->count--;
}

/* --- DPI lists --- */

int ctui_wm_hidpp_dpi_ranges(const unsigned char *raw, int len,
                             CTUI_WM_HIDPP_RANGE *out, int cap) {
  int count = 0;
  for (int i = 0; i + 1 < len && count < cap;) {
    int value = ctui_wm_hidpp_be16(raw + i);
    if (value == 0) {
      break;
    }

    if (value >> 13 == 7) {
      /* a step up to the next value, from the value before */
      if (i + 3 >= len || !count) {
        break;
      }

      int last = ctui_wm_hidpp_be16(raw + i + 2);
      CTUI_WM_HIDPP_RANGE *range = &out[count - 1];

      if (last <= range->to || (value & 0x1fff) == 0) {
        break; /* malformed */
      }

      if (range->from != range->to) {
        /* steps chained: 100 +1 200 +2 500 -> from where the last ended */
        if (count >= cap) {
          break;
        }

        range = &out[count++];
        *range = (CTUI_WM_HIDPP_RANGE){.from = out[count - 2].to,
                                       .to = out[count - 2].to};
      }

      range->step = value & 0x1fff;
      range->to =
          range->from + (last - range->from) / range->step * range->step;
      i += 4;
      continue;
    }

    /* a new value: joins the range before when it's that range's next */
    out[count++] = (CTUI_WM_HIDPP_RANGE){.from = value, .to = value, .step = 0};
    i += 2;
  }

  return count;
}

/* whether the list's bytes so far hold its end (a 0 value) */
static int dpi_list_done(const unsigned char *raw, int len) {
  for (int i = 0; i + 1 < len;) {
    int value = ctui_wm_hidpp_be16(raw + i);
    if (value == 0) {
      return 1;
    }

    i += value >> 13 == 7 ? 4 : 2;
  }

  return 0;
}

int ctui_wm_hidpp_dpi_snap(const CTUI_WM_HIDPP_DEV *dev, int dpi) {
  int best = dpi;
  int dist = -1;

  for (int i = 0; i < dev->dpi_n; i++) {
    const CTUI_WM_HIDPP_RANGE *range = &dev->dpis[i];
    int value = dpi < range->from ? range->from
                : dpi > range->to ? range->to
                                  : dpi;

    if (range->step > 0) {
      value = range->from + (value - range->from + range->step / 2) /
                                range->step * range->step;
      value = value > range->to ? range->to : value;
    }

    int distance = value > dpi ? value - dpi : dpi - value;
    if (dist < 0 || distance < dist) {
      best = value;
      dist = distance;
    }
  }

  return best;
}

/* the list's next value past dpi (dir +1/-1), or dpi at its end */
static int dpi_next(const CTUI_WM_HIDPP_DEV *dev, int dpi, int dir) {
  int best = dpi;
  for (int i = 0; i < dev->dpi_n; i++) {
    const CTUI_WM_HIDPP_RANGE *range = &dev->dpis[i];
    int value;

    if (dir > 0) {
      if (range->to <= dpi) {
        continue;
      }

      value = dpi < range->from
                  ? range->from
                  : range->from +
                        ((dpi - range->from) / range->step + 1) * range->step;
      best = best == dpi || value < best ? value : best;
    }

    else {
      if (range->from >= dpi) {
        continue;
      }

      value = dpi > range->to ? range->to
                              : range->from + (dpi - 1 - range->from) /
                                                  range->step * range->step;
      best = best == dpi || value > best ? value : best;
    }
  }

  return best;
}

int ctui_wm_hidpp_dpi_step(const CTUI_WM_HIDPP_DEV *dev, int dpi, int dir) {
  /* on a grid of 50 below 1000, 100 up to 5000, then 500: 1650 -> 1700 */
  int base = dir > 0 ? dpi : dpi - 1;
  int step = base < 1000 ? 50 : base < 5000 ? 100 : 500;
  int want = dir > 0 ? (dpi / step + 1) * step : (dpi - 1) / step * step;
  int value = ctui_wm_hidpp_dpi_snap(dev, want);

  /* snapped back over a gap in the list: its next value that way */
  return dir > 0 ? (value > dpi ? value : dpi_next(dev, dpi, 1))
                 : (value < dpi ? value : dpi_next(dev, dpi, -1));
}

int ctui_wm_hidpp_dpi_min(const CTUI_WM_HIDPP_DEV *dev) {
  return dev->dpi_n ? dev->dpis[0].from : 0;
}
int ctui_wm_hidpp_dpi_max(const CTUI_WM_HIDPP_DEV *dev) {
  return dev->dpi_n ? dev->dpis[dev->dpi_n - 1].to : 0;
}

/* --- applying what the user wants --- */

int ctui_wm_hidpp_rate_bit(int hz) {
  for (int count = 0; count < CTUI_WM_HIDPP_RATES; count++) {
    if (125 << count == hz) {
      return count;
    }
  }

  return -1;
}

/* 0x8060 speaks in ms: the store's rate bit n (125 << n Hz) is 8 >> n ms */
static int bit_ms(int bit) { return bit >= 0 && bit <= 3 ? 8 >> bit : 0; }

void ctui_wm_hidpp_push_dpi_get(CTUI_WM_HIDPP_DEV *dev) {
  unsigned char sensor = 0;
  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_DPI_GET, dev->f_dpi,
                     dev->dpi_v1 ? 2 : 5, &sensor, 1);
}

void ctui_wm_hidpp_push_rate_get(CTUI_WM_HIDPP_DEV *dev) {
  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_RATE_GET, dev->f_rate,
                     dev->rate_v1 ? 1 : 2, NULL, 0);
}

static void push_rate_set(CTUI_WM_HIDPP_DEV *dev, int bit) {
  unsigned char param = (unsigned char)(dev->rate_v1 ? bit_ms(bit) : bit);
  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_RATE_SET, dev->f_rate,
                     dev->rate_v1 ? 2 : 3, &param, 1);
}

static void send_dpi(CTUI_WM_HIDPP_DEV *dev, int dpi, int lod) {
  if (dev->dpi_v1) {
    unsigned char bytes[3] = {0, (unsigned char)(dpi >> 8), (unsigned char)dpi};
    ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_DPI_SET, dev->f_dpi, 3, bytes, 3);
    dev->dpi = dev->dpi_y = dpi;

    return;
  }

  unsigned char px_at[6] = {0,
                            (unsigned char)(dpi >> 8),
                            (unsigned char)dpi,
                            dev->has_y ? (unsigned char)(dpi >> 8) : 0,
                            dev->has_y ? (unsigned char)dpi : 0,
                            dev->has_lod && lod >= 0 ? (unsigned char)lod : 0};
  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_DPI_SET, dev->f_dpi, 6, px_at, 6);
  dev->dpi = dev->dpi_y = dpi;

  if (dev->has_lod && lod >= 0) {
    dev->lod = lod;
  }
}

/* host mode, then the wants: queued (and the store updated at once) */
void ctui_wm_hidpp_apply(CTUI_WM_HIDPP_DEV *dev, const CTUI_WM_HIDPP_WANT *w,
                         long now_ms) {
  if (!w || !dev->ready || !dev->f_dpi) {
    return;
  }

  /* a mapping of ours: onboard on it (the buttons only act there), DPI and
   * rate from it; else host mode with the settings */
  int on_profile = ctui_wm_hidpp_profile_apply(dev, w);
  if (on_profile == 2 && dev->f_rgb && dev->zone_n) {
    dev->relight_at = now_ms + CTUI_WM_HIDPP_RELIGHT_MS;
  }

  if (on_profile) {
    int bit = ctui_wm_hidpp_rate_bit(w->rate);
    if (bit >= 0 && (dev->rates & 1u << bit)) {
      dev->rate = w->rate; /* in the profile */
    }
  }

  else {
    if (dev->f_onboard && dev->onboard) {
      unsigned char host = 2;
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_MODE_SET, dev->f_onboard, 1, &host,
                         1);
      dev->onboard = 0;
    }

    if (w->dpi > 0 || w->lod >= 0) {
      send_dpi(dev, w->dpi > 0 ? ctui_wm_hidpp_dpi_snap(dev, w->dpi) : dev->dpi,
               w->lod >= 0 ? w->lod : dev->lod);
    }

    int bit = ctui_wm_hidpp_rate_bit(w->rate);
    if (dev->f_rate && bit >= 0 && (dev->rates & 1u << bit)) {
      push_rate_set(dev, bit);
      dev->rate = w->rate;
    }
  }

  if (ctui_wm_hidpp_light_differs(dev, w)) {
    ctui_wm_hidpp_light_set(dev, w->light, w->leds);
  }

  ctui_wm_hidpp_send_head(dev, now_ms);
}

/* --- replies --- */

static void offline(CTUI_WM_HIDPP_DEV *dev, long now_ms, const char *why) {
  /* asleep: tried every CTUI_WM_HIDPP_RETRY_MS, said once */
  ctui_logf(dev->online ? E_INF : E_DBG,
            "[CTUI_WM:MOUSE] - %s (%s): %s, trying every %d s\n", dev->name,
            dev->serial, why, CTUI_WM_HIDPP_RETRY_MS / 1000);
  dev->online = 0;
  dev->probing = 0;
  dev->queued = 0;
  dev->sent_at = 0;
  dev->retry_at = now_ms + CTUI_WM_HIDPP_RETRY_MS;
}

/* the reply r (its 16 parameter bytes at r + 4) to the head of `dev`'s queue */
static void reply(CTUI_WM_HIDPP *hidpp, CTUI_WM_HIDPP_DEV *dev,
                  const CTUI_WM_HIDPP_REQ *req, const unsigned char *bytes) {
  (void)hidpp;
  if (ctui_wm_hidpp_light_reply(dev, req, bytes) ||
      ctui_wm_hidpp_profile_reply(dev, req, bytes)) {
    return;
  }

  switch (req->kind) {
  case CTUI_WM_HIDPP_FEAT_DPI:
    dev->f_dpi = bytes[0];
    if (!dev->f_dpi) {
      ctui_wm_hidpp_push_feature(dev, CTUI_WM_HIDPP_FEAT_DPI_V1,
                                 FEATURE_DPI_V1);
    }

    else {
      unsigned char src_px[3] = {0, 0, 0};
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_DPI_CAPS, dev->f_dpi, 1, src_px, 1);
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_DPI_LIST, dev->f_dpi, 2, src_px, 3);
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_DPI_GET, dev->f_dpi, 5, src_px, 1);
    }

    break;
  case CTUI_WM_HIDPP_FEAT_RATE:
    dev->f_rate = bytes[0];
    if (!dev->f_rate) {
      ctui_wm_hidpp_push_feature(dev, CTUI_WM_HIDPP_FEAT_RATE_V1,
                                 FEATURE_RATE_V1);
    }

    else {
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_RATE_LIST, dev->f_rate, 1, NULL, 0);
      ctui_wm_hidpp_push_rate_get(dev);
    }

    break;
  case CTUI_WM_HIDPP_FEAT_DPI_V1:
    dev->f_dpi = bytes[0];
    dev->dpi_v1 = dev->f_dpi != 0;

    if (dev->f_dpi) {
      unsigned char sensor = 0;
      dev->has_y = dev->has_lod = 0;
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_DPI_LIST, dev->f_dpi, 1, &sensor,
                         1);
      ctui_wm_hidpp_push_dpi_get(dev);
    }

    break;
  case CTUI_WM_HIDPP_FEAT_RATE_V1:
    dev->f_rate = bytes[0];
    dev->rate_v1 = dev->f_rate != 0;

    if (dev->f_rate) {
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_RATE_LIST, dev->f_rate, 0, NULL, 0);
      ctui_wm_hidpp_push_rate_get(dev);
    }

    break;
  case CTUI_WM_HIDPP_FEAT_ONBOARD:
    dev->f_onboard = bytes[0];
    if (dev->f_onboard) {
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_MODE_GET, dev->f_onboard, 2, NULL,
                         0);
    }

    ctui_wm_hidpp_profile_probe(dev);
    break;
  case CTUI_WM_HIDPP_FEAT_WSTATUS:
    dev->f_wstatus = bytes[0];
    break;
  case CTUI_WM_HIDPP_DPI_CAPS:
    dev->has_y = bytes[2] & 1;
    dev->has_lod = (bytes[2] & 2) != 0;
    break;
  case CTUI_WM_HIDPP_DPI_LIST: {
    if (dev->dpi_v1) {
      /* one reply: [sensor, the list's 15 bytes] */
      dev->dpi_n = ctui_wm_hidpp_dpi_ranges(bytes + 1, 15, dev->dpis,
                                            CTUI_WM_HIDPP_MAX_RANGES);
      break;
    }

    int page = bytes[2];
    int room = (int)sizeof dev->dpi_raw - dev->dpi_raw_n;
    int count = room < 13 ? room : 13;

    memcpy(dev->dpi_raw + dev->dpi_raw_n, bytes + 3, (size_t)count);
    dev->dpi_raw_n += count;

    if (!dpi_list_done(dev->dpi_raw, dev->dpi_raw_n) && count == 13 &&
        page < 8) {
      /* the next page, before anything else */
      unsigned char params[3] = {0, 0, (unsigned char)(page + 1)};
      CTUI_WM_HIDPP_REQ keep[CTUI_WM_HIDPP_MAX_QUEUE];
      int kept = dev->queued - 1;

      memcpy(keep, dev->queue + 1, sizeof *keep * (size_t)kept);
      dev->queued = 1; /* the head, popped by the caller */
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_DPI_LIST, dev->f_dpi, 2, params, 3);
      memcpy(dev->queue + 2, keep, sizeof *keep * (size_t)kept);
      dev->queued += kept;
    }

    else {
      dev->dpi_n = ctui_wm_hidpp_dpi_ranges(
          dev->dpi_raw, dev->dpi_raw_n, dev->dpis, CTUI_WM_HIDPP_MAX_RANGES);
    }

    break;
  }

  case CTUI_WM_HIDPP_DPI_GET: {
    if (dev->dpi_v1) {
      int value = ctui_wm_hidpp_be16(bytes + 1); /* 0: the default's in use */
      dev->dpi = dev->dpi_y = value ? value : ctui_wm_hidpp_be16(bytes + 3);
      dev->lod = -1;
      break;
    }

    int x = ctui_wm_hidpp_be16(bytes + 1);
    int y = ctui_wm_hidpp_be16(bytes + 5);

    dev->dpi = x ? x : ctui_wm_hidpp_be16(bytes + 3);
    dev->dpi_y = y ? y : ctui_wm_hidpp_be16(bytes + 7);
    dev->lod = dev->has_lod ? bytes[9] : -1;
    break;
  }

  case CTUI_WM_HIDPP_RATE_LIST:
    if (dev->rate_v1) {
      /* bit n = n + 1 ms; only 1, 2, 4 and 8 ms are on the store's list */
      dev->rates = 0;
      for (int button = 0; button <= 3; button++) {
        if (bytes[0] & 1u << (bit_ms(button) - 1)) {
          dev->rates |= 1u << button;
        }
      }

      break;
    }

    dev->rates =
        (unsigned)ctui_wm_hidpp_be16(bytes) & ((1u << CTUI_WM_HIDPP_RATES) - 1);
    break;
  case CTUI_WM_HIDPP_RATE_GET:
    if (dev->rate_v1) {
      dev->rate =
          bytes[0] == 1 || bytes[0] == 2 || bytes[0] == 4 || bytes[0] == 8
              ? 1000 / bytes[0]
              : 0;
      break;
    }

    dev->rate = bytes[0] < CTUI_WM_HIDPP_RATES ? 125 << bytes[0] : 0;
    break;
  case CTUI_WM_HIDPP_MODE_GET:
    dev->onboard = bytes[0] == 1;
    if (dev->onboard) {
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROFILE_GET, dev->f_onboard, 4,
                         NULL, 0);
    }

    break;
  case CTUI_WM_HIDPP_PROFILE_GET:
    dev->profile = ctui_wm_hidpp_be16(bytes);
    break;
  case CTUI_WM_HIDPP_DPI_SET:
  case CTUI_WM_HIDPP_RATE_SET:
  case CTUI_WM_HIDPP_MODE_SET:
    break;
  default: /* the lights': taken above */
    break;
  }
}

int ctui_wm_hidpp_input(CTUI_WM_HIDPP *hidpp, CTUI_WM_HIDPP_DEV *dev,
                        const unsigned char *report, int len, long now_ms) {
  if (len < 7 || (report[0] != 0x10 && report[0] != 0x11) ||
      report[1] != dev->index) {
    return 0;
  }

  const CTUI_WM_HIDPP_REQ *req =
      dev->queued && dev->sent_at ? &dev->queue[0] : NULL;
  /* HID++ 1.0 error (the receiver's: the device isn't there) */
  if (report[2] == 0x8f) {
    if (req && report[3] == req->msg[2] && report[4] == req->msg[3]) {
      offline(dev, now_ms, "not answering");
      return 1;
    }

    return 0;
  }

  if (report[2] == 0xff) {
    if (req && report[3] == req->msg[2] && report[4] == req->msg[3]) {
      ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - %s: request %02x%02x: error %d\n",
                dev->serial, req->msg[2], req->msg[3], report[5]);
      int was_probe = req->kind <= CTUI_WM_HIDPP_FEAT_WSTATUS;

      pop(dev);
      if (was_probe) {
        offline(dev, now_ms, "probe refused");
        return 1;
      }

      goto next;
    }

    return 0;
  }

  if ((report[3] & 0x0f) == 0) {
    /* an event: the mouse (re)connected -> read it (and set it) again */
    if (dev->f_wstatus && report[2] == dev->f_wstatus && !dev->probing) {
      ctui_logf(E_INF, "[CTUI_WM:MOUSE] - %s (%s) connected\n", dev->name,
                dev->serial);
      probe(dev, now_ms);
    }

    else if (dev->f_rgb && report[2] == dev->f_rgb && report[3] >> 4 == 1) {
      ctui_wm_hidpp_light_activity(dev, report[4] != 0, now_ms);
    }

    else if (dev->dpi_v1 && report[2] == dev->f_dpi && report[3] >> 4 == 0) {
      /* the mouse's own DPI buttons (onboard): [sensor, dpi, dpi] */
      int dpi = ctui_wm_hidpp_be16(report + 5);
      if (dev->sw) {
        /* the indicator took the LEDs: ours again after it */
        dev->relight_at = now_ms + CTUI_WM_HIDPP_RELIGHT_MS;
      }

      if (dpi > 0 && dpi != dev->dpi) {
        dev->dpi = dev->dpi_y = dpi;
        return 1;
      }
    }

    else if (dev->f_onboard && report[2] == dev->f_onboard &&
             report[3] >> 4 == 1) {
      /* the DPI level the mouse's buttons picked */
      int was = dev->level;
      dev->level = report[4] < CTUI_WM_HIDPP_LEVELS ? report[4] : -1;
      return dev->level != was;
    }

    return 0;
  }

  if (!req || report[2] != req->msg[2] || report[3] != req->msg[3]) {
    return 0; /* someone else's (the kernel's own sw id), or late */
  }

  unsigned char bytes[16] = {0};
  memcpy(bytes, report + 4, (size_t)(len - 4 > 16 ? 16 : len - 4));
  CTUI_WM_HIDPP_REQ was = *req;

  reply(hidpp, dev, &was, bytes);
  pop(dev);
  dev->online = 1;
  dev->retry_at = 0;

next:
  if (!dev->queued && dev->probing) {
    dev->probing = 0;
    dev->ready = 1;

    if (dev->f_dpi) {
      ctui_logf(
          E_INF, "[CTUI_WM:MOUSE] - %s (%s): %d dpi, %d Hz, %s @ tick %d\n",
          dev->name, dev->serial, dev->dpi, dev->rate,
          dev->onboard ? "onboard profile" : "host mode", ctui_tick_advance());
    }

    ctui_wm_hidpp_apply(dev, ctui_wm_hidpp_want(hidpp, dev->serial), now_ms);
  }

  ctui_wm_hidpp_send_head(dev, now_ms);
  return !dev->probing;
}

/* --- the devices --- */

int ctui_wm_hidpp_uevent(const char *text, int *index, char *serial,
                         size_t serial_cap, char *name, size_t name_cap) {
  int ours = 0;
  char phys[128] = "";

  *serial = *name = '\0';
  for (const char *line = text; *line;) {
    const char *end = strchr(line, '\n');
    int len = end ? (int)(end - line) : (int)strlen(line);

    if (len == 28 && strncmp(line, "DRIVER=logitech-hidpp-device", 28) == 0) {
      ours = 1;
    }

    else if (strncmp(line, "HID_UNIQ=", 9) == 0) {
      snprintf(serial, serial_cap, "%.*s", len - 9, line + 9);
    }

    else if (strncmp(line, "HID_NAME=", 9) == 0) {
      snprintf(name, name_cap, "%.*s", len - 9, line + 9);
    }

    else if (strncmp(line, "HID_PHYS=", 9) == 0) {
      snprintf(phys, sizeof phys, "%.*s", len - 9, line + 9);
    }

    line += len + (end != NULL);
  }

  if (!ours) {
    return 0;
  }

  /* behind a receiver "usb-.../input2:1": device 1; wired: 0xff */
  const char *slash = strrchr(phys, '/');
  const char *colon = slash ? strchr(slash, ':') : NULL;

  *index = colon ? atoi(colon + 1) : 0xff;
  if (*index <= 0 || *index > 0xff) {
    *index = 0xff;
  }

  return 1;
}

static void watch(CTUI_WM_HIDPP *hidpp, int fd) {
  struct epoll_event event = {.events = EPOLLIN, .data.fd = fd};
  epoll_ctl(hidpp->epfd, EPOLL_CTL_ADD, fd, &event);
}

static void rescan(CTUI_WM_HIDPP *hidpp, long now_ms) {
  hidpp->rescan_at = now_ms + CTUI_WM_HIDPP_RESCAN_MS;
  DIR *dir = opendir(hidpp->sysfs);

  if (!dir) {
    return;
  }

  struct dirent *entry;
  while ((entry = readdir(dir))) {
    if (strncmp(entry->d_name, "hidraw", 6) != 0) {
      continue;
    }

    char path[512];
    char text[2048];
    snprintf(path, sizeof path, "%s/%s/device/uevent", hidpp->sysfs,
             entry->d_name);
    FILE *file = fopen(path, "r");

    if (!file) {
      continue;
    }

    size_t got = fread(text, 1, sizeof text - 1, file);
    fclose(file);
    text[got] = '\0';
    int index;
    char serial[32];
    char name[64];

    if (!ctui_wm_hidpp_uevent(text, &index, serial, sizeof serial, name,
                              sizeof name)) {
      continue;
    }

    if (!*serial) {
      snprintf(serial, sizeof serial, "%.31s", entry->d_name);
    }

    char dev[64];
    snprintf(dev, sizeof dev, "/dev/%.50s", entry->d_name);
    CTUI_WM_HIDPP_DEV *hidpp_dev = ctui_wm_hidpp_find(hidpp, serial);

    if (hidpp_dev && strcmp(hidpp_dev->path, dev) == 0) {
      continue;
    }

    if (hidpp_dev) {
      ctui_wm_hidpp_remove(hidpp, hidpp_dev); /* moved to another node */
    }

    int fd = open(dev, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - %s (%s): %s\n", dev, name,
                strerror(errno));
      continue;
    }

    hidpp_dev = ctui_wm_hidpp_add(hidpp, fd, index, serial, name, now_ms);
    if (!hidpp_dev) {
      close(fd);
      continue;
    }

    snprintf(hidpp_dev->path, sizeof hidpp_dev->path, "%s", dev);
    watch(hidpp, fd);
    ctui_logf(E_DBG, "[CTUI_WM:MOUSE] - %s: %s (%s), device %d\n", dev,
              hidpp_dev->name, serial, index);
  }

  closedir(dir);
}

int ctui_wm_hidpp_open(CTUI_WM_HIDPP *hidpp, long now_ms) {
  hidpp->epfd = epoll_create1(EPOLL_CLOEXEC);
  if (hidpp->epfd < 0) {
    return -1;
  }

  ctui_wm_hidpp_load(hidpp);
  rescan(hidpp, now_ms);
  return 0;
}

int ctui_wm_hidpp_prepare(CTUI_WM_HIDPP *hidpp, struct pollfd *poll_fds) {
  if (hidpp->epfd < 0) {
    return 0;
  }

  *poll_fds = (struct pollfd){.fd = hidpp->epfd, .events = POLLIN};
  return 1;
}

void ctui_wm_hidpp_read(CTUI_WM_HIDPP *hidpp, CTUI_WM_HIDPP_DEV *dev,
                        long now_ms) {
  int shown = 0;
  unsigned char report[64];

  for (;;) {
    ssize_t got = read(dev->fd, report, sizeof report);
    if (got > 0) {
      shown |= ctui_wm_hidpp_input(hidpp, dev, report, (int)got, now_ms);
      continue;
    }

    if (got < 0 && (errno == EAGAIN || errno == EINTR)) {
      break;
    }

    ctui_wm_hidpp_remove(hidpp, dev); /* unplugged */
    shown = 1;
    break;
  }

  if (shown && hidpp->changed) {
    hidpp->changed(hidpp, hidpp->userdata);
  }
}

void ctui_wm_hidpp_dispatch(CTUI_WM_HIDPP *hidpp, const struct pollfd *poll_fds,
                            long now_ms) {
  if (!(poll_fds->revents & POLLIN)) {
    return;
  }

  struct epoll_event evs[CTUI_WM_HIDPP_MAX_DEVS];
  int total = epoll_wait(hidpp->epfd, evs, CTUI_WM_HIDPP_MAX_DEVS, 0);

  for (int i = 0; i < total; i++) {
    for (int k = 0; k < hidpp->count; k++) {
      if (hidpp->devs[k].fd == evs[i].data.fd) {
        ctui_wm_hidpp_read(hidpp, &hidpp->devs[k], now_ms);
        break;
      }
    }
  }
}

long ctui_wm_hidpp_next_ms(const CTUI_WM_HIDPP *hidpp, long now_ms) {
  long at = hidpp->epfd >= 0 ? hidpp->rescan_at : -1;
  for (int i = 0; i < hidpp->count; i++) {
    const CTUI_WM_HIDPP_DEV *dev = &hidpp->devs[i];
    long due = dev->sent_at    ? dev->sent_at + CTUI_WM_HIDPP_TIMEOUT_MS
               : dev->retry_at ? dev->retry_at
                               : -1;

    if (due >= 0 && (at < 0 || due < at)) {
      at = due;
    }

    if (dev->relight_at && (at < 0 || dev->relight_at < at)) {
      at = dev->relight_at;
    }
  }

  return at < 0 ? -1 : at > now_ms ? at - now_ms : 0;
}

void ctui_wm_hidpp_tick(CTUI_WM_HIDPP *hidpp, long now_ms) {
  int shown = 0;
  for (int i = 0; i < hidpp->count; i++) {
    CTUI_WM_HIDPP_DEV *dev = &hidpp->devs[i];
    if (dev->sent_at && now_ms - dev->sent_at >= CTUI_WM_HIDPP_TIMEOUT_MS) {
      shown |= dev->online;
      offline(dev, now_ms, "no answer");
    }

    else if (!dev->sent_at && dev->retry_at && now_ms >= dev->retry_at &&
             !(dev->ready && !dev->f_dpi)) {
      probe(dev, now_ms);
    }

    if (dev->relight_at && now_ms >= dev->relight_at) {
      dev->relight_at = 0;
      ctui_wm_hidpp_light_reshow(dev);
      ctui_wm_hidpp_send_head(dev, now_ms);
    }
  }

  if (hidpp->epfd >= 0 && now_ms >= hidpp->rescan_at) {
    rescan(hidpp, now_ms);
  }

  if (shown && hidpp->changed) {
    hidpp->changed(hidpp, hidpp->userdata);
  }
}
