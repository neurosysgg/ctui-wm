#include "viz.h"

#include "widgets/backdrop.h"
#include "widgets/runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int rgb(const CTUI_JSON *section, const char *key, unsigned char out[3],
               char *err, size_t cap) {
  const CTUI_JSON *json = ctui_json_get(section, key);
  if (!json) {
    return 0;
  }

  const char *hex = ctui_json_str(json, NULL);
  if (!hex || ctui_wm_parse_rgb(hex, out) != 0) {
    snprintf(err, cap, "viz: \"%s\" is \"#rrggbb\"", key);
    return -1;
  }

  return 0;
}

int ctui_wm_viz_parse(CTUI_WM_VIZ *viz, const CTUI_JSON *section, char *err,
                      size_t cap) {
  const char *mode = ctui_json_str(ctui_json_get(section, "mode"), "bars");
  if (strcmp(mode, "bars") == 0) {
    viz->mode = CTUI_WM_VIZ_BARS;
  }

  else if (strcmp(mode, "wave") == 0) {
    viz->mode = CTUI_WM_VIZ_WAVE;
  }

  else if (strcmp(mode, "meter") == 0) {
    viz->mode = CTUI_WM_VIZ_METER;
  }

  else {
    snprintf(err, cap, "viz: \"mode\" is \"bars\", \"wave\" or \"meter\"");
    return -1;
  }

  viz->fps = ctui_json_int(ctui_json_get(section, "fps"), viz->fps);
  if (viz->fps < 1 || viz->fps > 120) {
    snprintf(err, cap, "viz: \"fps\" is 1 to 120");
    return -1;
  }

  const CTUI_JSON *range = ctui_json_get(section, "range");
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

    viz->floor_db = (float)floor_db;
    viz->top_db = (float)top_db;
  }

  /* in a look: the accent turning warm at the top (ctui-mus's bars) */
  const CTUI_LOOK *look = ctui_drawn_on() ? ctui_drawn_look() : NULL;
  if (look) {
    memcpy(viz->low, look->color[CTUI_LOOK_ACCENT], 3);
    memcpy(viz->high, look->color[CTUI_LOOK_WARM], 3);
  }

  viz->well = ctui_json_bool(ctui_json_get(section, "well"), viz->well);
  if (rgb(section, "low", viz->low, err, cap) != 0 ||
      rgb(section, "high", viz->high, err, cap) != 0) {
    return -1;
  }

  viz->bar_px = ctui_json_int(ctui_json_get(section, "bar_width"), viz->bar_px);
  viz->gap_px = ctui_json_int(ctui_json_get(section, "gap"), viz->gap_px);

  if (viz->bar_px < 1 || viz->gap_px < 0) {
    snprintf(err, cap,
             "viz: \"bar_width\" is at least 1 (px), \"gap\" not "
             "negative");
    return -1;
  }

  viz->peaks = ctui_json_bool(ctui_json_get(section, "peaks"), viz->peaks);
  viz->bg = ctui_wm_color(ctui_json_get(section, "bg"), viz->bg);
  const char *source = ctui_json_str(ctui_json_get(section, "source"), "");

  if (strlen(source) >= sizeof viz->source) {
    snprintf(err, cap, "viz: \"source\" is too long");
    return -1;
  }

  snprintf(viz->source, sizeof viz->source, "%s", source);
  return 0;
}

CTUI_WIDGET *ctui_wm_viz_build(const CTUI_JSON *section, char *err,
                               size_t cap) {
  CTUI_WM_VIZ *viz = ctui_wm_viz_new();
  if (!viz) {
    snprintf(err, cap, "viz: out of memory");
    return NULL;
  }

  if (ctui_wm_viz_parse(viz, section, err, cap) != 0) {
    free(viz);
    return NULL;
  }

  CTUI_WIDGET *widget = malloc(sizeof *widget);
  *widget = ctui_widget_make(0, 0, 0, 0, viz, ctui_wm_viz_render, NULL);

  if (ctui_wm_zone_kitty()) {
    ctui_widget_set_gfx_renderer(widget, CTUI_GFX_KITTY,
                                 ctui_wm_viz_gfx_render);
  }

  ctui_wm_after_init(widget, ctui_wm_viz_setup);
  return widget;
}
