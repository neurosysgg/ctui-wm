#ifndef CTUI_WM_JSON_H
#define CTUI_WM_JSON_H

#include <stddef.h>

/* A small JSON DOM parser for ctui-wm's hand-edited config. Accepts
 * standard JSON plus two concessions to humans: // line and block
 * comments anywhere whitespace is allowed, and trailing commas in
 * arrays/objects. Strings are decoded to UTF-8 (\uXXXX escapes and
 * surrogate pairs included). Object key order is preserved -- zones and
 * widgets are laid out in the order they're written. */

typedef enum {
  CTUI_WM_JSON_NULL,
  CTUI_WM_JSON_BOOL,
  CTUI_WM_JSON_NUMBER,
  CTUI_WM_JSON_STRING,
  CTUI_WM_JSON_ARRAY,
  CTUI_WM_JSON_OBJECT,
} CTUI_WM_JSON_TYPE;

typedef struct CTUI_WM_JSON CTUI_WM_JSON;
struct CTUI_WM_JSON {
  CTUI_WM_JSON_TYPE type;
  int boolean;
  double number;
  char *string;
  /* ARRAY: items[0..count). OBJECT: keys[i] -> items[i], in file order. */
  CTUI_WM_JSON *items;
  char **keys;
  int count;
};

/* parses text into a freshly allocated tree, or returns NULL and writes a
 * "line L, col C: what went wrong" message into err */
CTUI_WM_JSON *ctui_wm_json_parse(const char *text, char *err, size_t err_cap);
void ctui_wm_json_free(CTUI_WM_JSON *v);

/* object member lookup; NULL if v isn't an object or has no such key */
CTUI_WM_JSON *ctui_wm_json_get(const CTUI_WM_JSON *v, const char *key);

/* typed reads with a fallback for "missing or wrong type", so config
 * code can read optional settings in one line */
const char *ctui_wm_json_str(const CTUI_WM_JSON *v, const char *fallback);
double ctui_wm_json_num(const CTUI_WM_JSON *v, double fallback);
int ctui_wm_json_bool(const CTUI_WM_JSON *v, int fallback);

/* deep equality (object members compared in order); NULLs are equal to
 * each other only */
int ctui_wm_json_equal(const CTUI_WM_JSON *a, const CTUI_WM_JSON *b);

#endif
