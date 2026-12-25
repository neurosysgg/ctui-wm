/* the mouse's lights: 0x8071's zones and effects, 0x8081's LEDs one by one
 * (hidpp.h says the protocol) */

#include "hidpp_internal.h"

#include <string.h>

enum { FEATURE_RGB = 0x8071, FEATURE_PERKEY = 0x8081 };
enum { EFFECT_OFF = 0, EFFECT_STATIC = 1 };
#define PERKEY_PAGES 3
#define PERKEY_PAGE_BYTES 14

int ctui_wm_hidpp_leds_set(const int *leds, int count) {
  for (int i = 0; i < count; i++) {
    if (leds[i] != CTUI_WM_HIDPP_LED_SAME) {
      return 1;
    }
  }

  return 0;
}

static int leds_set(const CTUI_WM_HIDPP_DEV *dev) {
  return ctui_wm_hidpp_leds_set(dev->leds, dev->led_n);
}

void ctui_wm_hidpp_light_probe(CTUI_WM_HIDPP_DEV *dev) {
  dev->zone_n = 0;
  dev->led_n = 0;
  dev->sw = dev->idle = 0;
  ctui_wm_hidpp_push_feature(dev, CTUI_WM_HIDPP_FEAT_RGB, FEATURE_RGB);
  ctui_wm_hidpp_push_feature(dev, CTUI_WM_HIDPP_FEAT_PERKEY, FEATURE_PERKEY);
}

/* software control: flags 4 = tell us when idle, 2 = when used again;
 * give = hand them back */
static void push_sw(CTUI_WM_HIDPP_DEV *dev, int give, int flags) {
  unsigned char bytes[3] = {1, give ? 0 : 3, give ? 0 : (unsigned char)flags};
  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_RGB_SW, dev->f_rgb, 5, bytes, 3);
}

/* every zone static in rgb, or off (rgb < 0) */
static void push_light(CTUI_WM_HIDPP_DEV *dev, int rgb) {
  for (int z = 0; z < dev->zone_n; z++) {
    int effect = rgb < 0 ? dev->zone_off[z] : dev->zone_static[z];
    unsigned char bytes[13] = {(unsigned char)z, 0};

    if (effect < 0 && rgb < 0 && dev->zone_static[z] >= 0) {
      effect = dev->zone_static[z]; /* no "disabled" effect: static black */
    }

    if (effect < 0) {
      continue;
    }

    bytes[1] = (unsigned char)effect;
    if (rgb >= 0) {
      bytes[2] = (unsigned char)(rgb >> 16);
      bytes[3] = (unsigned char)(rgb >> 8);
      bytes[4] = (unsigned char)rgb;
    }

    bytes[12] = 1;
    ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_RGB_SET, dev->f_rgb, 1, bytes, 13);
  }
}

/* every LED in its colour (as the light: base), four a message, then the
 * frame that shows them */
static void push_leds(CTUI_WM_HIDPP_DEV *dev, int base) {
  for (int i = 0; i < dev->led_n; i += 4) {
    unsigned char bytes[16] = {0};
    int count = 0;

    for (int k = i; k < dev->led_n && k < i + 4; k++, count++) {
      int colour = dev->leds[k] == CTUI_WM_HIDPP_LED_SAME  ? base
                   : dev->leds[k] == CTUI_WM_HIDPP_LED_OFF ? 0
                                                           : dev->leds[k];
      bytes[count * 4] = dev->led_id[k];
      bytes[count * 4 + 1] = (unsigned char)(colour >> 16);
      bytes[count * 4 + 2] = (unsigned char)(colour >> 8);
      bytes[count * 4 + 3] = (unsigned char)colour;
    }

    ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PERKEY_SET, dev->f_perkey, 1, bytes,
                       count * 4);
  }

  unsigned char end = 0;
  ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PERKEY_FRAME, dev->f_perkey, 7, &end,
                     1);
}

/* what's wanted, lit: the zones (static under LEDs that are set: black
 * when the light is off or the mouse's own), then the LEDs */
static void show(CTUI_WM_HIDPP_DEV *dev) {
  if (!leds_set(dev)) {
    push_light(dev, dev->light);
    return;
  }

  int base = dev->light >= 0 ? dev->light : 0;
  push_light(dev, base);
  push_leds(dev, base);
}

/* whether anything is lit: the light, or an LED of its own */
static int lit(const CTUI_WM_HIDPP_DEV *dev) {
  if (dev->light >= 0) {
    return 1;
  }

  for (int i = 0; i < dev->led_n; i++) {
    if (dev->leds[i] >= 0) {
      return 1;
    }
  }

  return 0;
}

void ctui_wm_hidpp_light_set(CTUI_WM_HIDPP_DEV *dev, int light,
                             const int *leds) {
  if (!dev->f_rgb || !dev->zone_n) {
    return;
  }

  dev->light = light;
  memcpy(dev->leds, leds, sizeof dev->leds);
  dev->idle = 0;

  if (light == CTUI_WM_HIDPP_LIGHT_PROFILE && !leds_set(dev)) {
    if (dev->sw) {
      push_sw(dev, 1, 0);
      dev->sw = 0;
    }

    return;
  }

  push_sw(dev, 0, 4);
  dev->sw = 1;
  show(dev);
}

int ctui_wm_hidpp_light_differs(const CTUI_WM_HIDPP_DEV *dev,
                                const CTUI_WM_HIDPP_WANT *w) {
  int leds = ctui_wm_hidpp_leds_set(w->leds, dev->led_n);
  if (w->light != dev->light ||
      memcmp(w->leds, dev->leds, sizeof *dev->leds * (size_t)dev->led_n) != 0) {
    return 1;
  }

  return (w->light != CTUI_WM_HIDPP_LIGHT_PROFILE || leds) && !dev->sw;
}

void ctui_wm_hidpp_light_activity(CTUI_WM_HIDPP_DEV *dev, int active,
                                  long now_ms) {
  if (!dev->sw || !lit(dev) || active == !dev->idle) {
    return; /* not ours, off anyway, or the burst's repeats */
  }

  dev->idle = !active;
  push_sw(dev, 0, active ? 4 : 2);

  if (active) {
    show(dev);
  }

  else {
    push_light(dev, CTUI_WM_HIDPP_LIGHT_OFF);
  }

  ctui_wm_hidpp_send_head(dev, now_ms);
}

void ctui_wm_hidpp_light_reshow(CTUI_WM_HIDPP_DEV *dev) {
  if (dev->sw && !dev->idle && lit(dev)) {
    show(dev);
  }
}

void ctui_wm_hidpp_light_give(CTUI_WM_HIDPP_DEV *dev) {
  if (dev->sw) {
    push_sw(dev, 1, 0); /* the profile's lights with it */
    dev->sw = dev->idle = 0;
  }

  dev->light = CTUI_WM_HIDPP_LIGHT_PROFILE;
  for (int i = 0; i < CTUI_WM_HIDPP_MAX_LEDS; i++) {
    dev->leds[i] = CTUI_WM_HIDPP_LED_SAME;
  }
}

/* a page of 0x8081's key bitmap: its keys appended (1-254, at most
 * CTUI_WM_HIDPP_MAX_LEDS) */
static void perkey_page(CTUI_WM_HIDPP_DEV *dev, const unsigned char *bytes) {
  int page = bytes[1];
  for (int k = 0; k < PERKEY_PAGE_BYTES; k++) {
    for (int bit_at = 0; bit_at < 8; bit_at++) {
      int key = (page * PERKEY_PAGE_BYTES + k) * 8 + bit_at;
      if ((bytes[2 + k] >> bit_at & 1) && key >= 1 && key <= 254 &&
          dev->led_n < CTUI_WM_HIDPP_MAX_LEDS) {
        dev->led_id[dev->led_n++] = (unsigned char)key;
      }
    }
  }
}

int ctui_wm_hidpp_light_reply(CTUI_WM_HIDPP_DEV *dev,
                              const CTUI_WM_HIDPP_REQ *req,
                              const unsigned char *bytes) {
  switch (req->kind) {
  case CTUI_WM_HIDPP_FEAT_RGB:
    dev->f_rgb = bytes[0];
    if (dev->f_rgb) {
      unsigned char src_px[3] = {0xff, 0xff, 0};
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_RGB_INFO, dev->f_rgb, 0, src_px, 3);
    }

    return 1;
  case CTUI_WM_HIDPP_FEAT_PERKEY:
    dev->f_perkey = bytes[0];
    for (int page = 0; dev->f_perkey && page < PERKEY_PAGES; page++) {
      unsigned char params[2] = {0, (unsigned char)page};
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PERKEY_KEYS, dev->f_perkey, 0,
                         params, 2);
    }

    return 1;
  case CTUI_WM_HIDPP_PERKEY_KEYS:
    if (req->msg[5] < PERKEY_PAGES && bytes[1] == req->msg[5]) {
      perkey_page(dev, bytes);
    }

    return 1;
  case CTUI_WM_HIDPP_RGB_INFO:
    dev->zone_n =
        bytes[2] < CTUI_WM_HIDPP_MAX_ZONES ? bytes[2] : CTUI_WM_HIDPP_MAX_ZONES;
    for (int z = 0; z < dev->zone_n; z++) {
      unsigned char params[3] = {(unsigned char)z, 0xff, 0};
      dev->zone_static[z] = dev->zone_off[z] = -1;
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_RGB_ZONE, dev->f_rgb, 0, params, 3);
    }

    return 1;
  case CTUI_WM_HIDPP_RGB_ZONE: {
    int z = req->msg[4];
    for (int effect = 0; z < dev->zone_n && effect < bytes[4] && effect < 16;
         effect++) {
      unsigned char params[3] = {(unsigned char)z, (unsigned char)effect, 0};
      ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_RGB_EFFECT, dev->f_rgb, 0, params,
                         3);
    }

    return 1;
  }

  case CTUI_WM_HIDPP_RGB_EFFECT: {
    int z = req->msg[4];
    int error = req->msg[5];
    int id = ctui_wm_hidpp_be16(bytes + 2);

    if (z < dev->zone_n && id == EFFECT_STATIC && dev->zone_static[z] < 0) {
      dev->zone_static[z] = error;
    }

    else if (z < dev->zone_n && id == EFFECT_OFF && dev->zone_off[z] < 0) {
      dev->zone_off[z] = error;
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
