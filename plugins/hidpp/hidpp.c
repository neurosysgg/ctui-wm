/* strdup(), strcasecmp() and the epoll/dirent bits are POSIX/Linux, not C11 */
#define _DEFAULT_SOURCE

#include "hidpp.h"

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
  FEATURE_RGB = 0x8071,
};

enum { EFFECT_OFF = 0, EFFECT_STATIC = 1 };

static const int DEFAULT_PRESETS[] = {400, 800, 1600, 3200, 6400};

int ctui_wm_hidpp_init(CTUI_WM_HIDPP *h, const CTUI_JSON *settings, char *err,
                       size_t cap) {
  *h = (CTUI_WM_HIDPP){.epfd = -1, .sysfs = "/sys/class/hidraw"};
  if (settings && settings->type != CTUI_JSON_OBJECT) {
    snprintf(err, cap, "mouse: must be an object");
    return -1;
  }
  const CTUI_JSON *presets = ctui_json_get(settings, "presets");
  if (presets) {
    if (presets->type != CTUI_JSON_ARRAY || presets->count < 1 ||
        presets->count > (int)(sizeof h->presets / sizeof *h->presets)) {
      snprintf(err, cap, "mouse: \"presets\" is a list of 1-8 DPI values");
      return -1;
    }
    for (int i = 0; i < presets->count; i++) {
      int v = ctui_json_int(&presets->items[i], 0);
      if (v < 50 || v > 100000) {
        snprintf(err, cap, "mouse: \"presets\": %d isn't a DPI value", v);
        return -1;
      }
      h->presets[h->preset_n++] = v;
    }
  } else {
    for (size_t i = 0; i < sizeof DEFAULT_PRESETS / sizeof *DEFAULT_PRESETS;
         i++) {
      h->presets[h->preset_n++] = DEFAULT_PRESETS[i];
    }
  }
  const char *state = ctui_json_str(ctui_json_get(settings, "state"), "");
  const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  if (*state) {
    snprintf(h->state_path, sizeof h->state_path, "%s", state);
  } else if (st && *st) {
    snprintf(h->state_path, sizeof h->state_path, "%s/ctui-wm/mouse.json", st);
  } else {
    snprintf(h->state_path, sizeof h->state_path,
             "%s/.local/state/ctui-wm/mouse.json", home ? home : "/tmp");
  }
  return 0;
}

void ctui_wm_hidpp_free(CTUI_WM_HIDPP *h) {
  for (int i = 0; i < h->count; i++) {
    if (h->devs[i].fd >= 0) {
      close(h->devs[i].fd);
    }
  }
  h->count = 0;
  if (h->epfd >= 0) {
    close(h->epfd);
  }
  h->epfd = -1;
}

CTUI_WM_HIDPP_DEV *ctui_wm_hidpp_find(CTUI_WM_HIDPP *h, const char *serial) {
  for (int i = 0; i < h->count; i++) {
    if (strcasecmp(h->devs[i].serial, serial) == 0) {
      return &h->devs[i];
    }
  }
  return NULL;
}

/* --- the wants --- */

const CTUI_WM_HIDPP_WANT *ctui_wm_hidpp_want(const CTUI_WM_HIDPP *h,
                                             const char *serial) {
  for (int i = 0; i < h->want_n; i++) {
    if (strcasecmp(h->wants[i].serial, serial) == 0) {
      return &h->wants[i];
    }
  }
  return NULL;
}

int ctui_wm_hidpp_load(CTUI_WM_HIDPP *h) {
  h->want_n = 0;
  FILE *f = fopen(h->state_path, "r");
  if (!f) {
    return errno == ENOENT ? 0 : -1;
  }
  char text[8192];
  size_t n = fread(text, 1, sizeof text - 1, f);
  fclose(f);
  text[n] = '\0';
  char err[128];
  CTUI_JSON *doc = ctui_json_parse(text, err, sizeof err);
  if (!doc || doc->type != CTUI_JSON_OBJECT) {
    ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - %s: %s\n", h->state_path,
              doc ? "not an object" : err);
    ctui_json_free(doc);
    return -1;
  }
  for (int i = 0; i < doc->count && h->want_n < CTUI_WM_HIDPP_MAX_DEVS; i++) {
    const CTUI_JSON *o = &doc->items[i];
    CTUI_WM_HIDPP_WANT *w = &h->wants[h->want_n++];
    snprintf(w->serial, sizeof w->serial, "%s", doc->keys[i]);
    w->dpi = ctui_json_int(ctui_json_get(o, "dpi"), 0);
    w->rate = ctui_json_int(ctui_json_get(o, "rate"), 0);
    w->lod = ctui_json_int(ctui_json_get(o, "lod"), -1);
    w->light =
        ctui_json_int(ctui_json_get(o, "light"), CTUI_WM_HIDPP_LIGHT_PROFILE);
  }
  ctui_json_free(doc);
  return 0;
}

int ctui_wm_hidpp_save(const CTUI_WM_HIDPP *h) {
  CTUI_BUF s = {0};
  ctui_buf_add(&s, "{", 1);
  for (int i = 0; i < h->want_n; i++) {
    const CTUI_WM_HIDPP_WANT *w = &h->wants[i];
    ctui_buf_add(&s, i ? ",\n  " : "\n  ", i ? 4 : 3);
    ctui_json_quote(&s, w->serial);
    ctui_buf_printf(&s,
                    ": {\"dpi\": %d, \"rate\": %d, \"lod\": %d, \"light\": %d}",
                    w->dpi, w->rate, w->lod, w->light);
  }
  ctui_buf_add(&s, "\n}\n", 3);
  char tmp[600];
  snprintf(tmp, sizeof tmp, "%s.tmp", h->state_path);
  FILE *f = fopen(tmp, "w");
  int ok = f && fputs(s.s, f) >= 0;
  ok = f && fclose(f) == 0 && ok && rename(tmp, h->state_path) == 0;
  free(s.s);
  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - can't save %s\n", h->state_path);
    return -1;
  }
  return 0;
}

/* --- requests --- */

static void push(CTUI_WM_HIDPP_DEV *d, CTUI_WM_HIDPP_KIND kind,
                 unsigned char feature, int func, const unsigned char *params,
                 int n) {
  if (d->queued >= CTUI_WM_HIDPP_MAX_QUEUE) {
    ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - %s: queue full\n", d->serial);
    return;
  }
  CTUI_WM_HIDPP_REQ *q = &d->queue[d->queued++];
  memset(q, 0, sizeof *q);
  q->kind = kind;
  q->msg[0] = 0x11;
  q->msg[1] = (unsigned char)d->index;
  q->msg[2] = feature;
  q->msg[3] = (unsigned char)(func << 4 | CTUI_WM_HIDPP_SWID);
  if (n > 0) { /* params may be NULL then */
    memcpy(q->msg + 4, params, (size_t)(n > 16 ? 16 : n));
  }
}

static void push_feature(CTUI_WM_HIDPP_DEV *d, CTUI_WM_HIDPP_KIND kind,
                         int code) {
  unsigned char p[2] = {(unsigned char)(code >> 8), (unsigned char)code};
  push(d, kind, 0, 0, p, 2);
}

/* the head of the queue written, if it isn't yet */
static void send_head(CTUI_WM_HIDPP_DEV *d, long now_ms) {
  if (!d->queued || d->sent_at || d->fd < 0) {
    return;
  }
  d->sent_at = now_ms > 0 ? now_ms : 1;
  if (write(d->fd, d->queue[0].msg, 20) != 20) {
    /* answered as a timeout */
    ctui_logf(E_DBG, "[CTUI_WM:MOUSE] - %s: write: %s\n", d->serial,
              strerror(errno));
  }
}

static void pop(CTUI_WM_HIDPP_DEV *d) {
  if (d->queued) {
    memmove(d->queue, d->queue + 1, sizeof *d->queue * (size_t)--d->queued);
  }
  d->sent_at = 0;
}

static void probe(CTUI_WM_HIDPP_DEV *d, long now_ms) {
  d->queued = 0;
  d->sent_at = 0;
  d->probing = 1;
  d->retry_at = 0;
  d->dpi_raw_n = 0;
  d->dpi_v1 = d->rate_v1 = 0;
  d->zone_n = 0;
  d->sw = d->idle = 0; /* a power cycle gave the lights back */
  push_feature(d, CTUI_WM_HIDPP_FEAT_DPI, FEATURE_DPI);
  push_feature(d, CTUI_WM_HIDPP_FEAT_RATE, FEATURE_RATE);
  push_feature(d, CTUI_WM_HIDPP_FEAT_ONBOARD, FEATURE_ONBOARD);
  push_feature(d, CTUI_WM_HIDPP_FEAT_RGB, FEATURE_RGB);
  push_feature(d, CTUI_WM_HIDPP_FEAT_WSTATUS, FEATURE_WSTATUS);
  send_head(d, now_ms);
}

CTUI_WM_HIDPP_DEV *ctui_wm_hidpp_add(CTUI_WM_HIDPP *h, int fd, int index,
                                     const char *serial, const char *name,
                                     long now_ms) {
  if (h->count >= CTUI_WM_HIDPP_MAX_DEVS) {
    return NULL;
  }
  CTUI_WM_HIDPP_DEV *d = &h->devs[h->count++];
  *d = (CTUI_WM_HIDPP_DEV){.fd = fd,
                           .index = index,
                           .lod = -1,
                           .light = CTUI_WM_HIDPP_LIGHT_PROFILE};
  snprintf(d->serial, sizeof d->serial, "%s", serial);
  if (strncmp(name, "Logitech ", 9) == 0) {
    name += 9;
  }
  snprintf(d->name, sizeof d->name, "%s", name);
  probe(d, now_ms);
  return d;
}

void ctui_wm_hidpp_remove(CTUI_WM_HIDPP *h, CTUI_WM_HIDPP_DEV *d) {
  int i = (int)(d - h->devs);
  if (i < 0 || i >= h->count) {
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:MOUSE] - %s (%s) gone\n", d->name, d->serial);
  if (d->fd >= 0) {
    if (h->epfd >= 0) {
      epoll_ctl(h->epfd, EPOLL_CTL_DEL, d->fd, NULL);
    }
    close(d->fd);
  }
  memmove(&h->devs[i], &h->devs[i + 1],
          sizeof *h->devs * (size_t)(h->count - i - 1));
  h->count--;
}

/* --- DPI lists --- */

static int be16(const unsigned char *p) { return p[0] << 8 | p[1]; }

int ctui_wm_hidpp_dpi_ranges(const unsigned char *raw, int n,
                             CTUI_WM_HIDPP_RANGE *out, int cap) {
  int count = 0;
  for (int i = 0; i + 1 < n && count < cap;) {
    int v = be16(raw + i);
    if (v == 0) {
      break;
    }
    if (v >> 13 == 7) {
      /* a step up to the next value, from the value before */
      if (i + 3 >= n || !count) {
        break;
      }
      int last = be16(raw + i + 2);
      CTUI_WM_HIDPP_RANGE *r = &out[count - 1];
      if (last <= r->to || (v & 0x1fff) == 0) {
        break; /* malformed */
      }
      if (r->from != r->to) {
        /* steps chained: 100 +1 200 +2 500 -> from where the last ended */
        if (count >= cap) {
          break;
        }
        r = &out[count++];
        *r = (CTUI_WM_HIDPP_RANGE){.from = out[count - 2].to,
                                   .to = out[count - 2].to};
      }
      r->step = v & 0x1fff;
      r->to = r->from + (last - r->from) / r->step * r->step;
      i += 4;
      continue;
    }
    /* a new value: joins the range before when it's that range's next */
    out[count++] = (CTUI_WM_HIDPP_RANGE){.from = v, .to = v, .step = 0};
    i += 2;
  }
  return count;
}

/* whether the list's bytes so far hold its end (a 0 value) */
static int dpi_list_done(const unsigned char *raw, int n) {
  for (int i = 0; i + 1 < n;) {
    int v = be16(raw + i);
    if (v == 0) {
      return 1;
    }
    i += v >> 13 == 7 ? 4 : 2;
  }
  return 0;
}

int ctui_wm_hidpp_dpi_snap(const CTUI_WM_HIDPP_DEV *d, int dpi) {
  int best = dpi, dist = -1;
  for (int i = 0; i < d->dpi_n; i++) {
    const CTUI_WM_HIDPP_RANGE *r = &d->dpis[i];
    int v = dpi < r->from ? r->from : dpi > r->to ? r->to : dpi;
    if (r->step > 0) {
      v = r->from + (v - r->from + r->step / 2) / r->step * r->step;
      v = v > r->to ? r->to : v;
    }
    int dd = v > dpi ? v - dpi : dpi - v;
    if (dist < 0 || dd < dist) {
      best = v;
      dist = dd;
    }
  }
  return best;
}

/* the list's next value past dpi (dir +1/-1), or dpi at its end */
static int dpi_next(const CTUI_WM_HIDPP_DEV *d, int dpi, int dir) {
  int best = dpi;
  for (int i = 0; i < d->dpi_n; i++) {
    const CTUI_WM_HIDPP_RANGE *r = &d->dpis[i];
    int v;
    if (dir > 0) {
      if (r->to <= dpi) {
        continue;
      }
      v = dpi < r->from ? r->from
                        : r->from + ((dpi - r->from) / r->step + 1) * r->step;
      best = best == dpi || v < best ? v : best;
    } else {
      if (r->from >= dpi) {
        continue;
      }
      v = dpi > r->to ? r->to
                      : r->from + (dpi - 1 - r->from) / r->step * r->step;
      best = best == dpi || v > best ? v : best;
    }
  }
  return best;
}

int ctui_wm_hidpp_dpi_step(const CTUI_WM_HIDPP_DEV *d, int dpi, int dir) {
  /* on a grid of 50 below 1000, 100 up to 5000, then 500: 1650 -> 1700 */
  int base = dir > 0 ? dpi : dpi - 1;
  int step = base < 1000 ? 50 : base < 5000 ? 100 : 500;
  int want = dir > 0 ? (dpi / step + 1) * step : (dpi - 1) / step * step;
  int v = ctui_wm_hidpp_dpi_snap(d, want);
  /* snapped back over a gap in the list: its next value that way */
  return dir > 0 ? (v > dpi ? v : dpi_next(d, dpi, 1))
                 : (v < dpi ? v : dpi_next(d, dpi, -1));
}

static int dpi_min(const CTUI_WM_HIDPP_DEV *d) {
  return d->dpi_n ? d->dpis[0].from : 0;
}
static int dpi_max(const CTUI_WM_HIDPP_DEV *d) {
  return d->dpi_n ? d->dpis[d->dpi_n - 1].to : 0;
}

/* --- applying what the user wants --- */

static int rate_bit(int hz) {
  for (int n = 0; n < CTUI_WM_HIDPP_RATES; n++) {
    if (125 << n == hz) {
      return n;
    }
  }
  return -1;
}

/* 0x8060 speaks in ms: the store's rate bit n (125 << n Hz) is 8 >> n ms */
static int bit_ms(int bit) { return bit >= 0 && bit <= 3 ? 8 >> bit : 0; }

static void push_dpi_get(CTUI_WM_HIDPP_DEV *d) {
  unsigned char s = 0;
  push(d, CTUI_WM_HIDPP_DPI_GET, d->f_dpi, d->dpi_v1 ? 2 : 5, &s, 1);
}

static void push_rate_get(CTUI_WM_HIDPP_DEV *d) {
  push(d, CTUI_WM_HIDPP_RATE_GET, d->f_rate, d->rate_v1 ? 1 : 2, NULL, 0);
}

static void push_rate_set(CTUI_WM_HIDPP_DEV *d, int bit) {
  unsigned char p = (unsigned char)(d->rate_v1 ? bit_ms(bit) : bit);
  push(d, CTUI_WM_HIDPP_RATE_SET, d->f_rate, d->rate_v1 ? 2 : 3, &p, 1);
}

static void send_dpi(CTUI_WM_HIDPP_DEV *d, int dpi, int lod) {
  if (d->dpi_v1) {
    unsigned char p[3] = {0, (unsigned char)(dpi >> 8), (unsigned char)dpi};
    push(d, CTUI_WM_HIDPP_DPI_SET, d->f_dpi, 3, p, 3);
    d->dpi = d->dpi_y = dpi;
    return;
  }
  unsigned char p[6] = {0,
                        (unsigned char)(dpi >> 8),
                        (unsigned char)dpi,
                        d->has_y ? (unsigned char)(dpi >> 8) : 0,
                        d->has_y ? (unsigned char)dpi : 0,
                        d->has_lod && lod >= 0 ? (unsigned char)lod : 0};
  push(d, CTUI_WM_HIDPP_DPI_SET, d->f_dpi, 6, p, 6);
  d->dpi = d->dpi_y = dpi;
  if (d->has_lod && lod >= 0) {
    d->lod = lod;
  }
}

/* --- the lights --- */

/* software control: flags 4 = tell us when idle, 2 = when used again;
 * give = hand them back */
static void push_sw(CTUI_WM_HIDPP_DEV *d, int give, int flags) {
  unsigned char p[3] = {1, give ? 0 : 3, give ? 0 : (unsigned char)flags};
  push(d, CTUI_WM_HIDPP_RGB_SW, d->f_rgb, 5, p, 3);
}

/* every zone static in rgb, or off (rgb < 0) */
static void push_light(CTUI_WM_HIDPP_DEV *d, int rgb) {
  for (int z = 0; z < d->zone_n; z++) {
    int e = rgb < 0 ? d->zone_off[z] : d->zone_static[z];
    unsigned char p[13] = {(unsigned char)z, 0};
    if (e < 0 && rgb < 0 && d->zone_static[z] >= 0) {
      e = d->zone_static[z]; /* no "disabled" effect: static black */
    }
    if (e < 0) {
      continue;
    }
    p[1] = (unsigned char)e;
    if (rgb >= 0) {
      p[2] = (unsigned char)(rgb >> 16);
      p[3] = (unsigned char)(rgb >> 8);
      p[4] = (unsigned char)rgb;
    }
    p[12] = 1;
    push(d, CTUI_WM_HIDPP_RGB_SET, d->f_rgb, 1, p, 13);
  }
}

/* the lights as wanted: taken and lit (or off), or given back */
static void set_light(CTUI_WM_HIDPP_DEV *d, int light) {
  if (!d->f_rgb || !d->zone_n) {
    return;
  }
  d->light = light;
  d->idle = 0;
  if (light == CTUI_WM_HIDPP_LIGHT_PROFILE) {
    if (d->sw) {
      push_sw(d, 1, 0);
      d->sw = 0;
    }
    return;
  }
  push_sw(d, 0, 4);
  d->sw = 1;
  push_light(d, light);
}

/* the mouse's user-activity event: lights off while it's idle */
static void activity(CTUI_WM_HIDPP_DEV *d, int active, long now_ms) {
  if (!d->sw || d->light == CTUI_WM_HIDPP_LIGHT_OFF || active == !d->idle) {
    return; /* not ours, off anyway, or the burst's repeats */
  }
  d->idle = !active;
  push_sw(d, 0, active ? 4 : 2);
  push_light(d, active ? d->light : CTUI_WM_HIDPP_LIGHT_OFF);
  send_head(d, now_ms);
}

/* host mode, then the wants: queued (and the store updated at once) */
static void apply(CTUI_WM_HIDPP_DEV *d, const CTUI_WM_HIDPP_WANT *w,
                  long now_ms) {
  if (!w || !d->ready || !d->f_dpi) {
    return;
  }
  if (d->f_onboard && d->onboard) {
    unsigned char host = 2;
    push(d, CTUI_WM_HIDPP_MODE_SET, d->f_onboard, 1, &host, 1);
    d->onboard = 0;
  }
  if (w->dpi > 0 || w->lod >= 0) {
    send_dpi(d, w->dpi > 0 ? ctui_wm_hidpp_dpi_snap(d, w->dpi) : d->dpi,
             w->lod >= 0 ? w->lod : d->lod);
  }
  int bit = rate_bit(w->rate);
  if (d->f_rate && bit >= 0 && (d->rates & 1u << bit)) {
    push_rate_set(d, bit);
    d->rate = w->rate;
  }
  if (w->light != d->light ||
      (w->light != CTUI_WM_HIDPP_LIGHT_PROFILE && !d->sw)) {
    set_light(d, w->light);
  }
  send_head(d, now_ms);
}

/* --- replies --- */

static void offline(CTUI_WM_HIDPP_DEV *d, long now_ms, const char *why) {
  /* asleep: tried every CTUI_WM_HIDPP_RETRY_MS, said once */
  ctui_logf(d->online ? E_INF : E_DBG,
            "[CTUI_WM:MOUSE] - %s (%s): %s, trying every %d s\n", d->name,
            d->serial, why, CTUI_WM_HIDPP_RETRY_MS / 1000);
  d->online = 0;
  d->probing = 0;
  d->queued = 0;
  d->sent_at = 0;
  d->retry_at = now_ms + CTUI_WM_HIDPP_RETRY_MS;
}

/* the reply r (its 16 parameter bytes at r + 4) to the head of d's queue */
static void reply(CTUI_WM_HIDPP *h, CTUI_WM_HIDPP_DEV *d,
                  const CTUI_WM_HIDPP_REQ *q, const unsigned char *p) {
  (void)h;
  switch (q->kind) {
  case CTUI_WM_HIDPP_FEAT_DPI:
    d->f_dpi = p[0];
    if (!d->f_dpi) {
      push_feature(d, CTUI_WM_HIDPP_FEAT_DPI_V1, FEATURE_DPI_V1);
    } else {
      unsigned char s[3] = {0, 0, 0};
      push(d, CTUI_WM_HIDPP_DPI_CAPS, d->f_dpi, 1, s, 1);
      push(d, CTUI_WM_HIDPP_DPI_LIST, d->f_dpi, 2, s, 3);
      push(d, CTUI_WM_HIDPP_DPI_GET, d->f_dpi, 5, s, 1);
    }
    break;
  case CTUI_WM_HIDPP_FEAT_RATE:
    d->f_rate = p[0];
    if (!d->f_rate) {
      push_feature(d, CTUI_WM_HIDPP_FEAT_RATE_V1, FEATURE_RATE_V1);
    } else {
      push(d, CTUI_WM_HIDPP_RATE_LIST, d->f_rate, 1, NULL, 0);
      push_rate_get(d);
    }
    break;
  case CTUI_WM_HIDPP_FEAT_DPI_V1:
    d->f_dpi = p[0];
    d->dpi_v1 = d->f_dpi != 0;
    if (d->f_dpi) {
      unsigned char s = 0;
      d->has_y = d->has_lod = 0;
      push(d, CTUI_WM_HIDPP_DPI_LIST, d->f_dpi, 1, &s, 1);
      push_dpi_get(d);
    }
    break;
  case CTUI_WM_HIDPP_FEAT_RATE_V1:
    d->f_rate = p[0];
    d->rate_v1 = d->f_rate != 0;
    if (d->f_rate) {
      push(d, CTUI_WM_HIDPP_RATE_LIST, d->f_rate, 0, NULL, 0);
      push_rate_get(d);
    }
    break;
  case CTUI_WM_HIDPP_FEAT_ONBOARD:
    d->f_onboard = p[0];
    if (d->f_onboard) {
      push(d, CTUI_WM_HIDPP_MODE_GET, d->f_onboard, 2, NULL, 0);
    }
    break;
  case CTUI_WM_HIDPP_FEAT_WSTATUS:
    d->f_wstatus = p[0];
    break;
  case CTUI_WM_HIDPP_FEAT_RGB:
    d->f_rgb = p[0];
    if (d->f_rgb) {
      unsigned char s[3] = {0xff, 0xff, 0};
      push(d, CTUI_WM_HIDPP_RGB_INFO, d->f_rgb, 0, s, 3);
    }
    break;
  case CTUI_WM_HIDPP_RGB_INFO:
    d->zone_n = p[2] < CTUI_WM_HIDPP_MAX_ZONES ? p[2] : CTUI_WM_HIDPP_MAX_ZONES;
    for (int z = 0; z < d->zone_n; z++) {
      unsigned char s[3] = {(unsigned char)z, 0xff, 0};
      d->zone_static[z] = d->zone_off[z] = -1;
      push(d, CTUI_WM_HIDPP_RGB_ZONE, d->f_rgb, 0, s, 3);
    }
    break;
  case CTUI_WM_HIDPP_RGB_ZONE: {
    int z = q->msg[4];
    for (int e = 0; z < d->zone_n && e < p[4] && e < 16; e++) {
      unsigned char s[3] = {(unsigned char)z, (unsigned char)e, 0};
      push(d, CTUI_WM_HIDPP_RGB_EFFECT, d->f_rgb, 0, s, 3);
    }
    break;
  }
  case CTUI_WM_HIDPP_RGB_EFFECT: {
    int z = q->msg[4], e = q->msg[5], id = be16(p + 2);
    if (z < d->zone_n && id == EFFECT_STATIC && d->zone_static[z] < 0) {
      d->zone_static[z] = e;
    } else if (z < d->zone_n && id == EFFECT_OFF && d->zone_off[z] < 0) {
      d->zone_off[z] = e;
    }
    break;
  }
  case CTUI_WM_HIDPP_DPI_CAPS:
    d->has_y = p[2] & 1;
    d->has_lod = (p[2] & 2) != 0;
    break;
  case CTUI_WM_HIDPP_DPI_LIST: {
    if (d->dpi_v1) {
      /* one reply: [sensor, the list's 15 bytes] */
      d->dpi_n = ctui_wm_hidpp_dpi_ranges(p + 1, 15, d->dpis,
                                          CTUI_WM_HIDPP_MAX_RANGES);
      break;
    }
    int page = p[2];
    int room = (int)sizeof d->dpi_raw - d->dpi_raw_n;
    int n = room < 13 ? room : 13;
    memcpy(d->dpi_raw + d->dpi_raw_n, p + 3, (size_t)n);
    d->dpi_raw_n += n;
    if (!dpi_list_done(d->dpi_raw, d->dpi_raw_n) && n == 13 && page < 8) {
      /* the next page, before anything else */
      unsigned char s[3] = {0, 0, (unsigned char)(page + 1)};
      CTUI_WM_HIDPP_REQ keep[CTUI_WM_HIDPP_MAX_QUEUE];
      int kept = d->queued - 1;
      memcpy(keep, d->queue + 1, sizeof *keep * (size_t)kept);
      d->queued = 1; /* the head, popped by the caller */
      push(d, CTUI_WM_HIDPP_DPI_LIST, d->f_dpi, 2, s, 3);
      memcpy(d->queue + 2, keep, sizeof *keep * (size_t)kept);
      d->queued += kept;
    } else {
      d->dpi_n = ctui_wm_hidpp_dpi_ranges(d->dpi_raw, d->dpi_raw_n, d->dpis,
                                          CTUI_WM_HIDPP_MAX_RANGES);
    }
    break;
  }
  case CTUI_WM_HIDPP_DPI_GET: {
    if (d->dpi_v1) {
      int v = be16(p + 1); /* 0: the default's in use */
      d->dpi = d->dpi_y = v ? v : be16(p + 3);
      d->lod = -1;
      break;
    }
    int x = be16(p + 1), y = be16(p + 5);
    d->dpi = x ? x : be16(p + 3);
    d->dpi_y = y ? y : be16(p + 7);
    d->lod = d->has_lod ? p[9] : -1;
    break;
  }
  case CTUI_WM_HIDPP_RATE_LIST:
    if (d->rate_v1) {
      /* bit n = n + 1 ms; only 1, 2, 4 and 8 ms are on the store's list */
      d->rates = 0;
      for (int b = 0; b <= 3; b++) {
        if (p[0] & 1u << (bit_ms(b) - 1)) {
          d->rates |= 1u << b;
        }
      }
      break;
    }
    d->rates = (unsigned)be16(p) & ((1u << CTUI_WM_HIDPP_RATES) - 1);
    break;
  case CTUI_WM_HIDPP_RATE_GET:
    if (d->rate_v1) {
      d->rate =
          p[0] == 1 || p[0] == 2 || p[0] == 4 || p[0] == 8 ? 1000 / p[0] : 0;
      break;
    }
    d->rate = p[0] < CTUI_WM_HIDPP_RATES ? 125 << p[0] : 0;
    break;
  case CTUI_WM_HIDPP_MODE_GET:
    d->onboard = p[0] == 1;
    if (d->onboard) {
      push(d, CTUI_WM_HIDPP_PROFILE_GET, d->f_onboard, 4, NULL, 0);
    }
    break;
  case CTUI_WM_HIDPP_PROFILE_GET:
    d->profile = be16(p);
    break;
  case CTUI_WM_HIDPP_DPI_SET:
  case CTUI_WM_HIDPP_RATE_SET:
  case CTUI_WM_HIDPP_MODE_SET:
  case CTUI_WM_HIDPP_RGB_SW:
  case CTUI_WM_HIDPP_RGB_SET:
    break;
  }
}

int ctui_wm_hidpp_input(CTUI_WM_HIDPP *h, CTUI_WM_HIDPP_DEV *d,
                        const unsigned char *r, int n, long now_ms) {
  if (n < 7 || (r[0] != 0x10 && r[0] != 0x11) || r[1] != d->index) {
    return 0;
  }
  const CTUI_WM_HIDPP_REQ *q = d->queued && d->sent_at ? &d->queue[0] : NULL;
  /* HID++ 1.0 error (the receiver's: the device isn't there) */
  if (r[2] == 0x8f) {
    if (q && r[3] == q->msg[2] && r[4] == q->msg[3]) {
      offline(d, now_ms, "not answering");
      return 1;
    }
    return 0;
  }
  if (r[2] == 0xff) {
    if (q && r[3] == q->msg[2] && r[4] == q->msg[3]) {
      ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - %s: request %02x%02x: error %d\n",
                d->serial, q->msg[2], q->msg[3], r[5]);
      int was_probe = q->kind <= CTUI_WM_HIDPP_FEAT_WSTATUS;
      pop(d);
      if (was_probe) {
        offline(d, now_ms, "probe refused");
        return 1;
      }
      goto next;
    }
    return 0;
  }
  if ((r[3] & 0x0f) == 0) {
    /* an event: the mouse (re)connected -> read it (and set it) again */
    if (d->f_wstatus && r[2] == d->f_wstatus && !d->probing) {
      ctui_logf(E_INF, "[CTUI_WM:MOUSE] - %s (%s) connected\n", d->name,
                d->serial);
      probe(d, now_ms);
    } else if (d->f_rgb && r[2] == d->f_rgb && r[3] >> 4 == 1) {
      activity(d, r[4] != 0, now_ms);
    }
    return 0;
  }
  if (!q || r[2] != q->msg[2] || r[3] != q->msg[3]) {
    return 0; /* someone else's (the kernel's own sw id), or late */
  }
  unsigned char p[16] = {0};
  memcpy(p, r + 4, (size_t)(n - 4 > 16 ? 16 : n - 4));
  CTUI_WM_HIDPP_REQ was = *q;
  reply(h, d, &was, p);
  pop(d);
  d->online = 1;
  d->retry_at = 0;
next:
  if (!d->queued && d->probing) {
    d->probing = 0;
    d->ready = 1;
    if (d->f_dpi) {
      ctui_logf(
          E_INF, "[CTUI_WM:MOUSE] - %s (%s): %d dpi, %d Hz, %s @ tick %d\n",
          d->name, d->serial, d->dpi, d->rate,
          d->onboard ? "onboard profile" : "host mode", ctui_tick_advance());
    }
    apply(d, ctui_wm_hidpp_want(h, d->serial), now_ms);
  }
  send_head(d, now_ms);
  return !d->probing;
}

/* --- extras and commands --- */

void ctui_wm_hidpp_extras(const CTUI_WM_HIDPP *h, CTUI_BUF *out, int *n) {
  for (int i = 0; i < h->count; i++) {
    const CTUI_WM_HIDPP_DEV *d = &h->devs[i];
    if (!d->f_dpi && d->ready) {
      continue; /* not a mouse */
    }
    if (!d->ready) {
      continue; /* not read yet (or never was: asleep since we started) */
    }
    char note[48];
    if (d->online) {
      snprintf(note, sizeof note, "%d dpi", d->dpi);
    } else {
      snprintf(note, sizeof note, "asleep");
    }
    ctui_buf_printf(out, "%s{\"serial\":", (*n)++ ? "," : "");
    ctui_json_quote(out, d->serial);
    ctui_buf_add(out, ",\"note\":", 8);
    ctui_json_quote(out, note);
    ctui_buf_add(out, ",\"widget\":\"hidpp\",\"arg\":", 24);
    ctui_json_quote(out, d->serial);
    ctui_buf_add(out, ",\"mouse\":{\"name\":", 17);
    ctui_json_quote(out, d->name);
    ctui_buf_printf(
        out,
        ",\"online\":%s,\"mode\":\"%s\",\"profile\":%d,\"dpi\":%d,"
        "\"dpi_min\":%d,\"dpi_max\":%d,\"rate\":%d,\"lod\":%d,\"rates\":[",
        d->online ? "true" : "false", d->onboard ? "onboard" : "host",
        d->profile, d->dpi, dpi_min(d), dpi_max(d), d->rate,
        d->has_lod ? d->lod : -1);
    int first = 1;
    for (int b = 0; b < CTUI_WM_HIDPP_RATES; b++) {
      if (d->rates & 1u << b) {
        ctui_buf_printf(out, "%s%d", first ? "" : ",", 125 << b);
        first = 0;
      }
    }
    ctui_buf_add(out, "],\"presets\":[", 13);
    for (int p = 0; p < h->preset_n; p++) {
      ctui_buf_printf(out, "%s%d", p ? "," : "",
                      ctui_wm_hidpp_dpi_snap(d, h->presets[p]));
    }
    ctui_buf_printf(out, "],\"lights\":%s,\"light\":%d}}",
                    d->f_rgb && d->zone_n ? "true" : "false", d->light);
  }
}

static CTUI_WM_HIDPP_WANT *want_for(CTUI_WM_HIDPP *h,
                                    const CTUI_WM_HIDPP_DEV *d) {
  for (int i = 0; i < h->want_n; i++) {
    if (strcasecmp(h->wants[i].serial, d->serial) == 0) {
      return &h->wants[i];
    }
  }
  if (h->want_n >= CTUI_WM_HIDPP_MAX_DEVS) {
    return NULL;
  }
  /* host mode keeps what the mouse has now */
  CTUI_WM_HIDPP_WANT *w = &h->wants[h->want_n++];
  *w = (CTUI_WM_HIDPP_WANT){
      .dpi = d->dpi, .rate = d->rate, .lod = d->lod, .light = d->light};
  snprintf(w->serial, sizeof w->serial, "%s", d->serial);
  return w;
}

int ctui_wm_hidpp_command(CTUI_WM_HIDPP *h, const CTUI_JSON *msg, long now_ms) {
  CTUI_WM_HIDPP_DEV *d =
      ctui_wm_hidpp_find(h, ctui_json_str(ctui_json_get(msg, "serial"), ""));
  if (!d || !d->ready || !d->f_dpi) {
    return 0;
  }
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  if (strcmp(action, "onboard") == 0) {
    for (int i = 0; i < h->want_n; i++) {
      if (strcasecmp(h->wants[i].serial, d->serial) == 0) {
        h->wants[i] = h->wants[--h->want_n];
        ctui_wm_hidpp_save(h);
        break;
      }
    }
    if (!d->f_onboard || !d->online || d->onboard) {
      return 0;
    }
    /* back to the profile: its values come back with it, read them */
    unsigned char mode = 1;
    if (d->sw) {
      push_sw(d, 1, 0); /* the profile's lights with it */
      d->sw = d->idle = 0;
    }
    d->light = CTUI_WM_HIDPP_LIGHT_PROFILE;
    push(d, CTUI_WM_HIDPP_MODE_SET, d->f_onboard, 1, &mode, 1);
    push(d, CTUI_WM_HIDPP_PROFILE_GET, d->f_onboard, 4, NULL, 0);
    push_dpi_get(d);
    if (d->f_rate) {
      push_rate_get(d);
    }
    d->onboard = 1;
    send_head(d, now_ms);
    return 1;
  }
  if (strcmp(action, "set") != 0 && strcmp(action, "host") != 0) {
    return 0;
  }
  CTUI_WM_HIDPP_WANT *w = want_for(h, d);
  if (!w) {
    return 0;
  }
  const CTUI_JSON *v;
  if ((v = ctui_json_get(msg, "dpi"))) {
    w->dpi = ctui_wm_hidpp_dpi_snap(d, ctui_json_int(v, d->dpi));
  } else if ((v = ctui_json_get(msg, "dpi_step"))) {
    w->dpi =
        ctui_wm_hidpp_dpi_step(d, d->dpi, ctui_json_int(v, 0) < 0 ? -1 : 1);
  }
  if ((v = ctui_json_get(msg, "rate"))) {
    int bit = rate_bit(ctui_json_int(v, 0));
    if (bit >= 0 && (d->rates & 1u << bit)) {
      w->rate = 125 << bit;
    }
  }
  if ((v = ctui_json_get(msg, "lod")) && d->has_lod) {
    int lod = ctui_json_int(v, -1);
    w->lod = lod >= 0 && lod <= 2 ? lod : w->lod;
  }
  if ((v = ctui_json_get(msg, "light")) && d->f_rgb && d->zone_n) {
    int light = ctui_json_int(v, w->light);
    w->light = light >= CTUI_WM_HIDPP_LIGHT_PROFILE && light <= 0xffffff
                   ? light
                   : w->light;
  }
  ctui_wm_hidpp_save(h);
  if (!d->online) {
    return 0; /* set when it wakes */
  }
  apply(d, w, now_ms);
  return 1;
}

/* --- the devices --- */

int ctui_wm_hidpp_uevent(const char *text, int *index, char *serial,
                         size_t serial_cap, char *name, size_t name_cap) {
  int ours = 0;
  char phys[128] = "";
  *serial = *name = '\0';
  for (const char *l = text; *l;) {
    const char *e = strchr(l, '\n');
    int len = e ? (int)(e - l) : (int)strlen(l);
    if (len == 28 && strncmp(l, "DRIVER=logitech-hidpp-device", 28) == 0) {
      ours = 1;
    } else if (strncmp(l, "HID_UNIQ=", 9) == 0) {
      snprintf(serial, serial_cap, "%.*s", len - 9, l + 9);
    } else if (strncmp(l, "HID_NAME=", 9) == 0) {
      snprintf(name, name_cap, "%.*s", len - 9, l + 9);
    } else if (strncmp(l, "HID_PHYS=", 9) == 0) {
      snprintf(phys, sizeof phys, "%.*s", len - 9, l + 9);
    }
    l += len + (e != NULL);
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

static void watch(CTUI_WM_HIDPP *h, int fd) {
  struct epoll_event ev = {.events = EPOLLIN, .data.fd = fd};
  epoll_ctl(h->epfd, EPOLL_CTL_ADD, fd, &ev);
}

static void rescan(CTUI_WM_HIDPP *h, long now_ms) {
  h->rescan_at = now_ms + CTUI_WM_HIDPP_RESCAN_MS;
  DIR *dir = opendir(h->sysfs);
  if (!dir) {
    return;
  }
  struct dirent *e;
  while ((e = readdir(dir))) {
    if (strncmp(e->d_name, "hidraw", 6) != 0) {
      continue;
    }
    char path[512], text[2048];
    snprintf(path, sizeof path, "%s/%s/device/uevent", h->sysfs, e->d_name);
    FILE *f = fopen(path, "r");
    if (!f) {
      continue;
    }
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    int index;
    char serial[32], name[64];
    if (!ctui_wm_hidpp_uevent(text, &index, serial, sizeof serial, name,
                              sizeof name)) {
      continue;
    }
    if (!*serial) {
      snprintf(serial, sizeof serial, "%.31s", e->d_name);
    }
    char dev[64];
    snprintf(dev, sizeof dev, "/dev/%.50s", e->d_name);
    CTUI_WM_HIDPP_DEV *d = ctui_wm_hidpp_find(h, serial);
    if (d && strcmp(d->path, dev) == 0) {
      continue;
    }
    if (d) {
      ctui_wm_hidpp_remove(h, d); /* moved to another node */
    }
    int fd = open(dev, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - %s (%s): %s\n", dev, name,
                strerror(errno));
      continue;
    }
    d = ctui_wm_hidpp_add(h, fd, index, serial, name, now_ms);
    if (!d) {
      close(fd);
      continue;
    }
    snprintf(d->path, sizeof d->path, "%s", dev);
    watch(h, fd);
    ctui_logf(E_DBG, "[CTUI_WM:MOUSE] - %s: %s (%s), device %d\n", dev, d->name,
              serial, index);
  }
  closedir(dir);
}

int ctui_wm_hidpp_open(CTUI_WM_HIDPP *h, long now_ms) {
  h->epfd = epoll_create1(EPOLL_CLOEXEC);
  if (h->epfd < 0) {
    return -1;
  }
  ctui_wm_hidpp_load(h);
  rescan(h, now_ms);
  return 0;
}

int ctui_wm_hidpp_prepare(CTUI_WM_HIDPP *h, struct pollfd *pfd) {
  if (h->epfd < 0) {
    return 0;
  }
  *pfd = (struct pollfd){.fd = h->epfd, .events = POLLIN};
  return 1;
}

void ctui_wm_hidpp_read(CTUI_WM_HIDPP *h, CTUI_WM_HIDPP_DEV *d, long now_ms) {
  int shown = 0;
  unsigned char r[64];
  for (;;) {
    ssize_t n = read(d->fd, r, sizeof r);
    if (n > 0) {
      shown |= ctui_wm_hidpp_input(h, d, r, (int)n, now_ms);
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
      break;
    }
    ctui_wm_hidpp_remove(h, d); /* unplugged */
    shown = 1;
    break;
  }
  if (shown && h->changed) {
    h->changed(h, h->userdata);
  }
}

void ctui_wm_hidpp_dispatch(CTUI_WM_HIDPP *h, const struct pollfd *pfd,
                            long now_ms) {
  if (!(pfd->revents & POLLIN)) {
    return;
  }
  struct epoll_event evs[CTUI_WM_HIDPP_MAX_DEVS];
  int n = epoll_wait(h->epfd, evs, CTUI_WM_HIDPP_MAX_DEVS, 0);
  for (int i = 0; i < n; i++) {
    for (int k = 0; k < h->count; k++) {
      if (h->devs[k].fd == evs[i].data.fd) {
        ctui_wm_hidpp_read(h, &h->devs[k], now_ms);
        break;
      }
    }
  }
}

long ctui_wm_hidpp_next_ms(const CTUI_WM_HIDPP *h, long now_ms) {
  long at = h->epfd >= 0 ? h->rescan_at : -1;
  for (int i = 0; i < h->count; i++) {
    const CTUI_WM_HIDPP_DEV *d = &h->devs[i];
    long due = d->sent_at    ? d->sent_at + CTUI_WM_HIDPP_TIMEOUT_MS
               : d->retry_at ? d->retry_at
                             : -1;
    if (due >= 0 && (at < 0 || due < at)) {
      at = due;
    }
  }
  return at < 0 ? -1 : at > now_ms ? at - now_ms : 0;
}

void ctui_wm_hidpp_tick(CTUI_WM_HIDPP *h, long now_ms) {
  int shown = 0;
  for (int i = 0; i < h->count; i++) {
    CTUI_WM_HIDPP_DEV *d = &h->devs[i];
    if (d->sent_at && now_ms - d->sent_at >= CTUI_WM_HIDPP_TIMEOUT_MS) {
      shown |= d->online;
      offline(d, now_ms, "no answer");
    } else if (!d->sent_at && d->retry_at && now_ms >= d->retry_at &&
               !(d->ready && !d->f_dpi)) {
      probe(d, now_ms);
    }
  }
  if (h->epfd >= 0 && now_ms >= h->rescan_at) {
    rescan(h, now_ms);
  }
  if (shown && h->changed) {
    h->changed(h, h->userdata);
  }
}
