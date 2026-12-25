/* The river window manager: outputs */

#include "rwm_internal.h"

#include <stdio.h>
#include <stdlib.h>

/* --- outputs --- */

static void wl_output_geometry(void *ctx, struct wl_output *output, int32_t x,
                               int32_t y, int32_t phys_w, int32_t phys_h,
                               int32_t subpixel, const char *make,
                               const char *model, int32_t transform) {
  (void)ctx, (void)output, (void)x, (void)y, (void)phys_w, (void)phys_h,
      (void)subpixel;
  (void)make, (void)model, (void)transform;
}
static void wl_output_mode(void *ctx, struct wl_output *output, uint32_t flags,
                           int32_t w, int32_t h, int32_t refresh) {
  (void)ctx, (void)output, (void)flags, (void)w, (void)h, (void)refresh;
}
static void wl_output_done(void *ctx, struct wl_output *output) {
  (void)ctx, (void)output;
}
static void wl_output_scale(void *ctx, struct wl_output *output,
                            int32_t scale) {
  (void)ctx, (void)output, (void)scale;
}
static void wl_output_name(void *ctx, struct wl_output *output,
                           const char *name) {
  (void)output;
  OUT *out = ctx;

  snprintf(out->name, sizeof out->name, "%s", name);
  out->rwm->outputs_changed = 1;
  /* it comes a roundtrip after river's output: the areas depend on it */
  river_window_manager_v1_manage_dirty(out->rwm->wm);
}
static void wl_output_description(void *ctx, struct wl_output *output,
                                  const char *text) {
  (void)ctx, (void)output, (void)text;
}

static const struct wl_output_listener WL_OUTPUT = {
    .geometry = wl_output_geometry,
    .mode = wl_output_mode,
    .done = wl_output_done,
    .scale = wl_output_scale,
    .name = wl_output_name,
    .description = wl_output_description,
};

static void out_removed(void *ctx, struct river_output_v1 *river_output) {
  (void)river_output;
  OUT *out = ctx;

  out->removed = 1;
}
static void out_wl_output(void *ctx, struct river_output_v1 *river_output,
                          uint32_t name) {
  (void)river_output;
  OUT *out = ctx;
  RWM *rwm = out->rwm;

  for (int i = 0; i < rwm->global_count; i++) {
    if (rwm->globals[i].name == name) {
      uint32_t value =
          rwm->globals[i].version < 4 ? rwm->globals[i].version : 4;
      out->wl =
          wl_registry_bind(rwm->registry, name, &wl_output_interface, value);
      wl_output_add_listener(out->wl, &WL_OUTPUT, out);

      return;
    }
  }
}
static void out_position(void *ctx, struct river_output_v1 *river_output,
                         int32_t x, int32_t y) {
  (void)river_output;
  OUT *out = ctx;

  out->box.x = x;
  out->box.y = y;
  out->rwm->outputs_changed = 1;
}
static void out_dimensions(void *ctx, struct river_output_v1 *river_output,
                           int32_t w, int32_t h) {
  (void)river_output;
  OUT *out = ctx;

  out->box.w = w;
  out->box.h = h;
  out->rwm->outputs_changed = 1;
}
static void out_capture(void *ctx, struct river_output_v1 *river_output,
                        uint32_t count) {
  (void)ctx, (void)river_output, (void)count;
}

static const struct river_output_v1_listener OUTPUT = {
    .removed = out_removed,
    .wl_output = out_wl_output,
    .position = out_position,
    .dimensions = out_dimensions,
    .capture_sessions = out_capture,
};

static void ls_out_free_area(void *ctx,
                             struct river_layer_shell_output_v1 *output,
                             int32_t x, int32_t y, int32_t w, int32_t h) {
  (void)output;
  OUT *out = ctx;

  out->free = (CTUI_WM_RWM_BOX){x, y, w, h};
  out->has_free = 1;
  out->rwm->outputs_changed = 1;
}

static const struct river_layer_shell_output_v1_listener LS_OUTPUT = {
    .non_exclusive_area = ls_out_free_area,
};

void ctui_wm_rwm_wm_output(void *ctx, struct river_window_manager_v1 *manager,
                           struct river_output_v1 *obj) {
  (void)manager;
  RWM *rwm = ctx;
  OUT *out = calloc(1, sizeof *out);
  OUT **grown =
      realloc(rwm->outs, (size_t)(rwm->out_count + 1) * sizeof *grown);

  if (grown) {
    /* moved or not, the old block is gone */
    rwm->outs = grown;
  }

  if (!out || !grown) {
    free(out);
    return;
  }

  rwm->outs[rwm->out_count++] = out;
  out->rwm = rwm;
  out->obj = obj;
  river_output_v1_add_listener(obj, &OUTPUT, out);

  if (rwm->ls) {
    out->ls = river_layer_shell_v1_get_output(rwm->ls, obj);
    river_layer_shell_output_v1_add_listener(out->ls, &LS_OUTPUT, out);
  }

  rwm->outputs_changed = 1;
}

OUT *ctui_wm_rwm_out_at(RWM *rwm, int x, int y) {
  for (int i = 0; i < rwm->out_count; i++) {
    OUT *out = rwm->outs[i];
    if (!out->removed && x >= out->box.x && y >= out->box.y &&
        x < out->box.x + out->box.w && y < out->box.y + out->box.h) {
      return out;
    }
  }

  for (int i = 0; i < rwm->out_count; i++) {
    if (!rwm->outs[i]->removed) {
      return rwm->outs[i];
    }
  }

  return NULL;
}

/* where windows go on out */
CTUI_WM_RWM_BOX ctui_wm_rwm_out_area(RWM *rwm, OUT *out) {
  return ctui_wm_rwm_area(rwm->cfg, out->name, out->box, out->free,
                          out->has_free);
}
