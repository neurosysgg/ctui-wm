/* compositor/outman.c without a compositor: the config's "outputs"
 * parsed, a mode matched as the config names it, what applying would
 * change; and config.c's parsing of the section */
#include "base/config.h"
#include "compositor/outman.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <string.h>

static CTUI_WM_OUTMODE MODES[] = {
    {3840, 2160, 59997, 1}, {3840, 2160, 240000, 0}, {2560, 1440, 119998, 0},
    {2560, 1440, 59951, 0}, {2560, 1440, 143912, 0},
};

static CTUI_WM_OUTHEAD head(void) {
  return (CTUI_WM_OUTHEAD){.name = "HDMI-A-1",
                           .enabled = 1,
                           .modes = MODES,
                           .mode_count = 5,
                           .current = 1,
                           .x = 2560,
                           .y = 0,
                           .scale = 1.5,
                           .transform = 0,
                           .adaptive_sync = 0};
}

static int parse(const char *json, CTUI_WM_OUTPUT_CFG *out, char *err,
                 size_t cap) {
  CTUI_WM_JSON *o = ctui_wm_json_parse(json, err, cap);
  int rc = o ? ctui_wm_output_cfg_parse(o, "X", out, err, cap) : -1;
  ctui_wm_json_free(o);
  return rc;
}

static void test_parse(void) {
  CTUI_WM_OUTPUT_CFG c;
  char err[256] = "";
  CTUI_TEST_ASSERT(parse("{ \"mode\": \"2560x1440@120\", \"x\": 0, \"y\": 50, "
                         "\"scale\": 1.5, \"transform\": \"flipped-90\", "
                         "\"adaptive_sync\": true }",
                         &c, err, sizeof err) == 0 &&
                       c.enabled && c.width == 2560 && c.height == 1440 &&
                       c.refresh == 120000 && c.has_pos && c.y == 50 &&
                       c.scale == 1.5 && c.transform == 5 &&
                       c.adaptive_sync == 1,
                   "every key read");
  CTUI_TEST_ASSERT(parse("{ \"mode\": \"1920x1080\" }", &c, err, sizeof err) ==
                           0 &&
                       c.refresh == 0 && !c.has_pos && c.scale == 0 &&
                       c.transform == -1 && c.adaptive_sync == -1,
                   "what's left out: as it is");
  CTUI_TEST_ASSERT(parse("{ \"enabled\": false }", &c, err, sizeof err) == 0 &&
                       !c.enabled,
                   "off");
  const char *bad[] = {
      "{ \"mode\": \"1920\" }", "{ \"mode\": \"1920x\" }",
      "{ \"mode\": \"axb\" }",  "{ \"mode\": \"1920x1080@\" }",
      "{ \"x\": 5 }",           "{ \"scale\": 0 }",
      "{ \"scale\": \"2\" }",   "{ \"transform\": \"45\" }",
      "{ \"enabled\": 1 }",     "{ \"modes\": \"1920x1080\" }"};
  int refused = 1;
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    int rc = parse(bad[i], &c, err, sizeof err);
    if (rc == 0) {
      printf("  taken: %s\n", bad[i]);
    }
    refused &= rc != 0;
  }
  CTUI_TEST_ASSERT(refused, "bad modes, half a position, scales, "
                            "transforms, unknown keys: refused");
  CTUI_TEST_ASSERT(ctui_wm_transform_parse("270") == 3 &&
                       strcmp(ctui_wm_transform_name(6), "flipped-180") == 0 &&
                       ctui_wm_transform_parse("upside") == -1,
                   "transforms both ways");

  const char *text = "{ \"screens\": { \"DP-1\": { \"zones\": {} } },\n"
                     "  \"outputs\": { \"DP-1\": { \"mode\": "
                     "\"2560x1440@120\" },\n"
                     "               \"eDP-1\": { \"enabled\": false } } }";
  CTUI_WM_CONFIG *cfg = ctui_wm_config_parse(text, "t", err, sizeof err);
  CTUI_TEST_ASSERT(cfg && cfg->output_count == 2 &&
                       strcmp(cfg->outputs[1].name, "eDP-1") == 0 &&
                       !cfg->outputs[1].enabled,
                   "the config's \"outputs\" read");
  ctui_wm_config_free(cfg);
  cfg = ctui_wm_config_parse("{ \"screens\": { \"DP-1\": { \"zones\": {} } },"
                             " \"outputs\": { \"DP-1\": { \"mode\": 5 } } }",
                             "t", err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "\"mode\""),
                   "a bad one refuses the config, naming the key");
  ctui_wm_config_free(cfg);
}

static void test_match(void) {
  CTUI_WM_OUTHEAD h = head();
  CTUI_TEST_ASSERT(ctui_wm_outman_match(&h, 2560, 1440, 120000) == 2,
                   "@120 is the listed 119.998");
  CTUI_TEST_ASSERT(ctui_wm_outman_match(&h, 2560, 1440, 144000) == 4 &&
                       ctui_wm_outman_match(&h, 2560, 1440, 100000) == -1,
                   "the nearest within 1 Hz, else none");
  CTUI_TEST_ASSERT(ctui_wm_outman_match(&h, 3840, 2160, 0) == 0 &&
                       ctui_wm_outman_match(&h, 2560, 1440, 0) == 4,
                   "no refresh: the preferred of that size, else the "
                   "fastest");
  CTUI_TEST_ASSERT(ctui_wm_outman_match(&h, 0, 0, 0) == 0 &&
                       ctui_wm_outman_match(&h, 1024, 768, 0) == -1,
                   "no size: the preferred mode; a size it lacks: none");
}

static void test_differs(void) {
  CTUI_WM_OUTHEAD h = head();
  CTUI_WM_OUTPUT_CFG c;
  ctui_wm_outman_state(&h, &c);
  CTUI_TEST_ASSERT(!ctui_wm_outman_differs(&h, &c) && c.width == 3840 &&
                       c.refresh == 240000 && c.has_pos && c.x == 2560,
                   "its own state changes nothing");
  CTUI_WM_OUTPUT_CFG want = {.name = "HDMI-A-1",
                             .enabled = 1,
                             .width = 3840,
                             .height = 2160,
                             .refresh = 240000,
                             .transform = -1,
                             .adaptive_sync = -1};
  CTUI_TEST_ASSERT(!ctui_wm_outman_differs(&h, &want),
                   "a config leaving things out: the same");
  want.scale = 2;
  CTUI_TEST_ASSERT(ctui_wm_outman_differs(&h, &want), "another scale");
  want.scale = 0;
  want.refresh = 60000;
  CTUI_TEST_ASSERT(ctui_wm_outman_differs(&h, &want), "another mode");
  want.refresh = 240000;
  want.enabled = 0;
  CTUI_TEST_ASSERT(ctui_wm_outman_differs(&h, &want), "off");
  h.enabled = 0;
  CTUI_TEST_ASSERT(!ctui_wm_outman_differs(&h, &want), "off and off");
  char t[64];
  ctui_wm_outman_mode_text(2560, 1440, 119998, t, sizeof t);
  char u[64];
  ctui_wm_outman_mode_text(3840, 2160, 240000, u, sizeof u);
  char v[64];
  ctui_wm_outman_mode_text(1280, 720, 0, v, sizeof v);
  CTUI_TEST_ASSERT(strcmp(t, "2560x1440@119.998") == 0 &&
                       strcmp(u, "3840x2160@240") == 0 &&
                       strcmp(v, "1280x720") == 0,
                   "modes as text, the fewest digits");
}

int main(void) {
  ctui_log_init(E_ALL);
  test_parse();
  test_match();
  test_differs();
  ctui_log_shutdown();
  return ctui_test_summary();
}
