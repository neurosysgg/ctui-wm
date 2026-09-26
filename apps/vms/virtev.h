#ifndef CTUI_WM_VMS_VIRTEV_H
#define CTUI_WM_VMS_VIRTEV_H

#include "ctui.h"

/* libvirt's event loop on ctui's: virEventRegisterImpl() with libvirt's
 * handles as ctui fd watches and its timeouts as ctui timers, so the
 * connection's socket, keepalives and domain events all run in
 * ctui_app_run()'s one select() -- no thread, no loop of libvirt's.
 *
 * Call after ctui_app_init() (watches and timers need an app) and before
 * the first virConnectOpen(). Every callback redraws (returns 1). */
void ctui_wm_vms_event_init(void);

/* runs the free callbacks still due and frees the slots: at exit, after
 * the last connection closed and before ctui_app_free() (which frees the
 * watches and timers under them) */
void ctui_wm_vms_event_free(void);

#endif
