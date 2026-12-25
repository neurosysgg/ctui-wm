/* super_reload.c: what lets a reload (or re-exec) move a zone in place
 * instead of restarting it -- its signature without the geometry. */
#define _DEFAULT_SOURCE
#include "super/super_internal.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

/* a signature as child_sig() writes it: screen/zone, argv, content */
static char *sig(const char *argv, const char *content) {
  static char buf[1024];
  snprintf(buf, sizeof buf, "DP-1/main\x1e%s\x1e%s", argv, content);
  return buf;
}

/* the window kitty makes for an overlay's panel settings (super_overlay.c),
 * as the popup is told it */
static void test_overlay_window(void) {
  CHILD host = {.out_w = 2560, .out_h = 1440, .out_scale = 1.5};
  char out[64];
  const char *centred[] = {"edge=none", "margin-left=980", "columns=600px",
                           "lines=12", NULL};

  ctui_wm_super_overlay_window(&host, centred, out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(out, "--window=601x0@1.5") == 0,
                   "px: a px more (kitty's), cells: 0 (%s)", out);
  const char *osd[] = {"edge=bottom", "margin-left=400", "margin-right=400",
                       "lines=3", NULL};

  ctui_wm_super_overlay_window(&host, osd, out, sizeof out);
  CTUI_TEST_ASSERT(strcmp(out, "--window=1760x0@1.5") == 0,
                   "an edge panel spans its edge less its margins (%s)", out);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_overlay_window();
  char *a = ctui_wm_super_geo_free(
      sig("kitten\x1fpanel\x1f--edge=none\x1f--margin-left=435\x1f"
          "--margin-top=23\x1f--columns=2112px\x1f--lines=1310px\x1f-o\x1f"
          "map=ctrl+shift+t launch\x1f",
          "{\"widget\":\"terminal\",\"lines\":3}"));
  char *b = ctui_wm_super_geo_free(
      sig("kitten\x1fpanel\x1f--edge=none\x1f--margin-left=10\x1f"
          "--margin-top=40\x1f--columns=2115px\x1f--lines=1360px\x1f-o\x1f"
          "map=ctrl+shift+t launch\x1f",
          "{\"widget\":\"terminal\",\"lines\":3}"));

  CTUI_TEST_ASSERT(strcmp(a, b) == 0, "a panel moved and resized: equal");
  CTUI_TEST_ASSERT(strstr(a, "--margin-left=\x1f") && strstr(a, "\"lines\":3"),
                   "only the argv's geometry values go, not the content's");
  free(b);

  b = ctui_wm_super_geo_free(
      sig("kitten\x1fpanel\x1f--edge=bottom\x1f--margin-left=435\x1f"
          "--margin-top=23\x1f--columns=2112px\x1f--lines=1310px\x1f-o\x1f"
          "map=ctrl+shift+t launch\x1f",
          "{\"widget\":\"terminal\",\"lines\":3}"));
  CTUI_TEST_ASSERT(strcmp(a, b) != 0, "another edge: not equal");
  free(b);

  b = ctui_wm_super_geo_free(
      sig("kitten\x1fpanel\x1f--edge=none\x1f--margin-left=435\x1f"
          "--margin-top=23\x1f--columns=2112px\x1f--lines=1310px\x1f-o\x1f"
          "map=ctrl+shift+t launch\x1f",
          "{\"widget\":\"terminal\",\"lines\":4}"));
  CTUI_TEST_ASSERT(strcmp(a, b) != 0, "other content: not equal");
  free(b);
  free(a);

  a = ctui_wm_super_geo_free(sig("launch\x1f--type=os-panel\x1f--os-panel\x1f"
                                 "edge=bottom\x1f"
                                 "--os-panel\x1flines=56px\x1f",
                                 "{}"));
  b = ctui_wm_super_geo_free(sig("launch\x1f--type=os-panel\x1f--os-panel\x1f"
                                 "edge=bottom\x1f"
                                 "--os-panel\x1flines=28px\x1f",
                                 "{}"));
  CTUI_TEST_ASSERT(strcmp(a, b) == 0,
                   "an os-panel's settings (no dashes) count too");
  free(a);
  free(b);

  /* the zone command's box: a resize is a move too (the zone hears of its
   * new box from ctui_wm_super_box_write()) */
  a = ctui_wm_super_geo_free(sig("kitten\x1fpanel\x1f--lines=30px\x1f/bin/"
                                 "ctui-wm\x1fzone\x1f--box=1920x30@1\x1f",
                                 "{}"));
  b = ctui_wm_super_geo_free(sig("kitten\x1fpanel\x1f--lines=36px\x1f/bin/"
                                 "ctui-wm\x1fzone\x1f--box=1920x36@1\x1f",
                                 "{}"));
  CTUI_TEST_ASSERT(strcmp(a, b) == 0, "a resized bar: equal, --box too");
  free(b);
  b = ctui_wm_super_geo_free(sig("kitten\x1fpanel\x1f--lines=30px\x1f/bin/"
                                 "ctui-wm\x1fzone\x1f--boxes=2\x1f",
                                 "{}"));
  CTUI_TEST_ASSERT(strcmp(a, b) != 0, "only box= itself");
  free(a);
  free(b);

  a = ctui_wm_super_geo_free("no separators");
  CTUI_TEST_ASSERT(strcmp(a, "no separators") == 0, "garbage comes back as is");
  free(a);

  /* an older binary handed over signatures with the key maps in: a new
   * default key must not look like a changed zone (it would end every
   * shell in it) */
  a = ctui_wm_super_sig_without_maps(
      sig("kitten\x1fpanel\x1f-o\x1fmap=ctrl+shift+t launch\x1f-o\x1f"
          "watcher=/w.py\x1f-o\x1fmap=super+g launch\x1f",
          "{\"widget\":\"terminal\"}"));
  CTUI_TEST_ASSERT(strcmp(a, sig("kitten\x1fpanel\x1f-o\x1fwatcher=/w.py\x1f",
                                 "{\"widget\":\"terminal\"}")) == 0,
                   "key maps come out, other -o options stay");
  free(a);
  setenv("XDG_RUNTIME_DIR", "/run/t", 1);
  CTUI_TEST_ASSERT(ctui_wm_super_sig_skips("map=super+g launch"),
                   "key maps stay out of the signature");
  CTUI_TEST_ASSERT(ctui_wm_super_sig_skips("watcher=/run/t/ctui-wm/atexit.py"),
                   "so does the __atexit__ watcher");
  CTUI_TEST_ASSERT(
      !ctui_wm_super_sig_skips("watcher=/run/t/ctui-wm/watcher.py"),
      "the tab strip watcher stays in");
  CTUI_TEST_ASSERT(!ctui_wm_super_sig_skips("watcher=/elsewhere/atexit.py"),
                   "someone's own watcher stays in");
  CTUI_TEST_ASSERT(!ctui_wm_super_sig_skips("font_size=11"),
                   "other options stay in");
  a = ctui_wm_super_sig_without_maps("no separators");
  CTUI_TEST_ASSERT(strcmp(a, "no separators") == 0,
                   "no maps: comes back as is");
  free(a);

  return ctui_test_summary();
}
