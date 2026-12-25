/* the JSON parser (config, the hub's lines, kitty's and swaymsg's
 * replies, weather): whatever parses writes back to JSON that parses, and
 * writing that again changes nothing (not the same tree as the input:
 * the writer turns invalid UTF-8 into U+FFFD); and the config on top */
#include "fuzz.h"

#include "base/config.h"
#include "json/json.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  char err[256];
  CTUI_JSON *value = ctui_json_parse(text, err, sizeof err);

  if (value) {
    CTUI_BUF buf = {0};
    ctui_json_write(&buf, value);
    CTUI_JSON *back = buf.s ? ctui_json_parse(buf.s, err, sizeof err) : NULL;
    CTUI_BUF second_buf = {0};

    if (back) {
      ctui_json_write(&second_buf, back);
    }

    FUZZ_CHECK(back, "what json_write wrote doesn't parse: %s", buf.s);
    FUZZ_CHECK(second_buf.s && !strcmp(buf.s, second_buf.s),
               "writing it again changed it: %s -> %s", buf.s, second_buf.s);
    ctui_json_free(back);
    free(second_buf.s);
    free(buf.s);
    ctui_json_free(value);
    CTUI_WM_CONFIG *config =
        ctui_wm_config_parse(text, "fuzz.json", err, sizeof err);

    if (config) {
      ctui_wm_config_free(config);
    }
  }

  free(text);
  return 0;
}
