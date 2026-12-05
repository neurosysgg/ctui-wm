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
    const CTUI_JSON *leds = ctui_json_get(o, "leds");
    for (int k = 0; k < CTUI_WM_HIDPP_MAX_LEDS; k++) {
      int v = leds && leds->type == CTUI_JSON_ARRAY && k < leds->count
                  ? ctui_json_int(&leds->items[k], CTUI_WM_HIDPP_LED_SAME)
                  : CTUI_WM_HIDPP_LED_SAME;
      w->leds[k] = v >= CTUI_WM_HIDPP_LED_SAME && v <= 0xffffff
                       ? v
                       : CTUI_WM_HIDPP_LED_SAME;
    }
    const CTUI_JSON *bs = ctui_json_get(o, "buttons");
    for (int k = 0; bs && bs->type == CTUI_JSON_ARRAY && k < bs->count &&
                    k < CTUI_WM_HIDPP_MAX_BUTTONS;
         k++) {
      int c = ctui_wm_hidpp_button_parse(ctui_json_str(&bs->items[k], ""));
      w->buttons[k] = c > 0 ? c : 0;
    }
    const CTUI_JSON *ls = ctui_json_get(o, "levels");
    for (int k = 0; ls && ls->type == CTUI_JSON_ARRAY && k < ls->count &&
                    k < CTUI_WM_HIDPP_LEVELS;
         k++) {
      int v = ctui_json_int(&ls->items[k], 0);
      w->levels[k] = v >= 50 && v <= 100000 ? v : 0;
    }
    int level = ctui_json_int(ctui_json_get(o, "level"), 0);
    w->level = level >= 1 && level <= CTUI_WM_HIDPP_LEVELS ? level : 0;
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
                    ": {\"dpi\": %d, \"rate\": %d, \"lod\": %d, \"light\": %d",
                    w->dpi, w->rate, w->lod, w->light);
    int last = CTUI_WM_HIDPP_MAX_LEDS;
    while (last > 0 && w->leds[last - 1] == CTUI_WM_HIDPP_LED_SAME) {
      last--;
    }
    for (int k = 0; k < last; k++) { /* only up to the last one set */
      ctui_buf_printf(&s, "%s%d", k ? ", " : ", \"leds\": [", w->leds[k]);
    }
    if (last) {
      ctui_buf_add(&s, "]", 1);
    }
    int nb = CTUI_WM_HIDPP_MAX_BUTTONS, nl = CTUI_WM_HIDPP_LEVELS;
    while (nb > 0 && !w->buttons[nb - 1]) {
      nb--;
    }
    while (nl > 0 && !w->levels[nl - 1]) {
      nl--;
    }
    for (int k = 0; k < nb; k++) {
      char name[48];
      ctui_wm_hidpp_button_name(w->buttons[k], name, sizeof name);
      ctui_buf_add(&s, k ? ", " : ", \"buttons\": [", k ? 2 : 14);
      ctui_json_quote(&s, name);
    }
    ctui_buf_add(&s, "]", nb ? 1 : 0);
    for (int k = 0; k < nl; k++) {
      ctui_buf_printf(&s, "%s%d", k ? ", " : ", \"levels\": [", w->levels[k]);
    }
    ctui_buf_add(&s, "]", nl ? 1 : 0);
    if (w->level) {
      ctui_buf_printf(&s, ", \"level\": %d", w->level);
    }
    ctui_buf_add(&s, "}", 1);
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
        d->profile, d->dpi, ctui_wm_hidpp_dpi_min(d), ctui_wm_hidpp_dpi_max(d),
        d->rate, d->has_lod ? d->lod : -1);
    int first = 1;
    for (int b = 0; b < CTUI_WM_HIDPP_RATES; b++) {
      if (d->rates & 1u << b) {
        ctui_buf_printf(out, "%s%d", first ? "" : ",", 125 << b);
        first = 0;
      }
    }
    ctui_buf_add(out, "],\"presets\":[", 13);
    if (ctui_wm_hidpp_profile_ours(d)) { /* the levels: what it can pick */
      for (int p = 0; p < CTUI_WM_HIDPP_LEVELS; p++) {
        ctui_buf_printf(out, "%s%d", p ? "," : "",
                        ctui_wm_hidpp_profile_level_dpi(d, p));
      }
    } else {
      for (int p = 0; p < h->preset_n; p++) {
        ctui_buf_printf(out, "%s%d", p ? "," : "",
                        ctui_wm_hidpp_dpi_snap(d, h->presets[p]));
      }
    }
    ctui_buf_printf(out, "],\"lights\":%s,\"light\":%d",
                    d->f_rgb && d->zone_n ? "true" : "false", d->light);
    for (int k = 0; d->f_rgb && d->zone_n && k < d->led_n; k++) {
      ctui_buf_printf(out, "%s%d", k ? "," : ",\"leds\":[", d->leds[k]);
    }
    ctui_buf_add(out, "]", d->f_rgb && d->zone_n && d->led_n ? 1 : 0);
    ctui_wm_hidpp_profile_extras(d, ctui_wm_hidpp_want(h, d->serial), out);
    ctui_buf_add(out, "}}", 2);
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
  memcpy(w->leds, d->leds, sizeof w->leds);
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
    int ours = d->online && (ctui_wm_hidpp_profile_ours(d) || d->dir_ok);
    if (!d->f_onboard || !d->online || (d->onboard && !ours)) {
      return 0;
    }
    /* back to the profile: its values come back with it, read them */
    unsigned char mode = 1;
    ctui_wm_hidpp_light_give(d);
    if (ours) {
      ctui_wm_hidpp_profile_drop(d);
    }
    ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_MODE_SET, d->f_onboard, 1, &mode, 1);
    ctui_wm_hidpp_push(d, CTUI_WM_HIDPP_PROFILE_GET, d->f_onboard, 4, NULL, 0);
    ctui_wm_hidpp_push_dpi_get(d);
    if (d->f_rate) {
      ctui_wm_hidpp_push_rate_get(d);
    }
    d->onboard = 1;
    ctui_wm_hidpp_send_head(d, now_ms);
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
  if (ctui_wm_hidpp_profile_wanted(d, w) && (v = ctui_json_get(msg, "dpi"))) {
    /* on our profile: the level nearest (the popup's presets are them) */
    int at = ctui_wm_hidpp_profile_level_of(d, ctui_json_int(v, d->dpi));
    w->level = at >= 0 ? at + 1 : w->level;
  } else if (ctui_wm_hidpp_profile_wanted(d, w) &&
             (v = ctui_json_get(msg, "dpi_step"))) {
    /* on our profile: the DPI is one of its levels */
    int at = d->level >= 0 ? d->level : 0;
    at += ctui_json_int(v, 0) < 0 ? -1 : 1;
    at = at < 0                       ? 0
         : at >= CTUI_WM_HIDPP_LEVELS ? CTUI_WM_HIDPP_LEVELS - 1
                                      : at;
    w->level = at + 1;
  } else if ((v = ctui_json_get(msg, "dpi"))) {
    w->dpi = ctui_wm_hidpp_dpi_snap(d, ctui_json_int(v, d->dpi));
  } else if ((v = ctui_json_get(msg, "dpi_step"))) {
    w->dpi =
        ctui_wm_hidpp_dpi_step(d, d->dpi, ctui_json_int(v, 0) < 0 ? -1 : 1);
  }
  if ((v = ctui_json_get(msg, "rate"))) {
    int bit = ctui_wm_hidpp_rate_bit(ctui_json_int(v, 0));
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
  if ((v = ctui_json_get(msg, "leds")) && v->type == CTUI_JSON_ARRAY &&
      d->f_rgb && d->zone_n) {
    for (int k = 0; k < d->led_n; k++) {
      int c = k < v->count ? ctui_json_int(&v->items[k], CTUI_WM_HIDPP_LED_SAME)
                           : CTUI_WM_HIDPP_LED_SAME;
      w->leds[k] =
          c >= CTUI_WM_HIDPP_LED_SAME && c <= 0xffffff ? c : w->leds[k];
    }
  }
  if ((v = ctui_json_get(msg, "buttons")) && v->type == CTUI_JSON_ARRAY) {
    for (int k = 0; k < d->prof_buttons; k++) {
      int c = k < v->count
                  ? ctui_wm_hidpp_button_parse(ctui_json_str(&v->items[k], ""))
                  : 0;
      w->buttons[k] = c >= 0 ? c : w->buttons[k];
    }
  }
  if ((v = ctui_json_get(msg, "button")) && v->type == CTUI_JSON_ARRAY &&
      v->count == 2) {
    int k = ctui_json_int(&v->items[0], -1);
    int c = ctui_wm_hidpp_button_parse(ctui_json_str(&v->items[1], ""));
    if (k >= 0 && k < d->prof_buttons && c >= 0) {
      w->buttons[k] = c;
    }
  }
  if ((v = ctui_json_get(msg, "levels")) && v->type == CTUI_JSON_ARRAY) {
    for (int k = 0; k < CTUI_WM_HIDPP_LEVELS; k++) {
      int dpi = k < v->count ? ctui_json_int(&v->items[k], 0) : 0;
      w->levels[k] = dpi == 0 ? 0
                     : dpi >= 50 && dpi <= 100000
                         ? ctui_wm_hidpp_dpi_snap(d, dpi)
                         : w->levels[k];
    }
  }
  if ((v = ctui_json_get(msg, "level"))) {
    int level = ctui_json_int(v, -1);
    w->level =
        level >= 0 && level < CTUI_WM_HIDPP_LEVELS ? level + 1 : w->level;
  }
  if ((v = ctui_json_get(msg, "led")) && v->type == CTUI_JSON_ARRAY &&
      v->count == 2 && d->f_rgb && d->zone_n) {
    int k = ctui_json_int(&v->items[0], -1);
    int c = ctui_json_int(&v->items[1], CTUI_WM_HIDPP_LED_SAME - 1);
    if (k >= 0 && k < d->led_n && c >= CTUI_WM_HIDPP_LED_SAME &&
        c <= 0xffffff) {
      w->leds[k] = c;
    }
  }
  ctui_wm_hidpp_save(h);
  if (!d->online) {
    return 0; /* set when it wakes */
  }
  ctui_wm_hidpp_apply(d, w, now_ms);
  return 1;
}
