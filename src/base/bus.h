#ifndef CTUI_WM_BUS_H
#define CTUI_WM_BUS_H

#include <poll.h>

/* sd-bus glue: the session and system buses, driven from an existing
 * poll() loop instead of sd-bus's own event loop. Services (notify.h, ...)
 * put their objects on the buses this returns.
 *
 * sd-bus comes from libsystemd, or with `make BUS=basu` (CTUI_WM_BASU)
 * from basu: the same API without systemd, for distros without it.
 * Everything includes sd-bus through here. */

#ifdef CTUI_WM_BASU
#include <basu/sd-bus.h>

/* basu predates it (systemd 246): the message isn't wiped when freed */
static inline int sd_bus_message_sensitive(sd_bus_message *m) {
  (void)m;
  return 0;
}
#else
#include <systemd/sd-bus.h>
#endif

/* the user's session bus ($DBUS_SESSION_BUS_ADDRESS, so a private
 * `dbus-run-session` bus works too); NULL (logged) if there's none */
sd_bus *ctui_wm_bus_open(void);

/* the system bus (NetworkManager, UPower, ...); NULL (logged) if there's
 * none. CTUI_WM_SYSTEM_BUS=session returns the session bus instead, so
 * fake system services (tools/nm_fake.py, ...) can run on a private
 * `dbus-run-session` bus. */
sd_bus *ctui_wm_bus_open_system(void);

/* fills `poll_fds` for poll() and lowers *timeout_ms (-1 = none) to sd-bus's
 * next deadline */
void ctui_wm_bus_prepare(sd_bus *bus, struct pollfd *poll_fds,
                         long *timeout_ms);

/* processes everything sd-bus has queued; call after poll() returns,
 * ready or not (timeouts count too) */
void ctui_wm_bus_dispatch(sd_bus *bus);

/* the login session's id (logind): this process's, or, a systemd user
 * service being in none, the user's graphical one. *id is malloc'd.
 * sd-login with libsystemd; with basu, logind over `system` (so a fake on
 * CTUI_WM_SYSTEM_BUS=session answers too). 0, or <0 if there's none. */
int ctui_wm_bus_login_session(sd_bus *system, char **id);

/* flushes and closes */
void ctui_wm_bus_close(sd_bus *bus);

#endif
