/* popen(), setenv() and strdup() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "shot.h"

#include "base/config.h"
#include "base/hub.h"
#include "json/json.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

void ctui_wm_shot_settings(const CTUI_JSON *section, CTUI_WM_SHOT_CFG *out) {
  const char *home = getenv("HOME");
  const char *dir =
      ctui_json_str(ctui_json_get(section, "dir"), "~/Pictures/Screenshots");

  if (dir[0] == '~' && (dir[1] == '/' || !dir[1])) {
    snprintf(out->dir, sizeof out->dir, "%s%s", home ? home : "", dir + 1);
  }

  else {
    snprintf(out->dir, sizeof out->dir, "%s", dir);
  }

  snprintf(out->name, sizeof out->name, "%s",
           ctui_json_str(ctui_json_get(section, "name"),
                         "Screenshot_%Y-%m-%d_%H-%M-%S.png"));
  out->autosave = ctui_json_bool(ctui_json_get(section, "autosave"), 1);
  snprintf(out->select, sizeof out->select, "%s",
           ctui_json_str(ctui_json_get(section, "select"), "slurp"));
  snprintf(out->capture, sizeof out->capture, "%s",
           ctui_json_str(ctui_json_get(section, "capture"),
                         "grim -g \"$GEOMETRY\" \"$FILE\""));
}

int ctui_wm_shot_geometry(const char *text, int *x, int *y, int *w, int *h) {
  return sscanf(text, " %d,%d %dx%d", x, y, w, h) == 4 && *w > 0 && *h > 0 ? 0
                                                                           : -1;
}

int ctui_wm_shot_locate(const CTUI_WM_OUTPUT *outs, int count, int x, int y,
                        int w, int h, int *local_x, int *local_y, int *local_w,
                        int *line_h) {
  for (int i = 0; i < count; i++) {
    const CTUI_WM_OUTPUT *out = &outs[i];
    if (x < out->x || y < out->y || x >= out->x + out->width ||
        y >= out->y + out->height) {
      continue;
    }

    *local_x = x - out->x;
    *local_y = y - out->y;
    *local_w = x + w > out->x + out->width ? out->x + out->width - x : w;
    *line_h = y + h > out->y + out->height ? out->y + out->height - y : h;

    return i;
  }

  return -1;
}

void ctui_wm_shot_path(const CTUI_WM_SHOT_CFG *config, time_t when, char *out,
                       size_t cap) {
  char name[256];
  struct tm tm;
  localtime_r(&when, &tm);

  if (!strftime(name, sizeof name, config->name, &tm)) {
    snprintf(name, sizeof name, "Screenshot.png");
  }

  snprintf(out, cap, "%s/%s", config->dir, name);
}

void ctui_wm_shot_tmp(char *out, size_t cap) {
  snprintf(out, cap, "%s/shot.png", ctui_wm_runtime_dir());
}

static int tell(const char *json) {
  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), json) != 0) {
    fprintf(stderr, "ctui-wm: no supervisor running (%s)\n",
            ctui_wm_hub_socket());
    return 1;
  }

  return 0;
}

int ctui_wm_shot_capture_main(const CTUI_WM_CONFIG *config) {
  CTUI_WM_SHOT_CFG shot_cfg;
  ctui_wm_shot_settings(config->screenshot, &shot_cfg);

  static const char FAILED[] = "{\"cmd\":\"screenshot\",\"action\":\"failed\"}";

  /* the area: the select program's first line (empty or an error: the
   * user cancelled, as slurp does on Esc) */
  FILE *picker = popen(shot_cfg.select, "r");
  char line[256] = "";

  if (!picker || !fgets(line, sizeof line, picker)) {
    if (picker) {
      pclose(picker);
    }

    return tell(FAILED) ? 1 : 0;
  }

  int st = pclose(picker);
  int x;
  int y;
  int w;
  int h;

  if (!WIFEXITED(st) || WEXITSTATUS(st) != 0 ||
      ctui_wm_shot_geometry(line, &x, &y, &w, &h) != 0) {
    return tell(FAILED) ? 1 : 0;
  }

  CTUI_WM_OUTPUT outs[16];
  int count = ctui_wm_outputs_query(outs, 16);
  int left_x;
  int local_y;
  int line_w;
  int line_h;
  int at = ctui_wm_shot_locate(outs, count, x, y, w, h, &left_x, &local_y,
                               &line_w, &line_h);

  if (at < 0) {
    fprintf(stderr, "ctui-wm: %d,%d is on no output\n", x, y);
    tell(FAILED);
    return 1;
  }

  /* the area as cropped to that output: the popup covers one output */
  /* captured under a name of its own, then renamed over the one tmp
   * file: two captures in flight (run by hand; the supervisor has one at
   * a time) can't write into or remove each other's file */
  char geometry[96];
  char file[4200];
  char part[4300];

  snprintf(geometry, sizeof geometry, "%d,%d %dx%d", x, y, line_w, line_h);
  ctui_wm_shot_tmp(file, sizeof file);
  /* ".png" kept last, for capture commands going by the extension */
  snprintf(part, sizeof part, "%s/shot.%d.png", ctui_wm_runtime_dir(),
           (int)getpid());
  remove(part);
  setenv("GEOMETRY", geometry, 1);
  setenv("FILE", part, 1);
  st = system(shot_cfg.capture);
  FILE *stream = fopen(part, "rb");

  if (!WIFEXITED(st) || WEXITSTATUS(st) != 0 || !stream ||
      rename(part, file) != 0) {
    if (stream) {
      fclose(stream);
    }

    remove(part);
    fprintf(stderr, "ctui-wm: the capture failed (%s)\n", shot_cfg.capture);
    tell(FAILED);

    return 1;
  }

  fclose(stream);
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"cmd\":\"screenshot\",\"action\":\"captured\","
                        "\"file\":");
  ctui_json_quote(&buf, file);
  ctui_buf_add(&buf, ",\"output\":", 10);
  ctui_json_quote(&buf, outs[at].name);
  ctui_buf_printf(&buf, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", left_x,
                  local_y, line_w, line_h);
  int rc = tell(buf.s);

  free(buf.s);
  return rc;
}
