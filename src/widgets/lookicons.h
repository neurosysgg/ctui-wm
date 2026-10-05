#ifndef CTUI_WM_LOOKICONS_H
#define CTUI_WM_LOOKICONS_H

#include "look/look.h"

/* The look in this process (a zone, an app): ctui's drawn controls
 * (look/drawn.h) get it, their images go to ctui-wm's runtime dir (one
 * cache for every zone), and in a look a theme's small icon is scaled up
 * by whole factors (or its bigger sibling taken) instead of by kitty,
 * which blurs: ctui's icon hook (look/icon.h). NULL: no look -- the
 * widgets draw their glyphs as text, icons as they are. */
void ctui_wm_lookicons_set(const CTUI_LOOK *l);

#endif
