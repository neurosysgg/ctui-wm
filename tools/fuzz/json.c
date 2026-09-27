/* the JSON parser (config, the hub's lines, kitty's and swaymsg's
 * replies, weather): whatever parses writes back to JSON that parses, and
 * writing that again changes nothing (not the same tree as the input:
 * the writer turns invalid UTF-8 into U+FFFD); and the config on top */
#include "fuzz.h"

#include "base/config.h"
#include "base/json.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  char err[256];
  CTUI_WM_JSON *v = ctui_wm_json_parse(text, err, sizeof err);
  if (v) {
    CTUI_WM_BUF b = {0};
    ctui_wm_json_write(&b, v);
    CTUI_WM_JSON *back = b.s ? ctui_wm_json_parse(b.s, err, sizeof err) : NULL;
    CTUI_WM_BUF b2 = {0};
    if (back) {
      ctui_wm_json_write(&b2, back);
    }
    FUZZ_CHECK(back, "what json_write wrote doesn't parse: %s", b.s);
    FUZZ_CHECK(b2.s && !strcmp(b.s, b2.s),
               "writing it again changed it: %s -> %s", b.s, b2.s);
    ctui_wm_json_free(back);
    free(b2.s);
    free(b.s);
    ctui_wm_json_free(v);
    CTUI_WM_CONFIG *cfg = ctui_wm_config_parse(text, "fuzz.json", err,
                                               sizeof err);
    if (cfg) {
      ctui_wm_config_free(cfg);
    }
  }
  free(text);
  return 0;
}
