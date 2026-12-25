/* mkstemp(), setenv() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* The widget factory (zone/build.c): colour names, and that a bad one fails the
 * build (the zone shows the error, `ctui-wm check` reports it) instead of
 * silently falling back. Also config.c's check of the popups' "screen",
 * and ctui_wm_content_nth() (how a widget popup names its widget), and a
 * widget name no builder has going to a plugin (plugins/viz.so). */
#include "base/winsize.h"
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
  CTUI_JSON *value = ctui_json_parse(text, err, sizeof err);

  if (!value) {
    fprintf(stderr, "bad test JSON: %s\n", err);
  }

  return value;
}

static void test_color(void) {
  CTUI_JSON *value = parse("{\"a\": \"cyan\", \"b\": \"default\"}");
  CTUI_TEST_ASSERT(ctui_wm_color(ctui_json_get(value, "a"), CTUI_COLOR_RED) ==
                       CTUI_COLOR_CYAN,
                   "a known name");
  CTUI_TEST_ASSERT(ctui_wm_color(ctui_json_get(value, "b"), CTUI_COLOR_RED) ==
                       CTUI_COLOR_DEFAULT,
                   "\"default\" is a name too");
  CTUI_TEST_ASSERT(ctui_wm_color(NULL, CTUI_COLOR_RED) == CTUI_COLOR_RED,
                   "absent: the fallback");
  ctui_json_free(value);
}

static void test_build(void) {
  char err[256] = "";
  CTUI_JSON *value = parse("{\"widget\": \"clock\", \"fg\": \"green\"}");

  CTUI_TEST_ASSERT(ctui_wm_build(value, err, sizeof err) != NULL,
                   "good colours build");
  ctui_json_free(value);

  value = parse("{\"widget\": \"clock\", \"fg\": \"grey\"}");
  CTUI_TEST_ASSERT(ctui_wm_build(value, err, sizeof err) == NULL &&
                       strstr(err, "clock: unknown color \"grey\""),
                   "an unknown colour fails, naming widget and colour");
  ctui_json_free(value);

  value = parse("{\"widget\": \"clock\", \"bg\": 3}");
  CTUI_TEST_ASSERT(ctui_wm_build(value, err, sizeof err) == NULL &&
                       strstr(err, "(not a string)"),
                   "so does a colour that isn't a string");
  ctui_json_free(value);

  value = parse("{\"widget\": \"column\", \"children\": ["
                "{\"widget\": \"clock\"}, {\"widget\": \"label\", "
                "\"text\": \"x\", \"fg\": \"purple\"}]}");
  CTUI_TEST_ASSERT(ctui_wm_build(value, err, sizeof err) == NULL &&
                       strstr(err, "label: unknown color \"purple\""),
                   "inside a split, the child's error comes up");
  ctui_json_free(value);

  value = parse("{\"widget\": \"clock\"}");
  CTUI_TEST_ASSERT(ctui_wm_build(value, err, sizeof err) != NULL,
                   "a failed build leaves nothing behind for the next one");
  ctui_json_free(value);
  value =
      parse("{\"widget\": \"column\", \"gap\": 2, \"children\": ["
            "{\"widget\": \"clock\", \"size\": 3}, {\"widget\": \"clock\"}, "
            "{\"widget\": \"clock\", \"size\": \"40%\"}]}");
  CTUI_WIDGET *widget = ctui_wm_build(value, err, sizeof err);
  CTUI_SPLIT *split = widget ? widget->widget_data : NULL;

  CTUI_TEST_ASSERT(split && split->count == 5 && split->weights[0] == -3 &&
                       split->weights[1] == -2 && split->weights[3] == -2 &&
                       split->weights[4] == 4000,
                   "\"gap\": fixed-size spacers between the children");
  ctui_json_free(value);
  value = parse("{\"widget\": \"column\", \"gap\": 1, \"wells\": true, "
                "\"children\": [{\"widget\": \"clock\"}, {\"widget\": "
                "\"clock\"}]}");
  widget = ctui_wm_build(value, err, sizeof err);
  split = widget ? widget->widget_data : NULL;
  CTUI_TEST_ASSERT(split && split->count == 3 &&
                       split->children[0]->render == ctui_wm_well_render &&
                       split->children[1]->render != ctui_wm_well_render &&
                       split->children[2]->render == ctui_wm_well_render,
                   "\"wells\": each child in a well, the gaps bare");
  ctui_json_free(value);

  value = parse("{\"widget\": \"row\", \"gap\": -1, \"children\": ["
                "{\"widget\": \"clock\"}]}");
  CTUI_TEST_ASSERT(ctui_wm_build(value, err, sizeof err) == NULL &&
                       strstr(err, "row: \"gap\" can't be negative"),
                   "a negative gap fails");
  ctui_json_free(value);
}

static CTUI_WM_CONFIG *load(const char *text, char *err, size_t cap) {
  char path[] = "/tmp/ctui-wm-zone-test-XXXXXX";
  int fd = mkstemp(path);

  if (fd < 0 || write(fd, text, strlen(text)) != (ssize_t)strlen(text)) {
    return NULL;
  }

  close(fd);
  CTUI_WM_CONFIG *config = ctui_wm_config_load(path, err, cap);

  unlink(path);
  return config;
}

static void test_popup_screen(void) {
  char err[512] = "";
  const char *zones = "\"screens\": {\"DP-1\": {\"zones\": {\"a\": "
                      "{\"rect\": {\"x\": 0, \"y\": 0, \"w\": 10, "
                      "\"h\": 10}, \"content\": {\"widget\": \"clock\"}}}}}";
  char text[1024];
  snprintf(text, sizeof text, "{%s, \"osd\": {\"screen\": \"DP-1\"}}", zones);
  CTUI_WM_CONFIG *config = load(text, err, sizeof err);

  CTUI_TEST_ASSERT(config != NULL, "a popup on a configured screen");
  ctui_wm_config_free(config);
  snprintf(text, sizeof text, "{%s, \"notifications\": {\"screen\": \"DP-2\"}}",
           zones);
  config = load(text, err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "notifications: no screen \"DP-2\""),
                   "a screen that isn't configured is an error");
  ctui_wm_config_free(config);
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
    char text[512];
    char err[512] = "";
    char got[64] = "";
    snprintf(text, sizeof text,
             "{\"screens\": {\"DP-1\": {\"zones\": {\"a\": {\"rect\": "
             "{\"edge\": \"top\", \"height\": 28}, \"padding\": %s, "
             "\"content\": {\"widget\": \"clock\"}}}}}}",
             cases[i][0]);
    CTUI_WM_CONFIG *config = load(text, err, sizeof err);
    const CTUI_WM_ZONE *z =
        config ? ctui_wm_config_find(config, "DP-1", "a") : NULL;

    if (z) {
      snprintf(got, sizeof got, "%g %g %g %g", z->pad[0], z->pad[1], z->pad[2],
               z->pad[3]);
    }

    if (cases[i][1] ? !z || strcmp(got, cases[i][1]) != 0
                    : config || !strstr(err, "\"padding\" is a number")) {
      printf("  padding %s: got \"%s\" / %s\n", cases[i][0], got, err);
      ok = 0;
    }

    ctui_wm_config_free(config);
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
  char err[512];
  char text[1024];

  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    snprintf(text, sizeof text,
             "{\"screens\": {\"%s\": {\"zones\": {\"%s\": {\"rect\": "
             "{\"x\": 0, \"y\": 0, \"w\": 10, \"h\": 10}, \"content\": "
             "{\"widget\": \"clock\"}}}}}}",
             bad[i][0], bad[i][1]);
    CTUI_WM_CONFIG *config = load(text, err, sizeof err);

    CTUI_TEST_ASSERT(!config && strstr(err, "without \"/\""),
                     "\"%s\"/\"%s\" isn't a name for a file: %s", bad[i][0],
                     bad[i][1], err);
    ctui_wm_config_free(config);
  }

  CTUI_WM_CONFIG *config =
      load("{\"screens\": {\"DP-1\": {\"size\": \"0x-5\", \"zones\": {}}}}",
           err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "\"size\" must look like"),
                   "a size of 0 or less is an error: %s", err);
  ctui_wm_config_free(config);

  const char *zone = "{\"rect\": {\"x\": 0, \"y\": 0, \"w\": 10, \"h\": 10}, "
                     "\"content\": {\"widget\": \"clock\"}}";
  snprintf(text, sizeof text,
           "{\"screens\": {\"DP-1\": {\"zones\": {\"a\": %s, \"a\": %s}}}}",
           zone, zone);
  config = load(text, err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "zone \"a\" given twice"),
                   "a zone given twice is an error: %s", err);
  ctui_wm_config_free(config);
  snprintf(text, sizeof text,
           "{\"screens\": {\"DP-1\": {\"zones\": {}}, \"DP-1\": "
           "{\"zones\": {}}}}");
  config = load(text, err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "screen \"DP-1\" given twice"),
                   "a screen given twice is an error: %s", err);
  ctui_wm_config_free(config);

  const char *term = "{\"rect\": {\"x\": 0, \"y\": 0, \"w\": 10, \"h\": "
                     "10}, \"content\": {\"widget\": \"terminal\"}}";
  snprintf(text, sizeof text,
           "{\"screens\": {\"DP-1\": {\"zones\": {\"a\": %s}}, \"DP-2\": "
           "{\"zones\": {\"b\": %s}}}}",
           term, term);
  config = load(text, err, sizeof err);
  CTUI_TEST_ASSERT(!config &&
                       strstr(err, "DP-2/b: only one \"terminal\" zone") &&
                       strstr(err, "(DP-1/a is one)"),
                   "a second terminal zone is an error: %s", err);
  ctui_wm_config_free(config);
}

static void test_content_nth(void) {
  CTUI_JSON *value =
      parse("{\"widget\": \"row\", \"children\": [{\"widget\": \"clock\"}, "
            "{\"widget\": \"column\", \"children\": [{\"widget\": "
            "\"network\"}, {\"widget\": \"battery\"}]}, "
            "{\"widget\": \"devices\"}]}");
  const char *order[] = {"row",     "clock",   "column",
                         "network", "battery", "devices"};
  int ok = 1;

  for (int i = 0; i < 6; i++) {
    const CTUI_JSON *child = ctui_wm_content_nth(value, i);
    ok = ok && child &&
         strcmp(ctui_json_str(ctui_json_get(child, "widget"), ""), order[i]) ==
             0;
  }

  CTUI_TEST_ASSERT(ok, "depth-first: a split, then its children in order");
  CTUI_TEST_ASSERT(!ctui_wm_content_nth(value, 6) &&
                       !ctui_wm_content_nth(value, -1),
                   "past the end or negative: none");
  ctui_json_free(value);
}

static void test_plugin_widget(void) {
  char err[256] = "";
  setenv("CTUI_WM_PLUGIN_PATH", "plugins", 1);
  CTUI_JSON *value = parse("{\"widget\": \"viz\", \"mode\": \"wave\"}");
  CTUI_WIDGET *widget = ctui_wm_build(value, err, sizeof err);

  CTUI_TEST_ASSERT(widget && widget->render && !widget->gfx_render,
                   "\"viz\" builds through plugins/viz.so; text only while "
                   "kitty wasn't negotiated (%s)",
                   err);
  ctui_json_free(value);

  value = parse("{\"widget\": \"viz\", \"mode\": \"fire\"}");
  CTUI_TEST_ASSERT(!ctui_wm_build(value, err, sizeof err) &&
                       strstr(err, "viz: \"mode\""),
                   "the plugin's own errors come through: %s", err);
  ctui_json_free(value);

  value = parse("{\"widget\": \"lock\"}");
  CTUI_TEST_ASSERT(!ctui_wm_build(value, err, sizeof err) &&
                       strstr(err, "has no widget"),
                   "a plugin without the widget slot: %s", err);
  ctui_json_free(value);

  value = parse("{\"widget\": \"clcok\"}");
  CTUI_TEST_ASSERT(!ctui_wm_build(value, err, sizeof err) &&
                       strstr(err, "unknown widget \"clcok\" (clcok: no "
                                   "clcok.so"),
                   "an unknown name: %s", err);
  ctui_json_free(value);

  value = parse("{\"widget\": \"../lock\"}");
  CTUI_TEST_ASSERT(!ctui_wm_build(value, err, sizeof err) &&
                       strcmp(err, "unknown widget \"../lock\"") == 0,
                   "only a plain name is looked up as a file");
  ctui_json_free(value);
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

/* every builder once with its options, and each option it refuses with
 * the message the zone (and `ctui-wm check`) shows. NULL want: it builds */
static void test_builders(void) {
  char cwd[2048];
  char json[4096 + 256];

  if (!getcwd(cwd, sizeof cwd)) {
    cwd[0] = '\0';
  }

  char cache[] = "/tmp/ctui-wm-zone-cache-XXXXXX";
  if (mkdtemp(cache)) {
    setenv("XDG_CACHE_HOME", cache, 1);
  }

  static const struct {
    const char *json, *want;
  } CASES[] = {
      {"{\"widget\": \"text\", \"text\": \"hi\", \"align\": \"center\"}", NULL},
      {"{\"widget\": \"text\"}", "text: missing \"text\""},
      {"{\"widget\": \"label\", \"text\": \"hi\", \"fg\": \"cyan\"}", NULL},
      {"{\"widget\": \"label\"}", "label: missing \"text\""},
      {"{\"widget\": \"clock\", \"format\": \"%H\", \"well\": false}", NULL},
      {"{\"widget\": \"column\"}", "column: needs a non-empty \"children\""},
      {"{\"widget\": \"row\", \"children\": []}",
       "row: needs a non-empty \"children\""},
      {"{\"widget\": \"row\", \"children\": [{\"widget\": \"clock\", "
       "\"size\": \"x\"}]}",
       "child 0: bad \"size\""},
      {"{\"widget\": \"terminal\", \"rows\": 2, \"shell\": \"/bin/sh\", "
       "\"active_fg\": \"white\", \"idle_bg\": \"black\"}",
       NULL},
      {"{\"widget\": \"terminal\", \"rows\": 0}",
       "terminal: \"rows\" must be at least 1"},
      {"{\"widget\": \"notifications\", \"body_lines\": 2, \"max_lines\": 9, "
       "\"meta_fg\": \"blue\"}",
       NULL},
      {"{\"widget\": \"tray\", \"max_width\": 9, \"passive\": true, "
       "\"labels\": {\"nm\": \"net\"}, \"align\": \"right\"}",
       NULL},
      {"{\"widget\": \"tray\", \"max_width\": 0}",
       "tray: \"max_width\" must be at least 1"},
      {"{\"widget\": \"tray\", \"labels\": [1]}", "tray: \"labels\" must be"},
      {"{\"widget\": \"windowlist\", \"screen\": \"this\", \"desktop\": "
       "\"all\", \"label\": \"class\", \"title\": \"Windows\"}",
       NULL},
      {"{\"widget\": \"windowlist\", \"desktop\": \"some\"}",
       "windowlist: \"desktop\" is \"current\" or \"all\""},
      {"{\"widget\": \"tasks\", \"label\": \"icon\", \"pinned\": true, "
       "\"max_width\": 20}",
       NULL},
      {"{\"widget\": \"tasks\", \"label\": \"title\"}",
       "tasks: \"label\" is \"caption\", \"class\" or \"icon\""},
      {"{\"widget\": \"tasks\", \"max_width\": 0}",
       "tasks: \"max_width\" must be at least 1"},
      {"{\"widget\": \"media\", \"empty\": \"-\", \"bar_fg\": \"red\"}", NULL},
      {"{\"widget\": \"clipboard\", \"title\": \"Clips\", \"sel_bg\": "
       "\"blue\"}",
       NULL},
      {"{\"widget\": \"volume\", \"show\": [\"output\", \"streams\"], "
       "\"step\": 2, \"max\": 150}",
       NULL},
      {"{\"widget\": \"volume\", \"show\": [\"speakers\"]}",
       "volume: \"show\" must list"},
      {"{\"widget\": \"volume\", \"step\": 0}",
       "volume: \"step\" and \"max\" must be at least 1"},
      {"{\"widget\": \"network\"}", NULL},
      {"{\"widget\": \"battery\", \"step\": 5}", NULL},
      {"{\"widget\": \"battery\", \"step\": 0}",
       "battery: \"step\" must be at least 1"},
      {"{\"widget\": \"bluetooth\"}", NULL},
      {"{\"widget\": \"devices\"}", NULL},
      {"{\"widget\": \"start\"}", NULL},
      {"{\"widget\": \"sysmon\", \"show\": [\"cpu\", \"net\"], \"every\": 3, "
       "\"net\": \"eth0\"}",
       NULL},
      {"{\"widget\": \"sysmon\", \"show\": [\"disk\"]}",
       "sysmon: \"show\" lists cpu, mem, gpu, net"},
      {"{\"widget\": \"sysmon\", \"show\": [\"cpu\", \"cpu\"]}", "(each once)"},
      {"{\"widget\": \"sysmon\", \"every\": 100000}",
       "sysmon: \"every\" goes from"},
      {"{\"widget\": \"weather\", \"lat\": 52.5, \"lon\": 13.4, \"units\": "
       "\"imperial\", \"days\": 2, \"refresh\": 30, \"graph\": \"pixels\"}",
       NULL},
      {"{\"widget\": \"weather\"}",
       "weather: needs a \"location\" or \"lat\"/\"lon\""},
      {"{\"widget\": \"weather\", \"location\": \"Berlin\", \"units\": "
       "\"kelvin\"}",
       "weather: \"units\" is \"metric\" or \"imperial\""},
      {"{\"widget\": \"weather\", \"location\": \"Berlin\", \"days\": 99}",
       "weather: \"days\" goes from 0 to"},
      {"{\"widget\": \"weather\", \"location\": \"Berlin\", \"refresh\": 1}",
       "weather: \"refresh\" is at least 5"},
      {"{\"widget\": \"weather\", \"location\": \"Berlin\", \"graph\": "
       "\"bars\"}",
       "weather: \"graph\" is \"text\" or \"pixels\""},
      {"{\"widget\": \"art\", \"text\": \"/\\\\_/\\\\\", \"fg\": \"yellow\"}",
       NULL},
      {"{\"widget\": \"art\"}",
       "art: give one of \"image\", \"file\" or \"text\""},
      {"{\"widget\": \"art\", \"image\": \"cat.png\"}",
       "art: \"image\" needs an absolute or ~/ path"},
      {"{\"widget\": \"art\", \"file\": \"cat.txt\"}",
       "art: \"file\" needs an absolute or ~/ path"},
      {"{\"widget\": \"art\", \"file\": \"/nonexistent/cat.txt\"}",
       "art: can't read /nonexistent/cat.txt"},
  };
  for (size_t i = 0; i < sizeof CASES / sizeof *CASES; i++) {
    char err[256] = "";
    CTUI_JSON *value = parse(CASES[i].json);
    CTUI_WIDGET *widget = value ? ctui_wm_build(value, err, sizeof err) : NULL;

    if (CASES[i].want) {
      CTUI_TEST_ASSERT(!widget && strstr(err, CASES[i].want), "%s: \"%s\" (%s)",
                       CASES[i].json, CASES[i].want, err);
    }

    else {
      CTUI_TEST_ASSERT(widget != NULL, "%s builds (%s)", CASES[i].json, err);
    }

    ctui_wm_widget_setups_drop();
    ctui_json_free(value);
  }

  /* art from a picture (converted into the cache) and from a text file */
  char err[256] = "";
  snprintf(json, sizeof json,
           "{\"widget\": \"art\", \"image\": \"%s/tests/data/img/a.png\"}",
           cwd);
  CTUI_JSON *value = parse(json);

  CTUI_TEST_ASSERT(value && ctui_wm_build(value, err, sizeof err) != NULL,
                   "art from a PNG (%s)", err);
  ctui_json_free(value);
  snprintf(json, sizeof json,
           "{\"widget\": \"art\", \"file\": \"%s/tests/data/img/e.svg\"}", cwd);
  value = parse(json);
  CTUI_TEST_ASSERT(value && ctui_wm_build(value, err, sizeof err) != NULL,
                   "art from a text file (%s)", err);
  ctui_json_free(value);
  ctui_wm_widget_setups_drop();
  char cmd[128];

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", cache);
  CTUI_TEST_ASSERT(system(cmd) == 0, "the art cache removed");
}

/* the grid a click sends with a popup's request: a linked zone's own,
 * its pixels from the link's cell size (the widgets asked the tty, which
 * a zone on ctui-host hasn't: session 331) */
static void test_winsize(void) {
  struct winsize size;
  ctui_cell_px_set(9, 18);
  ctui_wm_winsize_set(30, 46);
  int rc = ctui_wm_winsize(&size);

  CTUI_TEST_ASSERT(rc == 0 && size.ws_row == 30 && size.ws_col == 46 &&
                       size.ws_xpixel == 414 && size.ws_ypixel == 540,
                   "a linked zone's grid: 46x30 cells, 414x540 px");
  ctui_wm_winsize_set(0, 0);
  rc = ctui_wm_winsize(&size);
  int tty = isatty(STDOUT_FILENO);

  CTUI_TEST_ASSERT(tty ? rc == 0 : rc == -1 && size.ws_row == 0,
                   "unset: the tty's again (none here: -1, zeroed)");
  ctui_cell_px_set(0, 0);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_winsize();
  test_box();
  test_color();
  test_build();
  test_builders();
  test_plugin_widget();
  test_popup_screen();
  test_names();
  test_padding();
  test_content_nth();
  ctui_log_shutdown();

  return ctui_test_summary();
}
