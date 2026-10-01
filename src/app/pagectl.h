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
 * the text as it is ("[ Go ]", ☐, three lines of box drawing). */

/* v drawn into self (as ctui_wm_markup_view_draw()), its controls under
 * their text through u, on paper (0xRRGGBB: the page's, around a check
 * box) */
void ctui_wm_pagectl_draw(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, CTUI_WM_DRAWN_UNDER *u,
                          uint32_t paper);

/* the look's control for a view's (CTUI_WM_MARKUP_CTL_* bits), on paper */
CTUI_WM_CONTROL ctui_wm_pagectl_control(int ctl, uint32_t paper);

#endif
