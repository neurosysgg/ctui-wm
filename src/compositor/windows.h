#ifndef CTUI_WM_WINDOWS_H
#define CTUI_WM_WINDOWS_H

#include "json/json.h"

#include <poll.h>

/* The window list, run by the supervisor: what taskbar windows exist,
 * which one is active, and a way to activate/minimize/close/place them.
 * The store is plain data (the tests feed it events directly); a backend
 * fills it and carries out the commands:
 *   - kwin.h: a KWin script over DBus (KWin keeps foreign-toplevel
 *     protocols to itself)
 *   - wltop.h: wlr-foreign-toplevel-management-v1, which every wlroots
 *     compositor offers (sway, labwc, Hyprland, niri, ...). No pids and
 *     no desktops there; placement goes through the compositor's own IPC
 *     where there is one (sway.h).
 * Zones get the windows as JSON from the hub. */

typedef struct {
  char *id; /* backend-made: KWin's internalId "{uuid}", "wlr-N" */
  char *caption;
  char *cls;       /* resourceClass (KWin), the app_id (wlr) */
  char *app;       /* desktop file name (may be "") */
  char *output;    /* connector name ("DP-1") */
  char *icon_path; /* the PNG to show (icons.h), set by the supervisor */
  char *wm_icon;   /* the icon_path river's WM was last told (NULL: none) */
  char **desktops; /* virtual desktop ids; none = on all desktops */
  int desktop_count;
  int minimized;
  int pid;      /* 0 = unknown */
  unsigned seq; /* order of arrival: later windows have higher ones */
} CTUI_WM_WINDOW;

typedef struct CTUI_WM_WINDOWS CTUI_WM_WINDOWS;

/* what a backend does for the store; every entry but name and close may
 * be NULL */
typedef struct {
  const char *name;
  /* action is "activate", "toggle" (activate, or minimize if it's the
   * active one already), "minimize" or "close"; -1 if it can't */
  int (*command)(void *impl, const char *action, const char *id);
  /* move window id to x/y (logical px, relative to output's top-left),
   * resize it to w x h, unmaximized, and activate it; -1 if it can't */
  int (*place)(void *impl, const char *id, const char *output, int x, int y,
               int w, int h);
  /* ms until tick wants to run (-1: never), and running it */
  long (*next_ms)(void *impl, long now_ms);
  void (*tick)(void *impl, long now_ms);
  /* one pollfd for the main loop (0: none), and handling it */
  int (*prepare)(void *impl, struct pollfd *polls);
  void (*dispatch)(void *impl, const struct pollfd *polls);
  void (*close)(void *impl);
} CTUI_WM_WINDOWS_BACKEND;

struct CTUI_WM_WINDOWS {
  CTUI_WM_WINDOW *windows; /* in the order they were first reported */
  int count, cap;
  /* the last taskbar window that was active (focus moving to a zone
   * doesn't clear it), and the current virtual desktop id */
  char *active, *desktop;
  /* the terminal zone (one at most, config.c): "SCREEN/ZONE" (NULL: none
   * reported), whether the keyboard went there after the active window
   * (a window becoming active ends that; its strip reports it), its active
   * tab's title, its tabs as a JSON array (ctui_wm_mux_summary()) and the
   * icon the supervisor gives it */
  char *term_zone, *term_title, *term_tabs, *term_icon;
  int term_focused;
  /* the backend says a layer surface (a zone, a bar, a popup) has the
   * keyboard: {"ev":"keyboard","id":"layer"|"window"} (river's WM) */
  int layer_focus;
  unsigned next_seq; /* the seq the next new window gets */
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_WINDOWS *windows, void *userdata);
  void *userdata;
  /* set by a backend's open */
  const CTUI_WM_WINDOWS_BACKEND *backend;
  void *impl;
};

void ctui_wm_windows_init(CTUI_WM_WINDOWS *windows);
/* closes the backend (if any) and drops the windows */
void ctui_wm_windows_free(CTUI_WM_WINDOWS *windows);

/* --- filling the store: each calls changed and returns 1 if it changed
 * anything --- */

/* forgets every window and the active one */
int ctui_wm_windows_reset(CTUI_WM_WINDOWS *windows);
/* adds window src->id, or updates it: every field but id, icon_path,
 * wm_icon and
 * seq is copied (NULL strings count as "") */
int ctui_wm_windows_set(CTUI_WM_WINDOWS *windows, const CTUI_WM_WINDOW *src);
int ctui_wm_windows_remove(CTUI_WM_WINDOWS *windows, const char *id);
int ctui_wm_windows_set_active(CTUI_WM_WINDOWS *windows, const char *id);
int ctui_wm_windows_set_desktop(CTUI_WM_WINDOWS *windows, const char *id);
/* the terminal zone's state from its strip: zone "SCREEN/ZONE", tabs a
 * JSON array (kept as text), title its active tab's; focused 1 takes the
 * focus from the active window. 0 gives it back only while no layer
 * surface has the keyboard (layer_focus): the keyboard moving on from the
 * terminal to a bar or a popup leaves the terminal the focused one, a
 * window becoming active (set_active) always ends it. NULL zone forgets
 * it all. */
int ctui_wm_windows_set_terminal(CTUI_WM_WINDOWS *windows, const char *zone,
                                 const char *title, const char *tabs,
                                 int focused);

/* the same as one JSON event (the KWin script's): {"ev":"reset"},
 * {"ev":"window","id",...fields} (add or update), {"ev":"remove","id"},
 * {"ev":"active","id"}, {"ev":"desktop","id"} or {"ev":"keyboard","id":
 * "layer"|"window"} (layer_focus). Unknown or malformed
 * events are no change. */
int ctui_wm_windows_event(CTUI_WM_WINDOWS *windows, const CTUI_JSON *event);

/* the window with id, or NULL */
CTUI_WM_WINDOW *ctui_wm_windows_find(CTUI_WM_WINDOWS *windows, const char *id);

/* the state as one JSON object for the hub: {"windows":[{"id","caption",
 * "class","app","output","icon_path","desktops":[...],"minimized"},...],
 * "active","desktop"}, and with a terminal zone "terminal":{"zone",
 * "focused","title","icon_path","tabs":[...]}. "active" is "" while the
 * terminal has the focus. */
void ctui_wm_windows_json(const CTUI_WM_WINDOWS *windows, CTUI_BUF *out);

/* the same snapshot for just the windows ids names (n of them), in that
 * order (unknown ids left out), with active as the active one: the Alt+Tab
 * switcher's list. CTUI_WM_WINDOWS_TERMINAL stands for the terminal zone,
 * listed like a window (class "kitty", its active tab's title). */
#define CTUI_WM_WINDOWS_TERMINAL "terminal"

void ctui_wm_windows_json_pick(const CTUI_WM_WINDOWS *windows, char *const *ids,
                               int total, const char *active, CTUI_BUF *out);

/* --- the backend's side, -1 (logged) without one that can --- */

int ctui_wm_windows_command(CTUI_WM_WINDOWS *windows, const char *action,
                            const char *id);
int ctui_wm_windows_place(CTUI_WM_WINDOWS *windows, const char *id,
                          const char *output, int x, int y, int w, int h);
long ctui_wm_windows_next_ms(const CTUI_WM_WINDOWS *windows, long now_ms);
void ctui_wm_windows_tick(CTUI_WM_WINDOWS *windows, long now_ms);
int ctui_wm_windows_prepare(CTUI_WM_WINDOWS *windows, struct pollfd *poll_fds);
void ctui_wm_windows_dispatch(CTUI_WM_WINDOWS *windows,
                              const struct pollfd *poll_fds);

#endif
