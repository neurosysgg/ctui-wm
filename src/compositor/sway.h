#ifndef CTUI_WM_SWAY_H
#define CTUI_WM_SWAY_H

#include "base/json.h"

/* What wlr-foreign-toplevel can't do on sway, over its IPC socket
 * ($SWAYSOCK, the i3 protocol): placing a window (ctrl+Enter in the
 * launcher). Blocking, briefly: sway answers at once, and each call gets
 * CTUI_WM_SWAY_TIMEOUT_MS. */

#define CTUI_WM_SWAY_TIMEOUT_MS 1000

/* the newest window (highest con id) in a GET_TREE reply whose app_id (or
 * X11 class) is app_id, preferring one titled title; -1 if none */
long ctui_wm_sway_find(const CTUI_WM_JSON *tree, const char *app_id,
                       const char *title);

/* output's top-left in a GET_OUTPUTS reply: 0, or -1 if it isn't there */
int ctui_wm_sway_output_origin(const CTUI_WM_JSON *outputs,
                               const char *output, int *x, int *y);

/* the RUN_COMMAND making con a floating w x h window at x/y (layout
 * coordinates) and focusing it */
void ctui_wm_sway_place_cmd(CTUI_WM_BUF *out, long con, int x, int y, int w,
                            int h);

/* moves the window app_id/title to x/y (logical px, relative to output's
 * top-left), sized w x h, and focuses it: 0, or -1 (logged) */
int ctui_wm_sway_place(const char *sock, const char *app_id,
                       const char *title, const char *output, int x, int y,
                       int w, int h);

#endif
