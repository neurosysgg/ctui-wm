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
  CTUI_JSON *object = ctui_json_parse(json, err, cap);
  int rc = object ? ctui_wm_output_cfg_parse(object, "X", out, err, cap) : -1;

  ctui_json_free(object);
  return rc;
}

static void test_parse(void) {
  CTUI_WM_OUTPUT_CFG output_cfg;
  char err[256] = "";

  CTUI_TEST_ASSERT(
      parse("{ \"mode\": \"2560x1440@120\", \"x\": 0, \"y\": 50, "
            "\"scale\": 1.5, \"transform\": \"flipped-90\", "
            "\"adaptive_sync\": true }",
            &output_cfg, err, sizeof err) == 0 &&
          output_cfg.enabled && output_cfg.width == 2560 &&
          output_cfg.height == 1440 && output_cfg.refresh == 120000 &&
          output_cfg.has_pos && output_cfg.y == 50 && output_cfg.scale == 1.5 &&
          output_cfg.transform == 5 && output_cfg.adaptive_sync == 1,
      "every key read");
  CTUI_TEST_ASSERT(
      parse("{ \"mode\": \"1920x1080\" }", &output_cfg, err, sizeof err) == 0 &&
          output_cfg.refresh == 0 && !output_cfg.has_pos &&
          output_cfg.scale == 0 && output_cfg.transform == -1 &&
          output_cfg.adaptive_sync == -1,
      "what's left out: as it is");
  CTUI_TEST_ASSERT(
      parse("{ \"enabled\": false }", &output_cfg, err, sizeof err) == 0 &&
          !output_cfg.enabled,
      "off");
  const char *bad[] = {
      "{ \"mode\": \"1920\" }", "{ \"mode\": \"1920x\" }",
      "{ \"mode\": \"axb\" }",  "{ \"mode\": \"1920x1080@\" }",
      "{ \"x\": 5 }",           "{ \"scale\": 0 }",
      "{ \"scale\": \"2\" }",   "{ \"transform\": \"45\" }",
      "{ \"enabled\": 1 }",     "{ \"modes\": \"1920x1080\" }"};
  int refused = 1;

  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    int rc = parse(bad[i], &output_cfg, err, sizeof err);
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
  CTUI_WM_CONFIG *config = ctui_wm_config_parse(text, "t", err, sizeof err);

  CTUI_TEST_ASSERT(config && config->output_count == 2 &&
                       strcmp(config->outputs[1].name, "eDP-1") == 0 &&
                       !config->outputs[1].enabled,
                   "the config's \"outputs\" read");
  ctui_wm_config_free(config);
  config =
      ctui_wm_config_parse("{ \"screens\": { \"DP-1\": { \"zones\": {} } },"
                           " \"outputs\": { \"DP-1\": { \"mode\": 5 } } }",
                           "t", err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "\"mode\""),
                   "a bad one refuses the config, naming the key");
  ctui_wm_config_free(config);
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
  CTUI_WM_OUTPUT_CFG config;
  ctui_wm_outman_state(&h, &config);
  CTUI_TEST_ASSERT(!ctui_wm_outman_differs(&h, &config) &&
                       config.width == 3840 && config.refresh == 240000 &&
                       config.has_pos && config.x == 2560,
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
  char text[64];
  ctui_wm_outman_mode_text(2560, 1440, 119998, text, sizeof text);
  char url[64];
  ctui_wm_outman_mode_text(3840, 2160, 240000, url, sizeof url);
  char value[64];

  ctui_wm_outman_mode_text(1280, 720, 0, value, sizeof value);
  CTUI_TEST_ASSERT(strcmp(text, "2560x1440@119.998") == 0 &&
                       strcmp(url, "3840x2160@240") == 0 &&
                       strcmp(value, "1280x720") == 0,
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
