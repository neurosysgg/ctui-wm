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
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void frame_hide(CTUI_WM_RWM_FRAME *fr) {
  wl_surface_attach(fr->bar_surface, NULL, 0, 0);
  wl_surface_commit(fr->bar_surface);
  if (fr->ring) {
    wl_surface_attach(fr->ring_surface, NULL, 0, 0);
    wl_surface_commit(fr->ring_surface);
  }
  ctui_wm_rwm_frame_strips_hide(fr);
  fr->shown = 0;
}

void ctui_wm_rwm_frame_render(CTUI_WM_RWM_FRAME *fr, int show, int w, int h,
                              int border, const CTUI_WM_RWM_TITLEBAR *bar) {
  CTUI_WM_RWM_FRAMES *f = fr->f;
  if (!show || w <= 0 || h <= 0) {
    if (fr->shown) {
      frame_hide(fr);
    }
    return;
  }
  int t = f->title_h;
  int bar_w = w + 2 * border;
  int moved = !fr->shown || border != fr->border;
  int sized = moved || w != fr->w || h != fr->h;
  if (!bar->title || !fr->title || strcmp(bar->title, fr->title) != 0) {
    free(fr->title);
    fr->title = strdup(bar->title ? bar->title : "");
    fr->drawn = 0;
  }
  int restyled =
      !bar->look != !fr->look.look ||
      (bar->look && memcmp(bar->look, &fr->caption, sizeof fr->caption));
  if (restyled) {
    fr->strips_drawn = 0;
  }
  if (restyled || bar->buttons != fr->look.buttons ||
      bar->active != fr->look.active || bar->maximized != fr->look.maximized ||
      memcmp(bar->bg, fr->look.bg, sizeof bar->bg) != 0) {
    fr->drawn = 0;
  }
  if (bar->look) {
    fr->caption = *bar->look;
  }
  const char *icon = bar->icon && *bar->icon ? bar->icon : NULL;
  if (!icon != !fr->icon_path || (icon && strcmp(icon, fr->icon_path) != 0)) {
    free(fr->icon_path);
    fr->icon_path = icon ? strdup(icon) : NULL;
    fr->icon_scale = 0; /* loaded again on the next draw */
    fr->drawn = 0;
  }
  fr->look.look = bar->look ? &fr->caption : NULL;
  fr->look.maximized = bar->maximized;
  fr->look.title = fr->title;
  fr->look.buttons = bar->buttons;
  fr->look.active = bar->active;
  memcpy(fr->look.bg, bar->bg, sizeof bar->bg);
  if (moved) {
    river_decoration_v1_set_offset(fr->bar, -border, -border - t);
    if (fr->ring) {
      river_decoration_v1_set_offset(fr->ring, -border - RING,
                                     -border - t - RING);
    }
  }
  fr->w = w, fr->h = h, fr->border = border;
  fr->bar_w = bar_w;
  fr->ring_w = bar_w + 2 * RING;
  fr->ring_h = h + 2 * border + t + 2 * RING;
  if (sized || !fr->drawn) {
    ctui_wm_rwm_frame_bar_draw(fr, 1);
  }
  if (sized) {
    ctui_wm_rwm_frame_ring_size(fr, 1);
  }
  if (fr->look.look) {
    ctui_wm_rwm_frame_strips_render(fr, 1, moved, sized);
  } else if (fr->strips_drawn || fr->strips[0].shown) {
    ctui_wm_rwm_frame_strips_hide(fr);
  }
  fr->shown = 1;
}

/* --- scale --- */

static void preferred_scale(void *data, struct wp_fractional_scale_v1 *o,
                            uint32_t scale) {
  (void)o;
  CTUI_WM_RWM_FRAME *fr = data;
  if ((int)scale != fr->scale120) {
    fr->scale120 = (int)scale;
    if (fr->shown) {
      ctui_wm_rwm_frame_bar_draw(fr, 0);
      if (fr->look.look) {
        fr->strips_drawn = 0;
        ctui_wm_rwm_frame_strips_render(fr, 0, 0, 0);
      }
    }
  }
}

static const struct wp_fractional_scale_v1_listener FRACTIONAL = {
    .preferred_scale = preferred_scale};

/* --- frames --- */

CTUI_WM_RWM_FRAME *ctui_wm_rwm_frame_new(CTUI_WM_RWM_FRAMES *f,
                                         struct river_window_v1 *win,
                                         void *user) {
  if (!ctui_wm_rwm_frames_ready(f)) {
    return NULL;
  }
  CTUI_WM_RWM_FRAME *fr = calloc(1, sizeof *fr);
  if (!fr) {
    return NULL;
  }
  fr->f = f;
  fr->win = win;
  fr->user = user;
  fr->scale120 = 120;
  fr->bar_tag = (SURF_TAG){fr, 0, -1};
  fr->ring_tag = (SURF_TAG){fr, 1, -1};
  fr->bar_surface = wl_compositor_create_surface(f->compositor);
  wl_surface_set_user_data(fr->bar_surface, &fr->bar_tag);
  fr->bar = river_window_v1_get_decoration_above(win, fr->bar_surface);
  if (f->viewporter) {
    fr->bar_viewport =
        wp_viewporter_get_viewport(f->viewporter, fr->bar_surface);
  }
  if (f->fractional && fr->bar_viewport) {
    fr->fractional = wp_fractional_scale_manager_v1_get_fractional_scale(
        f->fractional, fr->bar_surface);
    wp_fractional_scale_v1_add_listener(fr->fractional, &FRACTIONAL, fr);
  }
  if (f->pixel && f->viewporter) {
    fr->ring_surface = wl_compositor_create_surface(f->compositor);
    wl_surface_set_user_data(fr->ring_surface, &fr->ring_tag);
    fr->ring = river_window_v1_get_decoration_below(win, fr->ring_surface);
    fr->ring_viewport =
        wp_viewporter_get_viewport(f->viewporter, fr->ring_surface);
    fr->ring_buffer = wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(
        f->pixel, 0, 0, 0, 0);
  }
  return fr;
}

void ctui_wm_rwm_frame_free(CTUI_WM_RWM_FRAME *fr) {
  if (!fr) {
    return;
  }
  CTUI_WM_RWM_FRAMES *f = fr->f;
  if (f->over && f->over->frame == fr) {
    f->over = NULL;
  }
  if (f->pressed_on == fr) {
    f->pressed_on = NULL;
    f->pressed = CTUI_WM_RWM_PART_NONE;
  }
  if (f->last_title_on == fr) {
    f->last_title_on = NULL;
  }
  if (fr->fractional) {
    wp_fractional_scale_v1_destroy(fr->fractional);
  }
  if (fr->bar_viewport) {
    wp_viewport_destroy(fr->bar_viewport);
  }
  river_decoration_v1_destroy(fr->bar);
  wl_surface_destroy(fr->bar_surface);
  if (fr->ring) {
    wp_viewport_destroy(fr->ring_viewport);
    river_decoration_v1_destroy(fr->ring);
    wl_surface_destroy(fr->ring_surface);
    wl_buffer_destroy(fr->ring_buffer);
  }
  ctui_wm_rwm_frame_strips_free(fr);
  free(fr->icon_path);
  free(fr->icon_px);
  ctui_wm_rwm_frame_buf_free(&fr->bufs[0]);
  ctui_wm_rwm_frame_buf_free(&fr->bufs[1]);
  ctui_wm_raster_free(fr->raster);
  if (fr->screen) {
    ctui_screen_free(fr->screen);
  }
  free(fr->title);
  free(fr);
}

/* --- the pointer --- */

/* where on the ring (x, y in it): the edges a drag there resizes. In a
 * look the frame's sides resize too, as 95's: the edge is that much
 * deeper */
static uint32_t ring_edges(const CTUI_WM_RWM_FRAME *fr, double x, double y) {
  uint32_t e = 0;
  int w = fr->ring_w, h = fr->ring_h;
  int E = RING + (fr->look.look ? fr->border : 0);
  int near_top = y < E + CORNER, near_bottom = y >= h - E - CORNER;
  int near_left = x < E + CORNER, near_right = x >= w - E - CORNER;
  if (y < E || ((x < E || x >= w - E) && near_top)) {
    e |= RIVER_WINDOW_V1_EDGES_TOP;
  }
  if (y >= h - E || ((x < E || x >= w - E) && near_bottom)) {
    e |= RIVER_WINDOW_V1_EDGES_BOTTOM;
  }
  if (x < E || ((y < E || y >= h - E) && near_left)) {
    e |= RIVER_WINDOW_V1_EDGES_LEFT;
  }
  if (x >= w - E || ((y < E || y >= h - E) && near_right)) {
    e |= RIVER_WINDOW_V1_EDGES_RIGHT;
  }
  return e;
}

/* the edges a drag at x, y on tag's surface resizes: anywhere on the ring
 * and the frame's sides, on the bar only off the caption (in a look);
 * 0 = not a resize spot. Each surface's point is moved onto the ring's */
static uint32_t surf_edges(const SURF_TAG *tag, double x, double y) {
  const CTUI_WM_RWM_FRAME *fr = tag->frame;
  int B = fr->border, T = fr->f->title_h;
  if (tag->strip >= 0) {
    x += RING + (tag->strip == STRIP_RIGHT ? fr->w + B : 0);
    y += RING + B + T + (tag->strip == STRIP_BOTTOM ? fr->h : 0);
  } else if (!tag->ring) {
    if (!fr->look.look || (x >= B && x < B + fr->w && y >= B && y < B + T)) {
      return 0;
    }
    x += RING, y += RING;
  }
  return ring_edges(fr, x, y);
}

static int edge_shape(uint32_t e) {
  enum {
    T = RIVER_WINDOW_V1_EDGES_TOP,
    B = RIVER_WINDOW_V1_EDGES_BOTTOM,
    L = RIVER_WINDOW_V1_EDGES_LEFT,
    R = RIVER_WINDOW_V1_EDGES_RIGHT
  };
  switch (e) {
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
static CTUI_WM_RWM_PART bar_part(const CTUI_WM_RWM_FRAME *fr, double x,
                                 double y) {
  if (!fr->screen || fr->bar_w <= 0) {
    return CTUI_WM_RWM_PART_NONE;
  }
  if (fr->look.look) {
    /* the caption's layout in the buffer's px, as bar_draw drew it */
    int bd = ctui_wm_rwm_frame_dev(fr, fr->border);
    int pw = ctui_wm_rwm_frame_dev(fr, fr->bar_w) - 2 * bd,
        ph = ctui_wm_rwm_frame_dev(fr, ctui_wm_rwm_frame_bar_h(fr)) - bd;
    CTUI_WM_RWM_CAPTION cap;
    ctui_wm_rwm_caption_layout(pw, ph, fr->scale120,
                               fr->icon_px ? fr->icon_w : 0, &cap);
    return ctui_wm_rwm_caption_hit(&cap, pw, ph, fr->look.buttons,
                                   (int)(x * fr->scale120 / 120) - bd,
                                   (int)(y * fr->scale120 / 120) - bd);
  }
  /* the cells start at the bar's left edge (bar_draw) */
  int cols = fr->screen->cols;
  double cell = (double)fr->bar_w / cols;
  if (fr->raster) {
    int cw, ch;
    ctui_wm_raster_cell(fr->raster, &cw, &ch);
    cell = cw * 120.0 / fr->scale120;
  }
  int col = (int)(x / cell);
  return ctui_wm_rwm_titlebar_hit(cols, fr->look.buttons, col < 0 ? 0 : col);
}

static void pointer_update(CTUI_WM_RWM_FRAMES *f) {
  SURF_TAG *tag = f->over;
  int shape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
  CTUI_WM_RWM_PART hover = CTUI_WM_RWM_PART_NONE;
  uint32_t edges = tag ? surf_edges(tag, f->px, f->py) : 0;
  if (edges || (tag && tag->ring)) {
    shape = edge_shape(edges);
  } else if (tag) {
    hover = bar_part(tag->frame, f->px, f->py);
    if (hover == CTUI_WM_RWM_PART_TITLE || hover == CTUI_WM_RWM_PART_ICON) {
      hover = CTUI_WM_RWM_PART_NONE;
    }
  }
  if (f->shape && tag && shape != f->shape_now) {
    wp_cursor_shape_device_v1_set_shape(f->shape, f->enter_serial,
                                        (uint32_t)shape);
    f->shape_now = shape;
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

/* fr's held button (NONE: let go), redrawn when a caption shows it */
static void bar_press(CTUI_WM_RWM_FRAME *fr, CTUI_WM_RWM_PART part) {
  if (fr->look.pressed == part) {
    return;
  }
  fr->look.pressed = part;
  if (fr->look.look && fr->shown) {
    ctui_wm_rwm_frame_bar_draw(fr, 0);
  }
}

static void leave_frame(CTUI_WM_RWM_FRAMES *f) {
  SURF_TAG *tag = f->over;
  f->over = NULL;
  f->pressed = CTUI_WM_RWM_PART_NONE;
  if (f->pressed_on) {
    f->pressed_on->look.pressed = CTUI_WM_RWM_PART_NONE;
  }
  f->pressed_on = NULL;
  if (tag && !tag->ring && tag->frame->look.hover != CTUI_WM_RWM_PART_NONE) {
    tag->frame->look.hover = CTUI_WM_RWM_PART_NONE;
    if (tag->frame->shown) {
      ctui_wm_rwm_frame_bar_draw(tag->frame, 0);
    }
  }
}

static void ptr_enter(void *d, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
  (void)p;
  CTUI_WM_RWM_FRAMES *f = d;
  f->over = s ? wl_surface_get_user_data(s) : NULL;
  f->enter_serial = serial;
  f->shape_now = -1;
  f->px = wl_fixed_to_double(x), f->py = wl_fixed_to_double(y);
  pointer_update(f);
}

static void ptr_leave(void *d, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *s) {
  (void)p, (void)serial, (void)s;
  leave_frame(d);
}

static void ptr_motion(void *d, struct wl_pointer *p, uint32_t time,
                       wl_fixed_t x, wl_fixed_t y) {
  (void)p, (void)time;
  CTUI_WM_RWM_FRAMES *f = d;
  f->px = wl_fixed_to_double(x), f->py = wl_fixed_to_double(y);
  pointer_update(f);
}

static void ptr_button(void *d, struct wl_pointer *p, uint32_t serial,
                       uint32_t time, uint32_t button, uint32_t state) {
  (void)p, (void)serial, (void)time;
  CTUI_WM_RWM_FRAMES *f = d;
  SURF_TAG *tag = f->over;
  if (tag && !tag->ring && button == BTN_RIGHT && f->cb.menu &&
      state == WL_POINTER_BUTTON_STATE_PRESSED) {
    f->cb.menu(f->ctx, tag->frame->user, f->px, f->py);
    return;
  }
  if (!tag || button != BTN_LEFT) {
    return;
  }
  CTUI_WM_RWM_FRAME *fr = tag->frame;
  if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
    uint32_t edges = surf_edges(tag, f->px, f->py);
    if (edges || tag->ring) {
      f->cb.press(f->ctx, fr->user, CTUI_WM_RWM_PART_NONE, edges, 0);
      return;
    }
    CTUI_WM_RWM_PART part = bar_part(fr, f->px, f->py);
    if (part == CTUI_WM_RWM_PART_ICON && f->cb.menu) {
      /* 95's system menu: the window menu, from the icon */
      f->cb.menu(f->ctx, fr->user, f->px, f->py);
    } else if (part == CTUI_WM_RWM_PART_TITLE) {
      long now = now_ms();
      int dbl = f->last_title_on == fr && now - f->last_title_ms < DOUBLE_MS;
      f->last_title_on = dbl ? NULL : fr;
      f->last_title_ms = now;
      f->cb.press(f->ctx, fr->user, part, 0, dbl);
    } else if (part != CTUI_WM_RWM_PART_NONE) {
      f->pressed = part;
      f->pressed_on = fr;
      bar_press(fr, part);
      /* focus and raise, like a press on the title */
      f->cb.press(f->ctx, fr->user, part, 0, 0);
    }
    return;
  }
  CTUI_WM_RWM_PART was = f->pressed;
  CTUI_WM_RWM_FRAME *on = f->pressed_on;
  f->pressed = CTUI_WM_RWM_PART_NONE;
  f->pressed_on = NULL;
  if (on) {
    bar_press(on, CTUI_WM_RWM_PART_NONE);
  }
  if (on && on == fr && !tag->ring && was != CTUI_WM_RWM_PART_NONE &&
      bar_part(fr, f->px, f->py) == was) {
    f->cb.click(f->ctx, fr->user, was);
  }
}

static void ptr_axis(void *d, struct wl_pointer *p, uint32_t time,
                     uint32_t axis, wl_fixed_t value) {
  (void)d, (void)p, (void)time, (void)axis, (void)value;
}

static const struct wl_pointer_listener POINTER = {
    .enter = ptr_enter,
    .leave = ptr_leave,
    .motion = ptr_motion,
    .button = ptr_button,
    .axis = ptr_axis,
};

static void seat_caps(void *d, struct wl_seat *s, uint32_t caps) {
  CTUI_WM_RWM_FRAMES *f = d;
  int has = (caps & WL_SEAT_CAPABILITY_POINTER) != 0;
  if (has && !f->pointer) {
    f->pointer = wl_seat_get_pointer(s);
    wl_pointer_add_listener(f->pointer, &POINTER, f);
    if (f->shapes) {
      f->shape = wp_cursor_shape_manager_v1_get_pointer(f->shapes, f->pointer);
    }
  } else if (!has && f->pointer) {
    leave_frame(f);
    if (f->shape) {
      wp_cursor_shape_device_v1_destroy(f->shape);
      f->shape = NULL;
    }
    wl_pointer_release(f->pointer);
    f->pointer = NULL;
  }
}

static void seat_name(void *d, struct wl_seat *s, const char *name) {
  (void)d, (void)s, (void)name;
}

static const struct wl_seat_listener SEAT = {
    .capabilities = seat_caps,
    .name = seat_name,
};

/* --- setup --- */

CTUI_WM_RWM_FRAMES *ctui_wm_rwm_frames_new(struct wl_display *display,
                                           const CTUI_WM_RWM_FRAME_CB *cb,
                                           void *ctx) {
  CTUI_WM_RWM_FRAMES *f = calloc(1, sizeof *f);
  if (!f) {
    return NULL;
  }
  f->display = display;
  f->cb = *cb;
  f->ctx = ctx;
  f->points = 11;
  ctui_wm_raster_kitty_font(f->family, sizeof f->family, &f->points);
  ctui_wm_palette_default(&f->pal);
  /* the bar's height from the font at scale 1 */
  CTUI_WM_RASTER *r = ctui_wm_raster_open(f->family[0] ? f->family : NULL,
                                          f->points * 96.0 / 72.0);
  if (!r) {
    free(f);
    return NULL;
  }
  int cw, ch;
  ctui_wm_raster_cell(r, &cw, &ch);
  ctui_wm_raster_free(r);
  f->title_h = ch + 2 * PAD;
  return f;
}

void ctui_wm_rwm_frames_free(CTUI_WM_RWM_FRAMES *f) {
  if (!f) {
    return;
  }
  if (f->shape) {
    wp_cursor_shape_device_v1_destroy(f->shape);
  }
  if (f->pointer) {
    wl_pointer_release(f->pointer);
  }
  free(f);
}

void ctui_wm_rwm_frames_global(CTUI_WM_RWM_FRAMES *f, struct wl_registry *reg,
                               uint32_t name, const char *iface,
                               uint32_t version) {
  if (strcmp(iface, wl_compositor_interface.name) == 0 && !f->compositor) {
    f->compositor = wl_registry_bind(reg, name, &wl_compositor_interface,
                                     version < 4 ? version : 4);
  } else if (strcmp(iface, wl_shm_interface.name) == 0 && !f->shm) {
    f->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
  } else if (strcmp(iface, wp_viewporter_interface.name) == 0) {
    f->viewporter = wl_registry_bind(reg, name, &wp_viewporter_interface, 1);
  } else if (strcmp(iface, wp_fractional_scale_manager_v1_interface.name) ==
             0) {
    f->fractional = wl_registry_bind(
        reg, name, &wp_fractional_scale_manager_v1_interface, 1);
  } else if (strcmp(iface, wp_single_pixel_buffer_manager_v1_interface.name) ==
             0) {
    f->pixel = wl_registry_bind(
        reg, name, &wp_single_pixel_buffer_manager_v1_interface, 1);
  } else if (strcmp(iface, wp_cursor_shape_manager_v1_interface.name) == 0) {
    f->shapes =
        wl_registry_bind(reg, name, &wp_cursor_shape_manager_v1_interface, 1);
  } else if (strcmp(iface, wl_seat_interface.name) == 0 && !f->seat) {
    /* the first seat's pointer; river_seat_v1 names the same seats */
    /* v3: wl_pointer.release, and no frame/axis events to handle */
    f->seat = wl_registry_bind(reg, name, &wl_seat_interface,
                               version < 3 ? version : 3);
    wl_seat_add_listener(f->seat, &SEAT, f);
  }
}

int ctui_wm_rwm_frames_ready(const CTUI_WM_RWM_FRAMES *f) {
  return f && f->compositor && f->shm;
}

int ctui_wm_rwm_frames_title_h(const CTUI_WM_RWM_FRAMES *f) {
  return f ? f->title_h : 0;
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
static uint32_t pixel_channel(uint8_t c, double alpha) {
  return (uint32_t)(c / 255.0 * alpha * UINT32_MAX);
}

CTUI_WM_RWM_SWEEP *ctui_wm_rwm_sweep_new(CTUI_WM_RWM_FRAMES *f,
                                         struct river_window_manager_v1 *wm,
                                         const uint8_t rgb[3], int line) {
  if (!f || !f->compositor || !f->viewporter || !f->pixel) {
    return NULL;
  }
  CTUI_WM_RWM_SWEEP *s = calloc(1, sizeof *s);
  if (!s) {
    return NULL;
  }
  s->line = line > 0 ? line : 2;
  for (int i = 0; i < SWEEP_PARTS; i++) {
    double a = i == 0 ? 0.18 : 1.0;
    s->part[i].surface = wl_compositor_create_surface(f->compositor);
    s->part[i].shell =
        river_window_manager_v1_get_shell_surface(wm, s->part[i].surface);
    s->part[i].node = river_shell_surface_v1_get_node(s->part[i].shell);
    s->part[i].viewport =
        wp_viewporter_get_viewport(f->viewporter, s->part[i].surface);
    s->part[i].buffer =
        wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(
            f->pixel, pixel_channel(rgb[0], a), pixel_channel(rgb[1], a),
            pixel_channel(rgb[2], a), (uint32_t)(a * UINT32_MAX));
    /* no input: the drag goes on under it */
    struct wl_region *none = wl_compositor_create_region(f->compositor);
    wl_surface_set_input_region(s->part[i].surface, none);
    wl_region_destroy(none);
    wl_surface_attach(s->part[i].surface, s->part[i].buffer, 0, 0);
    wl_surface_damage_buffer(s->part[i].surface, 0, 0, 1, 1);
  }
  return s;
}

void ctui_wm_rwm_sweep_free(CTUI_WM_RWM_SWEEP *s) {
  if (!s) {
    return;
  }
  for (int i = 0; i < SWEEP_PARTS; i++) {
    wp_viewport_destroy(s->part[i].viewport);
    river_node_v1_destroy(s->part[i].node);
    river_shell_surface_v1_destroy(s->part[i].shell);
    wl_surface_destroy(s->part[i].surface);
    wl_buffer_destroy(s->part[i].buffer);
  }
  free(s);
}

void ctui_wm_rwm_sweep_render(CTUI_WM_RWM_SWEEP *s, int x, int y, int w,
                              int h) {
  if (!s) {
    return;
  }
  int l = s->line;
  w = w > 1 ? w : 1;
  h = h > 1 ? h : 1;
  int box[SWEEP_PARTS][4] = {
      {x, y, w, h}, {x, y, w, l},         {x, y + h - l, w, l},
      {x, y, l, h}, {x + w - l, y, l, h},
  };
  for (int i = 0; i < SWEEP_PARTS; i++) {
    river_node_v1_set_position(s->part[i].node, box[i][0], box[i][1]);
    river_node_v1_place_top(s->part[i].node);
    wp_viewport_set_destination(s->part[i].viewport,
                                box[i][2] > 0 ? box[i][2] : 1,
                                box[i][3] > 0 ? box[i][3] : 1);
    wl_surface_commit(s->part[i].surface);
  }
}
