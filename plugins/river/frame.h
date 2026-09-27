#ifndef CTUI_WM_RWM_FRAME_H
#define CTUI_WM_RWM_FRAME_H

#include "titlebar.h"

#include <stdint.h>
#include <wayland-client.h>

struct river_window_v1;

/* Window frames for windows using server-side decorations: a title bar
 * (titlebar.c's cells, rasterized) as a river decoration above the
 * window, and an invisible ring below it that takes edge drags for
 * resizing. The WM's own wl_pointer drives them: presses and clicks go
 * back to the WM through the callbacks, which act on them in the next
 * manage sequence. */

typedef struct CTUI_WM_RWM_FRAMES CTUI_WM_RWM_FRAMES;
typedef struct CTUI_WM_RWM_FRAME CTUI_WM_RWM_FRAME;

typedef struct {
  /* a left press: on the title (part TITLE, double = a double click) or
   * the ring (part NONE, edges: river_window_v1's edge bits) */
  void (*press)(void *ctx, void *win, CTUI_WM_RWM_PART part, uint32_t edges,
                int double_click);
  /* a button released where it was pressed */
  void (*click)(void *ctx, void *win, CTUI_WM_RWM_PART part);
  /* a right press on the title bar, x/y from the bar's top left (logical
   * px); NULL = none */
  void (*menu)(void *ctx, void *win, double x, double y);
} CTUI_WM_RWM_FRAME_CB;

/* the font: kitty's (family, points) unless given; NULL if no font */
CTUI_WM_RWM_FRAMES *ctui_wm_rwm_frames_new(struct wl_display *display,
                                           const CTUI_WM_RWM_FRAME_CB *cb,
                                           void *ctx);
void ctui_wm_rwm_frames_free(CTUI_WM_RWM_FRAMES *f);
/* offered every registry global; binds the ones frames need */
void ctui_wm_rwm_frames_global(CTUI_WM_RWM_FRAMES *f,
                               struct wl_registry *reg, uint32_t name,
                               const char *iface, uint32_t version);
/* frames can be drawn (the globals they need are there) */
int ctui_wm_rwm_frames_ready(const CTUI_WM_RWM_FRAMES *f);
/* the title bar's height, logical px */
int ctui_wm_rwm_frames_title_h(const CTUI_WM_RWM_FRAMES *f);

/* win: the window's river object; user: handed to the callbacks */
CTUI_WM_RWM_FRAME *ctui_wm_rwm_frame_new(CTUI_WM_RWM_FRAMES *f,
                                         struct river_window_v1 *win,
                                         void *user);
void ctui_wm_rwm_frame_free(CTUI_WM_RWM_FRAME *fr);
/* in a render sequence: the frame around a w x h window with a border
 * px wide, looking like bar (show 0: none) */
void ctui_wm_rwm_frame_render(CTUI_WM_RWM_FRAME *fr, int show, int w, int h,
                              int border, const CTUI_WM_RWM_TITLEBAR *bar);

/* The box a Super+middle drag sweeps (rwm_seat.c): a tint with an outline in
 * rgb, drawn as the WM's own shell surfaces. NULL without the viewporter
 * and single-pixel buffers (the sweep still works, unseen) */
typedef struct CTUI_WM_RWM_SWEEP CTUI_WM_RWM_SWEEP;
struct river_window_manager_v1;

CTUI_WM_RWM_SWEEP *ctui_wm_rwm_sweep_new(CTUI_WM_RWM_FRAMES *f,
                                         struct river_window_manager_v1 *wm,
                                         const uint8_t rgb[3], int line);
void ctui_wm_rwm_sweep_free(CTUI_WM_RWM_SWEEP *s);
/* in a render sequence: the box at x, y (layout px), on top */
void ctui_wm_rwm_sweep_render(CTUI_WM_RWM_SWEEP *s, int x, int y, int w,
                              int h);

#endif
