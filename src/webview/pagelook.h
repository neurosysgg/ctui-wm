#ifndef CTUI_WM_APP_PAGELOOK_H
#define CTUI_WM_APP_PAGELOOK_H

#include "look/look.h"
#include "markup/markup.h"

#include "ctui.h"

/* A markup view's colours from the config's "look" (the page view's in
 * ctui-web and ctui-feeds): the page is the look's sunken field (groove)
 * with its text, links and headings the accent lightened to read on it,
 * bullets and quote bars the accent, code on the face, the selected link
 * white-on-accent like a selection; truecolor cells. Pure. */

/* the roles for `look` into roles (a markup view's .roles) */
void ctui_wm_pagelook_roles(const CTUI_LOOK *look,
                            CTUI_CELL roles[CMARKUP_ROLES]);

/* a truecolor cell: fg over bg, 0xRRGGBB each */
CTUI_CELL ctui_wm_pagelook_cell(uint32_t fg, uint32_t bg, int attr);

/* `role` of `look` as 0xRRGGBB; a mix of two: a toward b by pct (0-100) */
uint32_t ctui_wm_pagelook_rgb(const CTUI_LOOK *look, int role);
uint32_t ctui_wm_pagelook_mix(uint32_t a, uint32_t b, int pct);

#endif
