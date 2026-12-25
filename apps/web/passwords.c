/* Where ctui-web's saved logins come from (passwords.h). */
#include "passwords.h"

#include "json/buf.h"
#include "json/json.h"

#include <stdio.h>
#include <string.h>

int ctui_wm_web_pass_from(const char *json, char *out, size_t cap) {
  char err[128];
  CTUI_JSON *root = json ? ctui_json_parse(json, err, sizeof err) : NULL;
  const char *from =
      root ? ctui_json_str(ctui_json_get(root, "from"), NULL) : NULL;
  int ok = from && *from && strcmp(from, "off") != 0 &&
           (size_t)snprintf(out, cap, "%s", from) < cap;

  ctui_json_free(root);
  return ok;
}

int ctui_wm_web_pass_sources(const char *from, const char *home,
                             char roots[][4096], int max) {
  static const struct {
    const char *name, *dirs[2];
  } KNOWN[] = {
      {"zen", {".config/zen", ".zen"}},
      {"firefox", {".mozilla/firefox", ".config/mozilla/firefox"}},
  };
  int count = 0;

  for (size_t i = 0; i < sizeof KNOWN / sizeof *KNOWN; i++) {
    if (!strcmp(from, KNOWN[i].name)) {
      for (int k = 0; k < 2 && count < max && home; k++) {
        snprintf(roots[count++], 4096, "%s/%s", home, KNOWN[i].dirs[k]);
      }

      return count;
    }
  }

  if (max < 1) {
    return 0;
  }

  if (!strncmp(from, "~/", 2)) {
    if (!home) {
      return 0;
    }

    snprintf(roots[0], 4096, "%s/%s", home, from + 2);
  }

  else {
    snprintf(roots[0], 4096, "%s", from);
  }

  return 1;
}

int ctui_wm_web_pass_open(const CTUI_WM_PASS_OPS *ops, const char *from,
                          const char *home, char *used, size_t cap, char *err,
                          size_t err_cap) {
  char roots[2][4096];
  int count = ctui_wm_web_pass_sources(from, home, roots, 2);

  if (!count) {
    snprintf(err, err_cap, "%s: no home to look under", from);
    return -1;
  }

  for (int i = 0; i < count; i++) {
    if (ops->open(roots[i], err, err_cap) == 0) {
      snprintf(used, cap, "%s", roots[i]);
      return 0;
    }
  }

  return -1;
}

char *ctui_wm_web_pass_text(const char *from) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\n  \"from\": \"");

  for (const char *c = from; *c; c++) {
    if (*c == '"' || *c == '\\') {
      ctui_buf_printf(&buf, "\\%c", *c);
    }

    else if ((unsigned char)*c < 0x20) {
      ctui_buf_printf(&buf, "\\u%04x", (unsigned char)*c);
    }

    else {
      ctui_buf_printf(&buf, "%c", *c);
    }
  }

  ctui_buf_printf(&buf, "\"\n}\n");
  return buf.s;
}
