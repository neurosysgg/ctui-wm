/* mkstemp(), setenv() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* The widget factory (zone/build.c): colour names, and that a bad one fails the
 * build (the zone shows the error, `ctui-wm check` reports it) instead of
 * silently falling back. Also config.c's check of the popups' "screen",
 * and ctui_wm_content_nth() (how a widget popup names its widget), and a
 * widget name no builder has going to a plugin (plugins/viz.so). */
#include "widgets/well.h"
#include "zone/zone.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static CTUI_JSON *parse(const char *text) {
  char err[256] = "";
  CTUI_JSON *v = ctui_json_parse(text, err, sizeof err);
  if (!v) {
    fprintf(stderr, "bad test JSON: %s\n", err);
  }
  return v;
}

static void test_color(void) {
  CTUI_JSON *v = parse("{\"a\": \"cyan\", \"b\": \"default\"}");
  CTUI_TEST_ASSERT(ctui_wm_color(ctui_json_get(v, "a"), CTUI_COLOR_RED) ==
                       CTUI_COLOR_CYAN,
                   "a known name");
  CTUI_TEST_ASSERT(ctui_wm_color(ctui_json_get(v, "b"), CTUI_COLOR_RED) ==
                       CTUI_COLOR_DEFAULT,
                   "\"default\" is a name too");
  CTUI_TEST_ASSERT(ctui_wm_color(NULL, CTUI_COLOR_RED) == CTUI_COLOR_RED,
                   "absent: the fallback");
  ctui_json_free(v);
}

static void test_build(void) {
  char err[256] = "";
  CTUI_JSON *v = parse("{\"widget\": \"clock\", \"fg\": \"green\"}");
  CTUI_TEST_ASSERT(ctui_wm_build(v, err, sizeof err) != NULL,
                   "good colours build");
  ctui_json_free(v);

  v = parse("{\"widget\": \"clock\", \"fg\": \"grey\"}");
  CTUI_TEST_ASSERT(ctui_wm_build(v, err, sizeof err) == NULL &&
                       strstr(err, "clock: unknown color \"grey\""),
                   "an unknown colour fails, naming widget and colour");
  ctui_json_free(v);

  v = parse("{\"widget\": \"clock\", \"bg\": 3}");
  CTUI_TEST_ASSERT(ctui_wm_build(v, err, sizeof err) == NULL &&
                       strstr(err, "(not a string)"),
                   "so does a colour that isn't a string");
  ctui_json_free(v);

  v = parse("{\"widget\": \"column\", \"children\": ["
            "{\"widget\": \"clock\"}, {\"widget\": \"label\", "
            "\"text\": \"x\", \"fg\": \"purple\"}]}");
  CTUI_TEST_ASSERT(ctui_wm_build(v, err, sizeof err) == NULL &&
                       strstr(err, "label: unknown color \"purple\""),
                   "inside a split, the child's error comes up");
  ctui_json_free(v);

  v = parse("{\"widget\": \"clock\"}");
  CTUI_TEST_ASSERT(ctui_wm_build(v, err, sizeof err) != NULL,
                   "a failed build leaves nothing behind for the next one");
  ctui_json_free(v);
  v = parse("{\"widget\": \"column\", \"gap\": 2, \"children\": ["
            "{\"widget\": \"clock\", \"size\": 3}, {\"widget\": \"clock\"}, "
            "{\"widget\": \"clock\", \"size\": \"40%\"}]}");
  CTUI_WIDGET *w = ctui_wm_build(v, err, sizeof err);
  CTUI_SPLIT *sp = w ? w->widget_data : NULL;
  CTUI_TEST_ASSERT(sp && sp->count == 5 && sp->weights[0] == -3 &&
                       sp->weights[1] == -2 && sp->weights[3] == -2 &&
                       sp->weights[4] == 4000,
                   "\"gap\": fixed-size spacers between the children");
  ctui_json_free(v);
  v = parse("{\"widget\": \"column\", \"gap\": 1, \"wells\": true, "
            "\"children\": [{\"widget\": \"clock\"}, {\"widget\": "
            "\"clock\"}]}");
  w = ctui_wm_build(v, err, sizeof err);
  sp = w ? w->widget_data : NULL;
  CTUI_TEST_ASSERT(sp && sp->count == 3 &&
                       sp->children[0]->render == ctui_wm_well_render &&
                       sp->children[1]->render != ctui_wm_well_render &&
                       sp->children[2]->render == ctui_wm_well_render,
                   "\"wells\": each child in a well, the gaps bare");
  ctui_json_free(v);

  v = parse("{\"widget\": \"row\", \"gap\": -1, \"children\": ["
            "{\"widget\": \"clock\"}]}");
  CTUI_TEST_ASSERT(ctui_wm_build(v, err, sizeof err) == NULL &&
                       strstr(err, "row: \"gap\" can't be negative"),
                   "a negative gap fails");
  ctui_json_free(v);
}

static CTUI_WM_CONFIG *load(const char *text, char *err, size_t cap) {
  char path[] = "/tmp/ctui-wm-zone-test-XXXXXX";
  int fd = mkstemp(path);
  if (fd < 0 || write(fd, text, strlen(text)) != (ssize_t)strlen(text)) {
    return NULL;
  }
  close(fd);
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(path, err, cap);
  unlink(path);
  return cfg;
}

static void test_popup_screen(void) {
  char err[512] = "";
  const char *zones = "\"screens\": {\"DP-1\": {\"zones\": {\"a\": "
                      "{\"rect\": {\"x\": 0, \"y\": 0, \"w\": 10, "
                      "\"h\": 10}, \"content\": {\"widget\": \"clock\"}}}}}";
  char text[1024];
  snprintf(text, sizeof text, "{%s, \"osd\": {\"screen\": \"DP-1\"}}", zones);
  CTUI_WM_CONFIG *cfg = load(text, err, sizeof err);
  CTUI_TEST_ASSERT(cfg != NULL, "a popup on a configured screen");
  ctui_wm_config_free(cfg);
  snprintf(text, sizeof text, "{%s, \"notifications\": {\"screen\": \"DP-2\"}}",
           zones);
  cfg = load(text, err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "notifications: no screen \"DP-2\""),
                   "a screen that isn't configured is an error");
  ctui_wm_config_free(cfg);
}

/* "padding": pt per side, set by the zone on its own kitty window */
static void test_padding(void) {
  static const char *const cases[][2] = {
      {"3", "3 3 3 3"},        {"{\"top\": 3, \"left\": 7.5}", "3 0 0 7.5"},
      {"{\"top\": -1}", NULL}, {"{\"middle\": 1}", NULL},
      {"\"3px\"", NULL},       {"101", NULL},
  };
  int ok = 1;
  for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
    char text[512], err[512] = "", got[64] = "";
    snprintf(text, sizeof text,
             "{\"screens\": {\"DP-1\": {\"zones\": {\"a\": {\"rect\": "
             "{\"edge\": \"top\", \"height\": 28}, \"padding\": %s, "
             "\"content\": {\"widget\": \"clock\"}}}}}}",
             cases[i][0]);
    CTUI_WM_CONFIG *cfg = load(text, err, sizeof err);
    const CTUI_WM_ZONE *z = cfg ? ctui_wm_config_find(cfg, "DP-1", "a") : NULL;
    if (z) {
      snprintf(got, sizeof got, "%g %g %g %g", z->pad[0], z->pad[1], z->pad[2],
               z->pad[3]);
    }
    if (cases[i][1] ? !z || strcmp(got, cases[i][1]) != 0
                    : cfg || !strstr(err, "\"padding\" is a number")) {
      printf("  padding %s: got \"%s\" / %s\n", cases[i][0], got, err);
      ok = 0;
    }
    ctui_wm_config_free(cfg);
  }
  CTUI_TEST_ASSERT(ok, "padding: a number for every side, or the sides "
                       "named; anything else is an error");
}

/* names go into socket and state paths; a size into margins */
static void test_names(void) {
  static const char *const bad[][2] = {
      {"DP-1", "../../x"}, {"..", "a"},  {"DP-1", ".hidden"},
      {"a/b", "main"},     {"DP-1", ""},
  };
  char err[512], text[1024];
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    snprintf(text, sizeof text,
             "{\"screens\": {\"%s\": {\"zones\": {\"%s\": {\"rect\": "
             "{\"x\": 0, \"y\": 0, \"w\": 10, \"h\": 10}, \"content\": "
             "{\"widget\": \"clock\"}}}}}}",
             bad[i][0], bad[i][1]);
    CTUI_WM_CONFIG *cfg = load(text, err, sizeof err);
    CTUI_TEST_ASSERT(!cfg && strstr(err, "without \"/\""),
                     "\"%s\"/\"%s\" isn't a name for a file: %s", bad[i][0],
                     bad[i][1], err);
    ctui_wm_config_free(cfg);
  }
  CTUI_WM_CONFIG *cfg =
      load("{\"screens\": {\"DP-1\": {\"size\": \"0x-5\", \"zones\": {}}}}",
           err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "\"size\" must look like"),
                   "a size of 0 or less is an error: %s", err);
  ctui_wm_config_free(cfg);

  const char *zone = "{\"rect\": {\"x\": 0, \"y\": 0, \"w\": 10, \"h\": 10}, "
                     "\"content\": {\"widget\": \"clock\"}}";
  snprintf(text, sizeof text,
           "{\"screens\": {\"DP-1\": {\"zones\": {\"a\": %s, \"a\": %s}}}}",
           zone, zone);
  cfg = load(text, err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "zone \"a\" given twice"),
                   "a zone given twice is an error: %s", err);
  ctui_wm_config_free(cfg);
  snprintf(text, sizeof text,
           "{\"screens\": {\"DP-1\": {\"zones\": {}}, \"DP-1\": "
           "{\"zones\": {}}}}");
  cfg = load(text, err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "screen \"DP-1\" given twice"),
                   "a screen given twice is an error: %s", err);
  ctui_wm_config_free(cfg);

  const char *term = "{\"rect\": {\"x\": 0, \"y\": 0, \"w\": 10, \"h\": "
                     "10}, \"content\": {\"widget\": \"terminal\"}}";
  snprintf(text, sizeof text,
           "{\"screens\": {\"DP-1\": {\"zones\": {\"a\": %s}}, \"DP-2\": "
           "{\"zones\": {\"b\": %s}}}}",
           term, term);
  cfg = load(text, err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "DP-2/b: only one \"terminal\" zone") &&
                       strstr(err, "(DP-1/a is one)"),
                   "a second terminal zone is an error: %s", err);
  ctui_wm_config_free(cfg);
}

static void test_content_nth(void) {
  CTUI_JSON *v =
      parse("{\"widget\": \"row\", \"children\": [{\"widget\": \"clock\"}, "
            "{\"widget\": \"column\", \"children\": [{\"widget\": "
            "\"network\"}, {\"widget\": \"battery\"}]}, "
            "{\"widget\": \"devices\"}]}");
  const char *order[] = {"row",     "clock",   "column",
                         "network", "battery", "devices"};
  int ok = 1;
  for (int i = 0; i < 6; i++) {
    const CTUI_JSON *c = ctui_wm_content_nth(v, i);
    ok = ok && c &&
         strcmp(ctui_json_str(ctui_json_get(c, "widget"), ""), order[i]) == 0;
  }
  CTUI_TEST_ASSERT(ok, "depth-first: a split, then its children in order");
  CTUI_TEST_ASSERT(!ctui_wm_content_nth(v, 6) && !ctui_wm_content_nth(v, -1),
                   "past the end or negative: none");
  ctui_json_free(v);
}

static void test_plugin_widget(void) {
  char err[256] = "";
  setenv("CTUI_WM_PLUGIN_PATH", "plugins", 1);
  CTUI_JSON *v = parse("{\"widget\": \"viz\", \"mode\": \"wave\"}");
  CTUI_WIDGET *w = ctui_wm_build(v, err, sizeof err);
  CTUI_TEST_ASSERT(w && w->render && !w->gfx_render,
                   "\"viz\" builds through plugins/viz.so; text only while "
                   "kitty wasn't negotiated (%s)",
                   err);
  ctui_json_free(v);

  v = parse("{\"widget\": \"viz\", \"mode\": \"fire\"}");
  CTUI_TEST_ASSERT(!ctui_wm_build(v, err, sizeof err) &&
                       strstr(err, "viz: \"mode\""),
                   "the plugin's own errors come through: %s", err);
  ctui_json_free(v);

  v = parse("{\"widget\": \"lock\"}");
  CTUI_TEST_ASSERT(!ctui_wm_build(v, err, sizeof err) &&
                       strstr(err, "has no widget"),
                   "a plugin without the widget slot: %s", err);
  ctui_json_free(v);

  v = parse("{\"widget\": \"clcok\"}");
  CTUI_TEST_ASSERT(!ctui_wm_build(v, err, sizeof err) &&
                       strstr(err, "unknown widget \"clcok\" (clcok: no "
                                   "clcok.so"),
                   "an unknown name: %s", err);
  ctui_json_free(v);

  v = parse("{\"widget\": \"../lock\"}");
  CTUI_TEST_ASSERT(!ctui_wm_build(v, err, sizeof err) &&
                       strcmp(err, "unknown widget \"../lock\"") == 0,
                   "only a plain name is looked up as a file");
  ctui_json_free(v);
}

/* the supervisor's `--box=WxH@SCALE` (zone.h) */
static void test_box(void) {
  CTUI_TEST_ASSERT(ctui_wm_zone_parse_box("2560x28@1") == 0 &&
                       ctui_wm_zone_parse_box("2560x28@1.5") == 0,
                   "a box: logical px and the output's scale");
  CTUI_TEST_ASSERT(ctui_wm_zone_parse_box("2560x28") != 0 &&
                       ctui_wm_zone_parse_box("0x28@1") != 0 &&
                       ctui_wm_zone_parse_box("2560x28@0") != 0 &&
                       ctui_wm_zone_parse_box("2560x28@1x") != 0,
                   "no scale, no size or anything after it: not a box");
  ctui_wm_zone_set_box(0, 0, 0);
  CTUI_TEST_ASSERT(ctui_wm_zone_parse_window("601x0@1.5") == 0 &&
                       ctui_wm_zone_parse_window("0x0@1") == 0 &&
                       ctui_wm_zone_parse_window("601x0") != 0 &&
                       ctui_wm_zone_parse_window("-1x0@1") != 0,
                   "an overlay's window: 0 for an axis in cells, a scale");
}

int main(void) {
  ctui_log_init(E_ALL);
  test_box();
  test_color();
  test_build();
  test_plugin_widget();
  test_popup_screen();
  test_names();
  test_padding();
  test_content_nth();
  ctui_log_shutdown();
  return ctui_test_summary();
}
