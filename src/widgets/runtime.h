#ifndef CTUI_WM_WIDGETS_RUNTIME_H
#define CTUI_WM_WIDGETS_RUNTIME_H

#include "json/json.h"

#include "ctui.h"

/* what every ctui-wm widget -- a built-in's or a plugin's -- can use from
 * the process it runs in (a zone, an overlay): setups after
 * ctui_app_init(), colour names from the config, word wrap, the graphics
 * tier. The zone process drives it (zone/zone.c); nothing here knows
 * about zones. */

/* a builder turns one content object ({"widget": "clock", ...settings})
 * into a heap-allocated widget. On failure it returns NULL and writes why
 * into err; the zone then shows that message instead of the widget. */
typedef CTUI_WIDGET *(*CTUI_WM_BUILDER)(const CTUI_JSON *settings, char *err,
                                        size_t err_cap);

/* queues setup(widget) to run once ctui_app_init() has reset the
 * registries -- for builders that need to register events/timers/fd
 * watches, which must happen after init, not while building */
void ctui_wm_after_init(CTUI_WIDGET *widget,
                        void (*setup)(CTUI_WIDGET *widget));

/* whether this process negotiated kitty graphics: zones only do when
 * their content has a plugin widget, overlays always try. A widget with a
 * kitty gfx_render sets it only then (a top-level one would fail init) */
int ctui_wm_zone_kitty(void);

/* "red", "cyan", "default", ... -> CTUI_COLOR_*; fallback if absent.
 * An unknown name also gives fallback, and ctui_wm_build() then fails
 * with it */
unsigned char ctui_wm_color(const CTUI_JSON *value, unsigned char fallback);

/* word wrap, one line per call: sets *line and *len to the next line of *cur_at
 * that fits width columns (breaking at \n, else at the last space that
 * fits) and advances *cur_at past it. Returns 0 once the text is used up. */
int ctui_wm_wrap(const char **cur_at, int width, const char **line,
                 size_t *len);

/* the zone process's side: sets what ctui_wm_zone_kitty() answers */
void ctui_wm_zone_kitty_set(int on);
/* the first unknown colour name ctui_wm_color() met since the last
 * clear, "" if none: a builder that met one fails with it */
const char *ctui_wm_color_bad(void);
void ctui_wm_color_bad_clear(void);
/* runs the queued setups (once, after ctui_app_init()), or drops them
 * (a tree that won't run: a failed build, `ctui-wm check`) */
void ctui_wm_widget_setups_run(void);
void ctui_wm_widget_setups_drop(void);

#endif
