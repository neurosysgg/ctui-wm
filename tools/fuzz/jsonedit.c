/* ctui-settings' in-place config edits: parts = op, path (keys split by
 * '/', "[N]" items), value (JSON), the text. An edit that succeeds must
 * give JSON that parses (jsonedit checks its own tree too). */
#include "fuzz.h"

#include "base/json.h"
#include "base/jsonedit.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  char *part[4];
  fuzz_split(data, size, part, 4);
  const char *path[9];
  int n = 0;
  for (char *s = part[1], *tok; n < 8 && (tok = strsep(&s, "/"));) {
    path[n++] = tok;
  }
  path[n] = NULL;
  char err[256];
  CTUI_WM_JSON *v = ctui_wm_json_parse(part[2], err, sizeof err);
  const char *text = part[3];
  char *out = NULL;
  int op = part[0][0] & 3, at = part[0][0] ? (unsigned char)part[0][1] : 0;
  if (op == 0 && v) {
    out = ctui_wm_jsonedit_set(text, path, v, err, sizeof err);
  } else if (op == 1) {
    out = ctui_wm_jsonedit_remove(text, path, err, sizeof err);
  } else if (op == 2 && v) {
    out = ctui_wm_jsonedit_insert(text, path, at, v, err, sizeof err);
  } else if (op == 3) {
    out = ctui_wm_jsonedit_swap(text, path, at, err, sizeof err);
  }
  if (out) {
    CTUI_WM_JSON *back = ctui_wm_json_parse(out, err, sizeof err);
    FUZZ_CHECK(back, "edit %d gave broken JSON (%s):\n%s", op, err, out);
    ctui_wm_json_free(back);
    free(out);
  }
  ctui_wm_json_free(v);
  fuzz_free(part, 4);
  return 0;
}
