#ifndef CTUI_WM_RWM_INPUT_H
#define CTUI_WM_RWM_INPUT_H

#include "json/json.h"

#include <stddef.h>
#include <wayland-client.h>

/* Keyboards, mice and touchpads, set up through river's input protocols
 * (river-input-management, -xkb-config, -libinput-config): the "wm"
 * config's "keyboard", "pointer" and "touchpad" objects. What the config
 * leaves out stays the device's default (libinput's, river's repeat, the
 * keymap from XKB_DEFAULT_* in the environment), also after a reload
 * drops a key that was set. */

/* one libinput setting each; "pointer" and "touchpad" take them all */
typedef enum {
  CTUI_WM_RWM_IN_ACCEL_PROFILE, /* "flat" | "adaptive" */
  CTUI_WM_RWM_IN_ACCEL_SPEED,   /* -1 .. 1 */
  CTUI_WM_RWM_IN_NATURAL_SCROLL,
  CTUI_WM_RWM_IN_LEFT_HANDED,
  CTUI_WM_RWM_IN_MIDDLE_EMULATION,
  CTUI_WM_RWM_IN_SCROLL_METHOD, /* "none" | "two_finger" | "edge" |
                                   "on_button_down" */
  CTUI_WM_RWM_IN_SCROLL_BUTTON, /* a button code (274 = BTN_MIDDLE) */
  CTUI_WM_RWM_IN_TAP,
  CTUI_WM_RWM_IN_TAP_BUTTON_MAP, /* "lrm" | "lmr": 1/2/3 fingers */
  CTUI_WM_RWM_IN_DRAG,
  CTUI_WM_RWM_IN_DRAG_LOCK,     /* false | "timeout" | "sticky" (true =
                                   "timeout") */
  CTUI_WM_RWM_IN_CLICK_METHOD,  /* "none" | "button_areas" | "clickfinger" */
  CTUI_WM_RWM_IN_DWT,           /* disable while typing */
  CTUI_WM_RWM_IN_DWTP,          /* disable while trackpointing */
  CTUI_WM_RWM_IN_EVENTS,        /* "enabled" | "disabled" |
                                   "disabled_on_external_mouse" */
  CTUI_WM_RWM_IN_SCROLL_FACTOR, /* > 0, river's (not libinput's) */
  CTUI_WM_RWM_IN_COUNT
} CTUI_WM_RWM_IN;

/* the settings one kind of device gets: val[i] (the protocol's enum
 * value, 0/1, or the number) where has[i] */
typedef struct {
  int has[CTUI_WM_RWM_IN_COUNT];
  double val[CTUI_WM_RWM_IN_COUNT];
} CTUI_WM_RWM_POINTER;

typedef struct {
  /* xkb's rule names, NULL = the environment's (XKB_DEFAULT_*); points
   * into the config */
  const char *rules, *model, *layout, *variant, *options;
  int has_keymap;                /* one of them is given */
  int repeat_rate, repeat_delay; /* -1 = not given */
  CTUI_WM_RWM_POINTER pointer;   /* every pointer */
  CTUI_WM_RWM_POINTER touchpad;  /* over "pointer" for touchpads */
} CTUI_WM_RWM_INPUT;

/* `wm_json`'s "keyboard", "pointer" and "touchpad" (`wm_json` may be NULL):
 * 0, or -1 with why in err. The keymap is compiled once to check it; out is
 * set up either way (nothing to free) */
int ctui_wm_rwm_input_load(const CTUI_JSON *wm_json, CTUI_WM_RWM_INPUT *out,
                           char *err, size_t err_cap);

/* setting i for a touchpad or not: touchpad's, else pointer's; 0 if
 * neither says (val untouched) */
int ctui_wm_rwm_input_value(const CTUI_WM_RWM_INPUT *in, int touchpad,
                            CTUI_WM_RWM_IN i, double *val);

/* setting i's config key ("accel_speed"): a string constant */
const char *ctui_wm_rwm_input_key(CTUI_WM_RWM_IN i);

/* the keymap in's names give, as xkbcommon's text (v1); NULL if it
 * doesn't compile. free() it */
char *ctui_wm_rwm_input_keymap(const CTUI_WM_RWM_INPUT *in);

/* --- against river --- */

typedef struct CTUI_WM_RWM_INPUTS CTUI_WM_RWM_INPUTS;

/* cfg is copied (its strings still point into the config) */
CTUI_WM_RWM_INPUTS *ctui_wm_rwm_inputs_new(const CTUI_WM_RWM_INPUT *cfg);
void ctui_wm_rwm_inputs_free(CTUI_WM_RWM_INPUTS *in);
/* offered every registry global; binds the ones it needs */
void ctui_wm_rwm_inputs_global(CTUI_WM_RWM_INPUTS *in,
                               struct wl_registry *registry, uint32_t name,
                               const char *iface, uint32_t version);
/* a reloaded config: applied to every device now */
void ctui_wm_rwm_inputs_set(CTUI_WM_RWM_INPUTS *in,
                            const CTUI_WM_RWM_INPUT *cfg);

#endif
