#ifndef CTUI_WM_RWM_TITLEBAR_H
#define CTUI_WM_RWM_TITLEBAR_H

#include "ctui.h"
#include "look/look.h"

#include <stdint.h>

/* A window frame's title bar as one row of cells (rasterized by the WM
 * into a river decoration surface): macOS-style traffic lights on the
 * left, close (red), minimize (yellow), maximize (green), then the title.
 * A light is a filled circle over 2 blank cells (3 with the gap after
 * it), painted in pixels by the WM from ctui_wm_rwm_titlebar_light() --
 * a font's "●" came out too small to hit. Under the pointer they show
 * what they do (× − +, all three at once); on a window without the focus
 * they're grey, and a button the window doesn't have is dim and part of
 * the title. No compositor needed. With a look, the bar is the look's
 * caption instead (caption.h): the title alone in the cells, the buttons
 * painted by the WM. */

typedef enum {
  CTUI_WM_RWM_PART_NONE,
  CTUI_WM_RWM_PART_TITLE,
  CTUI_WM_RWM_PART_MINIMIZE,
  CTUI_WM_RWM_PART_MAXIMIZE,
  CTUI_WM_RWM_PART_CLOSE,
  CTUI_WM_RWM_PART_ICON, /* a look's caption: the app icon (the window menu) */
} CTUI_WM_RWM_PART;

/* which buttons a bar has */
#define CTUI_WM_RWM_BTN_MINIMIZE 1u
#define CTUI_WM_RWM_BTN_MAXIMIZE 2u
#define CTUI_WM_RWM_BTN_CLOSE 4u
#define CTUI_WM_RWM_BTN_ALL 7u

typedef struct {
  const char *title;
  unsigned buttons;
  int active;             /* the focused window: coloured lights */
  uint8_t bg[3];          /* the frame's colour (its border's) */
  CTUI_WM_RWM_PART hover; /* drawn lit */
  /* the look's caption (caption.h) instead of the lights; NULL = none */
  const CTUI_LOOK *look;
  int maximized;            /* a tiled window: restore, not maximize */
  const char *icon;         /* a look's caption: the app's PNG, NULL none */
  CTUI_WM_RWM_PART pressed; /* held down, drawn sunk while under hover */
} CTUI_WM_RWM_TITLEBAR;

/* the part under column col of a cols-wide bar */
CTUI_WM_RWM_PART ctui_wm_rwm_titlebar_hit(int cols, unsigned buttons, int col);
/* light i (0 close, 1 minimize, 2 maximize) of bar: the first of its
 * CTUI_WM_RWM_LIGHT_CELLS cells, its colour, and the sign on it (0, or
 * 'x', '-', '+' under the pointer) */
#define CTUI_WM_RWM_LIGHTS 3
#define CTUI_WM_RWM_LIGHT_CELLS 2
typedef struct {
  int col;
  uint8_t rgb[3];
  char sign;
} CTUI_WM_RWM_LIGHT;
void ctui_wm_rwm_titlebar_light(const CTUI_WM_RWM_TITLEBAR *bar, int i,
                                CTUI_WM_RWM_LIGHT *out);

/* fills row 0 of `screen` (screen->cols wide), the lights' cells blank; with
 * a look, only the title, from column 0, in the caption's colours */
void ctui_wm_rwm_titlebar_render(CTUI_SCREEN *screen,
                                 const CTUI_WM_RWM_TITLEBAR *bar);

#endif
