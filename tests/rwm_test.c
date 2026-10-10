/* The river window manager's pieces that need no compositor
 * (plugins/river/rules.c): key specs, actions, the "wm" config over the
 * default keys, where windows go (a "windows" zone, the free area, the
 * output), centering and float sizes; plus the config's side ("windows"
 * zones, the "river" backend, "wm"); and the window memory a restarted WM
 * reads (plugins/river/memory.c); the frames' title bar (titlebar.c) and
 * the look's caption (caption.c). The
 * Wayland side (rwm*.c) runs against
 * a real river nested in a headless sway (see HISTORY.md). */
/* mkdtemp() is POSIX, not C11 */
#define _GNU_SOURCE

#include "base/config.h"
#include "caption.h"
#include "memory.h"
#include "rules.h"
#include "titlebar.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

static char g_dir[] = "/tmp/ctui-wm-rwm-XXXXXX";

static CTUI_WM_CONFIG *load(const char *json, char *err, size_t cap) {
  char path[128];
  snprintf(path, sizeof path, "%s/config.json", g_dir);
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(json, f);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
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
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("switch", &k) == 0 &&
                       k.action == CTUI_WM_RWM_SWITCH &&
                       ctui_wm_rwm_action_parse("switch-prev", &k) == 0 &&
                       k.action == CTUI_WM_RWM_SWITCH_PREV &&
                       ctui_wm_rwm_action_parse("focus-next", &k) == 0 &&
                       k.action == CTUI_WM_RWM_FOCUS_NEXT,
                   "switch/switch-prev, and focus-next still there");
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("move left", &k) == 0 &&
                       k.action == CTUI_WM_RWM_MOVE &&
                       strcmp(k.arg, "left") == 0 &&
                       ctui_wm_rwm_action_parse("move sideways", &k) != 0 &&
                       ctui_wm_rwm_action_parse("move", &k) != 0,
                   "move takes left, right, up or down");

  /* A | B side by side (B taller), C under A */
  CTUI_WM_RWM_BOX outs[] = {
      {0, 0, 2560, 1440}, {2560, 0, 3840, 2160}, {0, 1440, 2560, 1440}};
  CTUI_TEST_ASSERT(ctui_wm_rwm_box_toward(outs, 3, 0, 1, 0) == 1 &&
                       ctui_wm_rwm_box_toward(outs, 3, 0, 0, 1) == 2 &&
                       ctui_wm_rwm_box_toward(outs, 3, 0, -1, 0) == -1 &&
                       ctui_wm_rwm_box_toward(outs, 3, 0, 0, -1) == -1,
                   "from A: B right, C down, nothing left or up");
  CTUI_TEST_ASSERT(ctui_wm_rwm_box_toward(outs, 3, 1, -1, 0) == 0 &&
                       ctui_wm_rwm_box_toward(outs, 3, 2, 1, 0) == 1 &&
                       ctui_wm_rwm_box_toward(outs, 3, 2, 0, -1) == 0,
                   "from B left: A (C shares less and is farther); from C: "
                   "B right, A up");
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("media play-pause", &k) == 0 &&
                       k.action == CTUI_WM_RWM_MEDIA &&
                       strcmp(k.arg, "play-pause") == 0 &&
                       ctui_wm_rwm_action_parse("media previous", &k) == 0,
                   "media takes an MPRIS action");
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("window-menu", &k) == 0 &&
                       k.action == CTUI_WM_RWM_WINDOW_MENU && !k.arg,
                   "window-menu takes nothing");
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("media", &k) != 0 &&
                       ctui_wm_rwm_action_parse("media skip", &k) != 0,
                   "but only one the hub's media command knows");
  CTUI_TEST_ASSERT(ctui_wm_rwm_action_parse("spawn", &k) != 0 &&
                       ctui_wm_rwm_action_parse("close now", &k) != 0 &&
                       ctui_wm_rwm_action_parse("teleport", &k) != 0,
                   "a missing or extra argument, or an unknown action, is "
                   "refused");
}

static void test_rules(void) {
  char err[512] = "";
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
  k = find_key(&r, CTUI_WM_RWM_SUPER | CTUI_WM_RWM_SHIFT, XKB_KEY_s);
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_SCREENSHOT,
                   "super+shift+s a screenshot");
  k = find_key(&r, CTUI_WM_RWM_SUPER | CTUI_WM_RWM_SHIFT, XKB_KEY_e);
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_SESSION,
                   "super+shift+e the session menu, not straight out");
  k = find_key(&r, CTUI_WM_RWM_ALT, XKB_KEY_F3);
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_WINDOW_MENU,
                   "alt+f3 the focused window's menu");
  k = find_key(&r, CTUI_WM_RWM_SUPER, XKB_KEY_Escape);
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_LOCK, "super+escape locks");
  k = find_key(&r, 0, XKB_KEY_XF86AudioPlay);
  const CTUI_WM_RWM_KEY *next = find_key(&r, 0, XKB_KEY_XF86AudioNext);
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_MEDIA &&
                       strcmp(k->arg, "play-pause") == 0 && next &&
                       strcmp(next->arg, "next") == 0,
                   "the media keys drive the current player");
  k = find_key(&r, CTUI_WM_RWM_ALT, XKB_KEY_Tab);
  const CTUI_WM_RWM_KEY *back =
      find_key(&r, CTUI_WM_RWM_ALT | CTUI_WM_RWM_SHIFT, XKB_KEY_Tab);
  CTUI_TEST_ASSERT(k && k->action == CTUI_WM_RWM_SWITCH && back &&
                       back->action == CTUI_WM_RWM_SWITCH_PREV,
                   "alt+tab / alt+shift+tab the window switcher");
  ctui_wm_rwm_rules_free(&r);

  CTUI_WM_CONFIG *cfg =
      load("{\"screens\": {}, \"wm\": {\"border\": 3, \"padding\": 8,"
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
      "{\"screens\": {}, \"wm\": {\"sweep\": 3}}",
      "{\"screens\": {}, \"wm\": {\"rules\": {\"app_id\": \"zen\"}}}",
      "{\"screens\": {}, \"wm\": {\"rules\": [{\"frame\": true}]}}",
      "{\"screens\": {}, \"wm\": {\"rules\": [{\"app_id\": \"a\", \"zone\": 3}]}}",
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

/* "rules" and "sweep" */
static int frame_of(const CTUI_WM_RWM_RULES *r, const char *app_id) {
  CTUI_WM_RWM_RULE m;
  ctui_wm_rwm_rule_match(r, app_id, &m);
  return m.frame;
}

static void test_window_rules(void) {
  char err[512] = "";
  CTUI_WM_RWM_RULES r;
  ctui_wm_rwm_rules_load(NULL, &r, err, sizeof err);
  CTUI_TEST_ASSERT(r.sweep && strcmp(r.sweep, "kitty") == 0 &&
                       frame_of(&r, "zen") == -1,
                   "defaults: a sweep opens kitty, no rules");
  ctui_wm_rwm_rules_free(&r);
  CTUI_WM_CONFIG *cfg =
      load("{\"screens\": {}, \"wm\": {\"sweep\": \"\", \"rules\": ["
           " {\"app_id\": \"zen*\", \"frame\": true},"
           " {\"app_id\": \"mpv\", \"frame\": false, \"float\": true},"
           " {\"app_id\": \"steam\", \"output\": \"HDMI-A-1\"},"
           " {\"app_id\": \"*\", \"zone\": \"main\", \"frame\": true}]}}",
           err, sizeof err);
  CTUI_TEST_ASSERT(cfg &&
                       ctui_wm_rwm_rules_load(cfg, &r, err, sizeof err) == 0 &&
                       r.rule_count == 4,
                   "rules load: %s", cfg ? err : "");
  CTUI_TEST_ASSERT(!r.sweep, "\"sweep\": \"\" turns it off");
  CTUI_TEST_ASSERT(frame_of(&r, "zen") == 1 && frame_of(&r, "zen-browser") == 1,
                   "a glob frames zen");
  CTUI_WM_RWM_RULE m;
  ctui_wm_rwm_rule_match(&r, "mpv", &m);
  CTUI_TEST_ASSERT(
      m.frame == 0 && m.floating == 1 && strcmp(m.zone, "main") == 0 &&
          !m.output,
      "the first rule with a key wins it, later ones fill the rest");
  ctui_wm_rwm_rule_match(&r, "steam", &m);
  CTUI_TEST_ASSERT(m.frame == 1 && m.floating == -1 &&
                       strcmp(m.output, "HDMI-A-1") == 0,
                   "an output, and the catch-all's frame");
  ctui_wm_rwm_rule_match(&r, NULL, &m);
  CTUI_TEST_ASSERT(m.frame == -1 && m.floating == -1 && !m.zone && !m.output,
                   "no app id: no rule says anything");
  ctui_wm_rwm_rules_free(&r);
  ctui_wm_config_free(cfg);

  CTUI_WM_RWM_BOX b = ctui_wm_rwm_sweep_box(100, 200, 300, 150);
  CTUI_WM_RWM_BOX up = ctui_wm_rwm_sweep_box(400, 350, -300, -150);
  CTUI_TEST_ASSERT(b.x == 100 && b.y == 200 && b.w == 300 && b.h == 150 &&
                       up.x == 100 && up.y == 200 && up.w == 300 && up.h == 150,
                   "a sweep is the same box dragged either way");
}

static void test_area(void) {
  char err[512] = "";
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
  CTUI_TEST_ASSERT(a.x == 2560 + 400 && a.y == 40 && a.w == 1280 && a.h == 1000,
                   "a screen's windows fill its \"windows\" zone, in layout "
                   "coordinates (%d,%d %dx%d)",
                   a.x, a.y, a.w, a.h);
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

static void test_memory(void) {
  CTUI_WM_RWM_MEMORY m = {0};
  snprintf(m.instance, sizeof m.instance, "%s", "42:1000");
  ctui_wm_rwm_mem_add(&m,
                      &(CTUI_WM_RWM_MEM){.id = "a1",
                                         .output = "HDMI-A-1",
                                         .mode = CTUI_WM_RWM_MODE_FULLSCREEN,
                                         .before_fs = CTUI_WM_RWM_MODE_TILE,
                                         .zone = "main"});
  ctui_wm_rwm_mem_add(&m,
                      &(CTUI_WM_RWM_MEM){.id = "b\"2",
                                         .output = "DP-1",
                                         .mode = CTUI_WM_RWM_MODE_FLOAT,
                                         .before_fs = CTUI_WM_RWM_MODE_FLOAT,
                                         .box = {10, -5, 640, 480},
                                         .parent = "a1"});
  char *json = ctui_wm_rwm_mem_json(&m);
  char path[128];
  snprintf(path, sizeof path, "%s/windows.json", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_rwm_mem_save(path, json) == 0, "memory written");
  CTUI_WM_RWM_MEMORY back = {0};
  ctui_wm_rwm_mem_load(path, "42:1000", &back);
  const CTUI_WM_RWM_MEM *a = ctui_wm_rwm_mem_find(&back, "a1");
  const CTUI_WM_RWM_MEM *b = ctui_wm_rwm_mem_find(&back, "b\"2");
  CTUI_TEST_ASSERT(back.count == 2 && a && b, "both windows read back");
  CTUI_TEST_ASSERT(a && strcmp(a->output, "HDMI-A-1") == 0 &&
                       a->mode == CTUI_WM_RWM_MODE_FULLSCREEN &&
                       a->before_fs == CTUI_WM_RWM_MODE_TILE &&
                       strcmp(a->zone, "main") == 0,
                   "fullscreen over a tiled zone");
  CTUI_TEST_ASSERT(b && b->mode == CTUI_WM_RWM_MODE_FLOAT && b->box.x == 10 &&
                       b->box.y == -5 && b->box.w == 640 && b->box.h == 480 &&
                       strcmp(b->parent, "a1") == 0,
                   "floating box, relative to its output; its parent");
  CTUI_TEST_ASSERT(!ctui_wm_rwm_mem_find(&back, "c3"), "unknown id: none");
  ctui_wm_rwm_mem_clear(&back);
  ctui_wm_rwm_mem_load(path, "42:2000", &back);
  CTUI_TEST_ASSERT(back.count == 0, "another river's memory is ignored");
  ctui_wm_rwm_mem_clear(&back);
  ctui_wm_rwm_mem_load(path, "", &back);
  CTUI_TEST_ASSERT(back.count == 0, "no instance known: nothing");
  ctui_wm_rwm_mem_clear(&back);
  snprintf(path, sizeof path, "%s/missing.json", g_dir);
  ctui_wm_rwm_mem_load(path, "42:1000", &back);
  CTUI_TEST_ASSERT(back.count == 0, "no file: empty");
  ctui_wm_rwm_mem_parse("{\"instance\":\"42:1000\",\"windows\":["
                        "{\"id\":\"x\",\"mode\":\"float\",\"box\":[0,0,0,0]},"
                        "{\"mode\":\"tile\"}, 7]}",
                        "42:1000", &back);
  CTUI_TEST_ASSERT(back.count == 1 &&
                       back.items[0].mode == CTUI_WM_RWM_MODE_TILE,
                   "a float without a size tiles; entries without an id skip");
  ctui_wm_rwm_mem_clear(&back);
  ctui_wm_rwm_mem_parse("not json", "42:1000", &back);
  CTUI_TEST_ASSERT(back.count == 0, "a bad file: empty");
  ctui_wm_rwm_mem_clear(&back);
  free(json);
  ctui_wm_rwm_mem_clear(&m);

  int sv[2];
  char inst[64];
  CTUI_TEST_ASSERT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0 &&
                       ctui_wm_rwm_instance(sv[0], inst, sizeof inst) == 0,
                   "the peer's instance");
  char want[32];
  snprintf(want, sizeof want, "%d:", (int)getpid());
  CTUI_TEST_ASSERT(strncmp(inst, want, strlen(want)) == 0 &&
                       strlen(inst) > strlen(want),
                   "pid:starttime");
  close(sv[0]);
  close(sv[1]);
}

static void row_text(const CTUI_SCREEN *s, char *out, size_t cap) {
  size_t n = 0;
  for (int x = 0; x < s->cols && n + 5 < cap; x++) {
    uint32_t cp = s->cells[x].ch;
    if (cp != CTUI_CELL_CONT) {
      n += (size_t)ctui_utf8_encode(cp, out + n);
    }
  }
  out[n] = '\0';
}

static void test_titlebar(void) {
  CTUI_TEST_ASSERT(ctui_wm_rwm_titlebar_hit(30, CTUI_WM_RWM_BTN_ALL, 0) ==
                           CTUI_WM_RWM_PART_CLOSE &&
                       ctui_wm_rwm_titlebar_hit(30, CTUI_WM_RWM_BTN_ALL, 2) ==
                           CTUI_WM_RWM_PART_CLOSE &&
                       ctui_wm_rwm_titlebar_hit(30, CTUI_WM_RWM_BTN_ALL, 3) ==
                           CTUI_WM_RWM_PART_MINIMIZE &&
                       ctui_wm_rwm_titlebar_hit(30, CTUI_WM_RWM_BTN_ALL, 8) ==
                           CTUI_WM_RWM_PART_MAXIMIZE &&
                       ctui_wm_rwm_titlebar_hit(30, CTUI_WM_RWM_BTN_ALL, 9) ==
                           CTUI_WM_RWM_PART_TITLE,
                   "lights from the left, 3 cells each: close, minimize, "
                   "maximize");
  CTUI_TEST_ASSERT(ctui_wm_rwm_titlebar_hit(30, CTUI_WM_RWM_BTN_CLOSE, 3) ==
                           CTUI_WM_RWM_PART_TITLE &&
                       ctui_wm_rwm_titlebar_hit(30, CTUI_WM_RWM_BTN_CLOSE, 1) ==
                           CTUI_WM_RWM_PART_CLOSE,
                   "a light the window lacks is title (a dialog: close alone)");
  CTUI_TEST_ASSERT(ctui_wm_rwm_titlebar_hit(30, CTUI_WM_RWM_BTN_ALL, 30) ==
                           CTUI_WM_RWM_PART_NONE &&
                       ctui_wm_rwm_titlebar_hit(30, CTUI_WM_RWM_BTN_ALL, -1) ==
                           CTUI_WM_RWM_PART_NONE,
                   "outside the bar: nothing");

  CTUI_SCREEN *s = ctui_screen_create(1, 24);
  char text[256];
  CTUI_WM_RWM_LIGHT l[3];
  CTUI_WM_RWM_TITLEBAR bar = {.title = "Files",
                              .buttons = CTUI_WM_RWM_BTN_ALL,
                              .active = 1,
                              .bg = {0x3b, 0x42, 0x52}};
#define LIGHTS_OF(bar)                                                         \
  for (int i = 0; i < 3; i++) {                                                \
    ctui_wm_rwm_titlebar_light(&(bar), i, &l[i]);                              \
  }
  ctui_wm_rwm_titlebar_render(s, &bar);
  LIGHTS_OF(bar);
  row_text(s, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "          Files         ") == 0,
                   "the lights' cells blank (painted in pixels), then the "
                   "title");
  CTUI_TEST_ASSERT(l[0].col == 1 && l[1].col == 4 && l[2].col == 7 &&
                       l[0].rgb[0] == 0xff && l[1].rgb[1] == 0xbc &&
                       l[2].rgb[1] == 0xc8 && !l[0].sign,
                   "red, yellow, green, 2 cells each with a gap");
  CTUI_TEST_ASSERT(s->cells[0].color_mode == CTUI_COLOR_MODE_RGB &&
                       s->cells[0].bg_r == 0x3b && s->cells[10].fg_r > 0xc0,
                   "the frame colour, light text on a dark one");
  bar.active = 0;
  LIGHTS_OF(bar);
  CTUI_TEST_ASSERT(l[0].rgb[0] != 0xff && l[2].rgb[1] != 0xc8 &&
                       l[0].rgb[0] == l[2].rgb[0],
                   "not focused: the lights all one grey");
  bar.hover = CTUI_WM_RWM_PART_MINIMIZE;
  LIGHTS_OF(bar);
  CTUI_TEST_ASSERT(l[0].sign == 'x' && l[1].sign == '-' && l[2].sign == '+' &&
                       l[0].rgb[0] == 0xff,
                   "under the pointer: all three show what they do, coloured");
  bar.hover = CTUI_WM_RWM_PART_NONE;
  bar.buttons = CTUI_WM_RWM_BTN_CLOSE;
  bar.active = 1;
  LIGHTS_OF(bar);
  CTUI_TEST_ASSERT(l[0].rgb[0] == 0xff && l[1].rgb[1] != 0xbc && l[1].col == 4,
                   "a dialog: close lit, the others dim in place");
  bar.hover = CTUI_WM_RWM_PART_CLOSE;
  LIGHTS_OF(bar);
  CTUI_TEST_ASSERT(l[0].sign == 'x' && !l[1].sign,
                   "no sign on a light the window lacks");
  bar.hover = CTUI_WM_RWM_PART_NONE;
#undef LIGHTS_OF
  bar.bg[0] = bar.bg[1] = bar.bg[2] = 0xe0;
  bar.buttons = CTUI_WM_RWM_BTN_ALL;
  ctui_wm_rwm_titlebar_render(s, &bar);
  CTUI_TEST_ASSERT(s->cells[10].fg_r < 0x40, "dark text on a light frame");
  bar.title = "a very long window title indeed";
  ctui_wm_rwm_titlebar_render(s, &bar);
  row_text(s, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "          a very long … ") == 0,
                   "a long title cut with … at the right edge (%s)", text);
  bar.title = "日本語のタイトル";
  ctui_wm_rwm_titlebar_render(s, &bar);
  row_text(s, text, sizeof text);
  CTUI_TEST_ASSERT(strncmp(text, "          日本語のタイ…",
                           strlen("          日本語のタイ…")) == 0,
                   "wide characters take two cells (%s)", text);
  ctui_screen_free(s);
}

/* "frames": "look": the caption's layout, hits, colours, the config */
static void test_caption(void) {
  CTUI_WM_RWM_CAPTION c;
  ctui_wm_rwm_caption_layout(400, 24, 120, 0, &c);
  /* 2 px margins: buttons 22 x 20 at the left, macOS's order */
  CTUI_TEST_ASSERT(c.button[0].x == 2 && c.button[0].y == 2 &&
                       c.button[0].w == 22 && c.button[0].h == 20 &&
                       c.button[1].x == 26 && c.button[2].x == 50 &&
                       ctui_wm_rwm_caption_part(0) == CTUI_WM_RWM_PART_CLOSE &&
                       ctui_wm_rwm_caption_part(2) == CTUI_WM_RWM_PART_MAXIMIZE,
                   "close, minimize, maximize at the left, a margin apart");
  CTUI_TEST_ASSERT(c.title.x == 76 && c.title.w == 322 && c.title.h == 24,
                   "the title after the buttons to the right edge (%d+%d)",
                   c.title.x, c.title.w);
  CTUI_WM_RWM_CAPTION big;
  ctui_wm_rwm_caption_layout(600, 36, 180, 0, &big);
  CTUI_TEST_ASSERT(big.button[0].x == 3 && big.button[0].y == 3 &&
                       big.button[0].h == 30 && big.button[1].x == 38 &&
                       big.button[2].x == 73,
                   "at 1.5 the margins 3 px, whole pixels");
  CTUI_WM_RWM_CAPTION thin;
  ctui_wm_rwm_caption_layout(60, 24, 120, 0, &thin);
  CTUI_TEST_ASSERT(thin.button[0].w == 0 && thin.button[2].w == 0 &&
                       thin.title.w == 52,
                   "too narrow for its buttons: all title");

  unsigned all = CTUI_WM_RWM_BTN_ALL;
  CTUI_TEST_ASSERT(ctui_wm_rwm_caption_hit(&c, 400, 24, all, 10, 10) ==
                           CTUI_WM_RWM_PART_CLOSE &&
                       ctui_wm_rwm_caption_hit(&c, 400, 24, all, 60, 10) ==
                           CTUI_WM_RWM_PART_MAXIMIZE &&
                       ctui_wm_rwm_caption_hit(&c, 400, 24, all, 26, 21) ==
                           CTUI_WM_RWM_PART_MINIMIZE &&
                       ctui_wm_rwm_caption_hit(&c, 400, 24, all, 24, 10) ==
                           CTUI_WM_RWM_PART_TITLE &&
                       ctui_wm_rwm_caption_hit(&c, 400, 24, all, 10, 1) ==
                           CTUI_WM_RWM_PART_TITLE &&
                       ctui_wm_rwm_caption_hit(&c, 400, 24, all, 200, 10) ==
                           CTUI_WM_RWM_PART_TITLE,
                   "each button by its pixels; the gaps and margins are title");
  CTUI_TEST_ASSERT(ctui_wm_rwm_caption_hit(&c, 400, 24, CTUI_WM_RWM_BTN_CLOSE,
                                           30, 10) == CTUI_WM_RWM_PART_NONE &&
                       ctui_wm_rwm_caption_hit(&c, 400, 24, all, 400, 10) ==
                           CTUI_WM_RWM_PART_NONE,
                   "a greyed button takes no click; off the bar nothing");
  CTUI_WM_RWM_CAPTION ic;
  ctui_wm_rwm_caption_layout(400, 24, 120, 16, &ic);
  CTUI_TEST_ASSERT(c.icon.w == 0 && ic.icon.x == 76 && ic.icon.y == 4 &&
                       ic.icon.w == 16 && ic.title.x == 96 &&
                       ic.title.w == 302 &&
                       ctui_wm_rwm_caption_hit(&ic, 400, 24, all, 80, 10) ==
                           CTUI_WM_RWM_PART_ICON &&
                       ctui_wm_rwm_caption_hit(&ic, 400, 24, all, 80, 2) ==
                           CTUI_WM_RWM_PART_TITLE,
                   "the app icon after the buttons, centred, a margin "
                   "either side, then the title");
  ctui_wm_rwm_caption_layout(90, 24, 120, 16, &ic);
  CTUI_TEST_ASSERT(ic.icon.w == 0 && ic.button[2].w == 22,
                   "no room for the icon: the buttons stay, no icon");

  /* the frame's sides round a 400 x 300 window, 4 px under a 24 px
   * caption: one 408 x 332 box (the bar 28, the window, the bottom 4) */
  CTUI_WM_RWM_SIDE sd;
  ctui_wm_rwm_frame_side(CTUI_WM_RWM_SIDE_LEFT, 400, 300, 4, 24, 120, &sd);
  CTUI_TEST_ASSERT(sd.x == -4 && sd.y == 0 && sd.lw == 4 && sd.lh == 300 &&
                       sd.pw == 4 && sd.ph == 1 && sd.ox == 0 && sd.oy == 166 &&
                       sd.fw == 408 && sd.fh == 332,
                   "left: one row of the frame's middle, stretched down");
  ctui_wm_rwm_frame_side(CTUI_WM_RWM_SIDE_RIGHT, 400, 300, 4, 24, 120, &sd);
  CTUI_TEST_ASSERT(sd.x == 400 && sd.ox == 404 && sd.pw == 4,
                   "right: the box's right edge");
  ctui_wm_rwm_frame_side(CTUI_WM_RWM_SIDE_BOTTOM, 400, 300, 4, 24, 120, &sd);
  CTUI_TEST_ASSERT(sd.x == -4 && sd.y == 300 && sd.lw == 408 && sd.lh == 4 &&
                       sd.pw == 408 && sd.ph == 4 && sd.ox == 0 && sd.oy == 328,
                   "bottom: the box's last rows, both corners");
  ctui_wm_rwm_frame_side(CTUI_WM_RWM_SIDE_BOTTOM, 400, 300, 4, 24, 180, &sd);
  CTUI_TEST_ASSERT(sd.fw == 612 && sd.fh == 42 + 450 + 6 && sd.ph == 6 &&
                       sd.oy == sd.fh - 6,
                   "at 1.5: the device px of each part, summed");

  CTUI_LOOK l;
  ctui_look_builtin("win95", &l);
  uint8_t bg[3], fg[3];
  ctui_wm_rwm_caption_colors(&l, 1, bg, fg);
  CTUI_TEST_ASSERT(bg[0] == 0 && bg[2] == 0x80 && fg[0] == 0xff,
                   "focused: white on 95's navy (the accent)");
  ctui_wm_rwm_caption_colors(&l, 0, bg, fg);
  CTUI_TEST_ASSERT(bg[0] == 0x80 && fg[0] == 0xc0,
                   "not: silver on grey, as 95's inactive caption");
  ctui_look_builtin("nt-dark", &l);
  ctui_wm_rwm_caption_colors(&l, 0, bg, fg);
  CTUI_TEST_ASSERT(bg[0] == 0x5a && fg[0] == 0xdc,
                   "nt-dark: its light text on the grey");

  CTUI_SCREEN *s = ctui_screen_create(1, 12);
  char text[256];
  CTUI_WM_RWM_TITLEBAR bar = {.title = "Files",
                              .buttons = CTUI_WM_RWM_BTN_ALL,
                              .active = 1,
                              .look = &l};
  ctui_wm_rwm_titlebar_render(s, &bar);
  row_text(s, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "Files       ") == 0 &&
                       s->cells[0].bg_r == l.color[CTUI_LOOK_ACCENT][0] &&
                       s->cells[0].fg_r == l.color[CTUI_LOOK_ACCENT_TEXT][0],
                   "the cells hold the title alone, in the caption's colours "
                   "(%s)",
                   text);
  bar.title = "a long window title";
  ctui_wm_rwm_titlebar_render(s, &bar);
  row_text(s, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "a long wind…") == 0,
                   "cut with … at its last cell (%s)", text);
  ctui_screen_free(s);

  char err[512] = "";
  CTUI_WM_RWM_RULES r;
  CTUI_WM_CONFIG *cfg = load("{\"screens\": {}, \"look\": \"nt-dark\","
                             " \"wm\": {\"frames\": \"look\"}}",
                             err, sizeof err);
  CTUI_TEST_ASSERT(cfg &&
                       ctui_wm_rwm_rules_load(cfg, &r, err, sizeof err) == 0 &&
                       r.frames == CTUI_WM_RWM_FRAMES_LOOK &&
                       r.look.color[CTUI_LOOK_DISABLED][0] == 0x5a,
                   "\"frames\": \"look\" takes the config's look: %s", err);
  ctui_wm_rwm_rules_free(&r);
  ctui_wm_config_free(cfg);
  cfg = load("{\"screens\": {}, \"wm\": {\"frames\": \"look\"}}", err,
             sizeof err);
  CTUI_TEST_ASSERT(cfg &&
                       ctui_wm_rwm_rules_load(cfg, &r, err, sizeof err) == 0 &&
                       r.frames == 1,
                   "without a look: the lights");
  ctui_wm_rwm_rules_free(&r);
  ctui_wm_config_free(cfg);
  cfg = load("{\"screens\": {}, \"wm\": {\"frames\": \"pretty\"}}", err,
             sizeof err);
  CTUI_TEST_ASSERT(cfg &&
                       ctui_wm_rwm_rules_load(cfg, &r, err, sizeof err) == -1 &&
                       strstr(err, "frames"),
                   "another word is an error: %s", err);
  ctui_wm_rwm_rules_free(&r);
  ctui_wm_config_free(cfg);
}

/* "wm" "keyboard" / "pointer" / "touchpad" (plugins/river/input.c) */
static void test_input(void) {
  char err[512] = "";
  CTUI_WM_RWM_RULES r;
  CTUI_TEST_ASSERT(ctui_wm_rwm_rules_load(NULL, &r, err, sizeof err) == 0 &&
                       !r.input.has_keymap && r.input.repeat_rate == -1 &&
                       r.input.repeat_delay == -1,
                   "no config: river's keymap and repeat stay");
  double v = -5;
  CTUI_TEST_ASSERT(
      !ctui_wm_rwm_input_value(&r.input, 1, CTUI_WM_RWM_IN_TAP, &v) && v == -5,
      "and no libinput setting is touched");
  ctui_wm_rwm_rules_free(&r);

  CTUI_WM_CONFIG *cfg =
      load("{\"screens\":{},\"wm\":{"
           "\"keyboard\":{\"layout\":\"de,us\",\"options\":\"caps:escape\","
           "\"repeat_rate\":40,\"repeat_delay\":250},"
           "\"pointer\":{\"accel_profile\":\"flat\",\"accel_speed\":-0.25,"
           "\"natural_scroll\":false,\"scroll_factor\":1.5},"
           "\"touchpad\":{\"tap\":true,\"natural_scroll\":true,"
           "\"click_method\":\"clickfinger\",\"drag_lock\":true,"
           "\"scroll_method\":\"two_finger\",\"events\":"
           "\"disabled_on_external_mouse\"}}}",
           err, sizeof err);
  CTUI_TEST_ASSERT(cfg != NULL, "a config with input settings loads (%s)",
                   cfg ? "" : err);
  int rc = ctui_wm_rwm_rules_load(cfg, &r, err, sizeof err);
  CTUI_TEST_ASSERT(
      rc == 0 && r.input.has_keymap && strcmp(r.input.layout, "de,us") == 0 &&
          strcmp(r.input.options, "caps:escape") == 0 && !r.input.variant &&
          r.input.repeat_rate == 40 && r.input.repeat_delay == 250,
      "keyboard: names and repeat (%s)", rc ? err : "");
  CTUI_TEST_ASSERT(
      ctui_wm_rwm_input_value(&r.input, 0, CTUI_WM_RWM_IN_ACCEL_PROFILE, &v) &&
          v == 1,
      "\"flat\" is the protocol's 1");
  CTUI_TEST_ASSERT(
      ctui_wm_rwm_input_value(&r.input, 0, CTUI_WM_RWM_IN_ACCEL_SPEED, &v) &&
          v == -0.25,
      "accel_speed as given");
  CTUI_TEST_ASSERT(
      ctui_wm_rwm_input_value(&r.input, 0, CTUI_WM_RWM_IN_NATURAL_SCROLL, &v) &&
          v == 0 &&
          ctui_wm_rwm_input_value(&r.input, 1, CTUI_WM_RWM_IN_NATURAL_SCROLL,
                                  &v) &&
          v == 1,
      "a mouse scrolls the classic way, the touchpad naturally");
  CTUI_TEST_ASSERT(
      ctui_wm_rwm_input_value(&r.input, 1, CTUI_WM_RWM_IN_ACCEL_PROFILE, &v) &&
          v == 1,
      "the touchpad falls back to \"pointer\" where it's silent");
  CTUI_TEST_ASSERT(
      !ctui_wm_rwm_input_value(&r.input, 0, CTUI_WM_RWM_IN_TAP, &v),
      "a mouse gets no touchpad settings");
  CTUI_TEST_ASSERT(
      ctui_wm_rwm_input_value(&r.input, 1, CTUI_WM_RWM_IN_TAP, &v) && v == 1 &&
          ctui_wm_rwm_input_value(&r.input, 1, CTUI_WM_RWM_IN_CLICK_METHOD,
                                  &v) &&
          v == 2 &&
          ctui_wm_rwm_input_value(&r.input, 1, CTUI_WM_RWM_IN_DRAG_LOCK, &v) &&
          v == 1 &&
          ctui_wm_rwm_input_value(&r.input, 1, CTUI_WM_RWM_IN_EVENTS, &v) &&
          v == 2,
      "touchpad words -> protocol values (drag_lock true = "
      "timeout)");
  CTUI_TEST_ASSERT(
      ctui_wm_rwm_input_value(&r.input, 1, CTUI_WM_RWM_IN_SCROLL_FACTOR, &v) &&
          v == 1.5,
      "scroll_factor is river's, for both");
  char *km = ctui_wm_rwm_input_keymap(&r.input);
  CTUI_TEST_ASSERT(km && strstr(km, "xkb_keymap") && strstr(km, "German") &&
                       strstr(km, "English"),
                   "the keymap compiles, with both layouts");
  free(km);
  ctui_wm_rwm_rules_free(&r);
  ctui_wm_config_free(cfg);

  static const struct {
    const char *wm, *why;
  } BAD[] = {
      {"{\"keyboard\":{\"layout\":\"no-such-layout\"}}", "no keymap"},
      {"{\"keyboard\":{\"layout\":1}}", "must be a string"},
      {"{\"keyboard\":{\"repeat_rate\":-1}}", "whole number"},
      {"{\"keyboard\":{\"repeat_rate\":2.5}}", "whole number"},
      {"{\"keyboard\":{\"lyout\":\"de\"}}", "unknown key \"lyout\""},
      {"{\"keyboard\":[]}", "must be an object"},
      {"{\"pointer\":{\"accel_profile\":\"fast\"}}", "\"flat\", \"adaptive\""},
      {"{\"pointer\":{\"accel_speed\":2}}", "from -1 to 1"},
      {"{\"pointer\":{\"natural_scroll\":\"yes\"}}", "true or false"},
      {"{\"touchpad\":{\"tapp\":true}}", "unknown key \"tapp\""},
      {"{\"touchpad\":{\"scroll_factor\":0}}", "from 0.01"},
  };
  for (size_t i = 0; i < sizeof BAD / sizeof *BAD; i++) {
    char json[256];
    snprintf(json, sizeof json, "{\"screens\":{},\"wm\":%s}", BAD[i].wm);
    cfg = load(json, err, sizeof err);
    err[0] = '\0';
    rc = cfg ? ctui_wm_rwm_rules_load(cfg, &r, err, sizeof err) : 0;
    CTUI_TEST_ASSERT(cfg && rc != 0 && strstr(err, BAD[i].why),
                     "%s is refused: %s", BAD[i].wm, err);
    ctui_wm_rwm_rules_free(&r);
    ctui_wm_config_free(cfg);
  }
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
  test_window_rules();
  test_area();
  test_geometry();
  test_memory();
  test_titlebar();
  test_caption();
  test_input();
  char cmd[160];
  snprintf(cmd, sizeof cmd, "rm -rf %s", g_dir);
  if (system(cmd) != 0) {
    printf("couldn't clean up %s\n", g_dir);
  }
  return ctui_test_summary();
}
