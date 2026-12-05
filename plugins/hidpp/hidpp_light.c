/* the mouse's lights: 0x8071's zones and effects, 0x8081's LEDs one by one
 * (hidpp.h says the protocol) */

#include "hidpp_internal.h"

#include <string.h>

enum { FEATURE_RGB = 0x8071, FEATURE_PERKEY = 0x8081 };
enum { EFFECT_OFF = 0, EFFECT_STATIC = 1 };
#define PERKEY_PAGES 3
#define PERKEY_PAGE_BYTES 14

int ctui_wm_hidpp_leds_set(const int *leds, int n) {
  for (int i = 0; i < n; i++) {
    if (leds[i] != CTUI_WM_HIDPP_LED_SAME) {
      return 1;
    }
  }
  return 0;
}

static int leds_set(const CTUI_WM_HIDPP_DEV *d) {
  return ctui_wm_hidpp_leds_set(d->leds, d->led_n);
}

void ctui_wm_hidpp_light_probe(CTUI_WM_HIDPP_DEV *d) {
  d->zone_n = 0;
  d->led_n = 0;
  d->sw = d->idle = 0;
  ctui_wm_hidpp_push_feature(d, CTUI_WM_HIDPP_FEAT_RGB, FEATURE_RGB);
  ctui_wm_hidpp_push_feature(d, CTUI_WM_HIDPP_FEAT_PERKEY, FEATURE_PERKEY);
}

/* software control: flags 4 = tell us when idle, 2 = when used again;
 * give = hand them back */
static void push_sw(CTUI_WM_HIDPP_DEV *d, int give, int flags) {
  unsigned char p[3] = {1, give ? 0 : 3, give ? 0 : (unsigned char)flags};
  ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_RGB_SW, d->f_rgb, 5, p, 3);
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
    ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_RGB_SET, d->f_rgb, 1, p, 13);
  }
}

/* every LED in its colour (as the light: base), four a message, then the
 * frame that shows them */
static void push_leds(CTUI_WM_HIDPP_DEV *d, int base) {
  for (int i = 0; i < d->led_n; i += 4) {
    unsigned char p[16] = {0};
    int n = 0;
    for (int k = i; k < d->led_n && k < i + 4; k++, n++) {
      int c = d->leds[k] == CTUI_WM_HIDPP_LED_SAME  ? base
              : d->leds[k] == CTUI_WM_HIDPP_LED_OFF ? 0
                                                    : d->leds[k];
      p[n * 4] = d->led_id[k];
      p[n * 4 + 1] = (unsigned char)(c >> 16);
      p[n * 4 + 2] = (unsigned char)(c >> 8);
      p[n * 4 + 3] = (unsigned char)c;
    }
    ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PERKEY_SET, d->f_perkey, 1, p, n * 4);
  }
  unsigned char end = 0;
  ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PERKEY_FRAME, d->f_perkey, 7, &end, 1);
}

/* what's wanted, lit: the zones (static under LEDs that are set: black
 * when the light is off or the mouse's own), then the LEDs */
static void show(CTUI_WM_HIDPP_DEV *d) {
  if (!leds_set(d)) {
    push_light(d, d->light);
    return;
  }
  int base = d->light >= 0 ? d->light : 0;
  push_light(d, base);
  push_leds(d, base);
}

/* whether anything is lit: the light, or an LED of its own */
static int lit(const CTUI_WM_HIDPP_DEV *d) {
  if (d->light >= 0) {
    return 1;
  }
  for (int i = 0; i < d->led_n; i++) {
    if (d->leds[i] >= 0) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_hidpp_light_set(CTUI_WM_HIDPP_DEV *d, int light, const int *leds) {
  if (!d->f_rgb || !d->zone_n) {
    return;
  }
  d->light = light;
  memcpy(d->leds, leds, sizeof d->leds);
  d->idle = 0;
  if (light == CTUI_WM_HIDPP_LIGHT_PROFILE && !leds_set(d)) {
    if (d->sw) {
      push_sw(d, 1, 0);
      d->sw = 0;
    }
    return;
  }
  push_sw(d, 0, 4);
  d->sw = 1;
  show(d);
}

int ctui_wm_hidpp_light_differs(const CTUI_WM_HIDPP_DEV *d,
                                const CTUI_WM_HIDPP_WANT *w) {
  int leds = ctui_wm_hidpp_leds_set(w->leds, d->led_n);
  if (w->light != d->light ||
      memcmp(w->leds, d->leds, sizeof *d->leds * (size_t)d->led_n) != 0) {
    return 1;
  }
  return (w->light != CTUI_WM_HIDPP_LIGHT_PROFILE || leds) && !d->sw;
}

void ctui_wm_hidpp_light_activity(CTUI_WM_HIDPP_DEV *d, int active,
                                  long now_ms) {
  if (!d->sw || !lit(d) || active == !d->idle) {
    return; /* not ours, off anyway, or the burst's repeats */
  }
  d->idle = !active;
  push_sw(d, 0, active ? 4 : 2);
  if (active) {
    show(d);
  } else {
    push_light(d, CTUI_WM_HIDPP_LIGHT_OFF);
  }
  ctui_wm_hidpp_send_head(d, now_ms);
}

void ctui_wm_hidpp_light_reshow(CTUI_WM_HIDPP_DEV *d) {
  if (d->sw && !d->idle && lit(d)) {
    show(d);
  }
}

void ctui_wm_hidpp_light_give(CTUI_WM_HIDPP_DEV *d) {
  if (d->sw) {
    push_sw(d, 1, 0); /* the profile's lights with it */
    d->sw = d->idle = 0;
  }
  d->light = CTUI_WM_HIDPP_LIGHT_PROFILE;
  for (int i = 0; i < CTUI_WM_HIDPP_MAX_LEDS; i++) {
    d->leds[i] = CTUI_WM_HIDPP_LED_SAME;
  }
}

/* a page of 0x8081's key bitmap: its keys appended (1-254, at most
 * CTUI_WM_HIDPP_MAX_LEDS) */
static void perkey_page(CTUI_WM_HIDPP_DEV *d, const unsigned char *p) {
  int page = p[1];
  for (int k = 0; k < PERKEY_PAGE_BYTES; k++) {
    for (int b = 0; b < 8; b++) {
      int key = (page * PERKEY_PAGE_BYTES + k) * 8 + b;
      if ((p[2 + k] >> b & 1) && key >= 1 && key <= 254 &&
          d->led_n < CTUI_WM_HIDPP_MAX_LEDS) {
        d->led_id[d->led_n++] = (unsigned char)key;
      }
    }
  }
}

int ctui_wm_hidpp_light_reply(CTUI_WM_HIDPP_DEV *d, const CTUI_WM_HIDPP_REQ *q,
                              const unsigned char *p) {
  switch (q->kind) {
  case CTUI_WM_HIDPP_FEAT_RGB:
    d->f_rgb = p[0];
    if (d->f_rgb) {
      unsigned char s[3] = {0xff, 0xff, 0};
      ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_RGB_INFO, d->f_rgb, 0, s, 3);
    }
    return 1;
  case CTUI_WM_HIDPP_FEAT_PERKEY:
    d->f_perkey = p[0];
    for (int page = 0; d->f_perkey && page < PERKEY_PAGES; page++) {
      unsigned char s[2] = {0, (unsigned char)page};
      ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PERKEY_KEYS, d->f_perkey, 0, s, 2);
    }
    return 1;
  case CTUI_WM_HIDPP_PERKEY_KEYS:
    if (q->msg[5] < PERKEY_PAGES && p[1] == q->msg[5]) {
      perkey_page(d, p);
    }
    return 1;
  case CTUI_WM_HIDPP_RGB_INFO:
    d->zone_n = p[2] < CTUI_WM_HIDPP_MAX_ZONES ? p[2] : CTUI_WM_HIDPP_MAX_ZONES;
    for (int z = 0; z < d->zone_n; z++) {
      unsigned char s[3] = {(unsigned char)z, 0xff, 0};
      d->zone_static[z] = d->zone_off[z] = -1;
      ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_RGB_ZONE, d->f_rgb, 0, s, 3);
    }
    return 1;
  case CTUI_WM_HIDPP_RGB_ZONE: {
    int z = q->msg[4];
    for (int e = 0; z < d->zone_n && e < p[4] && e < 16; e++) {
      unsigned char s[3] = {(unsigned char)z, (unsigned char)e, 0};
      ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_RGB_EFFECT, d->f_rgb, 0, s, 3);
    }
    return 1;
  }
  case CTUI_WM_HIDPP_RGB_EFFECT: {
    int z = q->msg[4], e = q->msg[5], id = ctui_wm_hidpp_be16(p + 2);
    if (z < d->zone_n && id == EFFECT_STATIC && d->zone_static[z] < 0) {
      d->zone_static[z] = e;
    } else if (z < d->zone_n && id == EFFECT_OFF && d->zone_off[z] < 0) {
      d->zone_off[z] = e;
    }
    return 1;
  }
  case CTUI_WM_HIDPP_RGB_SW:
  case CTUI_WM_HIDPP_RGB_SET:
  case CTUI_WM_HIDPP_PERKEY_SET:
  case CTUI_WM_HIDPP_PERKEY_FRAME:
    return 1;
  default:
    return 0;
  }
}
