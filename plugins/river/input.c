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
                       struct river_input_device_v1 *device) {
  for (int i = 0; device && i < in->idev_count; i++) {
    if (in->idevs[i]->obj == device) {
      return in->idevs[i];
    }
  }

  return NULL;
}

/* libinput's answer to one setting */
static void result_log(void *ctx, struct river_libinput_result_v1 *result,
                       const char *what) {
  ctui_logf(E_WRN, "[CTUI_WM:INPUT] - %s: %s\n", (const char *)ctx, what);
  river_libinput_result_v1_destroy(result);
}
static void result_success(void *ctx, struct river_libinput_result_v1 *result) {
  (void)ctx;
  river_libinput_result_v1_destroy(result);
}
static void result_unsupported(void *ctx,
                               struct river_libinput_result_v1 *result) {
  result_log(ctx, result, "not supported");
}
static void result_invalid(void *ctx, struct river_libinput_result_v1 *result) {
  result_log(ctx, result, "invalid");
}
static const struct river_libinput_result_v1_listener RESULT = {
    .success = result_success,
    .unsupported = result_unsupported,
    .invalid = result_invalid,
};

static int ldev_supports(const LDEV *input_dev, CTUI_WM_RWM_IN i,
                         unsigned value) {
  switch (i) {
  case CTUI_WM_RWM_IN_ACCEL_PROFILE:
    return (input_dev->profiles & value) != 0;
  case CTUI_WM_RWM_IN_ACCEL_SPEED:
    return input_dev->profiles != 0;
  case CTUI_WM_RWM_IN_NATURAL_SCROLL:
    return input_dev->natural;
  case CTUI_WM_RWM_IN_LEFT_HANDED:
    return input_dev->left;
  case CTUI_WM_RWM_IN_MIDDLE_EMULATION:
    return input_dev->middle;
  case CTUI_WM_RWM_IN_SCROLL_METHOD:
    return input_dev->scrolls && (value == 0 || (input_dev->scrolls & value));
  case CTUI_WM_RWM_IN_SCROLL_BUTTON:
    return (input_dev->scrolls &
            RIVER_LIBINPUT_DEVICE_V1_SCROLL_METHODS_ON_BUTTON_DOWN) != 0;
  case CTUI_WM_RWM_IN_TAP:
  case CTUI_WM_RWM_IN_TAP_BUTTON_MAP:
  case CTUI_WM_RWM_IN_DRAG:
  case CTUI_WM_RWM_IN_DRAG_LOCK:
    return input_dev->tap_fingers > 0;
  case CTUI_WM_RWM_IN_CLICK_METHOD:
    return input_dev->clicks && (value == 0 || (input_dev->clicks & value));
  case CTUI_WM_RWM_IN_DWT:
    return input_dev->dwt;
  case CTUI_WM_RWM_IN_DWTP:
    return input_dev->dwtp;
  case CTUI_WM_RWM_IN_EVENTS:
    return value == 0 || (input_dev->events & value);
  default:
    return 0;
  }
}

static void ldev_send(LDEV *input_dev, CTUI_WM_RWM_IN i, double value,
                      struct river_libinput_result_v1 **res) {
  struct river_libinput_device_v1 *device = input_dev->obj;
  unsigned unsigned_value = (unsigned)value;
  struct wl_array array;

  switch (i) {
  case CTUI_WM_RWM_IN_ACCEL_PROFILE:
    *res = river_libinput_device_v1_set_accel_profile(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_ACCEL_SPEED:
    wl_array_init(&array);
    double *slot = wl_array_add(&array, sizeof value);

    if (slot) {
      *slot = value;
      *res = river_libinput_device_v1_set_accel_speed(device, &array);
    }

    wl_array_release(&array);
    break;
  case CTUI_WM_RWM_IN_NATURAL_SCROLL:
    *res = river_libinput_device_v1_set_natural_scroll(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_LEFT_HANDED:
    *res = river_libinput_device_v1_set_left_handed(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_MIDDLE_EMULATION:
    *res =
        river_libinput_device_v1_set_middle_emulation(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_SCROLL_METHOD:
    *res = river_libinput_device_v1_set_scroll_method(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_SCROLL_BUTTON:
    *res = river_libinput_device_v1_set_scroll_button(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_TAP:
    *res = river_libinput_device_v1_set_tap(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_TAP_BUTTON_MAP:
    *res = river_libinput_device_v1_set_tap_button_map(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_DRAG:
    *res = river_libinput_device_v1_set_drag(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_DRAG_LOCK:
    *res = river_libinput_device_v1_set_drag_lock(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_CLICK_METHOD:
    *res = river_libinput_device_v1_set_click_method(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_DWT:
    *res = river_libinput_device_v1_set_dwt(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_DWTP:
    *res = river_libinput_device_v1_set_dwtp(device, unsigned_value);
    break;
  case CTUI_WM_RWM_IN_EVENTS:
    *res = river_libinput_device_v1_set_send_events(device, unsigned_value);
    break;
  default:
    break;
  }
}

static void idev_apply(IDEV *device);

/* each setting: the config's, else the device's default; sent where it
 * differs from what the device has now */
static void ldev_apply(LDEV *input_dev) {
  if (!input_dev->done) {
    return;
  }

  IDEV *device = idev_find(input_dev->in, input_dev->dev);
  const char *name = device && device->name[0] ? device->name : "input device";
  int touchpad = input_dev->tap_fingers > 0;

  for (int i = 0; i < CTUI_WM_RWM_IN_SCROLL_FACTOR; i++) {
    double value;
    int given =
        ctui_wm_rwm_input_value(&input_dev->in->cfg, touchpad, i, &value);

    if (!given) {
      if (!input_dev->has_def[i]) {
        continue;
      }

      value = input_dev->def[i];
    }

    if (!ldev_supports(input_dev, i, (unsigned)value)) {
      if (given) {
        ctui_logf(E_DBG, "[CTUI_WM:INPUT] - %s: no %s\n", name,
                  ctui_wm_rwm_input_key(i));
      }

      continue;
    }

    if (input_dev->has_cur[i] && input_dev->cur[i] == value) {
      continue;
    }

    struct river_libinput_result_v1 *res = NULL;
    ldev_send(input_dev, i, value, &res);

    if (res) {
      /* the key's name outlives the result: a string constant */
      river_libinput_result_v1_add_listener(res, &RESULT,
                                            (void *)ctui_wm_rwm_input_key(i));
    }

    input_dev->cur[i] = value;
    input_dev->has_cur[i] = 1;
    ctui_logf(E_INF, "[CTUI_WM:INPUT] - %s: %s %g\n", name,
              ctui_wm_rwm_input_key(i), value);
  }

  if (device) {
    device->touchpad = touchpad;
    idev_apply(device);
  }
}

#define LDEV_OF(ctx)                                                           \
  LDEV *input_dev = ctx;                                                       \
  (void)device

static void ld_removed(void *ctx, struct river_libinput_device_v1 *device) {
  LDEV_OF(ctx);
  drop((void **)input_dev->in->ldevs, &input_dev->in->ldev_count, input_dev);
  river_libinput_device_v1_destroy(input_dev->obj);
  free(input_dev);
}
static void ld_input_device(void *ctx, struct river_libinput_device_v1 *device,
                            struct river_input_device_v1 *dev) {
  LDEV_OF(ctx);
  input_dev->dev = dev;
}
static void ld_done(void *ctx, struct river_libinput_device_v1 *device) {
  LDEV_OF(ctx);
  int first = !input_dev->done;

  input_dev->done = 1;
  if (first) {
    /* later dones answer our own changes */
    ldev_apply(input_dev);
  }
}

static void set_def(LDEV *input_dev, CTUI_WM_RWM_IN i, double value) {
  input_dev->def[i] = value;
  input_dev->has_def[i] = 1;
}
static void set_cur(LDEV *input_dev, CTUI_WM_RWM_IN i, double value) {
  input_dev->cur[i] = value;
  input_dev->has_cur[i] = 1;
}

static double array_double(struct wl_array *array) {
  double value = 0;
  if (array && array->size >= sizeof value) {
    memcpy(&value, array->data, sizeof value);
  }

  return value;
}

/* the uint events: a default and a current value per setting */
#define LD_PAIR(event, SET)                                                    \
  static void ld_##event##_default(                                            \
      void *ctx, struct river_libinput_device_v1 *device, uint32_t value) {    \
    LDEV_OF(ctx);                                                              \
    set_def(input_dev, SET, value);                                            \
  }                                                                            \
  static void ld_##event##_current(                                            \
      void *ctx, struct river_libinput_device_v1 *device, uint32_t value) {    \
    LDEV_OF(ctx);                                                              \
    set_cur(input_dev, SET, value);                                            \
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
#define LD_SUPPORT(event, field, type)                                         \
  static void ld_##event##_support(                                            \
      void *ctx, struct river_libinput_device_v1 *device, type value) {        \
    LDEV_OF(ctx);                                                              \
    input_dev->field = value;                                                  \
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

static void ld_accel_speed_default(void *ctx,
                                   struct river_libinput_device_v1 *device,
                                   struct wl_array *array) {
  LDEV_OF(ctx);
  set_def(input_dev, CTUI_WM_RWM_IN_ACCEL_SPEED, array_double(array));
}
static void ld_accel_speed_current(void *ctx,
                                   struct river_libinput_device_v1 *device,
                                   struct wl_array *array) {
  LDEV_OF(ctx);
  set_cur(input_dev, CTUI_WM_RWM_IN_ACCEL_SPEED, array_double(array));
}

/* what ctui-wm leaves alone */
static void ld_ignore_u(void *ctx, struct river_libinput_device_v1 *device,
                        uint32_t value) {
  (void)ctx, (void)device, (void)value;
}
static void ld_ignore_i(void *ctx, struct river_libinput_device_v1 *device,
                        int32_t value) {
  (void)ctx, (void)device, (void)value;
}
static void ld_ignore_a(void *ctx, struct river_libinput_device_v1 *device,
                        struct wl_array *array) {
  (void)ctx, (void)device, (void)array;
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

static void li_finished(void *ctx, struct river_libinput_config_v1 *config) {
  (void)ctx, (void)config;
}
static void li_device(void *ctx, struct river_libinput_config_v1 *config,
                      struct river_libinput_device_v1 *id) {
  CTUI_WM_RWM_INPUTS *in = ctx;
  (void)config;
  LDEV *input_dev = calloc(1, sizeof *input_dev);

  if (!input_dev ||
      push((void ***)&in->ldevs, &in->ldev_count, input_dev) != 0) {
    free(input_dev);
    river_libinput_device_v1_destroy(id);
    return;
  }

  input_dev->in = in;
  input_dev->obj = id;
  river_libinput_device_v1_add_listener(id, &LDEV_LISTENER, input_dev);
}
static const struct river_libinput_config_v1_listener LI = {
    .finished = li_finished,
    .libinput_device = li_device,
};

/* repeat for a keyboard, the scroll factor for a pointer: the config's,
 * else river's own once ours was set */
static void idev_apply(IDEV *device) {
  if (!device->done) {
    return;
  }

  const CTUI_WM_RWM_INPUT *input = &device->in->cfg;
  if (device->type == RIVER_INPUT_DEVICE_V1_TYPE_KEYBOARD) {
    int rate = input->repeat_rate >= 0 ? input->repeat_rate : RIVER_REPEAT_RATE;
    int delay =
        input->repeat_delay >= 0 ? input->repeat_delay : RIVER_REPEAT_DELAY;

    if (rate != device->rate || delay != device->delay) {
      river_input_device_v1_set_repeat_info(device->obj, rate, delay);
      device->rate = rate;
      device->delay = delay;
      ctui_logf(E_INF, "[CTUI_WM:INPUT] - %s: repeat %d/s after %d ms\n",
                device->name, rate, delay);
    }
  }

  else if (device->type == RIVER_INPUT_DEVICE_V1_TYPE_POINTER) {
    double frac = 1;
    ctui_wm_rwm_input_value(input, device->touchpad,
                            CTUI_WM_RWM_IN_SCROLL_FACTOR, &frac);

    if (frac != device->scroll) {
      river_input_device_v1_set_scroll_factor(device->obj,
                                              wl_fixed_from_double(frac));
      device->scroll = frac;
      ctui_logf(E_INF, "[CTUI_WM:INPUT] - %s: scroll_factor %g\n", device->name,
                frac);
    }
  }
}

static void id_removed(void *data, struct river_input_device_v1 *device) {
  IDEV *idev = data;
  (void)device;

  for (int i = 0; i < idev->in->ldev_count; i++) {
    if (idev->in->ldevs[i]->dev == idev->obj) {
      idev->in->ldevs[i]->dev = NULL;
    }
  }

  drop((void **)idev->in->idevs, &idev->in->idev_count, idev);
  river_input_device_v1_destroy(idev->obj);
  free(idev);
}
static void id_type(void *data, struct river_input_device_v1 *device,
                    uint32_t type) {
  IDEV *idev = data;
  (void)device;
  idev->type = (int)type;
}
static void id_name(void *data, struct river_input_device_v1 *device,
                    const char *name) {
  IDEV *idev = data;
  (void)device;
  snprintf(idev->name, sizeof idev->name, "%s", name);
}
static void id_done(void *data, struct river_input_device_v1 *device) {
  IDEV *idev = data;
  (void)device;

  if (!idev->done) {
    idev->done = 1;
    ctui_logf(E_DBG, "[CTUI_WM:INPUT] - device \"%s\", type %d\n", idev->name,
              idev->type);
    idev_apply(idev);
  }
}
static const struct river_input_device_v1_listener IDEV_LISTENER = {
    .removed = id_removed,
    .type = id_type,
    .name = id_name,
    .done = id_done,
};

static void im_finished(void *ctx, struct river_input_manager_v1 *manager) {
  (void)ctx, (void)manager;
}
static void im_device(void *data, struct river_input_manager_v1 *manager,
                      struct river_input_device_v1 *id) {
  CTUI_WM_RWM_INPUTS *in = data;
  (void)manager;
  IDEV *device = calloc(1, sizeof *device);

  if (!device || push((void ***)&in->idevs, &in->idev_count, device) != 0) {
    free(device);
    river_input_device_v1_destroy(id);
    return;
  }

  device->in = in;
  device->obj = id;
  device->type = -1;
  device->rate = RIVER_REPEAT_RATE;
  device->delay = RIVER_REPEAT_DELAY;
  device->scroll = 1;
  river_input_device_v1_add_listener(id, &IDEV_LISTENER, device);
}
static const struct river_input_manager_v1_listener IM = {
    .finished = im_finished,
    .input_device = im_device,
};

/* --- the keymap --- */

static void kbd_removed(void *ctx, struct river_xkb_keyboard_v1 *keyboard) {
  KBD *kbd = ctx;
  drop((void **)kbd->in->kbds, &kbd->in->kbd_count, kbd);
  river_xkb_keyboard_v1_destroy(keyboard);
  free(kbd);
}
static void kbd_input_device(void *ctx, struct river_xkb_keyboard_v1 *keyboard,
                             struct river_input_device_v1 *dev) {
  (void)ctx, (void)keyboard, (void)dev;
}
static void kbd_layout(void *ctx, struct river_xkb_keyboard_v1 *keyboard,
                       uint32_t index, const char *name) {
  (void)ctx, (void)keyboard, (void)index, (void)name;
}
static void kbd_state(void *ctx, struct river_xkb_keyboard_v1 *keyboard) {
  (void)ctx, (void)keyboard;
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

static void xkb_finished(void *ctx, struct river_xkb_config_v1 *config) {
  (void)ctx, (void)config;
}
static void xkb_keyboard(void *ctx, struct river_xkb_config_v1 *config,
                         struct river_xkb_keyboard_v1 *id) {
  CTUI_WM_RWM_INPUTS *in = ctx;
  (void)config;
  KBD *kbd = calloc(1, sizeof *kbd);

  if (!kbd || push((void ***)&in->kbds, &in->kbd_count, kbd) != 0) {
    free(kbd);
    river_xkb_keyboard_v1_destroy(id);
    return;
  }

  kbd->in = in;
  kbd->obj = id;
  river_xkb_keyboard_v1_add_listener(id, &KBD_LISTENER, kbd);

  if (in->keymap) {
    river_xkb_keyboard_v1_set_keymap(id, in->keymap);
  }
}
static const struct river_xkb_config_v1_listener XKB = {
    .finished = xkb_finished,
    .xkb_keyboard = xkb_keyboard,
};

static void keymap_success(void *ctx, struct river_xkb_keymap_v1 *keymap_obj) {
  CTUI_WM_RWM_INPUTS *in = ctx;
  if (keymap_obj != in->pending) {
    river_xkb_keymap_v1_destroy(keymap_obj); /* a newer one is on its way */
    return;
  }

  if (in->keymap) {
    river_xkb_keymap_v1_destroy(in->keymap);
  }

  in->keymap = keymap_obj;
  in->pending = NULL;

  for (int i = 0; i < in->kbd_count; i++) {
    river_xkb_keyboard_v1_set_keymap(in->kbds[i]->obj, keymap_obj);
  }

  ctui_logf(E_INF, "[CTUI_WM:INPUT] - keymap set on %d keyboard(s)\n",
            in->kbd_count);
}
static void keymap_failure(void *ctx, struct river_xkb_keymap_v1 *keymap,
                           const char *msg) {
  CTUI_WM_RWM_INPUTS *in = ctx;
  ctui_logf(E_ERR, "[CTUI_WM:INPUT] - river refused the keymap: %s\n", msg);

  if (keymap == in->pending) {
    in->pending = NULL;
  }

  river_xkb_keymap_v1_destroy(keymap);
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

  size_t len = strlen(text) + 1;
  int fd = memfd_create("ctui-wm-keymap", MFD_CLOEXEC | MFD_ALLOW_SEALING);

  if (fd < 0 || write(fd, text, len) != (ssize_t)len) {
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

void ctui_wm_rwm_inputs_global(CTUI_WM_RWM_INPUTS *in,
                               struct wl_registry *registry, uint32_t name,
                               const char *iface, uint32_t version) {
  /* v2 has the done events that say a device told everything */
  if (version < 2) {
    return;
  }

  if (strcmp(iface, river_input_manager_v1_interface.name) == 0 && !in->im) {
    in->im =
        wl_registry_bind(registry, name, &river_input_manager_v1_interface, 2);
    river_input_manager_v1_add_listener(in->im, &IM, in);
  }

  else if (strcmp(iface, river_libinput_config_v1_interface.name) == 0 &&
           !in->li) {
    in->li = wl_registry_bind(registry, name,
                              &river_libinput_config_v1_interface, 2);
    river_libinput_config_v1_add_listener(in->li, &LI, in);
  }

  else if (strcmp(iface, river_xkb_config_v1_interface.name) == 0 && !in->xkb) {
    in->xkb =
        wl_registry_bind(registry, name, &river_xkb_config_v1_interface, 2);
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
