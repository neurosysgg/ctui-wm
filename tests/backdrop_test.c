/* widgets/backdrop.c: the border lines between zones (the geometry; the
 * images are checked live -- see HISTORY.md), and the config's backdrop
 * zone. */
#define _POSIX_C_SOURCE 200809L

#include "base/config.h"
#include "widgets/backdrop.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const CTUI_WM_BD_LINE *find(const CTUI_WM_BD_LINE *l, int n, int vert,
                                   double at) {
  for (int i = 0; i < n; i++) {
    int v = l[i].x0 == l[i].x1;
    if (v == vert && (v ? l[i].x0 : l[i].y0) == at) {
      return &l[i];
    }
  }
  return NULL;
}

int main(void) {
  ctui_log_init(E_ALL);
  CTUI_WM_BD_LINE l[CTUI_WM_BD_MAX_LINES];

  /* the DP-1 layout: widget column, main zone, dock under both */
  CTUI_WM_RECT dp1[] = {
      {10, 23, 415, 1310}, {435, 23, 2112, 1310}, {0, 1384, 2560, 56}};
  int n = ctui_wm_backdrop_lines(dp1, 3, 64, l, CTUI_WM_BD_MAX_LINES);
  CTUI_TEST_ASSERT(n == 2,
                   "two lines: between the columns, above the dock "
                   "(%d)",
                   n);
  const CTUI_WM_BD_LINE *v = find(l, n, 1, 430);
  CTUI_TEST_ASSERT(v && v->y0 == 23,
                   "the vertical one runs down the middle of the 10px gap, "
                   "from the zones' top");
  CTUI_TEST_ASSERT(v && v->y1 == 1358.5, "and on to meet the dock's line (%g)",
                   v ? v->y1 : -1);
  const CTUI_WM_BD_LINE *h = find(l, n, 0, 1358.5);
  CTUI_TEST_ASSERT(h && h->x0 == 10 && h->x1 == 2547,
                   "the dock's line is one, across both zones' gap (%g..%g)",
                   h ? h->x0 : -1, h ? h->x1 : -1);

  /* no outer borders, nothing across a wide gap, nothing for overlap */
  CTUI_WM_RECT far[] = {
      {0, 0, 100, 100}, {300, 0, 100, 100}, {50, 50, 100, 100}};
  n = ctui_wm_backdrop_lines(far, 3, 64, l, CTUI_WM_BD_MAX_LINES);
  CTUI_TEST_ASSERT(n == 0, "a 200px gap or overlapping zones: no line (%d)", n);
  CTUI_WM_RECT one[] = {{0, 0, 2648, 28}};
  CTUI_TEST_ASSERT(
      ctui_wm_backdrop_lines(one, 1, 64, l, CTUI_WM_BD_MAX_LINES) == 0,
      "one zone alone: no line");
  CTUI_WM_RECT touching[] = {{0, 0, 100, 100}, {100, 20, 100, 50}};
  n = ctui_wm_backdrop_lines(touching, 2, 64, l, CTUI_WM_BD_MAX_LINES);
  CTUI_TEST_ASSERT(n == 1 && l[0].x0 == 100 && l[0].y0 == 20 && l[0].y1 == 70,
                   "zones that touch: a line on the seam, along the overlap");

  unsigned char rgb[3];
  CTUI_TEST_ASSERT(ctui_wm_parse_rgb("#5e5c60", rgb) == 0 && rgb[0] == 0x5e &&
                       rgb[1] == 0x5c && rgb[2] == 0x60,
                   "#rrggbb parses");
  CTUI_TEST_ASSERT(ctui_wm_parse_rgb("5e5c60", rgb) == -1 &&
                       ctui_wm_parse_rgb("#5e5c6", rgb) == -1 &&
                       ctui_wm_parse_rgb("#5e5c600", rgb) == -1,
                   "anything else doesn't");

  /* the config side: "backdrop" adds a zone covering the screen */
  char path[] = "/tmp/ctui-wm-backdrop-test-XXXXXX";
  int fd = mkstemp(path);
  FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
  if (f) {
    fputs("{\"screens\": {\"DP-1\": {\"backdrop\": {\"color\": \"#112233\"},"
          " \"zones\": {\"a\": {\"rect\": {\"x\": 0, \"y\": 0, \"w\": \"50%\","
          " \"h\": \"100%\"}, \"content\": {\"widget\": \"clock\"}}}}}}",
          f);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
  char err[512] = "";
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(path, err, sizeof err);
  const CTUI_WM_ZONE *bz =
      cfg ? ctui_wm_config_find(cfg, "DP-1", "backdrop") : NULL;
  CTUI_TEST_ASSERT(bz && bz->backdrop && strcmp(bz->layer, "background") == 0 &&
                       strcmp(bz->type, "desktop") == 0 && bz->shared,
                   "a backdrop zone: background layer, desktop, shared (%s)",
                   err);
  CTUI_WM_RECT r = bz ? ctui_wm_zone_rect(bz, 2560, 1440) : (CTUI_WM_RECT){0};
  CTUI_TEST_ASSERT(r.x == 0 && r.y == 0 && r.w == 2560 && r.h == 1440,
                   "covering the whole output");
  ctui_wm_config_free(cfg);

  /* its renderer: ctui-host's unless it says kitty or isn't shared */
  static const struct {
    const char *backdrop;
    int ok, ctui;
    const char *why;
  } renderers[] = {
      {"{}", 1, 1, "a shared backdrop is ctui-host's by default"},
      {"{\"renderer\": \"kitty\"}", 1, 0, "\"kitty\" keeps it in a kitty"},
      {"{\"shared\": false}", 1, 0, "one of its own is kitty's"},
      {"{\"shared\": false, \"renderer\": \"ctui\"}", 0, 0,
       "\"ctui\" on one of its own is refused"},
      {"{\"renderer\": \"gl\"}", 0, 0, "an unknown renderer is refused"},
  };
  for (size_t i = 0; i < sizeof renderers / sizeof renderers[0]; i++) {
    f = fopen(path, "w");
    if (f) {
      fprintf(f, "{\"screens\": {\"DP-1\": {\"backdrop\": %s, \"zones\": {}}}}",
              renderers[i].backdrop);
      fclose(f);
    }
    err[0] = '\0';
    cfg = ctui_wm_config_load(path, err, sizeof err);
    bz = cfg ? ctui_wm_config_find(cfg, "DP-1", "backdrop") : NULL;
    CTUI_TEST_ASSERT(renderers[i].ok ? bz && bz->ctui == renderers[i].ctui
                                     : !cfg && strstr(err, "renderer"),
                     "%s (%s)", renderers[i].why, err);
    ctui_wm_config_free(cfg);
  }

  f = fopen(path, "w");
  if (f) {
    fputs(
        "{\"screens\": {\"DP-1\": {\"backdrop\": {}, \"zones\": {\"backdrop\":"
        " {\"rect\": {\"x\": 0, \"y\": 0, \"w\": 1, \"h\": 1}, \"content\":"
        " {\"widget\": \"clock\"}}}}}}",
        f);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
  cfg = ctui_wm_config_load(path, err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "taken"),
                   "a zone of its own called \"backdrop\" clashes (%s)", err);
  ctui_wm_config_free(cfg);
  remove(path);

  ctui_log_shutdown();
  return ctui_test_summary();
}
