#ifndef CTUI_WM_KWIN_H
#define CTUI_WM_KWIN_H

#include "json.h"

#include <systemd/sd-bus.h>

/* The KWin bridge, run by the supervisor: what windows exist, which one
 * is active, and a way to activate/minimize/close them. Wayland's
 * foreign-toplevel protocols are privileged on KWin, so this goes through
 * KWin scripting instead: the supervisor writes a small script
 * (ctui_wm_kwin_script()), loads it over org.kde.KWin /Scripting, and the
 * script reports window events by calling back into the supervisor's
 * org.ctuiwm.KWin object with callDBus().
 *
 * A KWin script can't export methods of its own, so commands travel the
 * other way as a long poll: the script calls Poll(), and the supervisor
 * holds the reply until it has a command for it (or for
 * CTUI_WM_KWIN_POLL_MS, an empty reply that just keeps the chain alive --
 * KWin gives up on a call after 25s and never calls back).
 *
 * Like notify.h/tray.h, the store is plain data (the tests feed it script
 * events directly); ctui_wm_kwin_bus() connects it to KWin. Zones get the
 * windows as JSON from the hub. */

#define CTUI_WM_KWIN_POLL_MS 20000
#define CTUI_WM_KWIN_QUEUE 16

typedef struct {
  char *id;      /* KWin's internalId, "{uuid}" */
  char *caption;
  char *cls;     /* resourceClass */
  char *app;     /* desktopFileName (may be "") */
  char *output;  /* connector name ("DP-1") */
  char *icon_path; /* the PNG to show (icons.h), set by the supervisor */
  char **desktops; /* virtual desktop ids; none = on all desktops */
  int desktop_count;
  int minimized;
  int pid;
  unsigned seq; /* order of arrival: later windows have higher ones */
} CTUI_WM_WINDOW;

typedef struct CTUI_WM_KWIN CTUI_WM_KWIN;
struct CTUI_WM_KWIN {
  CTUI_WM_WINDOW *windows; /* in the order KWin first reported them */
  int count, cap;
  /* the last taskbar window that was active (focus moving to a zone
   * doesn't clear it), and the current virtual desktop id */
  char *active, *desktop;
  unsigned next_seq; /* the seq the next new window gets */
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_KWIN *k, void *userdata);
  void *userdata;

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
};

void ctui_wm_kwin_init(CTUI_WM_KWIN *k);
/* unloads the script and drops the object (if on a bus), the windows and
 * any queued commands, silently */
void ctui_wm_kwin_free(CTUI_WM_KWIN *k);

/* applies one event from the script: {"ev":"reset"}, {"ev":"window",
 * "id",...fields} (add or update), {"ev":"remove","id"}, {"ev":"active",
 * "id"} or {"ev":"desktop","id"}. Calls changed and returns 1 if it
 * changed anything, 0 otherwise (unknown/malformed events included). */
int ctui_wm_kwin_event(CTUI_WM_KWIN *k, const CTUI_WM_JSON *ev);

/* the window with id, or NULL */
CTUI_WM_WINDOW *ctui_wm_kwin_find(CTUI_WM_KWIN *k, const char *id);

/* the state as one JSON object for the hub: {"windows":[{"id","caption",
 * "class","app","output","desktops":[...],"minimized"},...],"active",
 * "desktop"} */
void ctui_wm_kwin_json(const CTUI_WM_KWIN *k, CTUI_WM_BUF *out);

/* the bridge script, calling back to bus name service */
void ctui_wm_kwin_script(CTUI_WM_BUF *out, const char *service);

/* exports the object, writes the script into dir and (re)loads it into
 * KWin, asynchronously. 0 if the object is up; KWin not being there (a
 * private bus) is only logged, and the store just stays empty. */
int ctui_wm_kwin_bus(CTUI_WM_KWIN *k, sd_bus *bus, const char *dir);

/* asks the script to act on window id: action is "activate", "toggle"
 * (activate, or minimize if it's the active one already), "minimize" or
 * "close". -1 for an unknown window/action or a full queue. */
int ctui_wm_kwin_command(CTUI_WM_KWIN *k, const char *action,
                         const char *id);

/* asks the script to move window id to x/y (logical px, relative to
 * output's top-left) and resize it to w x h, unmaximized, and activate
 * it. -1 for an unknown window or a full queue. */
int ctui_wm_kwin_place(CTUI_WM_KWIN *k, const char *id, const char *output,
                       int x, int y, int w, int h);

/* ms until the pending Poll() has to be answered (-1: none pending), and
 * answering it once that's due */
long ctui_wm_kwin_next_ms(const CTUI_WM_KWIN *k, long now_ms);
void ctui_wm_kwin_tick(CTUI_WM_KWIN *k, long now_ms);

#endif
