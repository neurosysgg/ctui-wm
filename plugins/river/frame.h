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

#endif
