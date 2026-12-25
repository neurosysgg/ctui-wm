#ifndef CTUI_WM_VIZ_H
#define CTUI_WM_VIZ_H

#include "vizview.h"
#include "json/json.h"

#include "ctui.h"

#include <stddef.h>

/* the viz plugin's widget slot: `"widget": "viz"` and its settings --
 * "mode": "bars" | "wave" | "meter", "fps" (1-120, 30), "range":
 * [floor, top] in dBFS (-60..0), "low"/"high": the gradient's
 * "#rrggbb", "bar_width"/"gap" (px, kitty), "peaks": false, "source": a
 * node.name (default: the default sink), "bg" (text tiers) */
CTUI_WIDGET *ctui_wm_viz_build(const CTUI_JSON *section, char *err, size_t cap);

/* the settings alone into `viz` (ctui_wm_viz_init()ed): 0, or -1 with why */
int ctui_wm_viz_parse(CTUI_WM_VIZ *viz, const CTUI_JSON *section, char *err,
                      size_t cap);

#endif
