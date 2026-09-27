/* The river window manager: outputs */

#include "rwm_internal.h"

#include <stdio.h>
#include <stdlib.h>

/* --- outputs --- */

static void wl_output_geometry(void *d, struct wl_output *o, int32_t x,
                               int32_t y, int32_t pw, int32_t ph, int32_t sp,
                               const char *make, const char *model,
                               int32_t tr) {
  (void)d, (void)o, (void)x, (void)y, (void)pw, (void)ph, (void)sp;
  (void)make, (void)model, (void)tr;
}
static void wl_output_mode(void *d, struct wl_output *o, uint32_t f, int32_t w,
                           int32_t h, int32_t refresh) {
  (void)d, (void)o, (void)f, (void)w, (void)h, (void)refresh;
}
static void wl_output_done(void *d, struct wl_output *o) {
  (void)d, (void)o;
}
static void wl_output_scale(void *d, struct wl_output *o, int32_t s) {
  (void)d, (void)o, (void)s;
}
static void wl_output_name(void *d, struct wl_output *o, const char *name) {
  (void)o;
  OUT *out = d;
  snprintf(out->name, sizeof out->name, "%s", name);
  out->rwm->outputs_changed = 1;
  /* it comes a roundtrip after river's output: the areas depend on it */
  river_window_manager_v1_manage_dirty(out->rwm->wm);
}
static void wl_output_description(void *d, struct wl_output *o,
                                  const char *s) {
  (void)d, (void)o, (void)s;
}

static const struct wl_output_listener WL_OUTPUT = {
    .geometry = wl_output_geometry,
    .mode = wl_output_mode,
    .done = wl_output_done,
    .scale = wl_output_scale,
    .name = wl_output_name,
    .description = wl_output_description,
};

static void out_removed(void *d, struct river_output_v1 *o) {
  (void)o;
  OUT *out = d;
  out->removed = 1;
}
static void out_wl_output(void *d, struct river_output_v1 *o, uint32_t name) {
  (void)o;
  OUT *out = d;
  RWM *r = out->rwm;
  for (int i = 0; i < r->global_count; i++) {
    if (r->globals[i].name == name) {
      uint32_t v = r->globals[i].version < 4 ? r->globals[i].version : 4;
      out->wl = wl_registry_bind(r->registry, name, &wl_output_interface, v);
      wl_output_add_listener(out->wl, &WL_OUTPUT, out);
      return;
    }
  }
}
static void out_position(void *d, struct river_output_v1 *o, int32_t x,
                         int32_t y) {
  (void)o;
  OUT *out = d;
  out->box.x = x;
  out->box.y = y;
  out->rwm->outputs_changed = 1;
}
static void out_dimensions(void *d, struct river_output_v1 *o, int32_t w,
                           int32_t h) {
  (void)o;
  OUT *out = d;
  out->box.w = w;
  out->box.h = h;
  out->rwm->outputs_changed = 1;
}
static void out_capture(void *d, struct river_output_v1 *o, uint32_t n) {
  (void)d, (void)o, (void)n;
}

static const struct river_output_v1_listener OUTPUT = {
    .removed = out_removed,
    .wl_output = out_wl_output,
    .position = out_position,
    .dimensions = out_dimensions,
    .capture_sessions = out_capture,
};

static void ls_out_free_area(void *d, struct river_layer_shell_output_v1 *o,
                             int32_t x, int32_t y, int32_t w, int32_t h) {
  (void)o;
  OUT *out = d;
  out->free = (CTUI_WM_RWM_BOX){x, y, w, h};
  out->has_free = 1;
  out->rwm->outputs_changed = 1;
}

static const struct river_layer_shell_output_v1_listener LS_OUTPUT = {
    .non_exclusive_area = ls_out_free_area,
};

void ctui_wm_rwm_wm_output(void *d, struct river_window_manager_v1 *m,
                           struct river_output_v1 *obj) {
  (void)m;
  RWM *r = d;
  OUT *out = calloc(1, sizeof *out);
  OUT **grown = realloc(r->outs, (size_t)(r->out_count + 1) * sizeof *grown);
  if (grown) { /* moved or not, the old block is gone */
    r->outs = grown;
  }
  if (!out || !grown) {
    free(out);
    return;
  }
  r->outs[r->out_count++] = out;
  out->rwm = r;
  out->obj = obj;
  river_output_v1_add_listener(obj, &OUTPUT, out);
  if (r->ls) {
    out->ls = river_layer_shell_v1_get_output(r->ls, obj);
    river_layer_shell_output_v1_add_listener(out->ls, &LS_OUTPUT, out);
  }
  r->outputs_changed = 1;
}

OUT *ctui_wm_rwm_out_at(RWM *r, int x, int y) {
  for (int i = 0; i < r->out_count; i++) {
    OUT *o = r->outs[i];
    if (!o->removed && x >= o->box.x && y >= o->box.y &&
        x < o->box.x + o->box.w && y < o->box.y + o->box.h) {
      return o;
    }
  }
  for (int i = 0; i < r->out_count; i++) {
    if (!r->outs[i]->removed) {
      return r->outs[i];
    }
  }
  return NULL;
}

/* where windows go on out */
CTUI_WM_RWM_BOX ctui_wm_rwm_out_area(RWM *r, OUT *out) {
  return ctui_wm_rwm_area(r->cfg, out->name, out->box, out->free,
                          out->has_free);
}
