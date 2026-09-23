#ifndef CTUI_WM_ZONE_H
#define CTUI_WM_ZONE_H

#include "config.h"

#include "ctui.h"

/* the zone process: one ctui app filling one zone's kitty panel, its
 * widget tree built from the zone's "content". Also runs standalone in any
 * terminal (`ctui-wm zone DP-1/widgets`) for development. */

/* builds zone's widget tree, runs it until quit/EOF; returns an exit code */
int ctui_wm_zone_run(const CTUI_WM_CONFIG *cfg, const char *screen,
                     const char *zone, int verbosity);

/* the notification popup: a "notifications" widget in popup mode, alone
 * in the overlay os-panel the supervisor launched it in */
int ctui_wm_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity);

/* the on-screen display: widgets/osdview.h alone in the overlay os-panel
 * the supervisor launched it in */
int ctui_wm_osd_run(const CTUI_WM_CONFIG *cfg, int verbosity);

/* the tray menu: widgets/menuview.h alone in the overlay os-panel the
 * supervisor launched it in */
int ctui_wm_menu_run(const CTUI_WM_CONFIG *cfg, int verbosity);

/* the clipboard popup (Meta+V): widgets/clipview.h in popup mode, alone in
 * the overlay os-panel the supervisor launched it in */
int ctui_wm_clippopup_run(const CTUI_WM_CONFIG *cfg, int verbosity);
/* the launcher popup (`ctui-wm launcher-popup`) */
int ctui_wm_launcher_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity);

/* --- widget factory, used by zone.c and the per-widget builders --- */

/* a builder turns one content object ({"widget": "clock", ...settings})
 * into a heap-allocated widget. On failure it returns NULL and writes why
 * into err; the zone then shows that message instead of the widget. */
typedef CTUI_WIDGET *(*CTUI_WM_BUILDER)(const CTUI_WM_JSON *settings,
                                        char *err, size_t err_cap);

/* builds any content object by dispatching on its "widget" name */
CTUI_WIDGET *ctui_wm_build(const CTUI_WM_JSON *content, char *err,
                           size_t err_cap);

/* queues setup(widget) to run once ctui_app_init() has reset the
 * registries -- for builders that need to register events/timers/fd
 * watches, which must happen after init, not while building */
void ctui_wm_after_init(CTUI_WIDGET *widget,
                        void (*setup)(CTUI_WIDGET *widget));

/* "red", "cyan", "default", ... -> CTUI_COLOR_*; fallback if absent or
 * unknown */
unsigned char ctui_wm_color(const CTUI_WM_JSON *v, unsigned char fallback);

/* word wrap, one line per call: sets *line and *len to the next line of *p
 * that fits width columns (breaking at \n, else at the last space that
 * fits) and advances *p past it. Returns 0 once the text is used up. */
int ctui_wm_wrap(const char **p, int width, const char **line, size_t *len);

#endif
