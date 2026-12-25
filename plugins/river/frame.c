/* clock_gettime(): POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "frame_internal.h"

#include "cursor-shape-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "river-window-management-v1-client-protocol.h"
#include "single-pixel-buffer-v1-client-protocol.h"
#include "viewporter-client-protocol.h"

#include "ctui.h"

#include <linux/input-event-codes.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

static void frame_hide(CTUI_WM_RWM_FRAME *frame) {
  wl_surface_attach(frame->bar_surface, NULL, 0, 0);
  wl_surface_commit(frame->bar_surface);

  if (frame->ring) {
    wl_surface_attach(frame->ring_surface, NULL, 0, 0);
    wl_surface_commit(frame->ring_surface);
  }

  ctui_wm_rwm_frame_strips_hide(frame);
  frame->shown = 0;
}

void ctui_wm_rwm_frame_render(CTUI_WM_RWM_FRAME *frame, int show, int w, int h,
                              int border, const CTUI_WM_RWM_TITLEBAR *bar) {
  CTUI_WM_RWM_FRAMES *frames = frame->f;
  if (!show || w <= 0 || h <= 0) {
    if (frame->shown) {
      frame_hide(frame);
    }

    return;
  }

  int title_h = frames->title_h;
  int bar_w = w + 2 * border;
  int moved = !frame->shown || border != frame->border;
  int sized = moved || w != frame->w || h != frame->h;

  if (!bar->title || !frame->title || strcmp(bar->title, frame->title) != 0) {
    free(frame->title);
    frame->title = strdup(bar->title ? bar->title : "");
    frame->drawn = 0;
  }

  int restyled =
      !bar->look != !frame->look.look ||
      (bar->look && memcmp(bar->look, &frame->caption, sizeof frame->caption));
  if (restyled) {
    frame->strips_drawn = 0;
  }

  if (restyled || bar->buttons != frame->look.buttons ||
      bar->active != frame->look.active ||
      bar->maximized != frame->look.maximized ||
      memcmp(bar->bg, frame->look.bg, sizeof bar->bg) != 0) {
    frame->drawn = 0;
  }

  if (bar->look) {
    frame->caption = *bar->look;
  }

  const char *icon = bar->icon && *bar->icon ? bar->icon : NULL;
  if (!icon != !frame->icon_path ||
      (icon && strcmp(icon, frame->icon_path) != 0)) {
    free(frame->icon_path);
    frame->icon_path = icon ? strdup(icon) : NULL;
    frame->icon_scale = 0; /* loaded again on the next draw */
    frame->drawn = 0;
  }

  frame->look.look = bar->look ? &frame->caption : NULL;
  frame->look.maximized = bar->maximized;
  frame->look.title = frame->title;
  frame->look.buttons = bar->buttons;
  frame->look.active = bar->active;
  memcpy(frame->look.bg, bar->bg, sizeof bar->bg);

  if (moved) {
    river_decoration_v1_set_offset(frame->bar, -border, -border - title_h);
    if (frame->ring) {
      river_decoration_v1_set_offset(frame->ring, -border - RING,
                                     -border - title_h - RING);
    }
  }

  frame->w = w;
  frame->h = h;
  frame->border = border;
  frame->bar_w = bar_w;
  frame->ring_w = bar_w + 2 * RING;
  frame->ring_h = h + 2 * border + title_h + 2 * RING;

  if (sized || !frame->drawn) {
    ctui_wm_rwm_frame_bar_draw(frame, 1);
  }

  if (sized) {
    ctui_wm_rwm_frame_ring_size(frame, 1);
  }

  if (frame->look.look) {
    ctui_wm_rwm_frame_strips_render(frame, 1, moved, sized);
  }

  else if (frame->strips_drawn || frame->strips[0].shown) {
    ctui_wm_rwm_frame_strips_hide(frame);
  }

  frame->shown = 1;
}

/* --- scale --- */

static void preferred_scale(void *data,
                            struct wp_fractional_scale_v1 *fractional_scale,
                            uint32_t scale) {
  (void)fractional_scale;
  CTUI_WM_RWM_FRAME *frame = data;

  if ((int)scale != frame->scale120) {
    frame->scale120 = (int)scale;
    if (frame->shown) {
      ctui_wm_rwm_frame_bar_draw(frame, 0);
      if (frame->look.look) {
        frame->strips_drawn = 0;
        ctui_wm_rwm_frame_strips_render(frame, 0, 0, 0);
      }
    }
  }
}

static const struct wp_fractional_scale_v1_listener FRACTIONAL = {
    .preferred_scale = preferred_scale};

/* --- frames --- */

CTUI_WM_RWM_FRAME *ctui_wm_rwm_frame_new(CTUI_WM_RWM_FRAMES *frames,
                                         struct river_window_v1 *win,
                                         void *user) {
  if (!ctui_wm_rwm_frames_ready(frames)) {
    return NULL;
  }

  CTUI_WM_RWM_FRAME *frame = calloc(1, sizeof *frame);
  if (!frame) {
    return NULL;
  }

  frame->f = frames;
  frame->win = win;
  frame->user = user;
  frame->scale120 = 120;
  frame->bar_tag = (SURF_TAG){frame, 0, -1};
  frame->ring_tag = (SURF_TAG){frame, 1, -1};
  frame->bar_surface = wl_compositor_create_surface(frames->compositor);
  wl_surface_set_user_data(frame->bar_surface, &frame->bar_tag);
  frame->bar = river_window_v1_get_decoration_above(win, frame->bar_surface);

  if (frames->viewporter) {
    frame->bar_viewport =
        wp_viewporter_get_viewport(frames->viewporter, frame->bar_surface);
  }

  if (frames->fractional && frame->bar_viewport) {
    frame->fractional = wp_fractional_scale_manager_v1_get_fractional_scale(
        frames->fractional, frame->bar_surface);
    wp_fractional_scale_v1_add_listener(frame->fractional, &FRACTIONAL, frame);
  }

  if (frames->pixel && frames->viewporter) {
    frame->ring_surface = wl_compositor_create_surface(frames->compositor);
    wl_surface_set_user_data(frame->ring_surface, &frame->ring_tag);
    frame->ring =
        river_window_v1_get_decoration_below(win, frame->ring_surface);
    frame->ring_viewport =
        wp_viewporter_get_viewport(frames->viewporter, frame->ring_surface);
    frame->ring_buffer =
        wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(frames->pixel,
                                                                 0, 0, 0, 0);
  }

  return frame;
}

void ctui_wm_rwm_frame_free(CTUI_WM_RWM_FRAME *frame) {
  if (!frame) {
    return;
  }

  CTUI_WM_RWM_FRAMES *frames = frame->f;
  if (frames->over && frames->over->frame == frame) {
    frames->over = NULL;
  }

  if (frames->pressed_on == frame) {
    frames->pressed_on = NULL;
    frames->pressed = CTUI_WM_RWM_PART_NONE;
  }

  if (frames->last_title_on == frame) {
    frames->last_title_on = NULL;
  }

  if (frame->fractional) {
    wp_fractional_scale_v1_destroy(frame->fractional);
  }

  if (frame->bar_viewport) {
    wp_viewport_destroy(frame->bar_viewport);
  }

  river_decoration_v1_destroy(frame->bar);
  wl_surface_destroy(frame->bar_surface);

  if (frame->ring) {
    wp_viewport_destroy(frame->ring_viewport);
    river_decoration_v1_destroy(frame->ring);
    wl_surface_destroy(frame->ring_surface);
    wl_buffer_destroy(frame->ring_buffer);
  }

  ctui_wm_rwm_frame_strips_free(frame);
  free(frame->icon_path);
  free(frame->icon_px);
  ctui_wm_rwm_frame_buf_free(&frame->bufs[0]);
  ctui_wm_rwm_frame_buf_free(&frame->bufs[1]);
  ctui_wm_raster_free(frame->raster);

  if (frame->screen) {
    ctui_screen_free(frame->screen);
  }

  free(frame->title);
  free(frame);
}

/* --- the pointer --- */

/* where on the ring (x, y in it): the edges a drag there resizes. In a
 * look the frame's sides resize too, as 95's: the edge is that much
 * deeper */
static uint32_t ring_edges(const CTUI_WM_RWM_FRAME *frame, double x, double y) {
  uint32_t edges = 0;
  int w = frame->ring_w;
  int h = frame->ring_h;
  int reach = RING + (frame->look.look ? frame->border : 0);
  int near_top = y < reach + CORNER;
  int near_bottom = y >= h - reach - CORNER;
  int near_left = x < reach + CORNER;
  int near_right = x >= w - reach - CORNER;

  if (y < reach || ((x < reach || x >= w - reach) && near_top)) {
    edges |= RIVER_WINDOW_V1_EDGES_TOP;
  }

  if (y >= h - reach || ((x < reach || x >= w - reach) && near_bottom)) {
    edges |= RIVER_WINDOW_V1_EDGES_BOTTOM;
  }

  if (x < reach || ((y < reach || y >= h - reach) && near_left)) {
    edges |= RIVER_WINDOW_V1_EDGES_LEFT;
  }

  if (x >= w - reach || ((y < reach || y >= h - reach) && near_right)) {
    edges |= RIVER_WINDOW_V1_EDGES_RIGHT;
  }

  return edges;
}

/* the edges a drag at x, y on tag's surface resizes: anywhere on the ring
 * and the frame's sides, on the bar only off the caption (in a look);
 * 0 = not a resize spot. Each surface's point is moved onto the ring's */
static uint32_t surf_edges(const SURF_TAG *tag, double x, double y) {
  const CTUI_WM_RWM_FRAME *frame = tag->frame;
  int border = frame->border;
  int title_h = frame->f->title_h;

  if (tag->strip >= 0) {
    x += RING + (tag->strip == STRIP_RIGHT ? frame->w + border : 0);
    y += RING + border + title_h + (tag->strip == STRIP_BOTTOM ? frame->h : 0);
  }

  else if (!tag->ring) {
    if (!frame->look.look || (x >= border && x < border + frame->w &&
                              y >= border && y < border + title_h)) {
      return 0;
    }

    x += RING;
    y += RING;
  }

  return ring_edges(frame, x, y);
}

static int edge_shape(uint32_t edges) {
  enum {
    T = RIVER_WINDOW_V1_EDGES_TOP,
    B = RIVER_WINDOW_V1_EDGES_BOTTOM,
    L = RIVER_WINDOW_V1_EDGES_LEFT,
    R = RIVER_WINDOW_V1_EDGES_RIGHT
  };
  switch (edges) {
  case T:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE;
  case B:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_S_RESIZE;
  case L:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_W_RESIZE;
  case R:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE;
  case T | L:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NW_RESIZE;
  case T | R:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NE_RESIZE;
  case B | L:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SW_RESIZE;
  case B | R:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SE_RESIZE;
  default:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
  }
}

/* the bar's part under the pointer at x, y (logical px) */
static CTUI_WM_RWM_PART bar_part(const CTUI_WM_RWM_FRAME *frame, double x,
                                 double y) {
  if (!frame->screen || frame->bar_w <= 0) {
    return CTUI_WM_RWM_PART_NONE;
  }

  if (frame->look.look) {
    /* the caption's layout in the buffer's px, as bar_draw drew it */
    int border_px = ctui_wm_rwm_frame_dev(frame, frame->border);
    int px_w = ctui_wm_rwm_frame_dev(frame, frame->bar_w) - 2 * border_px;
    int px_h = ctui_wm_rwm_frame_dev(frame, ctui_wm_rwm_frame_bar_h(frame)) -
               border_px;
    CTUI_WM_RWM_CAPTION cap;
    ctui_wm_rwm_caption_layout(px_w, px_h, frame->scale120,
                               frame->icon_px ? frame->icon_w : 0, &cap);

    return ctui_wm_rwm_caption_hit(&cap, px_w, px_h, frame->look.buttons,
                                   (int)(x * frame->scale120 / 120) - border_px,
                                   (int)(y * frame->scale120 / 120) -
                                       border_px);
  }

  /* the cells start at the bar's left edge (bar_draw) */
  int cols = frame->screen->cols;
  double cell = (double)frame->bar_w / cols;

  if (frame->raster) {
    int cell_w;
    int cell_h;
    ctui_wm_raster_cell(frame->raster, &cell_w, &cell_h);
    cell = cell_w * 120.0 / frame->scale120;
  }

  int col = (int)(x / cell);
  return ctui_wm_rwm_titlebar_hit(cols, frame->look.buttons, col < 0 ? 0 : col);
}

static void pointer_update(CTUI_WM_RWM_FRAMES *frames) {
  SURF_TAG *tag = frames->over;
  int shape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
  CTUI_WM_RWM_PART hover = CTUI_WM_RWM_PART_NONE;
  uint32_t edges = tag ? surf_edges(tag, frames->px, frames->py) : 0;

  if (edges || (tag && tag->ring)) {
    shape = edge_shape(edges);
  }

  else if (tag) {
    hover = bar_part(tag->frame, frames->px, frames->py);
    if (hover == CTUI_WM_RWM_PART_TITLE || hover == CTUI_WM_RWM_PART_ICON) {
      hover = CTUI_WM_RWM_PART_NONE;
    }
  }

  if (frames->shape && tag && shape != frames->shape_now) {
    wp_cursor_shape_device_v1_set_shape(frames->shape, frames->enter_serial,
                                        (uint32_t)shape);
    frames->shape_now = shape;
  }

  if (tag && !tag->ring && tag->frame->look.hover != hover) {
    CTUI_WM_RWM_TITLEBAR *bar = &tag->frame->look;
    /* the lights all light up; a caption only shows a held button's
     * coming and going under the pointer */
    int shows =
        !bar->look || (bar->pressed != CTUI_WM_RWM_PART_NONE &&
                       (bar->pressed == hover || bar->pressed == bar->hover));

    bar->hover = hover;
    if (tag->frame->shown && shows) {
      ctui_wm_rwm_frame_bar_draw(tag->frame, 0);
    }
  }
}

/* `frame`'s held button (NONE: let go), redrawn when a caption shows it */
static void bar_press(CTUI_WM_RWM_FRAME *frame, CTUI_WM_RWM_PART part) {
  if (frame->look.pressed == part) {
    return;
  }

  frame->look.pressed = part;
  if (frame->look.look && frame->shown) {
    ctui_wm_rwm_frame_bar_draw(frame, 0);
  }
}

static void leave_frame(CTUI_WM_RWM_FRAMES *frames) {
  SURF_TAG *tag = frames->over;
  frames->over = NULL;
  frames->pressed = CTUI_WM_RWM_PART_NONE;

  if (frames->pressed_on) {
    frames->pressed_on->look.pressed = CTUI_WM_RWM_PART_NONE;
  }

  frames->pressed_on = NULL;
  if (tag && !tag->ring && tag->frame->look.hover != CTUI_WM_RWM_PART_NONE) {
    tag->frame->look.hover = CTUI_WM_RWM_PART_NONE;
    if (tag->frame->shown) {
      ctui_wm_rwm_frame_bar_draw(tag->frame, 0);
    }
  }
}

static void ptr_enter(void *ctx, struct wl_pointer *pointer, uint32_t serial,
                      struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y) {
  (void)pointer;
  CTUI_WM_RWM_FRAMES *frames = ctx;

  frames->over = surface ? wl_surface_get_user_data(surface) : NULL;
  frames->enter_serial = serial;
  frames->shape_now = -1;
  frames->px = wl_fixed_to_double(x);
  frames->py = wl_fixed_to_double(y);
  pointer_update(frames);
}

static void ptr_leave(void *ctx, struct wl_pointer *pointer, uint32_t serial,
                      struct wl_surface *surface) {
  (void)pointer, (void)serial, (void)surface;
  leave_frame(ctx);
}

static void ptr_motion(void *ctx, struct wl_pointer *pointer, uint32_t time,
                       wl_fixed_t x, wl_fixed_t y) {
  (void)pointer, (void)time;
  CTUI_WM_RWM_FRAMES *frames = ctx;

  frames->px = wl_fixed_to_double(x);
  frames->py = wl_fixed_to_double(y);
  pointer_update(frames);
}

static void ptr_button(void *data, struct wl_pointer *pointer, uint32_t serial,
                       uint32_t time, uint32_t button, uint32_t state) {
  (void)pointer, (void)serial, (void)time;
  CTUI_WM_RWM_FRAMES *frames = data;
  SURF_TAG *tag = frames->over;

  if (tag && !tag->ring && button == BTN_RIGHT && frames->cb.menu &&
      state == WL_POINTER_BUTTON_STATE_PRESSED) {
    frames->cb.menu(frames->ctx, tag->frame->user, frames->px, frames->py);
    return;
  }

  if (!tag || button != BTN_LEFT) {
    return;
  }

  CTUI_WM_RWM_FRAME *frame = tag->frame;
  if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
    uint32_t edges = surf_edges(tag, frames->px, frames->py);
    if (edges || tag->ring) {
      frames->cb.press(frames->ctx, frame->user, CTUI_WM_RWM_PART_NONE, edges,
                       0);
      return;
    }

    CTUI_WM_RWM_PART part = bar_part(frame, frames->px, frames->py);
    if (part == CTUI_WM_RWM_PART_ICON && frames->cb.menu) {
      /* 95's system menu: the window menu, from the icon */
      frames->cb.menu(frames->ctx, frame->user, frames->px, frames->py);
    }

    else if (part == CTUI_WM_RWM_PART_TITLE) {
      long now = now_ms();
      int dbl = frames->last_title_on == frame &&
                now - frames->last_title_ms < DOUBLE_MS;

      frames->last_title_on = dbl ? NULL : frame;
      frames->last_title_ms = now;
      frames->cb.press(frames->ctx, frame->user, part, 0, dbl);
    }

    else if (part != CTUI_WM_RWM_PART_NONE) {
      frames->pressed = part;
      frames->pressed_on = frame;
      bar_press(frame, part);
      /* focus and raise, like a press on the title */
      frames->cb.press(frames->ctx, frame->user, part, 0, 0);
    }

    return;
  }

  CTUI_WM_RWM_PART was = frames->pressed;
  CTUI_WM_RWM_FRAME *on = frames->pressed_on;

  frames->pressed = CTUI_WM_RWM_PART_NONE;
  frames->pressed_on = NULL;

  if (on) {
    bar_press(on, CTUI_WM_RWM_PART_NONE);
  }

  if (on && on == frame && !tag->ring && was != CTUI_WM_RWM_PART_NONE &&
      bar_part(frame, frames->px, frames->py) == was) {
    frames->cb.click(frames->ctx, frame->user, was);
  }
}

static void ptr_axis(void *ctx, struct wl_pointer *pointer, uint32_t time,
                     uint32_t axis, wl_fixed_t value) {
  (void)ctx, (void)pointer, (void)time, (void)axis, (void)value;
}

static const struct wl_pointer_listener POINTER = {
    .enter = ptr_enter,
    .leave = ptr_leave,
    .motion = ptr_motion,
    .button = ptr_button,
    .axis = ptr_axis,
};

static void seat_caps(void *ctx, struct wl_seat *seat, uint32_t caps) {
  CTUI_WM_RWM_FRAMES *frames = ctx;
  int has = (caps & WL_SEAT_CAPABILITY_POINTER) != 0;

  if (has && !frames->pointer) {
    frames->pointer = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(frames->pointer, &POINTER, frames);

    if (frames->shapes) {
      frames->shape = wp_cursor_shape_manager_v1_get_pointer(frames->shapes,
                                                             frames->pointer);
    }
  }

  else if (!has && frames->pointer) {
    leave_frame(frames);
    if (frames->shape) {
      wp_cursor_shape_device_v1_destroy(frames->shape);
      frames->shape = NULL;
    }

    wl_pointer_release(frames->pointer);
    frames->pointer = NULL;
  }
}

static void seat_name(void *ctx, struct wl_seat *seat, const char *name) {
  (void)ctx, (void)seat, (void)name;
}

static const struct wl_seat_listener SEAT = {
    .capabilities = seat_caps,
    .name = seat_name,
};

/* --- setup --- */

CTUI_WM_RWM_FRAMES *
ctui_wm_rwm_frames_new(struct wl_display *display,
                       const CTUI_WM_RWM_FRAME_CB *callbacks, void *ctx) {
  CTUI_WM_RWM_FRAMES *frames = calloc(1, sizeof *frames);
  if (!frames) {
    return NULL;
  }

  frames->display = display;
  frames->cb = *callbacks;
  frames->ctx = ctx;
  frames->points = 11;
  ctui_wm_raster_kitty_font(frames->family, sizeof frames->family,
                            &frames->points);
  ctui_wm_palette_default(&frames->pal);
  /* the bar's height from the font at scale 1 */
  CTUI_WM_RASTER *raster = ctui_wm_raster_open(
      frames->family[0] ? frames->family : NULL, frames->points * 96.0 / 72.0);

  if (!raster) {
    free(frames);
    return NULL;
  }

  int cell_w;
  int cell_h;
  ctui_wm_raster_cell(raster, &cell_w, &cell_h);
  ctui_wm_raster_free(raster);
  frames->title_h = cell_h + 2 * PAD;

  return frames;
}

void ctui_wm_rwm_frames_free(CTUI_WM_RWM_FRAMES *frames) {
  if (!frames) {
    return;
  }

  if (frames->shape) {
    wp_cursor_shape_device_v1_destroy(frames->shape);
  }

  if (frames->pointer) {
    wl_pointer_release(frames->pointer);
  }

  free(frames);
}

void ctui_wm_rwm_frames_global(CTUI_WM_RWM_FRAMES *frames,
                               struct wl_registry *registry, uint32_t name,
                               const char *iface, uint32_t version) {
  if (strcmp(iface, wl_compositor_interface.name) == 0 && !frames->compositor) {
    frames->compositor = wl_registry_bind(
        registry, name, &wl_compositor_interface, version < 4 ? version : 4);
  }

  else if (strcmp(iface, wl_shm_interface.name) == 0 && !frames->shm) {
    frames->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
  }

  else if (strcmp(iface, wp_viewporter_interface.name) == 0) {
    frames->viewporter =
        wl_registry_bind(registry, name, &wp_viewporter_interface, 1);
  }

  else if (strcmp(iface, wp_fractional_scale_manager_v1_interface.name) == 0) {
    frames->fractional = wl_registry_bind(
        registry, name, &wp_fractional_scale_manager_v1_interface, 1);
  }

  else if (strcmp(iface, wp_single_pixel_buffer_manager_v1_interface.name) ==
           0) {
    frames->pixel = wl_registry_bind(
        registry, name, &wp_single_pixel_buffer_manager_v1_interface, 1);
  }

  else if (strcmp(iface, wp_cursor_shape_manager_v1_interface.name) == 0) {
    frames->shapes = wl_registry_bind(registry, name,
                                      &wp_cursor_shape_manager_v1_interface, 1);
  }

  else if (strcmp(iface, wl_seat_interface.name) == 0 && !frames->seat) {
    /* the first seat's pointer; river_seat_v1 names the same seats */
    /* v3: wl_pointer.release, and no frame/axis events to handle */
    frames->seat = wl_registry_bind(registry, name, &wl_seat_interface,
                                    version < 3 ? version : 3);
    wl_seat_add_listener(frames->seat, &SEAT, frames);
  }
}

int ctui_wm_rwm_frames_ready(const CTUI_WM_RWM_FRAMES *frames) {
  return frames && frames->compositor && frames->shm;
}

int ctui_wm_rwm_frames_title_h(const CTUI_WM_RWM_FRAMES *frames) {
  return frames ? frames->title_h : 0;
}

/* --- the sweep box --- */

/* the tint, then the outline's top, bottom, left, right */
#define SWEEP_PARTS 5

struct CTUI_WM_RWM_SWEEP {
  struct {
    struct wl_surface *surface;
    struct river_shell_surface_v1 *shell;
    struct river_node_v1 *node;
    struct wp_viewport *viewport;
    struct wl_buffer *buffer;
  } part[SWEEP_PARTS];
  int line;
};

/* one channel of a premultiplied single-pixel buffer */
static uint32_t pixel_channel(uint8_t byte, double alpha) {
  return (uint32_t)(byte / 255.0 * alpha * UINT32_MAX);
}

CTUI_WM_RWM_SWEEP *
ctui_wm_rwm_sweep_new(CTUI_WM_RWM_FRAMES *frames,
                      struct river_window_manager_v1 *manager,
                      const uint8_t rgb[3], int line) {
  if (!frames || !frames->compositor || !frames->viewporter || !frames->pixel) {
    return NULL;
  }

  CTUI_WM_RWM_SWEEP *sweep = calloc(1, sizeof *sweep);
  if (!sweep) {
    return NULL;
  }

  sweep->line = line > 0 ? line : 2;
  for (int i = 0; i < SWEEP_PARTS; i++) {
    double alpha = i == 0 ? 0.18 : 1.0;
    sweep->part[i].surface = wl_compositor_create_surface(frames->compositor);
    sweep->part[i].shell = river_window_manager_v1_get_shell_surface(
        manager, sweep->part[i].surface);
    sweep->part[i].node = river_shell_surface_v1_get_node(sweep->part[i].shell);
    sweep->part[i].viewport =
        wp_viewporter_get_viewport(frames->viewporter, sweep->part[i].surface);
    sweep->part[i].buffer =
        wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(
            frames->pixel, pixel_channel(rgb[0], alpha),
            pixel_channel(rgb[1], alpha), pixel_channel(rgb[2], alpha),
            (uint32_t)(alpha * UINT32_MAX));
    /* no input: the drag goes on under it */
    struct wl_region *none = wl_compositor_create_region(frames->compositor);

    wl_surface_set_input_region(sweep->part[i].surface, none);
    wl_region_destroy(none);
    wl_surface_attach(sweep->part[i].surface, sweep->part[i].buffer, 0, 0);
    wl_surface_damage_buffer(sweep->part[i].surface, 0, 0, 1, 1);
  }

  return sweep;
}

void ctui_wm_rwm_sweep_free(CTUI_WM_RWM_SWEEP *sweep) {
  if (!sweep) {
    return;
  }

  for (int i = 0; i < SWEEP_PARTS; i++) {
    wp_viewport_destroy(sweep->part[i].viewport);
    river_node_v1_destroy(sweep->part[i].node);
    river_shell_surface_v1_destroy(sweep->part[i].shell);
    wl_surface_destroy(sweep->part[i].surface);
    wl_buffer_destroy(sweep->part[i].buffer);
  }

  free(sweep);
}

void ctui_wm_rwm_sweep_render(CTUI_WM_RWM_SWEEP *sweep, int x, int y, int w,
                              int h) {
  if (!sweep) {
    return;
  }

  int line_w = sweep->line;
  w = w > 1 ? w : 1;
  h = h > 1 ? h : 1;
  int box[SWEEP_PARTS][4] = {
      {x, y, w, h},
      {x, y, w, line_w},
      {x, y + h - line_w, w, line_w},
      {x, y, line_w, h},
      {x + w - line_w, y, line_w, h},
  };

  for (int i = 0; i < SWEEP_PARTS; i++) {
    river_node_v1_set_position(sweep->part[i].node, box[i][0], box[i][1]);
    river_node_v1_place_top(sweep->part[i].node);
    wp_viewport_set_destination(sweep->part[i].viewport,
                                box[i][2] > 0 ? box[i][2] : 1,
                                box[i][3] > 0 ? box[i][3] : 1);
    wl_surface_commit(sweep->part[i].surface);
  }
}
