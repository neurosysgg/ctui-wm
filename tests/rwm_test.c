/* The river window manager's pieces that need no compositor
 * (plugins/river/rules.c): key specs, actions, the "wm" config over the
 * default keys, where windows go (a "windows" zone, the free area, the
 * output), centering and float sizes; plus the config's side ("windows"
 * zones, the "river" backend, "wm"). The Wayland side (rwm.c) runs against
 * a real river nested in a headless sway (see PLAN.md). */
/* mkdtemp() is POSIX, not C11 */
#define _GNU_SOURCE

#include "config.h"
#include "rules.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

static char g_dir[] = "/tmp/ctui-wm-rwm-XXXXXX";

static CTUI_WM_CONFIG *load(const char *json, char *err, size_t cap) {
  char path[128];
  snprintf(path, sizeof path, "%s/config.json", g_dir);
  FILE *f = fopen(path, "w");
  fputs(json, f);
  fclose(f);
  return ctui_wm_config_load(path, err, cap);
}

static const CTUI_WM_RWM_KEY *find_key(const CTUI_WM_RWM_RULES *r,
                                       uint32_t mods, uint32_t sym) {
  for (int i = 0; i < r->key_count; i++) {
    if (r->keys[i].mods == mods && r->keys[i].keysym == sym &&
        !r->keys[i].tap) {
      return &r->keys[i];
    }
  }
  return NULL;
}

static void test_keys(void) {
  CTUI_WM_RWM_KEY k;
  CTUI_TEST_ASSERT(ctui_wm_rwm_key_parse("super+shift+q", &k) == 0 &&
                       k.mods == (CTUI_WM_RWM_SUPER | CTUI_WM_RWM_SHIFT) &&
                       k.keysym == XKB_KEY_q && !k.tap,
                   "super+shift+q: two modifiers and q");
  CTUI_TEST_ASSERT(ctui_wm_rwm_key_parse("Ctrl+Alt+Return", &k) == 0 &&
                       k.mods == (CTUI_WM_RWM_CTRL | CTUI_WM_RWM_ALT) &&
                       k.keysym == XKB_KEY_Return,
                   "modifier names in any case, xkb key names");
  CTUI_TEST_ASSERT(ctui_wm_rwm_key_parse("super+return", &k) == 0 &&
                       k.keysym == XKB_KEY_Return,
                   "key names in any case too");
  CTUI_TEST_ASSERT(ctui_wm_rwm_key_parse("super+a", &k) == 0 &&
                       k.keysym == XKB_KEY_a,
                   "a letter stays lowercase (the keysym the key gives)");
  CTUI_TEST_ASSERT(ctui_wm_rwm_key_parse("super", &k) == 0 && k.tap &&
                       k.keysym == XKB_KEY_Super_L && k.mods == 0,
                   "super alone is a tap of Super_L");
  CTUI_TEST_ASSERT(ctui_wm_rwm_key_parse("XF86AudioRaiseVolume", &k) == 0 &&
                       k.mods == 0 && k.keysym == XKB_KEY_XF86AudioRaiseVolume,
                   "a media key without modifiers");
  CTUI_TEST_ASSERT(ctui_wm_rwm_key_parse("super+plus", &k) == 0 &&
                       k.keysym == XKB_KEY_plus,
                   "plus by its name");
  CTUI_TEST_ASSERT(ctui_wm_rwm_key_parse("hyper+q", &k) != 0,
                   "an unknown modifier is refused");
  CTUI_TEST_ASSERT(ctui_wm_rwm_key_parse("super+nosuchkey", &k) != 0 &&
                       ctui_wm_rwm_key_parse("super+", &k) != 0 &&
                       ctui_wm_rwm_key_parse("", &k) != 0,
                   "no key, or an unknown one, is refused");
}

static void test_actions(void) {
  CTUI_WM_RWM_KEY k = {0};
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("spawn kitty -1", &k) == 0 &&
                       k.action == CTUI_WM_RWM_SPAWN &&
                       strcmp(k.arg, "kitty -1") == 0,
                   "spawn keeps the whole command line");
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("zone main", &k) == 0 &&
                       k.action == CTUI_WM_RWM_ZONE &&
                       strcmp(k.arg, "main") == 0,
                   "zone takes a name");
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("close", &k) == 0 &&
                       k.action == CTUI_WM_RWM_CLOSE && !k.arg,
                   "close takes nothing");
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("spawn", &k) != 0 &&
                       ctui_wm_rwm_action_parse("close now", &k) != 0 &&
                       ctui_wm_rwm_action_parse("teleport", &k) != 0,
                   "a missing or extra argument, or an unknown action, is "
                   "refused");
}

static void test_rules(void) {
  char err[512];
  CTUI_WM_RWM_RULES r;
  CTUI_TEST_ASSERT(ctui_wm_rwm_rules_load(NULL, &r, err, sizeof err) == 0 &&
                       r.border == 2 && r.padding == 0 && r.key_count > 10,
                   "no config: the defaults (%d keys)", r.key_count);
  const CTUI_WM_RWM_KEY *k = find_key(&r, CTUI_WM_RWM_SUPER, XKB_KEY_v);
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_CLIPBOARD,
                   "super+v is the clipboard by default");
  int taps = 0;
  for (int i = 0; i < r.key_count; i++) {
    taps += r.keys[i].tap && r.keys[i].action == CTUI_WM_RWM_LAUNCHER;
  }
  CTUI_TEST_ASSERT(taps == 1, "and a Super tap the launcher");
  k = find_key(&r, CTUI_WM_RWM_SUPER | CTUI_WM_RWM_SHIFT, XKB_KEY_l);
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_LAYOUT,
                   "super+shift+l the layout editor");
  ctui_wm_rwm_rules_free(&r);

  CTUI_WM_CONFIG *cfg = load(
      "{\"screens\": {}, \"wm\": {\"border\": 3, \"padding\": 8,"
      " \"active\": \"#ff0000\", \"keys\": {\"super+v\": \"\","
      " \"super+t\": \"spawn foot\", \"super+q\": \"minimize\"}}}",
      err, sizeof err);
  CTUI_TEST_ASSERT(cfg && ctui_wm_rwm_rules_load(cfg, &r, err, sizeof err) == 0,
                   "a \"wm\" object loads: %s", cfg ? "" : err);
  CTUI_TEST_ASSERT(r.border == 3 && r.padding == 8 && r.active[0] == 0xff &&
                       r.active[1] == 0 && r.active[3] == 0xff,
                   "its border, padding and color");
  CTUI_TEST_ASSERT(!find_key(&r, CTUI_WM_RWM_SUPER, XKB_KEY_v),
                   "\"\" unbinds a default key");
  k = find_key(&r, CTUI_WM_RWM_SUPER, XKB_KEY_t);
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_SPAWN &&
                       strcmp(k->arg, "foot") == 0,
                   "a new key is added");
  k = find_key(&r, CTUI_WM_RWM_SUPER, XKB_KEY_q);
  int q = 0;
  for (int i = 0; i < r.key_count; i++) {
    q += r.keys[i].mods == CTUI_WM_RWM_SUPER && r.keys[i].keysym == XKB_KEY_q;
  }
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_MINIMIZE && q == 1,
                   "a default key is rebound, not bound twice");
  ctui_wm_rwm_rules_free(&r);
  ctui_wm_config_free(cfg);

  const char *bad[] = {
      "{\"screens\": {}, \"wm\": {\"keys\": {\"super+zz\": \"close\"}}}",
      "{\"screens\": {}, \"wm\": {\"keys\": {\"super+t\": \"fly\"}}}",
      "{\"screens\": {}, \"wm\": {\"keys\": {\"super+t\": 3}}}",
      "{\"screens\": {}, \"wm\": {\"active\": \"red\"}}",
      "{\"screens\": {}, \"wm\": {\"border\": -1}}",
  };
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    cfg = load(bad[i], err, sizeof err);
    int rc = cfg ? ctui_wm_rwm_rules_load(cfg, &r, err, sizeof err) : 0;
    CTUI_TEST_ASSERT(cfg && rc != 0 && strstr(err, "\"wm\""),
                     "refused with the reason: %s", err);
    ctui_wm_rwm_rules_free(&r);
    ctui_wm_config_free(cfg);
  }
}

static void test_area(void) {
  char err[512];
  CTUI_WM_CONFIG *cfg = load(
      "{\"screens\": {"
      " \"DP-1\": {\"zones\": {"
      "  \"side\": {\"rect\": {\"x\": \"0\", \"y\": \"0\", \"w\": \"400px\","
      "   \"h\": \"100%\"}, \"content\": {\"widget\": \"clock\"}},"
      "  \"main\": {\"rect\": {\"x\": \"400px\", \"y\": \"40px\","
      "   \"w\": \"50%\", \"h\": \"1000px\"}, \"windows\": true,"
      "   \"content\": {\"widget\": \"clock\"}}}},"
      " \"HDMI-A-1\": {\"zones\": {"
      "  \"bar\": {\"rect\": {\"edge\": \"top\", \"height\": \"28px\"},"
      "   \"reserve\": true, \"content\": {\"widget\": \"clock\"}}}}},"
      " \"windows\": {\"backend\": \"river\"}}",
      err, sizeof err);
  CTUI_TEST_ASSERT(cfg && strcmp(cfg->windows_backend, "river") == 0,
                   "\"river\" is a window list backend: %s", cfg ? "" : err);
  if (!cfg) {
    return;
  }
  CTUI_TEST_ASSERT(cfg->screens[0].zones[1].windows &&
                       !cfg->screens[0].zones[0].windows,
                   "\"windows\": true marks a zone");
  CTUI_WM_RWM_BOX dp = {2560, 0, 2560, 1440}, none = {0};
  CTUI_WM_RWM_BOX a = ctui_wm_rwm_area(cfg, "DP-1", dp, none, 0);
  CTUI_TEST_ASSERT(a.x == 2560 + 400 && a.y == 40 && a.w == 1280 &&
                       a.h == 1000,
                   "a screen's windows fill its \"windows\" zone, in layout "
                   "coordinates (%d,%d %dx%d)", a.x, a.y, a.w, a.h);
  CTUI_WM_RWM_BOX hdmi = {0, 0, 2560, 1440}, free = {0, 28, 2560, 1412};
  a = ctui_wm_rwm_area(cfg, "HDMI-A-1", hdmi, free, 1);
  CTUI_TEST_ASSERT(a.y == 28 && a.h == 1412,
                   "without one, what the layer surfaces leave free");
  a = ctui_wm_rwm_area(cfg, "HDMI-A-1", hdmi, free, 0);
  CTUI_TEST_ASSERT(a.y == 0 && a.h == 1440, "before river says: the output");
  a = ctui_wm_rwm_area(cfg, "WL-1", hdmi, free, 1);
  CTUI_TEST_ASSERT(a.y == 28, "an unconfigured screen: the free area");
  CTUI_WM_RWM_BOX z;
  CTUI_TEST_ASSERT(ctui_wm_rwm_zone_box(cfg, "DP-1", "side", dp, &z) == 0 &&
                       z.x == 2560 && z.w == 400 && z.h == 1440 &&
                       ctui_wm_rwm_zone_box(cfg, "DP-1", "nope", dp, &z) != 0,
                   "any zone by name (\"zone NAME\")");
  ctui_wm_config_free(cfg);

  cfg = load("{\"screens\": {}, \"wm\": []}", err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "\"wm\" must be an object"),
                   "\"wm\" must be an object: %s", err);
  ctui_wm_config_free(cfg);
}

static void test_geometry(void) {
  CTUI_WM_RWM_BOX area = {100, 50, 1000, 800};
  CTUI_WM_RWM_BOX c = ctui_wm_rwm_center(area, 400, 200);
  CTUI_TEST_ASSERT(c.x == 400 && c.y == 350 && c.w == 400,
                   "centered in the area");
  c = ctui_wm_rwm_center(area, 1200, 900);
  CTUI_TEST_ASSERT(c.x == 100 && c.y == 50,
                   "too big: its top-left corner on screen");
  c = ctui_wm_rwm_inset(area, 8);
  CTUI_TEST_ASSERT(c.x == 108 && c.y == 58 && c.w == 984 && c.h == 784,
                   "padding on every side");
  c = ctui_wm_rwm_inset((CTUI_WM_RWM_BOX){0, 0, 10, 10}, 8);
  CTUI_TEST_ASSERT(c.w == 1 && c.h == 1, "never below 1x1");
  int w, h;
  ctui_wm_rwm_float_size(area, 0, 0, 0, 0, &w, &h);
  CTUI_TEST_ASSERT(w == 666 && h == 533, "floating: two thirds of the area");
  ctui_wm_rwm_float_size(area, 700, 0, 0, 300, &w, &h);
  CTUI_TEST_ASSERT(w == 700 && h == 300, "within the window's min/max");
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }
  test_keys();
  test_actions();
  test_rules();
  test_area();
  test_geometry();
  char cmd[160];
  snprintf(cmd, sizeof cmd, "rm -rf %s", g_dir);
  if (system(cmd) != 0) {
    printf("couldn't clean up %s\n", g_dir);
  }
  return ctui_test_summary();
}
