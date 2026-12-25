#ifndef CTUI_WM_RWM_CAPTION_H
#define CTUI_WM_RWM_CAPTION_H

#include "titlebar.h"

#include "look/look.h"

#include <stdint.h>

/* A title bar in the look ("wm": {"frames": "look"}): 95's caption, laid
 * out in the bar buffer's own pixels. A solid bar (the accent on the
 * focused window, the look's disabled grey on the others), the title on
 * it, close / minimize / maximize (restore on a tiled window) as the
 * look's raised buttons at the left in macOS's order (the user's call),
 * a margin apart: as tall as the bar less 2 margins, 2 px wider than
 * tall; the title after them. A button the window
 * lacks is drawn greyed and takes no clicks, as 95's. The same layout
 * draws (frame.c) and hit-tests, so the two never disagree. */

typedef struct {
  int x, y, w, h;
} CTUI_WM_RWM_RECT;

/* close, minimize, maximize, left to right */
#define CTUI_WM_RWM_CAPTION_BUTTONS 3

typedef struct {
  CTUI_WM_RWM_RECT title; /* where the title's cells go */
  CTUI_WM_RWM_RECT button[CTUI_WM_RWM_CAPTION_BUTTONS];
  CTUI_WM_RWM_RECT icon; /* the app's icon, before the title (w 0: none) */
} CTUI_WM_RWM_CAPTION;

/* the caption of a w x h px bar at scale120 (120 = 1.0): the margins
 * scale with it, whole pixels; a bar too narrow for its buttons gets none
 * (w 0) and is all title. icon: the app icon's side in px (0: none),
 * centred between the buttons and the title, a margin either side */
void ctui_wm_rwm_caption_layout(int w, int h, int scale120, int icon,
                                CTUI_WM_RWM_CAPTION *out);

/* button i's part (CTUI_WM_RWM_PART_MINIMIZE, ...) and its flag in a
 * bar's buttons (CTUI_WM_RWM_BTN_MINIMIZE, ...) */
CTUI_WM_RWM_PART ctui_wm_rwm_caption_part(int i);
unsigned ctui_wm_rwm_caption_flag(int i);

/* the part under px (x, y) of a caption: a button the window has (in
 * buttons), the icon, else TITLE anywhere else on the bar, NONE off it or
 * on a button it lacks */
CTUI_WM_RWM_PART ctui_wm_rwm_caption_hit(const CTUI_WM_RWM_CAPTION *caption,
                                         int w, int h, unsigned buttons, int x,
                                         int y);

/* A side of the look's frame round a w x h window (logical px), b px wide
 * under a t px caption, at scale120: one raised box of the whole frame
 * (fw x fh device px) drawn piece by piece. The top is the bar's (the
 * caption inside it); left and right are one row the viewport stretches,
 * the bottom carries both corners. */
enum { CTUI_WM_RWM_SIDE_LEFT, CTUI_WM_RWM_SIDE_RIGHT, CTUI_WM_RWM_SIDE_BOTTOM };

typedef struct {
  int x, y;   /* where it sits, from the window's top left (logical) */
  int lw, lh; /* its size (logical) */
  int pw, ph; /* its buffer (device px) */
  int ox, oy; /* the part of the frame it shows (device px) */
  int fw, fh; /* the whole frame (device px) */
} CTUI_WM_RWM_SIDE;

void ctui_wm_rwm_frame_side(int side, int w, int h, int border, int title_h,
                            int scale120, CTUI_WM_RWM_SIDE *out);

/* the bar's colour and its title's in `look` */
void ctui_wm_rwm_caption_colors(const CTUI_LOOK *look, int active,
                                uint8_t bg[3], uint8_t fg[3]);

#endif
