#ifndef CTUI_WM_PLASMA_H
#define CTUI_WM_PLASMA_H

#include "base/bus.h"

/* Standing in for plasmashell while it isn't running (its unit stopped or
 * masked, HISTORY.md phase 7). KDE keeps calling plasmashell's bus name,
 * org.kde.plasmashell: kded6 the OSD (osd.c puts /org/kde/osdService on
 * our connection), KWin a lone Meta press (/PlasmaShell
 * activateLauncherMenu). And two of plasmashell's global shortcuts go
 * dead without it: the launcher's ("activate application launcher",
 * Alt+F1) and klipper's clipboard popup ("show-on-mouse-pos", Meta+V).
 * While we hold the name, we register those two actions with kglobalaccel
 * under plasmashell's component, so they keep whatever keys the user gave
 * them in System Settings, and run ours instead. Nothing in KDE's config
 * changes: plasmashell coming back just takes them over again.
 *
 * The name is plasmashell's own, which it claims as a unique KDBusService
 * without replacing anyone: holding it when plasmashell starts would make
 * the new plasmashell think it's already running. So we only want the
 * name while plasmashell's systemd unit is down, and let go the moment
 * the unit starts activating (before plasmashell runs). Without systemd
 * on the bus (a private test bus) we simply queue for it. */

typedef enum {
  CTUI_WM_PLASMA_NONE,
  CTUI_WM_PLASMA_LAUNCHER,  /* toggle the launcher popup */
  CTUI_WM_PLASMA_CLIPBOARD, /* toggle the clipboard popup */
} CTUI_WM_PLASMA_ACTION;

/* a shortcut we take over: plasmashell's action name -> ours */
#define CTUI_WM_PLASMA_LAUNCHER_ACTION "activate application launcher"
#define CTUI_WM_PLASMA_CLIPBOARD_ACTION "show-on-mouse-pos"

/* a second press of the same action within this many ms is dropped: Meta
 * may reach us twice, as KWin's activateLauncherMenu and as kglobalaccel's
 * shortcut, and one toggle would undo the other */
#define CTUI_WM_PLASMA_REPEAT_MS 300

typedef struct {
  /* which shortcuts to take over (ctui_wm_plasma_set()) */
  int launcher, clipboard;
  /* called for every press that counts */
  void (*action)(CTUI_WM_PLASMA_ACTION action, void *userdata);
  void *userdata;
  long last_ms[3]; /* per action: its last press, monotonic ms */
  /* set by ctui_wm_plasma_bus() */
  sd_bus *bus;
  sd_bus_slot *slots[8];
  char unit_path[256]; /* plasmashell's systemd unit, "" = no systemd */
  char unit_state[32]; /* its last ActiveState */
  int want_name;       /* 1 while we hold or queue for org.kde.plasmashell */
  int have_name;       /* 1 while we hold it */
  int held[3];         /* per action: registered with kglobalaccel */
} CTUI_WM_PLASMA;

void ctui_wm_plasma_init(CTUI_WM_PLASMA *plasma);

/* which of plasmashell's shortcuts to take over; (un)registers them right
 * away while we hold the name */
void ctui_wm_plasma_set(CTUI_WM_PLASMA *plasma, int launcher, int clipboard);

/* a press of a kglobalaccel shortcut (component, action) or a Meta
 * (activateLauncherMenu: "plasmashell", CTUI_WM_PLASMA_LAUNCHER_ACTION) at
 * now_ms -> what to do: NONE for someone else's, one not taken over, or a
 * repeat. Doesn't call the action callback (the bus side does). */
CTUI_WM_PLASMA_ACTION ctui_wm_plasma_pressed(CTUI_WM_PLASMA *plasma,
                                             const char *component,
                                             const char *action, long now_ms);

/* exports /PlasmaShell and starts following plasmashell's unit to know
 * when to (un)claim org.kde.plasmashell. 0 on success. */
int ctui_wm_plasma_bus(CTUI_WM_PLASMA *plasma, sd_bus *bus);

/* gives the shortcuts back and drops the name/object/matches (if any) */
void ctui_wm_plasma_free(CTUI_WM_PLASMA *plasma);

#endif
