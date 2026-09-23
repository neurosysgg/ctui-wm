#ifndef CTUI_WM_OUTPUTS_H
#define CTUI_WM_OUTPUTS_H

/* the compositor's connected outputs and their logical (post-scale,
 * post-rotation) sizes -- what percentage zone rects resolve against and
 * what layer-shell margins are measured in */
typedef struct {
  char name[64];
  int width, height;
  double scale; /* device px per logical px */
} CTUI_WM_OUTPUT;

/* fills out[0..max) with every enabled output; returns the count, or -1
 * (logged) if the compositor couldn't be asked. KDE-only for now: reads
 * `kscreen-doctor -j`. A screen's "size" in the config skips this. */
int ctui_wm_outputs_query(CTUI_WM_OUTPUT *out, int max);

#endif
