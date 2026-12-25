#ifndef CTUI_WM_RWM_H
#define CTUI_WM_RWM_H

#include "base/config.h"

/* `ctui-wm wm`: ctui-wm as river's window manager (river 0.4's
 * river-window-management-v1: river draws, the WM decides). A Wayland
 * client of its own, the river plugin's `wm` slot, started by the
 * supervisor before any zone (river closes layer surfaces while no WM
 * has bound its layer shell) and restarted if it dies; river keeps every
 * window across that and hands them to the next WM.
 *
 * Policy (rules.h has the config side): a window fills its screen's
 * area -- the zone marked "windows": true, else what the layer surfaces
 * leave free -- on the output under the pointer; dialogs and fixed-size
 * windows float centered; fullscreen, maximize and minimize requests are
 * honoured; click focuses and raises; super+drag moves, super+right-drag
 * resizes (both float the window); keys from "wm" "keys".
 *
 * The supervisor gets the windows over the hub, as role "wm", in the
 * window store's event format (windows.h: {"ev":"window",...}), and
 * sends {"wm":"activate"|"toggle"|"minimize"|"close","id"} and
 * {"wm":"place","id","output","x","y","w","h"} back. Keys asking for the
 * launcher/clipboard become hub commands too.
 *
 * config_path is re-read on SIGHUP. Returns the exit status; 1 if river
 * isn't there or already has a WM. Logs through ctui's log, which the
 * caller has opened. */
int ctui_wm_rwm_main(const CTUI_WM_CONFIG *config, const char *config_path);

#endif
