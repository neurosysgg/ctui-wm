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
/* whether ctui_wm_zone_run() returned because of a SIGUSR2: the
 * supervisor re-exec'd into a new build and wants this zone process to
 * follow, in place (same pid and window: a tab strip keeps its tab) */
int ctui_wm_zone_reexec_wanted(void);

/* builds zone's widget tree without running it (`ctui-wm check`): 0, or
 * -1 with the error the zone would show written into err. Builders may
 * convert "art" images into the cache, nothing else. */
int ctui_wm_zone_check(const CTUI_WM_CONFIG *cfg, const char *screen,
                       const char *zone, char *err, size_t err_cap);

/* a widget popup: the index-th content object of screen/zone (see
 * ctui_wm_content_nth()), built alone in the overlay os-panel the
 * supervisor launched it in -- the full form of a one-row widget that was
 * clicked. Or, with named "NAME=ARG" (index unused), a widget that isn't
 * in the config: {"widget": NAME, "arg": ARG} (the lights' popup, "wiz",
 * opened from a brightness row) */
/* a screenshot's popup (shot.h): the shot plugin's "shot" widget on
 * file, alone and unframed -- its panel lies exactly over the captured
 * area */
int ctui_wm_shot_popup_run(const CTUI_WM_CONFIG *cfg, const char *file,
                           int verbosity);

int ctui_wm_widget_popup_run(const CTUI_WM_CONFIG *cfg, const char *screen,
                             const char *zone, int index, const char *named,
                             int verbosity);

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
/* the prompt popup: the agents' questions (widgets/promptview.h) */
int ctui_wm_prompt_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity);

/* the Alt+Tab window switcher (river): a "windowlist" of the windows the
 * WM is cycling through, alone in the overlay os-panel the supervisor
 * launched it in; colors from "wm" "switcher" */
int ctui_wm_switcher_popup_run(const CTUI_WM_CONFIG *cfg, int verbosity);
/* the zone layout editor's overlay on screen (widgets/layoutview.h) */
int ctui_wm_layout_editor_run(const CTUI_WM_CONFIG *cfg, const char *screen,
                              int verbosity);

/* --- widget factory, used by zone.c and the per-widget builders --- */

/* a builder turns one content object ({"widget": "clock", ...settings})
 * into a heap-allocated widget. On failure it returns NULL and writes why
 * into err; the zone then shows that message instead of the widget. */
typedef CTUI_WIDGET *(*CTUI_WM_BUILDER)(const CTUI_WM_JSON *settings,
                                        char *err, size_t err_cap);

/* builds any content object by dispatching on its "widget" name; a name
 * no built-in widget has is a plugin's (plugins/NAME.so, its widget
 * slot: plugin.h) */
CTUI_WIDGET *ctui_wm_build(const CTUI_WM_JSON *content, char *err,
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
unsigned char ctui_wm_color(const CTUI_WM_JSON *v, unsigned char fallback);

/* word wrap, one line per call: sets *line and *len to the next line of *p
 * that fits width columns (breaking at \n, else at the last space that
 * fits) and advances *p past it. Returns 0 once the text is used up. */
int ctui_wm_wrap(const char **p, int width, const char **line, size_t *len);

#endif
