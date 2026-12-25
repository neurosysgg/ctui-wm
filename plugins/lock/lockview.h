#ifndef CTUI_WM_LOCKVIEW_H
#define CTUI_WM_LOCKVIEW_H

#include "ctui.h"

#include <stddef.h>
#include <time.h>

/* The lock screen (`ctui-wm lock`), one per output: a big clock (digits
 * and ':' out of block elements; anything else in its format is left
 * out), the date under it, and on the primary output the password field
 * with a status line (checking, wrong password, what PAM says) and caps
 * lock / the keyboard layout. Centred in whatever size it gets.
 *
 * Keys: typing fills the field (dots), backspace, ctrl+u / Esc clear it,
 * Enter submits. While an attempt is being checked keys are ignored.
 * What's typed is wiped (explicit_bzero) on submit, clear and wipe; the
 * owner keeps the struct in mlock()ed memory. */

enum {
  CTUI_WM_LOCKVIEW_REDRAW = 1,
  CTUI_WM_LOCKVIEW_SUBMIT = 2, /* input holds an attempt: check it */
};

typedef struct {
  unsigned char fg, bg, dim_fg, error_fg, warn_fg;
  const char *clock_format; /* strftime(); NULL = "%H:%M" */
  const char *date_format;  /* NULL = "%A, %d %B" */
  int primary;              /* shows the field */

  char input[256];
  int checking;
  int attempts;      /* wrong ones since the last unlock */
  char message[256]; /* PAM's words, or a wrong-password line */
  int caps;
  char layout[64];

  char clock[32], date[96]; /* formatted */
} CTUI_WM_LOCKVIEW;

CTUI_WM_LOCKVIEW ctui_wm_lockview_make(int primary);

/* formats the clock and date for now: 1 if they changed */
int ctui_wm_lockview_tick(CTUI_WM_LOCKVIEW *view, time_t now);
/* CTUI_WM_LOCKVIEW_* bits */
int ctui_wm_lockview_key(CTUI_WM_LOCKVIEW *view,
                         const CTUI_KEYPRESS_EVENT_DATA *keypress);
/* the attempt's answer: ok, else message (NULL = "wrong password") */
void ctui_wm_lockview_result(CTUI_WM_LOCKVIEW *view, int ok,
                             const char *message);
/* wipes what's typed */
void ctui_wm_lockview_wipe(CTUI_WM_LOCKVIEW *view);

/* the big clock's size for text within at most cols x rows: its scale
 * (block pixels per digit pixel, 0 = doesn't fit), width and height */
int ctui_wm_lockview_big_size(const char *text, int cols, int rows, int *w,
                              int *h);

void ctui_wm_lockview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

#endif
