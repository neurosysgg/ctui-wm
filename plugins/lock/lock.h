#ifndef CTUI_WM_LOCK_H
#define CTUI_WM_LOCK_H

#include "base/config.h"

/* `ctui-wm lock`: the lock screen, a Wayland client of its own that
 * locks the session through ext-session-lock-v1 and draws ctui widgets
 * (widgets/lockview.h) with raster.h into shared memory buffers, a lock
 * surface per output (hotplugged ones too). The password is checked by
 * PAM in a child (lockauth.h); the right one unlocks and exits 0. Once
 * the compositor has locked, a newline is written to ready_fd (>= 0)
 * and it is closed. Without the PAM service nothing is locked (exit 2);
 * without ext-session-lock (KWin) or when the compositor refuses (another
 * locker), exit 1. If it dies or its connection breaks, the compositor
 * keeps the session locked: run it again to unlock.
 *
 * With preview it is an ordinary window instead, which checks the
 * password (when PAM's service is installed) but locks nothing: how the
 * look and PAM get tried out, on any compositor. Returns the exit
 * status. Logs through ctui's log, which the caller has opened. Reached
 * through the lock plugin's `lock` slot (plugin.h). */
int ctui_wm_lock_main(const CTUI_WM_CONFIG *config, int preview, int ready_fd);

#endif
