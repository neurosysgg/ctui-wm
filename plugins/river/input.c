/* memfd_create(): not C11 */
#define _GNU_SOURCE

#include "input.h"

#include "river-input-management-v1-client-protocol.h"
#include "river-libinput-config-v1-client-protocol.h"
#include "river-xkb-config-v1-client-protocol.h"

#include "ctui.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>

/* river's own repeat until told otherwise (Keyboard.zig in 0.4.8): what a
 * keyboard gets back when a reload drops "repeat_rate"/"repeat_delay" */
#define RIVER_REPEAT_RATE 40
#define RIVER_REPEAT_DELAY 400

/* --- against river --- */

typedef struct IDEV IDEV;

/* a river_input_device_v1: keyboards get the repeat, pointers the
 * scroll factor */
struct IDEV {
  CTUI_WM_RWM_INPUTS *in;
  struct river_input_device_v1 *obj;
  char name[128];
  int type, done;
  int touchpad;    /* its libinput device can tap */
  int rate, delay; /* what it was last given (river's own at first) */
  double scroll;   /* the same, 1 at first */
};

/* a river_libinput_device_v1: what it supports, its defaults, and what
 * it's set to now */
typedef struct {
  CTUI_WM_RWM_INPUTS *in;
  struct river_libinput_device_v1 *obj;
  struct river_input_device_v1 *dev;
  int done;
  int tap_fingers;
  uint32_t profiles, clicks, scrolls, events; /* supported, as masks */
  int natural, left, middle, dwt, dwtp;       /* supported */
  int has_def[CTUI_WM_RWM_IN_COUNT], has_cur[CTUI_WM_RWM_IN_COUNT];
  double def[CTUI_WM_RWM_IN_COUNT], cur[CTUI_WM_RWM_IN_COUNT];
} LDEV;

typedef struct {
  CTUI_WM_RWM_INPUTS *in;
  struct river_xkb_keyboard_v1 *obj;
} KBD;

struct CTUI_WM_RWM_INPUTS {
  CTUI_WM_RWM_INPUT cfg;
  struct river_input_manager_v1 *im;
  struct river_xkb_config_v1 *xkb;
  struct river_libinput_config_v1 *li;
  IDEV **idevs;
  int idev_count;
  LDEV **ldevs;
  int ldev_count;
  KBD **kbds;
  int kbd_count;
  /* the keymap keyboards get: pending until river says it compiled */
  struct river_xkb_keymap_v1 *keymap, *pending;
  int keymap_set; /* keyboards got one of ours (a reload without names
                     then goes back to the environment's) */
};

static int push(void ***list, int *count, void *item) {
  void **grown = realloc(*list, (size_t)(*count + 1) * sizeof *grown);
  if (!grown) {
    return -1;
  }
  *list = grown;
  grown[(*count)++] = item;
  return 0;
}

static void drop(void **list, int *count, void *item) {
  for (int i = 0; i < *count; i++) {
    if (list[i] == item) {
      list[i] = list[--*count];
      return;
    }
  }
}

static IDEV *idev_find(CTUI_WM_RWM_INPUTS *in,
                       struct river_input_device_v1 *o) {
  for (int i = 0; o && i < in->idev_count; i++) {
    if (in->idevs[i]->obj == o) {
      return in->idevs[i];
    }
  }
  return NULL;
}

/* libinput's answer to one setting */
static void result_log(void *d, struct river_libinput_result_v1 *o,
                       const char *what) {
  ctui_logf(E_WRN, "[CTUI_WM:INPUT] - %s: %s\n", (const char *)d, what);
  river_libinput_result_v1_destroy(o);
}
static void result_success(void *d, struct river_libinput_result_v1 *o) {
  (void)d;
  river_libinput_result_v1_destroy(o);
}
static void result_unsupported(void *d, struct river_libinput_result_v1 *o) {
  result_log(d, o, "not supported");
}
static void result_invalid(void *d, struct river_libinput_result_v1 *o) {
  result_log(d, o, "invalid");
}
static const struct river_libinput_result_v1_listener RESULT = {
    .success = result_success,
    .unsupported = result_unsupported,
    .invalid = result_invalid,
};

static int ldev_supports(const LDEV *l, CTUI_WM_RWM_IN i, unsigned v) {
  switch (i) {
  case CTUI_WM_RWM_IN_ACCEL_PROFILE:
    return (l->profiles & v) != 0;
  case CTUI_WM_RWM_IN_ACCEL_SPEED:
    return l->profiles != 0;
  case CTUI_WM_RWM_IN_NATURAL_SCROLL:
    return l->natural;
  case CTUI_WM_RWM_IN_LEFT_HANDED:
    return l->left;
  case CTUI_WM_RWM_IN_MIDDLE_EMULATION:
    return l->middle;
  case CTUI_WM_RWM_IN_SCROLL_METHOD:
    return l->scrolls && (v == 0 || (l->scrolls & v));
  case CTUI_WM_RWM_IN_SCROLL_BUTTON:
    return (l->scrolls &
            RIVER_LIBINPUT_DEVICE_V1_SCROLL_METHODS_ON_BUTTON_DOWN) != 0;
  case CTUI_WM_RWM_IN_TAP:
  case CTUI_WM_RWM_IN_TAP_BUTTON_MAP:
  case CTUI_WM_RWM_IN_DRAG:
  case CTUI_WM_RWM_IN_DRAG_LOCK:
    return l->tap_fingers > 0;
  case CTUI_WM_RWM_IN_CLICK_METHOD:
    return l->clicks && (v == 0 || (l->clicks & v));
  case CTUI_WM_RWM_IN_DWT:
    return l->dwt;
  case CTUI_WM_RWM_IN_DWTP:
    return l->dwtp;
  case CTUI_WM_RWM_IN_EVENTS:
    return v == 0 || (l->events & v);
  default:
    return 0;
  }
}

static void ldev_send(LDEV *l, CTUI_WM_RWM_IN i, double v,
                      struct river_libinput_result_v1 **res) {
  struct river_libinput_device_v1 *o = l->obj;
  unsigned u = (unsigned)v;
  struct wl_array a;
  switch (i) {
  case CTUI_WM_RWM_IN_ACCEL_PROFILE:
    *res = river_libinput_device_v1_set_accel_profile(o, u);
    break;
  case CTUI_WM_RWM_IN_ACCEL_SPEED:
    wl_array_init(&a);
    double *p = wl_array_add(&a, sizeof v);
    if (p) {
      *p = v;
      *res = river_libinput_device_v1_set_accel_speed(o, &a);
    }
    wl_array_release(&a);
    break;
  case CTUI_WM_RWM_IN_NATURAL_SCROLL:
    *res = river_libinput_device_v1_set_natural_scroll(o, u);
    break;
  case CTUI_WM_RWM_IN_LEFT_HANDED:
    *res = river_libinput_device_v1_set_left_handed(o, u);
    break;
  case CTUI_WM_RWM_IN_MIDDLE_EMULATION:
    *res = river_libinput_device_v1_set_middle_emulation(o, u);
    break;
  case CTUI_WM_RWM_IN_SCROLL_METHOD:
    *res = river_libinput_device_v1_set_scroll_method(o, u);
    break;
  case CTUI_WM_RWM_IN_SCROLL_BUTTON:
    *res = river_libinput_device_v1_set_scroll_button(o, u);
    break;
  case CTUI_WM_RWM_IN_TAP:
    *res = river_libinput_device_v1_set_tap(o, u);
    break;
  case CTUI_WM_RWM_IN_TAP_BUTTON_MAP:
    *res = river_libinput_device_v1_set_tap_button_map(o, u);
    break;
  case CTUI_WM_RWM_IN_DRAG:
    *res = river_libinput_device_v1_set_drag(o, u);
    break;
  case CTUI_WM_RWM_IN_DRAG_LOCK:
    *res = river_libinput_device_v1_set_drag_lock(o, u);
    break;
  case CTUI_WM_RWM_IN_CLICK_METHOD:
    *res = river_libinput_device_v1_set_click_method(o, u);
    break;
  case CTUI_WM_RWM_IN_DWT:
    *res = river_libinput_device_v1_set_dwt(o, u);
    break;
  case CTUI_WM_RWM_IN_DWTP:
    *res = river_libinput_device_v1_set_dwtp(o, u);
    break;
  case CTUI_WM_RWM_IN_EVENTS:
    *res = river_libinput_device_v1_set_send_events(o, u);
    break;
  default:
    break;
  }
}

static void idev_apply(IDEV *d);

/* each setting: the config's, else the device's default; sent where it
 * differs from what the device has now */
static void ldev_apply(LDEV *l) {
  if (!l->done) {
    return;
  }
  IDEV *d = idev_find(l->in, l->dev);
  const char *name = d && d->name[0] ? d->name : "input device";
  int touchpad = l->tap_fingers > 0;
  for (int i = 0; i < CTUI_WM_RWM_IN_SCROLL_FACTOR; i++) {
    double v;
    int given = ctui_wm_rwm_input_value(&l->in->cfg, touchpad, i, &v);
    if (!given) {
      if (!l->has_def[i]) {
        continue;
      }
      v = l->def[i];
    }
    if (!ldev_supports(l, i, (unsigned)v)) {
      if (given) {
        ctui_logf(E_DBG, "[CTUI_WM:INPUT] - %s: no %s\n", name,
                  ctui_wm_rwm_input_key(i));
      }
      continue;
    }
    if (l->has_cur[i] && l->cur[i] == v) {
      continue;
    }
    struct river_libinput_result_v1 *res = NULL;
    ldev_send(l, i, v, &res);
    if (res) {
      /* the key's name outlives the result: a string constant */
      river_libinput_result_v1_add_listener(res, &RESULT,
                                            (void *)ctui_wm_rwm_input_key(i));
    }
    l->cur[i] = v;
    l->has_cur[i] = 1;
    ctui_logf(E_INF, "[CTUI_WM:INPUT] - %s: %s %g\n", name,
              ctui_wm_rwm_input_key(i), v);
  }
  if (d) {
    d->touchpad = touchpad;
    idev_apply(d);
  }
}

#define LDEV_OF(d)                                                             \
  LDEV *l = d;                                                                 \
  (void)o

static void ld_removed(void *d, struct river_libinput_device_v1 *o) {
  LDEV_OF(d);
  drop((void **)l->in->ldevs, &l->in->ldev_count, l);
  river_libinput_device_v1_destroy(l->obj);
  free(l);
}
static void ld_input_device(void *d, struct river_libinput_device_v1 *o,
                            struct river_input_device_v1 *dev) {
  LDEV_OF(d);
  l->dev = dev;
}
static void ld_done(void *d, struct river_libinput_device_v1 *o) {
  LDEV_OF(d);
  int first = !l->done;
  l->done = 1;
  if (first) { /* later dones answer our own changes */
    ldev_apply(l);
  }
}

static void set_def(LDEV *l, CTUI_WM_RWM_IN i, double v) {
  l->def[i] = v;
  l->has_def[i] = 1;
}
static void set_cur(LDEV *l, CTUI_WM_RWM_IN i, double v) {
  l->cur[i] = v;
  l->has_cur[i] = 1;
}

static double array_double(struct wl_array *a) {
  double v = 0;
  if (a && a->size >= sizeof v) {
    memcpy(&v, a->data, sizeof v);
  }
  return v;
}

/* the uint events: a default and a current value per setting */
#define LD_PAIR(ev, SET)                                                       \
  static void ld_##ev##_default(void *d, struct river_libinput_device_v1 *o,   \
                                uint32_t v) {                                  \
    LDEV_OF(d);                                                                \
    set_def(l, SET, v);                                                        \
  }                                                                            \
  static void ld_##ev##_current(void *d, struct river_libinput_device_v1 *o,   \
                                uint32_t v) {                                  \
    LDEV_OF(d);                                                                \
    set_cur(l, SET, v);                                                        \
  }
LD_PAIR(send_events, CTUI_WM_RWM_IN_EVENTS)
LD_PAIR(tap, CTUI_WM_RWM_IN_TAP)
LD_PAIR(tap_button_map, CTUI_WM_RWM_IN_TAP_BUTTON_MAP)
LD_PAIR(drag, CTUI_WM_RWM_IN_DRAG)
LD_PAIR(drag_lock, CTUI_WM_RWM_IN_DRAG_LOCK)
LD_PAIR(accel_profile, CTUI_WM_RWM_IN_ACCEL_PROFILE)
LD_PAIR(natural_scroll, CTUI_WM_RWM_IN_NATURAL_SCROLL)
LD_PAIR(left_handed, CTUI_WM_RWM_IN_LEFT_HANDED)
LD_PAIR(click_method, CTUI_WM_RWM_IN_CLICK_METHOD)
LD_PAIR(middle_emulation, CTUI_WM_RWM_IN_MIDDLE_EMULATION)
LD_PAIR(scroll_method, CTUI_WM_RWM_IN_SCROLL_METHOD)
LD_PAIR(scroll_button, CTUI_WM_RWM_IN_SCROLL_BUTTON)
LD_PAIR(dwt, CTUI_WM_RWM_IN_DWT)
LD_PAIR(dwtp, CTUI_WM_RWM_IN_DWTP)

/* what the device can do */
#define LD_SUPPORT(ev, field, type)                                            \
  static void ld_##ev##_support(void *d, struct river_libinput_device_v1 *o,   \
                                type v) {                                      \
    LDEV_OF(d);                                                                \
    l->field = v;                                                              \
  }
LD_SUPPORT(send_events, events, uint32_t)
LD_SUPPORT(tap, tap_fingers, int32_t)
LD_SUPPORT(accel_profiles, profiles, uint32_t)
LD_SUPPORT(natural_scroll, natural, int32_t)
LD_SUPPORT(left_handed, left, int32_t)
LD_SUPPORT(click_method, clicks, uint32_t)
LD_SUPPORT(middle_emulation, middle, int32_t)
LD_SUPPORT(scroll_method, scrolls, uint32_t)
LD_SUPPORT(dwt, dwt, int32_t)
LD_SUPPORT(dwtp, dwtp, int32_t)

static void ld_accel_speed_default(void *d, struct river_libinput_device_v1 *o,
                                   struct wl_array *a) {
  LDEV_OF(d);
  set_def(l, CTUI_WM_RWM_IN_ACCEL_SPEED, array_double(a));
}
static void ld_accel_speed_current(void *d, struct river_libinput_device_v1 *o,
                                   struct wl_array *a) {
  LDEV_OF(d);
  set_cur(l, CTUI_WM_RWM_IN_ACCEL_SPEED, array_double(a));
}

/* what ctui-wm leaves alone */
static void ld_ignore_u(void *d, struct river_libinput_device_v1 *o,
                        uint32_t v) {
  (void)d, (void)o, (void)v;
}
static void ld_ignore_i(void *d, struct river_libinput_device_v1 *o,
                        int32_t v) {
  (void)d, (void)o, (void)v;
}
static void ld_ignore_a(void *d, struct river_libinput_device_v1 *o,
                        struct wl_array *v) {
  (void)d, (void)o, (void)v;
}

static const struct river_libinput_device_v1_listener LDEV_LISTENER = {
    .removed = ld_removed,
    .input_device = ld_input_device,
    .send_events_support = ld_send_events_support,
    .send_events_default = ld_send_events_default,
    .send_events_current = ld_send_events_current,
    .tap_support = ld_tap_support,
    .tap_default = ld_tap_default,
    .tap_current = ld_tap_current,
    .tap_button_map_default = ld_tap_button_map_default,
    .tap_button_map_current = ld_tap_button_map_current,
    .drag_default = ld_drag_default,
    .drag_current = ld_drag_current,
    .drag_lock_default = ld_drag_lock_default,
    .drag_lock_current = ld_drag_lock_current,
    .three_finger_drag_support = ld_ignore_i,
    .three_finger_drag_default = ld_ignore_u,
    .three_finger_drag_current = ld_ignore_u,
    .calibration_matrix_support = ld_ignore_i,
    .calibration_matrix_default = ld_ignore_a,
    .calibration_matrix_current = ld_ignore_a,
    .accel_profiles_support = ld_accel_profiles_support,
    .accel_profile_default = ld_accel_profile_default,
    .accel_profile_current = ld_accel_profile_current,
    .accel_speed_default = ld_accel_speed_default,
    .accel_speed_current = ld_accel_speed_current,
    .natural_scroll_support = ld_natural_scroll_support,
    .natural_scroll_default = ld_natural_scroll_default,
    .natural_scroll_current = ld_natural_scroll_current,
    .left_handed_support = ld_left_handed_support,
    .left_handed_default = ld_left_handed_default,
    .left_handed_current = ld_left_handed_current,
    .click_method_support = ld_click_method_support,
    .click_method_default = ld_click_method_default,
    .click_method_current = ld_click_method_current,
    .clickfinger_button_map_default = ld_ignore_u,
    .clickfinger_button_map_current = ld_ignore_u,
    .middle_emulation_support = ld_middle_emulation_support,
    .middle_emulation_default = ld_middle_emulation_default,
    .middle_emulation_current = ld_middle_emulation_current,
    .scroll_method_support = ld_scroll_method_support,
    .scroll_method_default = ld_scroll_method_default,
    .scroll_method_current = ld_scroll_method_current,
    .scroll_button_default = ld_scroll_button_default,
    .scroll_button_current = ld_scroll_button_current,
    .scroll_button_lock_default = ld_ignore_u,
    .scroll_button_lock_current = ld_ignore_u,
    .dwt_support = ld_dwt_support,
    .dwt_default = ld_dwt_default,
    .dwt_current = ld_dwt_current,
    .dwtp_support = ld_dwtp_support,
    .dwtp_default = ld_dwtp_default,
    .dwtp_current = ld_dwtp_current,
    .rotation_support = ld_ignore_i,
    .rotation_default = ld_ignore_u,
    .rotation_current = ld_ignore_u,
    .done = ld_done,
};

static void li_finished(void *d, struct river_libinput_config_v1 *o) {
  (void)d, (void)o;
}
static void li_device(void *d, struct river_libinput_config_v1 *o,
                      struct river_libinput_device_v1 *id) {
  CTUI_WM_RWM_INPUTS *in = d;
  (void)o;
  LDEV *l = calloc(1, sizeof *l);
  if (!l || push((void ***)&in->ldevs, &in->ldev_count, l) != 0) {
    free(l);
    river_libinput_device_v1_destroy(id);
    return;
  }
  l->in = in;
  l->obj = id;
  river_libinput_device_v1_add_listener(id, &LDEV_LISTENER, l);
}
static const struct river_libinput_config_v1_listener LI = {
    .finished = li_finished,
    .libinput_device = li_device,
};

/* repeat for a keyboard, the scroll factor for a pointer: the config's,
 * else river's own once ours was set */
static void idev_apply(IDEV *d) {
  if (!d->done) {
    return;
  }
  const CTUI_WM_RWM_INPUT *c = &d->in->cfg;
  if (d->type == RIVER_INPUT_DEVICE_V1_TYPE_KEYBOARD) {
    int rate = c->repeat_rate >= 0 ? c->repeat_rate : RIVER_REPEAT_RATE;
    int delay = c->repeat_delay >= 0 ? c->repeat_delay : RIVER_REPEAT_DELAY;
    if (rate != d->rate || delay != d->delay) {
      river_input_device_v1_set_repeat_info(d->obj, rate, delay);
      d->rate = rate;
      d->delay = delay;
      ctui_logf(E_INF, "[CTUI_WM:INPUT] - %s: repeat %d/s after %d ms\n",
                d->name, rate, delay);
    }
  } else if (d->type == RIVER_INPUT_DEVICE_V1_TYPE_POINTER) {
    double f = 1;
    ctui_wm_rwm_input_value(c, d->touchpad, CTUI_WM_RWM_IN_SCROLL_FACTOR, &f);
    if (f != d->scroll) {
      river_input_device_v1_set_scroll_factor(d->obj, wl_fixed_from_double(f));
      d->scroll = f;
      ctui_logf(E_INF, "[CTUI_WM:INPUT] - %s: scroll_factor %g\n", d->name, f);
    }
  }
}

static void id_removed(void *data, struct river_input_device_v1 *o) {
  IDEV *d = data;
  (void)o;
  for (int i = 0; i < d->in->ldev_count; i++) {
    if (d->in->ldevs[i]->dev == d->obj) {
      d->in->ldevs[i]->dev = NULL;
    }
  }
  drop((void **)d->in->idevs, &d->in->idev_count, d);
  river_input_device_v1_destroy(d->obj);
  free(d);
}
static void id_type(void *data, struct river_input_device_v1 *o,
                    uint32_t type) {
  IDEV *d = data;
  (void)o;
  d->type = (int)type;
}
static void id_name(void *data, struct river_input_device_v1 *o,
                    const char *name) {
  IDEV *d = data;
  (void)o;
  snprintf(d->name, sizeof d->name, "%s", name);
}
static void id_done(void *data, struct river_input_device_v1 *o) {
  IDEV *d = data;
  (void)o;
  if (!d->done) {
    d->done = 1;
    ctui_logf(E_DBG, "[CTUI_WM:INPUT] - device \"%s\", type %d\n", d->name,
              d->type);
    idev_apply(d);
  }
}
static const struct river_input_device_v1_listener IDEV_LISTENER = {
    .removed = id_removed,
    .type = id_type,
    .name = id_name,
    .done = id_done,
};

static void im_finished(void *d, struct river_input_manager_v1 *o) {
  (void)d, (void)o;
}
static void im_device(void *data, struct river_input_manager_v1 *o,
                      struct river_input_device_v1 *id) {
  CTUI_WM_RWM_INPUTS *in = data;
  (void)o;
  IDEV *d = calloc(1, sizeof *d);
  if (!d || push((void ***)&in->idevs, &in->idev_count, d) != 0) {
    free(d);
    river_input_device_v1_destroy(id);
    return;
  }
  d->in = in;
  d->obj = id;
  d->type = -1;
  d->rate = RIVER_REPEAT_RATE;
  d->delay = RIVER_REPEAT_DELAY;
  d->scroll = 1;
  river_input_device_v1_add_listener(id, &IDEV_LISTENER, d);
}
static const struct river_input_manager_v1_listener IM = {
    .finished = im_finished,
    .input_device = im_device,
};

/* --- the keymap --- */

static void kbd_removed(void *d, struct river_xkb_keyboard_v1 *o) {
  KBD *k = d;
  drop((void **)k->in->kbds, &k->in->kbd_count, k);
  river_xkb_keyboard_v1_destroy(o);
  free(k);
}
static void kbd_input_device(void *d, struct river_xkb_keyboard_v1 *o,
                             struct river_input_device_v1 *dev) {
  (void)d, (void)o, (void)dev;
}
static void kbd_layout(void *d, struct river_xkb_keyboard_v1 *o, uint32_t index,
                       const char *name) {
  (void)d, (void)o, (void)index, (void)name;
}
static void kbd_state(void *d, struct river_xkb_keyboard_v1 *o) {
  (void)d, (void)o;
}
static const struct river_xkb_keyboard_v1_listener KBD_LISTENER = {
    .removed = kbd_removed,
    .input_device = kbd_input_device,
    .layout = kbd_layout,
    .capslock_enabled = kbd_state,
    .capslock_disabled = kbd_state,
    .numlock_enabled = kbd_state,
    .numlock_disabled = kbd_state,
    .done = kbd_state,
};

static void xkb_finished(void *d, struct river_xkb_config_v1 *o) {
  (void)d, (void)o;
}
static void xkb_keyboard(void *d, struct river_xkb_config_v1 *o,
                         struct river_xkb_keyboard_v1 *id) {
  CTUI_WM_RWM_INPUTS *in = d;
  (void)o;
  KBD *k = calloc(1, sizeof *k);
  if (!k || push((void ***)&in->kbds, &in->kbd_count, k) != 0) {
    free(k);
    river_xkb_keyboard_v1_destroy(id);
    return;
  }
  k->in = in;
  k->obj = id;
  river_xkb_keyboard_v1_add_listener(id, &KBD_LISTENER, k);
  if (in->keymap) {
    river_xkb_keyboard_v1_set_keymap(id, in->keymap);
  }
}
static const struct river_xkb_config_v1_listener XKB = {
    .finished = xkb_finished,
    .xkb_keyboard = xkb_keyboard,
};

static void keymap_success(void *d, struct river_xkb_keymap_v1 *o) {
  CTUI_WM_RWM_INPUTS *in = d;
  if (o != in->pending) {
    river_xkb_keymap_v1_destroy(o); /* a newer one is on its way */
    return;
  }
  if (in->keymap) {
    river_xkb_keymap_v1_destroy(in->keymap);
  }
  in->keymap = o;
  in->pending = NULL;
  for (int i = 0; i < in->kbd_count; i++) {
    river_xkb_keyboard_v1_set_keymap(in->kbds[i]->obj, o);
  }
  ctui_logf(E_INF, "[CTUI_WM:INPUT] - keymap set on %d keyboard(s)\n",
            in->kbd_count);
}
static void keymap_failure(void *d, struct river_xkb_keymap_v1 *o,
                           const char *msg) {
  CTUI_WM_RWM_INPUTS *in = d;
  ctui_logf(E_ERR, "[CTUI_WM:INPUT] - river refused the keymap: %s\n", msg);
  if (o == in->pending) {
    in->pending = NULL;
  }
  river_xkb_keymap_v1_destroy(o);
}
static const struct river_xkb_keymap_v1_listener KEYMAP = {
    .success = keymap_success,
    .failure = keymap_failure,
};

/* the config's keymap to river; the keyboards get it once it compiled
 * there */
static void keymap_send(CTUI_WM_RWM_INPUTS *in) {
  if (!in->xkb) {
    return;
  }
  char *text = ctui_wm_rwm_input_keymap(&in->cfg);
  if (!text) {
    ctui_logf(E_ERR, "[CTUI_WM:INPUT] - the keymap doesn't compile\n");
    return;
  }
  size_t n = strlen(text) + 1;
  int fd = memfd_create("ctui-wm-keymap", MFD_CLOEXEC | MFD_ALLOW_SEALING);
  if (fd < 0 || write(fd, text, n) != (ssize_t)n) {
    ctui_logf(E_ERR, "[CTUI_WM:INPUT] - keymap: no memfd\n");
    if (fd >= 0) {
      close(fd);
    }
    free(text);
    return;
  }
  free(text);
  fcntl(fd, F_ADD_SEALS,
        F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL);
  in->pending = river_xkb_config_v1_create_keymap(
      in->xkb, fd, RIVER_XKB_CONFIG_V1_KEYMAP_FORMAT_TEXT_V1);
  close(fd);
  river_xkb_keymap_v1_add_listener(in->pending, &KEYMAP, in);
  in->keymap_set = in->cfg.has_keymap;
}

static int same(const char *a, const char *b) {
  return (!a && !b) || (a && b && strcmp(a, b) == 0);
}

CTUI_WM_RWM_INPUTS *ctui_wm_rwm_inputs_new(const CTUI_WM_RWM_INPUT *cfg) {
  CTUI_WM_RWM_INPUTS *in = calloc(1, sizeof *in);
  if (in) {
    in->cfg = *cfg;
  }
  return in;
}

void ctui_wm_rwm_inputs_global(CTUI_WM_RWM_INPUTS *in, struct wl_registry *reg,
                               uint32_t name, const char *iface,
                               uint32_t version) {
  /* v2 has the done events that say a device told everything */
  if (version < 2) {
    return;
  }
  if (strcmp(iface, river_input_manager_v1_interface.name) == 0 && !in->im) {
    in->im = wl_registry_bind(reg, name, &river_input_manager_v1_interface, 2);
    river_input_manager_v1_add_listener(in->im, &IM, in);
  } else if (strcmp(iface, river_libinput_config_v1_interface.name) == 0 &&
             !in->li) {
    in->li =
        wl_registry_bind(reg, name, &river_libinput_config_v1_interface, 2);
    river_libinput_config_v1_add_listener(in->li, &LI, in);
  } else if (strcmp(iface, river_xkb_config_v1_interface.name) == 0 &&
             !in->xkb) {
    in->xkb = wl_registry_bind(reg, name, &river_xkb_config_v1_interface, 2);
    river_xkb_config_v1_add_listener(in->xkb, &XKB, in);
    if (in->cfg.has_keymap) {
      keymap_send(in);
    }
  }
}

void ctui_wm_rwm_inputs_set(CTUI_WM_RWM_INPUTS *in,
                            const CTUI_WM_RWM_INPUT *cfg) {
  CTUI_WM_RWM_INPUT old = in->cfg;
  in->cfg = *cfg;
  /* old's strings may point into the config just freed: compared only
   * while it's still there (the caller frees it after this) */
  int changed = cfg->has_keymap
                    ? !old.has_keymap || !same(old.rules, cfg->rules) ||
                          !same(old.model, cfg->model) ||
                          !same(old.layout, cfg->layout) ||
                          !same(old.variant, cfg->variant) ||
                          !same(old.options, cfg->options)
                    : in->keymap_set; /* back to the environment's */
  if (changed) {
    keymap_send(in);
  }
  for (int i = 0; i < in->ldev_count; i++) {
    ldev_apply(in->ldevs[i]);
  }
  for (int i = 0; i < in->idev_count; i++) {
    idev_apply(in->idevs[i]);
  }
}

void ctui_wm_rwm_inputs_free(CTUI_WM_RWM_INPUTS *in) {
  if (!in) {
    return;
  }
  /* the proxies go with the display connection */
  for (int i = 0; i < in->idev_count; i++) {
    free(in->idevs[i]);
  }
  for (int i = 0; i < in->ldev_count; i++) {
    free(in->ldevs[i]);
  }
  for (int i = 0; i < in->kbd_count; i++) {
    free(in->kbds[i]);
  }
  free(in->idevs);
  free(in->ldevs);
  free(in->kbds);
  free(in);
}
