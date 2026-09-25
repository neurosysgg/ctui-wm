#ifndef CTUI_WM_RWM_TITLEBAR_H
#define CTUI_WM_RWM_TITLEBAR_H

#include "ctui.h"

#include <stdint.h>

/* A window frame's title bar as one row of cells (rasterized by the WM
 * into a river decoration surface): the title on the left, then the
 * buttons, 3 cells each: " ─ " minimize, " □ " maximize (" ▣ " while it
 * fills its area), " ✕ " close. No compositor needed. */

typedef enum {
  CTUI_WM_RWM_PART_NONE,
  CTUI_WM_RWM_PART_TITLE,
  CTUI_WM_RWM_PART_MINIMIZE,
  CTUI_WM_RWM_PART_MAXIMIZE,
  CTUI_WM_RWM_PART_CLOSE,
} CTUI_WM_RWM_PART;

/* which buttons a bar has */
#define CTUI_WM_RWM_BTN_MINIMIZE 1u
#define CTUI_WM_RWM_BTN_MAXIMIZE 2u
#define CTUI_WM_RWM_BTN_CLOSE 4u
#define CTUI_WM_RWM_BTN_ALL 7u

typedef struct {
  const char *title;
  unsigned buttons;
  int maximized;
  uint8_t bg[3];          /* the frame's colour (its border's) */
  CTUI_WM_RWM_PART hover; /* drawn lit */
} CTUI_WM_RWM_TITLEBAR;

/* the part under column col of a cols-wide bar */
CTUI_WM_RWM_PART ctui_wm_rwm_titlebar_hit(int cols, unsigned buttons,
                                          int col);
/* fills row 0 of s (s->cols wide) */
void ctui_wm_rwm_titlebar_render(CTUI_SCREEN *s,
                                 const CTUI_WM_RWM_TITLEBAR *bar);

#endif
