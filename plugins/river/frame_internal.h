#ifndef CTUI_WM_RWM_FRAME_INTERNAL_H
#define CTUI_WM_RWM_FRAME_INTERNAL_H

/* frame.c's shared state, for the files it's split into: frame.c (the
 * frames' life, their render, the pointer, setup, the sweep box) and
 * frame_draw.c (buffers, the bar and the frame's sides drawn). */

#include "frame.h"

#include "caption.h"
#include "raster.h"

#include "ctui.h"

#include <stddef.h>
#include <stdint.h>

#define RING 6    /* px around the frame that resize it */
#define CORNER 16 /* px along an edge from a corner that resize both ways */
#define PAD 3     /* px above and below the title's cells */
#define DOUBLE_MS 400

typedef struct {
  struct wl_buffer *buffer;
  uint32_t *pixels;
  size_t size;
  int width, height;
  int busy;
} BUF;

/* the frame's sides in a look, drawn by us (the top is the bar's) */
enum {
  STRIP_LEFT = CTUI_WM_RWM_SIDE_LEFT,
  STRIP_RIGHT = CTUI_WM_RWM_SIDE_RIGHT,
  STRIP_BOTTOM = CTUI_WM_RWM_SIDE_BOTTOM,
  STRIPS
};

/* what a surface's user data points at: its frame and which part (ring:
 * it only resizes; strip: which side, else -1) */
typedef struct {
  CTUI_WM_RWM_FRAME *frame;
  int ring, strip;
} SURF_TAG;

/* a side of the frame: a decoration above the window. Left and right are
 * one row stretched by the viewport (every row of a side is the same) */
typedef struct {
  struct wl_surface *surface;
  struct river_decoration_v1 *deco;
  struct wp_viewport *viewport;
  SURF_TAG tag;
  BUF bufs[2];
  int shown;
} STRIP;

struct CTUI_WM_RWM_FRAME {
  CTUI_WM_RWM_FRAMES *f;
  struct river_window_v1 *win;
  void *user;
  /* the title bar, above the window */
  struct wl_surface *bar_surface;
  struct river_decoration_v1 *bar;
  struct wp_viewport *bar_viewport;
  struct wp_fractional_scale_v1 *fractional;
  SURF_TAG bar_tag;
  int scale120;
  BUF bufs[2];
  CTUI_WM_RASTER *raster;
  int raster_scale120;
  CTUI_SCREEN *screen;
  /* the resize ring, below it: one transparent pixel stretched */
  struct wl_surface *ring_surface;
  struct river_decoration_v1 *ring;
  struct wp_viewport *ring_viewport;
  struct wl_buffer *ring_buffer;
  SURF_TAG ring_tag;
  /* in a look: the frame's sides (made on first use) */
  STRIP strips[STRIPS];
  int strips_drawn; /* size/scale/look are what the strips show */
  /* what's shown */
  int shown, w, h, border, bar_w, ring_w, ring_h;
  char *title;
  CTUI_WM_RWM_TITLEBAR look; /* its title is the frame's own copy */
  CTUI_LOOK caption;         /* look.look points here when it has one */
  /* the app icon in a look's caption: its file, its pixels as loaded for
   * icon_scale (16 px, the 24 px sibling from 1.5 up); NULL = none */
  char *icon_path;
  unsigned char *icon_px;
  int icon_w, icon_h, icon_scale;
  int drawn; /* look/size/scale are what the bar shows */
};

struct CTUI_WM_RWM_FRAMES {
  struct wl_display *display;
  CTUI_WM_RWM_FRAME_CB cb;
  void *ctx;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct wp_viewporter *viewporter;
  struct wp_fractional_scale_manager_v1 *fractional;
  struct wp_single_pixel_buffer_manager_v1 *pixel;
  struct wp_cursor_shape_manager_v1 *shapes;
  struct wl_seat *seat;
  struct wl_pointer *pointer;
  struct wp_cursor_shape_device_v1 *shape;
  char family[128];
  double points;
  int title_h;
  CTUI_WM_PALETTE pal;
  /* the pointer */
  SURF_TAG *over;
  uint32_t enter_serial;
  double px, py;
  int shape_now;
  CTUI_WM_RWM_PART pressed; /* a button held down since its press */
  CTUI_WM_RWM_FRAME *pressed_on;
  long last_title_ms;
  CTUI_WM_RWM_FRAME *last_title_on;
};

/* --- frame_draw.c --- */

void ctui_wm_rwm_frame_buf_free(BUF *buf);
/* the icon's pixels for the frame's scale, (re)loaded when that changed */
void ctui_wm_rwm_frame_icon_load(CTUI_WM_RWM_FRAME *frame);
/* the bar's height: the caption, and in a look the frame's top above it */
int ctui_wm_rwm_frame_bar_h(const CTUI_WM_RWM_FRAME *frame);
/* logical px at the frame's scale, whole device px */
int ctui_wm_rwm_frame_dev(const CTUI_WM_RWM_FRAME *frame, int value);
/* draws the bar at its size and scale and commits it (sync: as part of
 * the render sequence under way): 0, or -1 when it couldn't */
int ctui_wm_rwm_frame_bar_draw(CTUI_WM_RWM_FRAME *frame, int sync);
void ctui_wm_rwm_frame_ring_size(CTUI_WM_RWM_FRAME *frame, int sync);
/* the frame's sides in a look: placed (moved), drawn (sized, or not yet) */
void ctui_wm_rwm_frame_strips_render(CTUI_WM_RWM_FRAME *frame, int sync,
                                     int moved, int sized);
void ctui_wm_rwm_frame_strips_hide(CTUI_WM_RWM_FRAME *frame);
void ctui_wm_rwm_frame_strips_free(CTUI_WM_RWM_FRAME *frame);

#endif
