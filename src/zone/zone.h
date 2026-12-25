#ifndef CTUI_WM_ZONE_H
#define CTUI_WM_ZONE_H

#include "base/config.h"
#include "widgets/runtime.h"

#include "ctui.h"

/* the zone process: one ctui app filling one zone's kitty panel, its
 * widget tree built from the zone's "content". Also runs standalone in any
 * terminal (`ctui-wm zone DP-1/widgets`) for development. */

/* builds zone's widget tree, runs it until quit/EOF; returns an exit code */
int ctui_wm_zone_run(const CTUI_WM_CONFIG *config, const char *screen,
                     const char *zone, int verbosity);
/* the zone's surface as the supervisor made it (`--box=WxH@SCALE`):
 * logical px and the output's scale, so a bar in the look covers its
 * window to the pixel (zone.c's face); unset (standalone), it covers the
 * cells */
void ctui_wm_zone_set_box(int w, int h, double scale);
/* "WxH@SCALE" into the box; 0, or -1 if it isn't one */
int ctui_wm_zone_parse_box(const char *text);
/* an overlay's window as the supervisor made it (`--window=WxH@SCALE`,
 * super_overlay.c): logical px, 0 for an axis sized in cells; 0, or -1 if
 * `text` isn't one. Its frame's look edge ends where the window does
 * (widgets/frame.h). */
int ctui_wm_zone_parse_window(const char *text);
/* the zone drawn through ctui's link on fd (`--link=FD`: ctui-host's
 * surface, config.h's "renderer": "ctui") instead of a kitty's terminal:
 * its grid from the host, the look's colours as the link's defaults, no
 * kitty padding or background image (the bar is drawn under the cells).
 * Before ctui_wm_zone_run(); -1 = a terminal (the default) */
void ctui_wm_zone_set_link(int fd);

/* whether ctui_wm_zone_run() returned because of a SIGUSR2: the
 * supervisor re-exec'd into a new build and wants this zone process to
 * follow, in place (same pid and window: a tab strip keeps its tab) */
int ctui_wm_zone_reexec_wanted(void);

/* builds zone's widget tree without running it (`ctui-wm check`): 0, or
 * -1 with the error the zone would show written into err. Builders may
 * convert "art" images into the cache, nothing else. */
int ctui_wm_zone_check(const CTUI_WM_CONFIG *config, const char *screen,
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
int ctui_wm_shot_popup_run(const CTUI_WM_CONFIG *config, const char *file,
                           int verbosity);

int ctui_wm_widget_popup_run(const CTUI_WM_CONFIG *config, const char *screen,
                             const char *zone, int index, const char *named,
                             int verbosity);

/* the notification popup: a "notifications" widget in popup mode, alone
 * in the overlay os-panel the supervisor launched it in */
int ctui_wm_popup_run(const CTUI_WM_CONFIG *config, int verbosity);

/* the on-screen display: widgets/osdview.h alone in the overlay os-panel
 * the supervisor launched it in */
int ctui_wm_osd_run(const CTUI_WM_CONFIG *config, int verbosity);

/* the tray menu: widgets/menuview.h alone in the overlay os-panel the
 * supervisor launched it in */
int ctui_wm_menu_run(const CTUI_WM_CONFIG *config, int verbosity);

/* the clipboard popup (Meta+V): widgets/clipview.h in popup mode, alone in
 * the overlay os-panel the supervisor launched it in */
int ctui_wm_clippopup_run(const CTUI_WM_CONFIG *config, int verbosity);
/* the launcher popup (`ctui-wm launcher-popup`) */
int ctui_wm_launcher_popup_run(const CTUI_WM_CONFIG *config, int verbosity);
/* the prompt popup: the agents' questions (widgets/promptview.h) */
int ctui_wm_prompt_popup_run(const CTUI_WM_CONFIG *config, int verbosity);

/* the Alt+Tab window switcher (river): a "windowlist" of the windows the
 * WM is cycling through, alone in the overlay os-panel the supervisor
 * launched it in; colors from "wm" "switcher" */
int ctui_wm_switcher_popup_run(const CTUI_WM_CONFIG *config, int verbosity);
/* the zone layout editor's overlay on screen (widgets/layoutview.h) */
int ctui_wm_layout_editor_run(const CTUI_WM_CONFIG *config, const char *screen,
                              int verbosity);

/* --- the widget factory (zone/build.c, zone/builders.c) --- */

/* builds any content object by dispatching on its "widget" name; a name
 * no built-in widget has is a plugin's (plugins/NAME.so, its widget
 * slot: plugin.h) */
CTUI_WIDGET *ctui_wm_build(const CTUI_JSON *content, char *err, size_t err_cap);

#endif
