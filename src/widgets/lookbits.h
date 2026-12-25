#ifndef CTUI_WM_LOOKBITS_H
#define CTUI_WM_LOOKBITS_H

#include "look/drawn.h"
#include "widgets/hover.h"

#include "ctui.h"

/* The pieces the popups' widgets draw in the look (look/drawn.h), each a
 * control under cols cells of self's row from col, put through u (between
 * the widget's ctui_drawn_under_begin() and _end()); each 0 (and nothing
 * drawn) without a look in kitty, so the caller draws its text-tier
 * colours instead. The text over them stays text, on the default
 * background, which shows the control. */

/* the look's accent bar (a selected row, a popup card's title): the
 * colour to write its text in (the look's accent_text), or NULL */
const unsigned char *ctui_wm_look_accent_bar(CTUI_DRAWN_UNDER *drawn_under,
                                             const CTUI_WIDGET *self, int row,
                                             int col, int cols);
/* an etched groove across the row (a separator): 1, or 0 */
int ctui_wm_look_groove(CTUI_DRAWN_UNDER *drawn_under, const CTUI_WIDGET *self,
                        int row, int col, int cols);
/* a sunken text field (an input line): 1, or 0 */
int ctui_wm_look_field(CTUI_DRAWN_UNDER *drawn_under, const CTUI_WIDGET *self,
                       int row, int col, int cols);
/* a raised button, flags CTUI_LOOK_CTL_* (FOCUSED: the default one's
 * dotted rectangle): 1, or 0 */
int ctui_wm_look_button(CTUI_DRAWN_UNDER *drawn_under, const CTUI_WIDGET *self,
                        int row, int col, int cols, unsigned flags);

/* ctui_drawn_end_chip() (a row's ✕ ⏏ ↻ … at its end), the chip raised
 * while the pointer is on it (h: the widget's hover) */
void ctui_wm_look_end_chip(const CTUI_WM_HOVER *h, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp, int row,
                           CTUI_LOOK_GLYPH glyph, const char *text,
                           unsigned char fg, unsigned char bg);

/* a list's scrollbar down rows cells of column col from row: total
 * entries, rows of them shown from first -- the look's (its thumb snapped
 * to quarter cells: a long list paints few pictures), else a line with a
 * heavy thumb. The mouse: ctui_scrollbar_mouse() (ctui's
 * widgets/scrollbar.h) over the same cells. */
void ctui_wm_look_scrollbar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                            int col, int rows, int total, int first,
                            unsigned char fg, unsigned char dim_fg,
                            unsigned char bg);
/* the same for a list whose entries aren't a row each (cards): span of
 * the total shown, the bar rows cells high */
void ctui_wm_look_scrollbar_span(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                                 int row, int col, int rows, int total,
                                 int span, int first, unsigned char fg,
                                 unsigned char dim_fg, unsigned char bg);

/* ctui_widget_puts_cut(), its text in rgb (a 24-bit fg over bg: on an
 * accent bar) when rgb isn't NULL; the columns written */
int ctui_wm_look_puts_cut(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                          int col, const char *text, int width,
                          unsigned char fg, unsigned char bg,
                          const unsigned char *rgb);

#endif
