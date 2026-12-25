#ifndef CTUI_WM_OUTPUTS_H
#define CTUI_WM_OUTPUTS_H

#include <poll.h>

/* the compositor's connected outputs and their logical (post-scale,
 * post-rotation) sizes -- what percentage zone rects resolve against and
 * what layer-shell margins are measured in */
typedef struct {
  char name[64];
  int width, height;
  double scale; /* device px per logical px */
  int x, y;     /* logical position in the compositor's layout */
} CTUI_WM_OUTPUT;

/* fills out[0..max) with every enabled output; returns the count, or -1
 * (logged) if the compositor couldn't be asked. Asks Wayland: wl_output
 * (v4, for the connector name) and xdg-output (the logical size), which
 * every layer-shell compositor has; `kscreen-doctor -j` (at most 3 s)
 * only if there's no Wayland connection. 0 when the compositor has no
 * outputs right now (all off, a VT switch). A screen's "size" in the
 * config skips this. */
int ctui_wm_outputs_query(CTUI_WM_OUTPUT *out, int max);

/* --- watching for hotplug: a Wayland connection of its own that notices
 * outputs appearing, disappearing or changing size --- */

typedef struct CTUI_WM_OUTPUTS_WATCH CTUI_WM_OUTPUTS_WATCH;

/* NULL (logged) if there's no compositor to watch */
CTUI_WM_OUTPUTS_WATCH *ctui_wm_outputs_watch_open(void);
void ctui_wm_outputs_watch_close(CTUI_WM_OUTPUTS_WATCH *w);
/* the main loop's side: one pollfd (0 if the connection is gone), then
 * handling it. dispatch returns 1 when the outputs (names, sizes, scales)
 * differ from what it last reported -- not for the ones there at open --,
 * and -1 (logged) once when the compositor has gone away; after that
 * prepare hands out no pollfd */
int ctui_wm_outputs_watch_prepare(CTUI_WM_OUTPUTS_WATCH *w,
                                  struct pollfd *poll_fds);
int ctui_wm_outputs_watch_dispatch(CTUI_WM_OUTPUTS_WATCH *w,
                                   const struct pollfd *poll_fds);

/* the outputs a watch knows about, like ctui_wm_outputs_query() */
int ctui_wm_outputs_watch_list(const CTUI_WM_OUTPUTS_WATCH *w,
                               CTUI_WM_OUTPUT *out, int max);

#endif
