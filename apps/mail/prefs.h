#ifndef CTUI_WM_MAIL_PREFS_H
#define CTUI_WM_MAIL_PREFS_H

#include <stddef.h>

/* A Mozilla prefs.js (or user.js): `user_pref("name", value);` statements
 * (pref() and sticky_pref() too), value a string, an integer, true or
 * false; comments as in JavaScript, and #. A statement that doesn't parse is
 * skipped (counted), the way Mozilla's own parser recovers. */
typedef struct {
  char *name;
  char *value; /* a string's text (escapes decoded, UTF-8), an integer's
                * digits, "true", "false" */
} CTUI_WM_PREF;

typedef struct {
  CTUI_WM_PREF *v;
  int n, cap;
  int bad; /* statements skipped */
} CTUI_WM_PREFS;

/* text's statements into `prefs` (zeroed first): 0, or -1 out of memory */
int ctui_wm_prefs_parse(const char *text, CTUI_WM_PREFS *prefs);
void ctui_wm_prefs_free(CTUI_WM_PREFS *prefs);

/* name's value (the last one set wins), or NULL */
const char *ctui_wm_prefs_get(const CTUI_WM_PREFS *prefs, const char *name);
/* printf-style name */
const char *ctui_wm_prefs_getf(const CTUI_WM_PREFS *prefs, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
/* an integer's value, or fallback (missing, or not an integer) */
int ctui_wm_prefs_int(const char *value, int fallback);

#endif
