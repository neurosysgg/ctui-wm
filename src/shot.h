#ifndef CTUI_WM_SHOT_H
#define CTUI_WM_SHOT_H

#include "base/config.h"
#include "compositor/outputs.h"

#include <stddef.h>
#include <time.h>

/* Screenshots: the capture itself is delegated -- a "select" program
 * prints the area ("X,Y WxH" in the compositor's logical layout, slurp's
 * format) and a "capture" program writes it to a PNG (grim) -- and the
 * result is shown by the shot plugin (plugins/shot) in a popup laid
 * exactly over the captured area, so the popup looks like the screen
 * itself with a toolbar on it.
 *
 * The flow: `ctui-wm screenshot` or the WM's key (super+shift+s) ->
 * {"cmd":"screenshot","action":"take"} -> the supervisor runs `ctui-wm
 * shot-capture` (below; select, capture, tell the hub) -> "captured" ->
 * the supervisor opens `ctui-wm shot-popup FILE` over the area; the
 * popup saves/deletes files itself and asks the supervisor to copy (it
 * owns the clipboard). */

typedef struct {
  char dir[4096];     /* where shots are saved, ~ expanded */
  char name[256];     /* strftime() pattern for a file name */
  int autosave;       /* save every shot as it's taken */
  char select[1024];  /* sh -c; prints "X,Y WxH" */
  char capture[1024]; /* sh -c; $GEOMETRY ("X,Y WxH"), $FILE */
} CTUI_WM_SHOT_CFG;

/* the top-level "screenshot" object (NULL: all defaults) */
void ctui_wm_shot_settings(const CTUI_JSON *section, CTUI_WM_SHOT_CFG *out);

/* "X,Y WxH" -> numbers; 0, or -1 if it isn't one */
int ctui_wm_shot_geometry(const char *text, int *x, int *y, int *w, int *h);

/* the output holding the area's top-left corner, and the area on it
 * (output-relative, cropped to it); its index, or -1 if none has it */
int ctui_wm_shot_locate(const CTUI_WM_OUTPUT *outs, int count, int x, int y,
                        int w, int h, int *local_x, int *local_y, int *local_w,
                        int *line_h);

/* where the next shot saves: dir/strftime(name) */
void ctui_wm_shot_path(const CTUI_WM_SHOT_CFG *config, time_t when, char *out,
                       size_t cap);

/* the capture file every shot goes through first:
 * $XDG_RUNTIME_DIR/ctui-wm/shot.png */
void ctui_wm_shot_tmp(char *out, size_t cap);

/* `ctui-wm shot-capture`: select, capture, tell the supervisor's hub
 * ("captured" with the file and where, or "failed"); the exit status */
int ctui_wm_shot_capture_main(const CTUI_WM_CONFIG *config);

#endif
