#ifndef CTUI_WM_APP_PAGECTL_H
#define CTUI_WM_APP_PAGECTL_H

#include "markup/view.h"
#include "widgets/drawn.h"

#include "ctui.h"

#include <stdint.h>

/* A page's form controls drawn in the look (a markup view in ctui-web):
 * where controls are drawn (a look, in kitty) the view leaves their
 * edges blank and their text on the terminal's background, and each one
 * -- a button raised, a text field or a drop-down sunken, a check box, a
 * radio button, a bordered one-line box's frame (a badge, a tag: laid
 * out as a chip) -- is put under its text (widgets/drawn.h); elsewhere
 * the text as it is ("[ Go ]", ☐, three lines of box drawing). Where they
 * are drawn, so are the page's frames (markup.h): bordered boxes, tables
 * (raised round sunken cells), code blocks on a sunken field, rules
 * etched, alerts as message boxes with their icons, backgrounds as
 * panels (the look's face, a hue's tint), shadows raised, fieldsets as
 * group boxes. */

/* v drawn into self (as ctui_wm_markup_view_draw()), its controls under
 * their text through u, on paper (0xRRGGBB: the page's, around a check
 * box) */
void ctui_wm_pagectl_draw(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, CTUI_WM_DRAWN_UNDER *u,
                          uint32_t paper);

/* the look's control for a view's (CTUI_WM_MARKUP_CTL_* bits), on paper */
CTUI_WM_CONTROL ctui_wm_pagectl_control(int ctl, uint32_t paper);
/* the look's focus rectangle round a selected link's text in ink (95's
 * dotted one, at the cells' edges), on ground (CTUI_WM_CTL_TINT |
 * 0xRRGGBB: the paper, a panel) */
CTUI_WM_CONTROL ctui_wm_pagectl_focus(uint32_t ink, uint32_t ground);
/* the look's control for frame f's row on the layout's line (a box's
 * edges, a table's, a code block's field, an icon), on paper, a flat
 * line in ink (CTUI_WM_CTL_TINT | 0xRRGGBB; 0: the look's shadow), fill
 * inside (the same; 0: the paper) */
CTUI_WM_CONTROL ctui_wm_pagectl_frame(const CTUI_WM_MARKUP_FRAME *f, int line,
                                      uint32_t paper, uint32_t ink,
                                      uint32_t fill);
/* the colours a page's backgrounds are painted in, on paper, by their
 * CTUI_WM_CSS_PANEL_* (out: CTUI_WM_CSS_PANELS of them, CTUI_WM_CTL_TINT
 * | 0xRRGGBB, 0 none): the paper, the look's face and halfway to it, a
 * hue's colour (v's) faint on the paper; all 0 without a look */
void ctui_wm_pagectl_panels(const CTUI_WM_MARKUP_VIEW *v, uint32_t paper,
                            uint32_t *out);

#endif
