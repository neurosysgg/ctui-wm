/* strdup(): not C11 */
#define _GNU_SOURCE

/* the input settings' config half (input.h): no river in it, so
 * ctui-settings checks a config the way the window manager will */
#include "input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon.h>

/* --- the config --- */

typedef struct {
  const char *name;
  unsigned val;
} WORD;

static const WORD PROFILES[] = {{"flat", 1}, {"adaptive", 2}, {NULL, 0}};
static const WORD SCROLL_METHODS[] = {{"none", 0},
                                      {"two_finger", 1},
                                      {"edge", 2},
                                      {"on_button_down", 4},
                                      {NULL, 0}};
static const WORD BUTTON_MAPS[] = {{"lrm", 0}, {"lmr", 1}, {NULL, 0}};
static const WORD DRAG_LOCKS[] = {{"timeout", 1}, {"sticky", 2}, {NULL, 0}};
static const WORD CLICK_METHODS[] = {
    {"none", 0}, {"button_areas", 1}, {"clickfinger", 2}, {NULL, 0}};
static const WORD EVENTS[] = {{"enabled", 0},
                              {"disabled", 1},
                              {"disabled_on_external_mouse", 2},
                              {NULL, 0}};

typedef enum { K_BOOL, K_WORD, K_NUM } KIND;

static const struct {
  const char *key;
  KIND kind;
  const WORD *words; /* K_WORD's names; for DRAG_LOCK a bool works too */
  double lo, hi;     /* K_NUM's range */
} SETTINGS[CTUI_WM_RWM_IN_COUNT] = {
    [CTUI_WM_RWM_IN_ACCEL_PROFILE] = {"accel_profile", K_WORD, PROFILES, 0, 0},
    [CTUI_WM_RWM_IN_ACCEL_SPEED] = {"accel_speed", K_NUM, NULL, -1, 1},
    [CTUI_WM_RWM_IN_NATURAL_SCROLL] = {"natural_scroll", K_BOOL, NULL, 0, 0},
    [CTUI_WM_RWM_IN_LEFT_HANDED] = {"left_handed", K_BOOL, NULL, 0, 0},
    [CTUI_WM_RWM_IN_MIDDLE_EMULATION] = {"middle_emulation", K_BOOL, NULL, 0,
                                         0},
    [CTUI_WM_RWM_IN_SCROLL_METHOD] = {"scroll_method", K_WORD, SCROLL_METHODS,
                                      0, 0},
    [CTUI_WM_RWM_IN_SCROLL_BUTTON] = {"scroll_button", K_NUM, NULL, 0, 0x2ff},
    [CTUI_WM_RWM_IN_TAP] = {"tap", K_BOOL, NULL, 0, 0},
    [CTUI_WM_RWM_IN_TAP_BUTTON_MAP] = {"tap_button_map", K_WORD, BUTTON_MAPS, 0,
                                       0},
    [CTUI_WM_RWM_IN_DRAG] = {"drag", K_BOOL, NULL, 0, 0},
    [CTUI_WM_RWM_IN_DRAG_LOCK] = {"drag_lock", K_WORD, DRAG_LOCKS, 0, 0},
    [CTUI_WM_RWM_IN_CLICK_METHOD] = {"click_method", K_WORD, CLICK_METHODS, 0,
                                     0},
    [CTUI_WM_RWM_IN_DWT] = {"dwt", K_BOOL, NULL, 0, 0},
    [CTUI_WM_RWM_IN_DWTP] = {"dwtp", K_BOOL, NULL, 0, 0},
    [CTUI_WM_RWM_IN_EVENTS] = {"events", K_WORD, EVENTS, 0, 0},
    [CTUI_WM_RWM_IN_SCROLL_FACTOR] = {"scroll_factor", K_NUM, NULL, 0.01, 100},
};

const char *ctui_wm_rwm_input_key(CTUI_WM_RWM_IN i) { return SETTINGS[i].key; }

static int load_pointer(const CTUI_JSON *object, const char *what,
                        CTUI_WM_RWM_POINTER *out, char *err, size_t err_cap) {
  if (!object) {
    return 0;
  }

  if (object->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"wm\" \"%s\" must be an object", what);
    return -1;
  }

  for (int k = 0; k < object->count; k++) {
    const CTUI_JSON *value = &object->items[k];
    int i = 0;

    while (i < CTUI_WM_RWM_IN_COUNT &&
           strcmp(SETTINGS[i].key, object->keys[k]) != 0) {
      i++;
    }

    if (i == CTUI_WM_RWM_IN_COUNT) {
      snprintf(err, err_cap, "\"wm\" \"%s\": unknown key \"%s\"", what,
               object->keys[k]);
      return -1;
    }

    int ok = 0;
    if (SETTINGS[i].kind == K_BOOL ||
        (i == CTUI_WM_RWM_IN_DRAG_LOCK && value->type == CTUI_JSON_BOOL)) {
      ok = value->type == CTUI_JSON_BOOL;
      out->val[i] = value->boolean ? 1 : 0;
    }

    else if (SETTINGS[i].kind == K_NUM) {
      ok = value->type == CTUI_JSON_NUMBER && value->number >= SETTINGS[i].lo &&
           value->number <= SETTINGS[i].hi;
      out->val[i] = value->number;
    }

    else if (value->type == CTUI_JSON_STRING) {
      for (const WORD *w = SETTINGS[i].words; w->name && !ok; w++) {
        if (strcmp(w->name, value->string) == 0) {
          ok = 1;
          out->val[i] = w->val;
        }
      }
    }

    if (!ok) {
      char words[160] = "";
      for (const WORD *w = SETTINGS[i].words; w && w->name; w++) {
        size_t len = strlen(words);
        snprintf(words + len, sizeof words - len, "%s\"%s\"", len ? ", " : "",
                 w->name);
      }

      if (SETTINGS[i].kind == K_BOOL) {
        snprintf(err, err_cap, "\"wm\" \"%s\" \"%s\" must be true or false",
                 what, object->keys[k]);
      }

      else if (SETTINGS[i].kind == K_NUM) {
        snprintf(err, err_cap,
                 "\"wm\" \"%s\" \"%s\" must be a number from %g "
                 "to %g",
                 what, object->keys[k], SETTINGS[i].lo, SETTINGS[i].hi);
      }

      else {
        snprintf(err, err_cap, "\"wm\" \"%s\" \"%s\" must be one of %s", what,
                 object->keys[k], words);
      }

      return -1;
    }

    out->has[i] = 1;
  }

  return 0;
}

int ctui_wm_rwm_input_load(const CTUI_JSON *wm_json, CTUI_WM_RWM_INPUT *out,
                           char *err, size_t err_cap) {
  memset(out, 0, sizeof *out);
  out->repeat_rate = out->repeat_delay = -1;
  const CTUI_JSON *kb = wm_json ? ctui_json_get(wm_json, "keyboard") : NULL;

  if (kb && kb->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"wm\" \"keyboard\" must be an object");
    return -1;
  }

  static const char *const NAMES[] = {"rules", "model", "layout", "variant",
                                      "options"};
  const char **fields[] = {&out->rules, &out->model, &out->layout,
                           &out->variant, &out->options};

  for (int k = 0; kb && k < kb->count; k++) {
    const CTUI_JSON *value = &kb->items[k];
    size_t i = 0;

    while (i < sizeof NAMES / sizeof *NAMES &&
           strcmp(NAMES[i], kb->keys[k]) != 0) {
      i++;
    }

    if (i < sizeof NAMES / sizeof *NAMES) {
      if (value->type != CTUI_JSON_STRING) {
        snprintf(err, err_cap, "\"wm\" \"keyboard\" \"%s\" must be a string",
                 kb->keys[k]);
        return -1;
      }

      *fields[i] = value->string;
      out->has_keymap = 1;
      continue;
    }

    int *rep = strcmp(kb->keys[k], "repeat_rate") == 0    ? &out->repeat_rate
               : strcmp(kb->keys[k], "repeat_delay") == 0 ? &out->repeat_delay
                                                          : NULL;
    if (!rep) {
      snprintf(err, err_cap, "\"wm\" \"keyboard\": unknown key \"%s\"",
               kb->keys[k]);
      return -1;
    }

    *rep = ctui_json_int(value, -1);
    if (value->type != CTUI_JSON_NUMBER || *rep != value->number || *rep < 0 ||
        *rep > 10000) {
      snprintf(err, err_cap,
               "\"wm\" \"keyboard\" \"%s\" must be a whole "
               "number from 0 to 10000",
               kb->keys[k]);
      return -1;
    }
  }

  if (out->has_keymap) {
    char *keymap_text = ctui_wm_rwm_input_keymap(out);
    if (!keymap_text) {
      snprintf(err, err_cap,
               "\"wm\" \"keyboard\": xkb has no keymap for "
               "layout \"%s\" variant \"%s\" options \"%s\"",
               out->layout ? out->layout : "", out->variant ? out->variant : "",
               out->options ? out->options : "");
      return -1;
    }

    free(keymap_text);
  }

  if (load_pointer(wm_json ? ctui_json_get(wm_json, "pointer") : NULL,
                   "pointer", &out->pointer, err, err_cap) != 0 ||
      load_pointer(wm_json ? ctui_json_get(wm_json, "touchpad") : NULL,
                   "touchpad", &out->touchpad, err, err_cap) != 0) {
    return -1;
  }

  return 0;
}

int ctui_wm_rwm_input_value(const CTUI_WM_RWM_INPUT *in, int touchpad,
                            CTUI_WM_RWM_IN i, double *val) {
  const CTUI_WM_RWM_POINTER *rwm_pointer =
      touchpad && in->touchpad.has[i] ? &in->touchpad : &in->pointer;
  if (!rwm_pointer->has[i]) {
    return 0;
  }

  *val = rwm_pointer->val[i];
  return 1;
}

char *ctui_wm_rwm_input_keymap(const CTUI_WM_RWM_INPUT *in) {
  struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  if (!ctx) {
    return NULL;
  }

  /* a keymap that doesn't compile is reported by the caller */
  xkb_context_set_log_level(ctx, XKB_LOG_LEVEL_CRITICAL);
  /* NULL names take XKB_DEFAULT_* from the environment */
  struct xkb_rule_names names = {in->rules, in->model, in->layout, in->variant,
                                 in->options};
  struct xkb_keymap *keymap =
      xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
  char *text = keymap
                   ? xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1)
                   : NULL;

  xkb_keymap_unref(keymap);
  xkb_context_unref(ctx);
  return text;
}
