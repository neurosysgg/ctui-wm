#ifndef CTUI_WM_BUS_H
#define CTUI_WM_BUS_H

#include <poll.h>
#include <systemd/sd-bus.h>

/* sd-bus glue: the session and system buses, driven from an existing
 * poll() loop instead of sd-bus's own event loop. Services (notify.h, ...)
 * put their objects on the buses this returns. */

/* the user's session bus ($DBUS_SESSION_BUS_ADDRESS, so a private
 * `dbus-run-session` bus works too); NULL (logged) if there's none */
sd_bus *ctui_wm_bus_open(void);

/* the system bus (NetworkManager, UPower, ...); NULL (logged) if there's
 * none. CTUI_WM_SYSTEM_BUS=session returns the session bus instead, so
 * fake system services (tools/nm_fake.py, ...) can run on a private
 * `dbus-run-session` bus. */
sd_bus *ctui_wm_bus_open_system(void);

/* fills pfd for poll() and lowers *timeout_ms (-1 = none) to sd-bus's
 * next deadline */
void ctui_wm_bus_prepare(sd_bus *bus, struct pollfd *pfd, long *timeout_ms);

/* processes everything sd-bus has queued; call after poll() returns,
 * ready or not (timeouts count too) */
void ctui_wm_bus_dispatch(sd_bus *bus);

/* flushes and closes */
void ctui_wm_bus_close(sd_bus *bus);

#endif
