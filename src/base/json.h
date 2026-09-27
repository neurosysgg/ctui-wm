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
  /* where the value was in the parsed text: bytes [start, end) (so a
   * value can be replaced in the text without touching the comments and
   * layout around it); 0, 0 for a tree built by hand */
  size_t start, end;
  /* an object member's: where its "key" began (jsonedit.h deletes a
   * member from there) */
  size_t key_start;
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
/* a number as an integer: truncated toward zero and clamped to the
 * type's range, where a plain cast of an out-of-range double is
 * undefined ("lines": 1e20 in a config, a peer's pid) */
int ctui_wm_json_int(const CTUI_WM_JSON *v, int fallback);
unsigned ctui_wm_json_uint(const CTUI_WM_JSON *v, unsigned fallback);
long long ctui_wm_json_llong(const CTUI_WM_JSON *v, long long fallback);

/* deep equality (object members compared in order); NULLs are equal to
 * each other only */
int ctui_wm_json_equal(const CTUI_WM_JSON *a, const CTUI_WM_JSON *b);

/* --- writing: a growable string plus JSON string quoting --- */

typedef struct {
  char *s; /* NUL-terminated once anything was added; free() when done */
  size_t len, cap;
} CTUI_WM_BUF;

void ctui_wm_buf_add(CTUI_WM_BUF *b, const char *s, size_t n);
/* b's text into out (cap bytes) if it fits whole: a command cut short
 * would be broken JSON, so one that doesn't fit leaves out "" (logged).
 * Frees b either way; 1 if copied. */
int ctui_wm_buf_move(CTUI_WM_BUF *b, char *out, size_t cap);
/* formats straight into b: no argument may point into b itself */
void ctui_wm_buf_printf(CTUI_WM_BUF *b, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* appends s as a JSON string literal, ASCII-only (non-ASCII as \u
 * escapes, like kitten @ itself sends), so no byte of it can be mistaken
 * for framing -- neither kitty's ESC-based one nor a newline-per-message
 * stream */
void ctui_wm_json_quote(CTUI_WM_BUF *b, const char *s);
/* a NULL-terminated list as a JSON array of strings */
void ctui_wm_json_quote_list(CTUI_WM_BUF *b, const char *const *list);
/* appends v as JSON (strings quoted as above; NULL writes null): what
 * ctui_wm_json_parse() reads back into an equal tree */
void ctui_wm_json_write(CTUI_WM_BUF *b, const CTUI_WM_JSON *v);

#endif
