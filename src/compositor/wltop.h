#ifndef CTUI_WM_WLTOP_H
#define CTUI_WM_WLTOP_H

#include "compositor/windows.h"

/* The wlroots backend of the window list (windows.h): a client of
 * wlr-foreign-toplevel-management-v1 on a Wayland connection of its own,
 * run on the supervisor's poll(). Toplevels with a parent (dialogs) are
 * left out, like KWin's skipTaskbar ones. The protocol has no pids and
 * no desktops: windows get pid 0 and no desktop list (= on every desktop),
 * the store no current desktop. Toplevels get ids "wlr-1", "wlr-2", ...
 *
 * Placement goes through the compositor's IPC: sway's ($SWAYSOCK, see
 * sway.h); elsewhere it's refused (logged). */

/* connects and makes itself `windows`'s backend: 0. -1 (logged, `windows`
 * untouched) if there's no compositor or it lacks the protocol -- KWin, for
 * one. */
int ctui_wm_wltop_open(CTUI_WM_WINDOWS *windows);

#endif
