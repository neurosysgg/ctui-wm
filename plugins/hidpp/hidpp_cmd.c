/* the store's state file (the wants by serial), the extras the widgets
 * show and the hub's "mouse" commands (hidpp.h) */

/* strcasecmp() is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "hidpp_internal.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- the wants --- */

const CTUI_WM_HIDPP_WANT *ctui_wm_hidpp_want(const CTUI_WM_HIDPP *hidpp,
                                             const char *serial) {
  for (int i = 0; i < hidpp->want_n; i++) {
    if (strcasecmp(hidpp->wants[i].serial, serial) == 0) {
      return &hidpp->wants[i];
    }
  }

  return NULL;
}

int ctui_wm_hidpp_load(CTUI_WM_HIDPP *hidpp) {
  hidpp->want_n = 0;
  FILE *file = fopen(hidpp->state_path, "r");

  if (!file) {
    return errno == ENOENT ? 0 : -1;
  }

  char text[8192];
  size_t got = fread(text, 1, sizeof text - 1, file);

  fclose(file);
  text[got] = '\0';
  char err[128];
  CTUI_JSON *doc = ctui_json_parse(text, err, sizeof err);

  if (!doc || doc->type != CTUI_JSON_OBJECT) {
    ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - %s: %s\n", hidpp->state_path,
              doc ? "not an object" : err);
    ctui_json_free(doc);
    return -1;
  }

  for (int i = 0; i < doc->count && hidpp->want_n < CTUI_WM_HIDPP_MAX_DEVS;
       i++) {
    const CTUI_JSON *object = &doc->items[i];
    CTUI_WM_HIDPP_WANT *w = &hidpp->wants[hidpp->want_n++];

    snprintf(w->serial, sizeof w->serial, "%s", doc->keys[i]);
    w->dpi = ctui_json_int(ctui_json_get(object, "dpi"), 0);
    w->rate = ctui_json_int(ctui_json_get(object, "rate"), 0);
    w->lod = ctui_json_int(ctui_json_get(object, "lod"), -1);
    w->light = ctui_json_int(ctui_json_get(object, "light"),
                             CTUI_WM_HIDPP_LIGHT_PROFILE);
    const CTUI_JSON *leds = ctui_json_get(object, "leds");

    for (int k = 0; k < CTUI_WM_HIDPP_MAX_LEDS; k++) {
      int value = leds && leds->type == CTUI_JSON_ARRAY && k < leds->count
                      ? ctui_json_int(&leds->items[k], CTUI_WM_HIDPP_LED_SAME)
                      : CTUI_WM_HIDPP_LED_SAME;
      w->leds[k] = value >= CTUI_WM_HIDPP_LED_SAME && value <= 0xffffff
                       ? value
                       : CTUI_WM_HIDPP_LED_SAME;
    }

    const CTUI_JSON *boxes = ctui_json_get(object, "buttons");
    for (int k = 0; boxes && boxes->type == CTUI_JSON_ARRAY &&
                    k < boxes->count && k < CTUI_WM_HIDPP_MAX_BUTTONS;
         k++) {
      int button =
          ctui_wm_hidpp_button_parse(ctui_json_str(&boxes->items[k], ""));
      w->buttons[k] = button > 0 ? button : 0;
    }

    const CTUI_JSON *listing = ctui_json_get(object, "levels");
    for (int k = 0; listing && listing->type == CTUI_JSON_ARRAY &&
                    k < listing->count && k < CTUI_WM_HIDPP_LEVELS;
         k++) {
      int number = ctui_json_int(&listing->items[k], 0);
      w->levels[k] = number >= 50 && number <= 100000 ? number : 0;
    }

    int level = ctui_json_int(ctui_json_get(object, "level"), 0);
    w->level = level >= 1 && level <= CTUI_WM_HIDPP_LEVELS ? level : 0;
  }

  ctui_json_free(doc);
  return 0;
}

int ctui_wm_hidpp_save(const CTUI_WM_HIDPP *hidpp) {
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{", 1);

  for (int i = 0; i < hidpp->want_n; i++) {
    const CTUI_WM_HIDPP_WANT *w = &hidpp->wants[i];
    ctui_buf_add(&buf, i ? ",\n  " : "\n  ", i ? 4 : 3);
    ctui_json_quote(&buf, w->serial);
    ctui_buf_printf(&buf,
                    ": {\"dpi\": %d, \"rate\": %d, \"lod\": %d, \"light\": %d",
                    w->dpi, w->rate, w->lod, w->light);
    int last = CTUI_WM_HIDPP_MAX_LEDS;

    while (last > 0 && w->leds[last - 1] == CTUI_WM_HIDPP_LED_SAME) {
      last--;
    }

    for (int k = 0; k < last; k++) {
      /* only up to the last one set */
      ctui_buf_printf(&buf, "%s%d", k ? ", " : ", \"leds\": [", w->leds[k]);
    }

    if (last) {
      ctui_buf_add(&buf, "]", 1);
    }

    int button_count = CTUI_WM_HIDPP_MAX_BUTTONS;
    int nl = CTUI_WM_HIDPP_LEVELS;

    while (button_count > 0 && !w->buttons[button_count - 1]) {
      button_count--;
    }

    while (nl > 0 && !w->levels[nl - 1]) {
      nl--;
    }

    for (int k = 0; k < button_count; k++) {
      char name[48];
      ctui_wm_hidpp_button_name(w->buttons[k], name, sizeof name);
      ctui_buf_add(&buf, k ? ", " : ", \"buttons\": [", k ? 2 : 14);
      ctui_json_quote(&buf, name);
    }

    ctui_buf_add(&buf, "]", button_count ? 1 : 0);
    for (int k = 0; k < nl; k++) {
      ctui_buf_printf(&buf, "%s%d", k ? ", " : ", \"levels\": [", w->levels[k]);
    }

    ctui_buf_add(&buf, "]", nl ? 1 : 0);
    if (w->level) {
      ctui_buf_printf(&buf, ", \"level\": %d", w->level);
    }

    ctui_buf_add(&buf, "}", 1);
  }

  ctui_buf_add(&buf, "\n}\n", 3);
  char tmp[600];
  snprintf(tmp, sizeof tmp, "%s.tmp", hidpp->state_path);
  FILE *file = fopen(tmp, "w");
  int ok = file && fputs(buf.s, file) >= 0;

  ok = file && fclose(file) == 0 && ok && rename(tmp, hidpp->state_path) == 0;
  free(buf.s);

  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:MOUSE] - can't save %s\n", hidpp->state_path);
    return -1;
  }

  return 0;
}

/* --- extras and commands --- */

void ctui_wm_hidpp_extras(const CTUI_WM_HIDPP *hidpp, CTUI_BUF *out,
                          int *total) {
  for (int i = 0; i < hidpp->count; i++) {
    const CTUI_WM_HIDPP_DEV *dev = &hidpp->devs[i];
    if (!dev->f_dpi && dev->ready) {
      continue; /* not a mouse */
    }

    if (!dev->ready) {
      continue; /* not read yet (or never was: asleep since we started) */
    }

    char note[48];
    if (dev->online) {
      snprintf(note, sizeof note, "%d dpi", dev->dpi);
    }

    else {
      snprintf(note, sizeof note, "asleep");
    }

    ctui_buf_printf(out, "%s{\"serial\":", (*total)++ ? "," : "");
    ctui_json_quote(out, dev->serial);
    ctui_buf_add(out, ",\"note\":", 8);
    ctui_json_quote(out, note);
    ctui_buf_add(out, ",\"widget\":\"hidpp\",\"arg\":", 24);
    ctui_json_quote(out, dev->serial);
    ctui_buf_add(out, ",\"mouse\":{\"name\":", 17);
    ctui_json_quote(out, dev->name);
    ctui_buf_printf(
        out,
        ",\"online\":%s,\"mode\":\"%s\",\"profile\":%d,\"dpi\":%d,"
        "\"dpi_min\":%d,\"dpi_max\":%d,\"rate\":%d,\"lod\":%d,\"rates\":[",
        dev->online ? "true" : "false", dev->onboard ? "onboard" : "host",
        dev->profile, dev->dpi, ctui_wm_hidpp_dpi_min(dev),
        ctui_wm_hidpp_dpi_max(dev), dev->rate, dev->has_lod ? dev->lod : -1);
    int first = 1;

    for (int button = 0; button < CTUI_WM_HIDPP_RATES; button++) {
      if (dev->rates & 1u << button) {
        ctui_buf_printf(out, "%s%d", first ? "" : ",", 125 << button);
        first = 0;
      }
    }

    ctui_buf_add(out, "],\"presets\":[", 13);
    if (ctui_wm_hidpp_profile_ours(dev)) {
      /* the levels: what it can pick */
      for (int profile = 0; profile < CTUI_WM_HIDPP_LEVELS; profile++) {
        ctui_buf_printf(out, "%s%d", profile ? "," : "",
                        ctui_wm_hidpp_profile_level_dpi(dev, profile));
      }
    }

    else {
      for (int profile_at = 0; profile_at < hidpp->preset_n; profile_at++) {
        ctui_buf_printf(
            out, "%s%d", profile_at ? "," : "",
            ctui_wm_hidpp_dpi_snap(dev, hidpp->presets[profile_at]));
      }
    }

    ctui_buf_printf(out, "],\"lights\":%s,\"light\":%d",
                    dev->f_rgb && dev->zone_n ? "true" : "false", dev->light);
    for (int k = 0; dev->f_rgb && dev->zone_n && k < dev->led_n; k++) {
      ctui_buf_printf(out, "%s%d", k ? "," : ",\"leds\":[", dev->leds[k]);
    }

    ctui_buf_add(out, "]", dev->f_rgb && dev->zone_n && dev->led_n ? 1 : 0);
    ctui_wm_hidpp_profile_extras(dev, ctui_wm_hidpp_want(hidpp, dev->serial),
                                 out);
    ctui_buf_add(out, "}}", 2);
  }
}

static CTUI_WM_HIDPP_WANT *want_for(CTUI_WM_HIDPP *hidpp,
                                    const CTUI_WM_HIDPP_DEV *dev) {
  for (int i = 0; i < hidpp->want_n; i++) {
    if (strcasecmp(hidpp->wants[i].serial, dev->serial) == 0) {
      return &hidpp->wants[i];
    }
  }

  if (hidpp->want_n >= CTUI_WM_HIDPP_MAX_DEVS) {
    return NULL;
  }

  /* host mode keeps what the mouse has now */
  CTUI_WM_HIDPP_WANT *w = &hidpp->wants[hidpp->want_n++];
  *w = (CTUI_WM_HIDPP_WANT){
      .dpi = dev->dpi, .rate = dev->rate, .lod = dev->lod, .light = dev->light};
  memcpy(w->leds, dev->leds, sizeof w->leds);
  snprintf(w->serial, sizeof w->serial, "%s", dev->serial);

  return w;
}

int ctui_wm_hidpp_command(CTUI_WM_HIDPP *hidpp, const CTUI_JSON *msg,
                          long now_ms) {
  CTUI_WM_HIDPP_DEV *dev = ctui_wm_hidpp_find(
      hidpp, ctui_json_str(ctui_json_get(msg, "serial"), ""));
  if (!dev || !dev->ready || !dev->f_dpi) {
    return 0;
  }

  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  if (strcmp(action, "onboard") == 0) {
    for (int i = 0; i < hidpp->want_n; i++) {
      if (strcasecmp(hidpp->wants[i].serial, dev->serial) == 0) {
        hidpp->wants[i] = hidpp->wants[--hidpp->want_n];
        ctui_wm_hidpp_save(hidpp);
        break;
      }
    }

    int ours = dev->online && (ctui_wm_hidpp_profile_ours(dev) || dev->dir_ok);
    if (!dev->f_onboard || !dev->online || (dev->onboard && !ours)) {
      return 0;
    }

    /* back to the profile: its values come back with it, read them */
    unsigned char mode = 1;
    ctui_wm_hidpp_light_give(dev);

    if (ours) {
      ctui_wm_hidpp_profile_drop(dev);
    }

    ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_MODE_SET, dev->f_onboard, 1, &mode,
                       1);
    ctui_wm_hidpp_push(dev, CTUI_WM_HIDPP_PROFILE_GET, dev->f_onboard, 4, NULL,
                       0);
    ctui_wm_hidpp_push_dpi_get(dev);

    if (dev->f_rate) {
      ctui_wm_hidpp_push_rate_get(dev);
    }

    dev->onboard = 1;
    ctui_wm_hidpp_send_head(dev, now_ms);
    return 1;
  }

  if (strcmp(action, "set") != 0 && strcmp(action, "host") != 0) {
    return 0;
  }

  CTUI_WM_HIDPP_WANT *w = want_for(hidpp, dev);
  if (!w) {
    return 0;
  }

  const CTUI_JSON *value;
  if (ctui_wm_hidpp_profile_wanted(dev, w) &&
      (value = ctui_json_get(msg, "dpi"))) {
    /* on our profile: the level nearest (the popup's presets are them) */
    int at =
        ctui_wm_hidpp_profile_level_of(dev, ctui_json_int(value, dev->dpi));
    w->level = at >= 0 ? at + 1 : w->level;
  }

  else if (ctui_wm_hidpp_profile_wanted(dev, w) &&
           (value = ctui_json_get(msg, "dpi_step"))) {
    /* on our profile: the DPI is one of its levels */
    int at = dev->level >= 0 ? dev->level : 0;
    at += ctui_json_int(value, 0) < 0 ? -1 : 1;
    at = at < 0                       ? 0
         : at >= CTUI_WM_HIDPP_LEVELS ? CTUI_WM_HIDPP_LEVELS - 1
                                      : at;
    w->level = at + 1;
  }

  else if ((value = ctui_json_get(msg, "dpi"))) {
    w->dpi = ctui_wm_hidpp_dpi_snap(dev, ctui_json_int(value, dev->dpi));
  }

  else if ((value = ctui_json_get(msg, "dpi_step"))) {
    w->dpi = ctui_wm_hidpp_dpi_step(dev, dev->dpi,
                                    ctui_json_int(value, 0) < 0 ? -1 : 1);
  }

  if ((value = ctui_json_get(msg, "rate"))) {
    int bit = ctui_wm_hidpp_rate_bit(ctui_json_int(value, 0));
    if (bit >= 0 && (dev->rates & 1u << bit)) {
      w->rate = 125 << bit;
    }
  }

  if ((value = ctui_json_get(msg, "lod")) && dev->has_lod) {
    int number = ctui_json_int(value, -1);
    w->lod = number >= 0 && number <= 2 ? number : w->lod;
  }

  if ((value = ctui_json_get(msg, "light")) && dev->f_rgb && dev->zone_n) {
    int light = ctui_json_int(value, w->light);
    w->light = light >= CTUI_WM_HIDPP_LIGHT_PROFILE && light <= 0xffffff
                   ? light
                   : w->light;
  }

  if ((value = ctui_json_get(msg, "leds")) && value->type == CTUI_JSON_ARRAY &&
      dev->f_rgb && dev->zone_n) {
    for (int k = 0; k < dev->led_n; k++) {
      int number = k < value->count
                       ? ctui_json_int(&value->items[k], CTUI_WM_HIDPP_LED_SAME)
                       : CTUI_WM_HIDPP_LED_SAME;
      w->leds[k] = number >= CTUI_WM_HIDPP_LED_SAME && number <= 0xffffff
                       ? number
                       : w->leds[k];
    }
  }

  if ((value = ctui_json_get(msg, "buttons")) &&
      value->type == CTUI_JSON_ARRAY) {
    for (int k = 0; k < dev->prof_buttons; k++) {
      int button =
          k < value->count
              ? ctui_wm_hidpp_button_parse(ctui_json_str(&value->items[k], ""))
              : 0;
      w->buttons[k] = button >= 0 ? button : w->buttons[k];
    }
  }

  if ((value = ctui_json_get(msg, "button")) &&
      value->type == CTUI_JSON_ARRAY && value->count == 2) {
    int slot = ctui_json_int(&value->items[0], -1);
    int level = ctui_wm_hidpp_button_parse(ctui_json_str(&value->items[1], ""));

    if (slot >= 0 && slot < dev->prof_buttons && level >= 0) {
      w->buttons[slot] = level;
    }
  }

  if ((value = ctui_json_get(msg, "levels")) &&
      value->type == CTUI_JSON_ARRAY) {
    for (int k = 0; k < CTUI_WM_HIDPP_LEVELS; k++) {
      int dpi = k < value->count ? ctui_json_int(&value->items[k], 0) : 0;
      w->levels[k] = dpi == 0 ? 0
                     : dpi >= 50 && dpi <= 100000
                         ? ctui_wm_hidpp_dpi_snap(dev, dpi)
                         : w->levels[k];
    }
  }

  if ((value = ctui_json_get(msg, "level"))) {
    int level = ctui_json_int(value, -1);
    w->level =
        level >= 0 && level < CTUI_WM_HIDPP_LEVELS ? level + 1 : w->level;
  }

  if ((value = ctui_json_get(msg, "led")) && value->type == CTUI_JSON_ARRAY &&
      value->count == 2 && dev->f_rgb && dev->zone_n) {
    int index_at = ctui_json_int(&value->items[0], -1);
    int mode = ctui_json_int(&value->items[1], CTUI_WM_HIDPP_LED_SAME - 1);

    if (index_at >= 0 && index_at < dev->led_n &&
        mode >= CTUI_WM_HIDPP_LED_SAME && mode <= 0xffffff) {
      w->leds[index_at] = mode;
    }
  }

  ctui_wm_hidpp_save(hidpp);
  if (!dev->online) {
    return 0; /* set when it wakes */
  }

  ctui_wm_hidpp_apply(dev, w, now_ms);
  return 1;
}
