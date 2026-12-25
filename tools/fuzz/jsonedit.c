/* ctui-settings' in-place config edits: parts = op, path (keys split by
 * '/', "[N]" items), value (JSON), the text. An edit that succeeds must
 * give JSON that parses (jsonedit checks its own tree too). */
#include "fuzz.h"

#include "base/jsonedit.h"
#include "json/json.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  char *part[4];
  fuzz_split(data, size, part, 4);
  const char *path[9];
  int count = 0;

  for (char *text = part[1], *tok; count < 8 && (tok = strsep(&text, "/"));) {
    path[count++] = tok;
  }

  path[count] = NULL;
  char err[256];
  CTUI_JSON *value = ctui_json_parse(part[2], err, sizeof err);
  const char *text = part[3];
  char *out = NULL;
  int op = part[0][0] & 3;
  int at = part[0][0] ? (unsigned char)part[0][1] : 0;

  if (op == 0 && value) {
    out = ctui_wm_jsonedit_set(text, path, value, err, sizeof err);
  }

  else if (op == 1) {
    out = ctui_wm_jsonedit_remove(text, path, err, sizeof err);
  }

  else if (op == 2 && value) {
    out = ctui_wm_jsonedit_insert(text, path, at, value, err, sizeof err);
  }

  else if (op == 3) {
    out = ctui_wm_jsonedit_swap(text, path, at, err, sizeof err);
  }

  if (out) {
    CTUI_JSON *back = ctui_json_parse(out, err, sizeof err);
    FUZZ_CHECK(back, "edit %d gave broken JSON (%s):\n%s", op, err, out);
    ctui_json_free(back);
    free(out);
  }

  ctui_json_free(value);
  fuzz_free(part, 4);
  return 0;
}
