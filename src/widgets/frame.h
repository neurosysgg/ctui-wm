#ifndef CTUI_WM_FRAME_H
#define CTUI_WM_FRAME_H

#include "base/config.h"

#include "ctui.h"
#include "look/drawn.h"
#include "widgets/border.h"

/* The frame around an overlay (a notification popup, the OSD, the tray
 * menu, the keyboard and widget popups): the whole window filled with the
 * popup's bg, ctui's border widget around its edge, and the content inset
 * by CTUI_WM_FRAME_MARGIN. In kitty the border is ctui's pixel stroke
 * (ctui_border_kitty_gfx_render(): a line along the outer edge of the
 * border cells, so those cells read as padding); elsewhere the border
 * cells are just more bg. The supervisor sizes each popup this much larger
 * (config.h's CTUI_WM_POPUPS_CFG rows/cols). Drawn (a look, in kitty): 95's
 * raised window edge round the whole box instead, under its cells, the
 * face inside it. */

typedef struct {
  CTUI_BORDER border;
  CTUI_WIDGET border_widget;
  CTUI_WIDGET *content;
  unsigned char bg;
  int drawn;              /* the look's window edge, not the stroke */
  CTUI_DRAWN_UNDER under; /* its image */
} CTUI_WM_FRAME;

/* a frame around content: its stroke rgb (kitty) and rounded corners, bg
 * under the border and padding */
CTUI_WIDGET *ctui_wm_frame_wrap(CTUI_WIDGET *content,
                                const unsigned char rgb[3], int rounded,
                                unsigned char bg);

/* the frame's layout/render (set by ctui_wm_frame_wrap(); layout takes the
 * frame's box as given, the content gets it inset) */
void ctui_wm_frame_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_frame_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

#endif
