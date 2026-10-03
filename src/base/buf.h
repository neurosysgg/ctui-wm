#ifndef CTUI_WM_BUF_H
#define CTUI_WM_BUF_H

#include <stddef.h>

/* A growable string: JSON written out (base/json.h), kitty commands, an
 * HTML element's attribute pool, a page's text as it's taken apart. */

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

#endif
