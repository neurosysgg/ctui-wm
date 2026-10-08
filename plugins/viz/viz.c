#include "viz.h"

#include "widgets/backdrop.h"
#include "widgets/runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int rgb(const CTUI_JSON *s, const char *key, unsigned char out[3],
               char *err, size_t cap) {
  const CTUI_JSON *j = ctui_json_get(s, key);
  if (!j) {
    return 0;
  }
  const char *hex = ctui_json_str(j, NULL);
  if (!hex || ctui_wm_parse_rgb(hex, out) != 0) {
    snprintf(err, cap, "viz: \"%s\" is \"#rrggbb\"", key);
    return -1;
  }
  return 0;
}

int ctui_wm_viz_parse(CTUI_WM_VIZ *v, const CTUI_JSON *s, char *err,
                      size_t cap) {
  const char *mode = ctui_json_str(ctui_json_get(s, "mode"), "bars");
  if (strcmp(mode, "bars") == 0) {
    v->mode = CTUI_WM_VIZ_BARS;
  } else if (strcmp(mode, "wave") == 0) {
    v->mode = CTUI_WM_VIZ_WAVE;
  } else if (strcmp(mode, "meter") == 0) {
    v->mode = CTUI_WM_VIZ_METER;
  } else {
    snprintf(err, cap, "viz: \"mode\" is \"bars\", \"wave\" or \"meter\"");
    return -1;
  }
  v->fps = ctui_json_int(ctui_json_get(s, "fps"), v->fps);
  if (v->fps < 1 || v->fps > 120) {
    snprintf(err, cap, "viz: \"fps\" is 1 to 120");
    return -1;
  }
  const CTUI_JSON *range = ctui_json_get(s, "range");
  if (range) {
    if (range->type != CTUI_JSON_ARRAY || range->count != 2) {
      snprintf(err, cap, "viz: \"range\" is [floor, top] in dBFS");
      return -1;
    }
    /* checked as doubles: a 1e300 would be UB cast to float */
    double floor_db = ctui_json_num(&range->items[0], 1);
    double top_db = ctui_json_num(&range->items[1], 1);
    if (floor_db < -60.0 || top_db > 0.0 || top_db - floor_db < 3.0) {
      snprintf(err, cap,
               "viz: \"range\" is [floor, top] within -60..0 dBFS, "
               "at least 3 dB apart");
      return -1;
    }
    v->floor_db = (float)floor_db;
    v->top_db = (float)top_db;
  }
  /* in a look: the accent turning warm at the top (ctui-mus's bars) */
  const CTUI_LOOK *l = ctui_drawn_on() ? ctui_drawn_look() : NULL;
  if (l) {
    memcpy(v->low, l->color[CTUI_LOOK_ACCENT], 3);
    memcpy(v->high, l->color[CTUI_LOOK_WARM], 3);
  }
  v->well = ctui_json_bool(ctui_json_get(s, "well"), v->well);
  if (rgb(s, "low", v->low, err, cap) != 0 ||
      rgb(s, "high", v->high, err, cap) != 0) {
    return -1;
  }
  v->bar_px = ctui_json_int(ctui_json_get(s, "bar_width"), v->bar_px);
  v->gap_px = ctui_json_int(ctui_json_get(s, "gap"), v->gap_px);
  if (v->bar_px < 1 || v->gap_px < 0) {
    snprintf(err, cap,
             "viz: \"bar_width\" is at least 1 (px), \"gap\" not "
             "negative");
    return -1;
  }
  v->peaks = ctui_json_bool(ctui_json_get(s, "peaks"), v->peaks);
  v->bg = ctui_wm_color(ctui_json_get(s, "bg"), v->bg);
  const char *source = ctui_json_str(ctui_json_get(s, "source"), "");
  if (strlen(source) >= sizeof v->source) {
    snprintf(err, cap, "viz: \"source\" is too long");
    return -1;
  }
  snprintf(v->source, sizeof v->source, "%s", source);
  return 0;
}

CTUI_WIDGET *ctui_wm_viz_build(const CTUI_JSON *s, char *err, size_t cap) {
  CTUI_WM_VIZ *v = ctui_wm_viz_new();
  if (!v) {
    snprintf(err, cap, "viz: out of memory");
    return NULL;
  }
  if (ctui_wm_viz_parse(v, s, err, cap) != 0) {
    free(v);
    return NULL;
  }
  CTUI_WIDGET *w = malloc(sizeof *w);
  *w = ctui_widget_make(0, 0, 0, 0, v, ctui_wm_viz_render, NULL);
  if (ctui_wm_zone_kitty()) {
    ctui_widget_set_gfx_renderer(w, CTUI_GFX_KITTY, ctui_wm_viz_gfx_render);
  }
  ctui_wm_after_init(w, ctui_wm_viz_setup);
  return w;
}
