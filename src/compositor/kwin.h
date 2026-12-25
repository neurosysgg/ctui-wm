#ifndef CTUI_WM_KWIN_H
#define CTUI_WM_KWIN_H

#include "base/bus.h"
#include "compositor/windows.h"

/* The KWin backend of the window list (windows.h). Wayland's
 * foreign-toplevel protocols are privileged on KWin, so this goes through
 * KWin scripting instead: the supervisor writes a small script
 * (ctui_wm_kwin_script()), loads it over org.kde.KWin /Scripting, and the
 * script reports window events by calling back into the supervisor's
 * org.ctuiwm.KWin object with callDBus(); they go into the store as
 * ctui_wm_windows_event()s.
 *
 * A KWin script can't export methods of its own, so commands travel the
 * other way as a long poll: the script calls Poll(), and the supervisor
 * holds the reply until it has a command for it (or for
 * CTUI_WM_KWIN_POLL_MS, an empty reply that just keeps the chain alive --
 * KWin gives up on a call after 25s and never calls back). */

#define CTUI_WM_KWIN_POLL_MS 20000
#define CTUI_WM_KWIN_QUEUE 16

typedef struct CTUI_WM_KWIN CTUI_WM_KWIN;
struct CTUI_WM_KWIN {
  CTUI_WM_WINDOWS *ws;
  /* set by ctui_wm_kwin_bus() */
  sd_bus *bus;
  sd_bus_slot *slot;
  char script_path[4096 + 32];
  int loaded; /* KWin accepted and started the script */
  /* the script's pending Poll() and when it arrived */
  sd_bus_message *poll;
  long poll_since_ms;
  /* commands (JSON lines) waiting for a Poll() */
  char *queue[CTUI_WM_KWIN_QUEUE];
  int queued;
  /* org.kde.KWin's unique name, the only caller we take */
  char *owner;
};

/* makes `kwin` `windows`'s backend, queueing commands; closing `windows`
 * zeroes kwin. `kwin`'s storage has to outlive that: bus replies still in
 * flight find it zeroed and bail (the supervisor keeps one for good). */
void ctui_wm_kwin_attach(CTUI_WM_KWIN *kwin, CTUI_WM_WINDOWS *windows);

/* the bridge script, calling back to bus name service */
void ctui_wm_kwin_script(CTUI_BUF *out, const char *service);

/* exports the object, writes the script into dir and (re)loads it into
 * KWin, asynchronously. 0 if the object is up; KWin not being there (a
 * private bus) is only logged, and the store just stays empty. */
int ctui_wm_kwin_bus(CTUI_WM_KWIN *kwin, sd_bus *bus, const char *dir);

#endif
