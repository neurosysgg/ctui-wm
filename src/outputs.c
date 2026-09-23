/* popen() is POSIX, not C11 -- see ../ctui/src/core/term.c */
#define _POSIX_C_SOURCE 200809L

#include "outputs.h"

#include "ctui.h"
#include "json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *slurp_command(const char *cmd) {
  FILE *p = popen(cmd, "r");
  if (!p) {
    return NULL;
  }
  size_t len = 0, cap = 8192;
  char *buf = malloc(cap);
  size_t n;
  while ((n = fread(buf + len, 1, cap - len - 1, p)) > 0) {
    len += n;
    if (cap - len < 2) {
      cap *= 2;
      buf = realloc(buf, cap);
    }
  }
  buf[len] = '\0';
  if (pclose(p) != 0) {
    free(buf);
    return NULL;
  }
  return buf;
}

int ctui_wm_outputs_query(CTUI_WM_OUTPUT *out, int max) {
  char *text = slurp_command("kscreen-doctor -j 2>/dev/null");
  if (!text) {
    ctui_log(E_ERR, "[CTUI_WM:OUTPUTS] - kscreen-doctor -j failed; set "
                    "\"size\" on each screen in the config instead\n");
    return -1;
  }
  char err[256];
  CTUI_WM_JSON *doc = ctui_wm_json_parse(text, err, sizeof err);
  free(text);
  const CTUI_WM_JSON *outputs = ctui_wm_json_get(doc, "outputs");
  if (!outputs || outputs->type != CTUI_WM_JSON_ARRAY) {
    ctui_logf(E_ERR,
              "[CTUI_WM:OUTPUTS] - unexpected kscreen-doctor output (%s)\n",
              doc ? "no outputs array" : err);
    ctui_wm_json_free(doc);
    return -1;
  }

  int count = 0;
  for (int i = 0; i < outputs->count && count < max; i++) {
    const CTUI_WM_JSON *o = &outputs->items[i];
    if (!ctui_wm_json_bool(ctui_wm_json_get(o, "enabled"), 0)) {
      continue;
    }
    const char *mode_id =
        ctui_wm_json_str(ctui_wm_json_get(o, "currentModeId"), "");
    const CTUI_WM_JSON *modes = ctui_wm_json_get(o, "modes");
    const CTUI_WM_JSON *size = NULL;
    for (int m = 0; modes && m < modes->count; m++) {
      const char *id =
          ctui_wm_json_str(ctui_wm_json_get(&modes->items[m], "id"), "");
      if (strcmp(id, mode_id) == 0) {
        size = ctui_wm_json_get(&modes->items[m], "size");
      }
    }
    if (!size) {
      continue;
    }
    double scale = ctui_wm_json_num(ctui_wm_json_get(o, "scale"), 1.0);
    double w = ctui_wm_json_num(ctui_wm_json_get(size, "width"), 0) / scale;
    double h = ctui_wm_json_num(ctui_wm_json_get(size, "height"), 0) / scale;
    /* kscreen rotation: 1 none, 2 left, 4 inverted, 8 right */
    int rot = (int)ctui_wm_json_num(ctui_wm_json_get(o, "rotation"), 1);
    if (rot == 2 || rot == 8) {
      double t = w;
      w = h;
      h = t;
    }

    CTUI_WM_OUTPUT *dst = &out[count++];
    snprintf(dst->name, sizeof dst->name, "%s",
             ctui_wm_json_str(ctui_wm_json_get(o, "name"), "?"));
    dst->width = (int)lround(w);
    dst->height = (int)lround(h);
    dst->scale = scale > 0 ? scale : 1.0;
    ctui_logf(E_INF, "[CTUI_WM:OUTPUTS] - %s is %dx%d logical @ tick %d\n",
              dst->name, dst->width, dst->height, ctui_tick_advance());
  }
  ctui_wm_json_free(doc);
  return count;
}
