#ifndef CTUI_WM_KITTYCONF_H
#define CTUI_WM_KITTYCONF_H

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
int ctui_wm_kitty_conf_check(const char *const *lines, int n, char **why);

#endif
