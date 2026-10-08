#ifndef CTUI_WM_LOOKBITS_H
#define CTUI_WM_LOOKBITS_H

#include "look/drawn.h"

#include "ctui.h"

/* The pieces the popups' widgets draw in the look (look/drawn.h), each a
 * control under cols cells of self's row from col, put through u (between
 * the widget's ctui_drawn_under_begin() and _end()); each 0 (and nothing
 * drawn) without a look in kitty, so the caller draws its text-tier
 * colours instead. The text over them stays text, on the default
 * background, which shows the control. */

/* the look's accent bar (a selected row, a popup card's title): the
 * colour to write its text in (the look's accent_text), or NULL */
const unsigned char *ctui_wm_look_accent_bar(CTUI_DRAWN_UNDER *u,
                                             const CTUI_WIDGET *self, int row,
                                             int col, int cols);
/* an etched groove across the row (a separator): 1, or 0 */
int ctui_wm_look_groove(CTUI_DRAWN_UNDER *u, const CTUI_WIDGET *self, int row,
                        int col, int cols);
/* a sunken text field (an input line): 1, or 0 */
int ctui_wm_look_field(CTUI_DRAWN_UNDER *u, const CTUI_WIDGET *self, int row,
                       int col, int cols);
/* a raised button, flags CTUI_LOOK_CTL_* (FOCUSED: the default one's
 * dotted rectangle): 1, or 0 */
int ctui_wm_look_button(CTUI_DRAWN_UNDER *u, const CTUI_WIDGET *self, int row,
                        int col, int cols, unsigned flags);

/* ctui_widget_puts_cut(), its text in rgb (a 24-bit fg over bg: on an
 * accent bar) when rgb isn't NULL; the columns written */
int ctui_wm_look_puts_cut(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                          int col, const char *s, int width, unsigned char fg,
                          unsigned char bg, const unsigned char *rgb);

#endif
