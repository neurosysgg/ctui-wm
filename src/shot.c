/* popen(), setenv() and strdup() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "shot.h"

#include "base/config.h"
#include "base/hub.h"
#include "base/json.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

void ctui_wm_shot_settings(const CTUI_WM_JSON *s, CTUI_WM_SHOT_CFG *out) {
  const char *home = getenv("HOME");
  const char *dir =
      ctui_wm_json_str(ctui_wm_json_get(s, "dir"), "~/Pictures/Screenshots");
  if (dir[0] == '~' && (dir[1] == '/' || !dir[1])) {
    snprintf(out->dir, sizeof out->dir, "%s%s", home ? home : "", dir + 1);
  } else {
    snprintf(out->dir, sizeof out->dir, "%s", dir);
  }
  snprintf(out->name, sizeof out->name, "%s",
           ctui_wm_json_str(ctui_wm_json_get(s, "name"),
                            "Screenshot_%Y-%m-%d_%H-%M-%S.png"));
  out->autosave = ctui_wm_json_bool(ctui_wm_json_get(s, "autosave"), 1);
  snprintf(out->select, sizeof out->select, "%s",
           ctui_wm_json_str(ctui_wm_json_get(s, "select"), "slurp"));
  snprintf(out->capture, sizeof out->capture, "%s",
           ctui_wm_json_str(ctui_wm_json_get(s, "capture"),
                            "grim -g \"$GEOMETRY\" \"$FILE\""));
}

int ctui_wm_shot_geometry(const char *text, int *x, int *y, int *w, int *h) {
  return sscanf(text, " %d,%d %dx%d", x, y, w, h) == 4 && *w > 0 && *h > 0 ? 0
                                                                           : -1;
}

int ctui_wm_shot_locate(const CTUI_WM_OUTPUT *outs, int n, int x, int y, int w,
                        int h, int *lx, int *ly, int *lw, int *lh) {
  for (int i = 0; i < n; i++) {
    const CTUI_WM_OUTPUT *o = &outs[i];
    if (x < o->x || y < o->y || x >= o->x + o->width || y >= o->y + o->height) {
      continue;
    }
    *lx = x - o->x;
    *ly = y - o->y;
    *lw = x + w > o->x + o->width ? o->x + o->width - x : w;
    *lh = y + h > o->y + o->height ? o->y + o->height - y : h;
    return i;
  }
  return -1;
}

void ctui_wm_shot_path(const CTUI_WM_SHOT_CFG *c, time_t when, char *out,
                       size_t cap) {
  char name[256];
  struct tm tm;
  localtime_r(&when, &tm);
  if (!strftime(name, sizeof name, c->name, &tm)) {
    snprintf(name, sizeof name, "Screenshot.png");
  }
  snprintf(out, cap, "%s/%s", c->dir, name);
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

int ctui_wm_shot_capture_main(const CTUI_WM_CONFIG *cfg) {
  CTUI_WM_SHOT_CFG c;
  ctui_wm_shot_settings(cfg->screenshot, &c);
  static const char FAILED[] = "{\"cmd\":\"screenshot\",\"action\":\"failed\"}";

  /* the area: the select program's first line (empty or an error: the
   * user cancelled, as slurp does on Esc) */
  FILE *p = popen(c.select, "r");
  char line[256] = "";
  if (!p || !fgets(line, sizeof line, p)) {
    if (p) {
      pclose(p);
    }
    return tell(FAILED) ? 1 : 0;
  }
  int st = pclose(p);
  int x, y, w, h;
  if (!WIFEXITED(st) || WEXITSTATUS(st) != 0 ||
      ctui_wm_shot_geometry(line, &x, &y, &w, &h) != 0) {
    return tell(FAILED) ? 1 : 0;
  }
  CTUI_WM_OUTPUT outs[16];
  int n = ctui_wm_outputs_query(outs, 16);
  int lx, ly, lw, lh;
  int at = ctui_wm_shot_locate(outs, n, x, y, w, h, &lx, &ly, &lw, &lh);
  if (at < 0) {
    fprintf(stderr, "ctui-wm: %d,%d is on no output\n", x, y);
    tell(FAILED);
    return 1;
  }

  /* the area as cropped to that output: the popup covers one output */
  /* captured under a name of its own, then renamed over the one tmp
   * file: two captures in flight (run by hand; the supervisor has one at
   * a time) can't write into or remove each other's file */
  char geometry[96], file[4200], part[4300];
  snprintf(geometry, sizeof geometry, "%d,%d %dx%d", x, y, lw, lh);
  ctui_wm_shot_tmp(file, sizeof file);
  /* ".png" kept last, for capture commands going by the extension */
  snprintf(part, sizeof part, "%s/shot.%d.png", ctui_wm_runtime_dir(),
           (int)getpid());
  remove(part);
  setenv("GEOMETRY", geometry, 1);
  setenv("FILE", part, 1);
  st = system(c.capture);
  FILE *f = fopen(part, "rb");
  if (!WIFEXITED(st) || WEXITSTATUS(st) != 0 || !f || rename(part, file) != 0) {
    if (f) {
      fclose(f);
    }
    remove(part);
    fprintf(stderr, "ctui-wm: the capture failed (%s)\n", c.capture);
    tell(FAILED);
    return 1;
  }
  fclose(f);
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"cmd\":\"screenshot\",\"action\":\"captured\","
                         "\"file\":");
  ctui_wm_json_quote(&b, file);
  ctui_wm_buf_add(&b, ",\"output\":", 10);
  ctui_wm_json_quote(&b, outs[at].name);
  ctui_wm_buf_printf(&b, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", lx, ly, lw,
                     lh);
  int rc = tell(b.s);
  free(b.s);
  return rc;
}
