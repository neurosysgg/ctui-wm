#ifndef CTUI_WM_KITTYCONF_H
#define CTUI_WM_KITTYCONF_H

#include <stddef.h>
#include <stdint.h>

/* kitty.conf lines checked by the kitty installed: its own config parser,
 * so exactly what that kitty accepts, no table of ours to go stale. A bad
 * value doesn't stop a kitty -- it opens its "errors in kitty.conf" window
 * where the zone's widget should be -- and an unknown name is ignored
 * with a line in its log, so the supervisor would never notice either. */

/* asks `kitty +runpy` (one call, ~50 ms) about lines ("name value", as in
 * kitty.conf; a zone's "kitty" option name=value becomes "name value").
 * why[i] gets NULL when lines[i] is fine, else kitty's complaint
 * (malloc'd: "Ignoring unknown config key: fnot_size", "Invalid cursor
 * shape: square allowed values are block, beam, underline"). 0, or -1
 * (logged, every why[i] NULL) when kitty couldn't be asked: nothing is
 * known then. */
int ctui_wm_kitty_conf_check(const char *const *lines, int total, char **why);

/* kitty.conf's theme as the installed kitty reads it (its includes too):
 * color0-15, then foreground and background (what a cell on the default
 * takes), 0xRRGGBB. For what paints cells without a kitty: ctui-host's
 * surfaces, an app's window of its own */
#define CTUI_WM_KITTY_COLOURS 18
#define CTUI_WM_KITTY_FG 16
#define CTUI_WM_KITTY_BG 17
/* asks `kitty +runpy` (~50 ms, 5 s at most): 0, or -1 (logged; pal left
 * alone) when there's no kitty or it said something else */
int ctui_wm_kitty_palette(uint32_t pal[CTUI_WM_KITTY_COLOURS]);
/* that script's output (`len` bytes: a "#rrggbb" line a colour) into pal: 0,
 * or -1 (pal left alone) unless it's CTUI_WM_KITTY_COLOURS such lines
 * exactly */
int ctui_wm_kitty_palette_parse(const char *out, size_t len,
                                uint32_t pal[CTUI_WM_KITTY_COLOURS]);

#endif
