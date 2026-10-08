#ifndef CTUI_WM_PHOTO_ICONS_H
#define CTUI_WM_PHOTO_ICONS_H

#include "look/paint.h"

/* ctui-photo's toolbox icons as role masks (paint.h), in the tools' order
 * (ui/photo_internal.h's PHOTO_TOOL): NULL past the last */
const CTUI_LOOK_MASK *ctui_wm_photo_icon(int tool);
/* the colour swatches' swap arrows, 8 x 8 */
const CTUI_LOOK_MASK *ctui_wm_photo_icon_swap(void);
int ctui_wm_photo_icons(void);

#endif
