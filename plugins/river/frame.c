/* memfd_create(): not C11 */
#define _GNU_SOURCE

#include "frame.h"

#include "caption.h"
#include "cursor-shape-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "raster.h"
#include "river-window-management-v1-client-protocol.h"
#include "single-pixel-buffer-v1-client-protocol.h"
#include "viewporter-client-protocol.h"

#include "ctui.h"
#include "look/control.h"

#include <errno.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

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

/* what a surface's user data points at: its frame and which part */
typedef struct {
  CTUI_WM_RWM_FRAME *frame;
  int ring;
} SURF_TAG;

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
  /* what's shown */
  int shown, w, h, border, bar_w, ring_w, ring_h;
  char *title;
  CTUI_WM_RWM_TITLEBAR look; /* its title is the frame's own copy */
  CTUI_LOOK caption;         /* look.look points here when it has one */
  int drawn;                 /* look/size/scale are what the bar shows */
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

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* --- buffers --- */

static void buffer_release(void *data, struct wl_buffer *buffer) {
  (void)buffer;
  ((BUF *)data)->busy = 0;
}

static const struct wl_buffer_listener BUFFER_LISTENER = {.release =
                                                              buffer_release};

static void buf_free(BUF *b) {
  if (b->buffer) {
    wl_buffer_destroy(b->buffer);
  }
  if (b->pixels) {
    munmap(b->pixels, b->size);
  }
  *b = (BUF){0};
}

static int buf_make(CTUI_WM_RWM_FRAMES *f, BUF *b, int width, int height) {
  buf_free(b);
  int stride = width * 4;
  size_t size = (size_t)stride * (size_t)height;
  int fd = memfd_create("ctui-wm-frame", MFD_CLOEXEC);
  if (fd < 0 || ftruncate(fd, (off_t)size) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - no frame buffer: %s\n",
              strerror(errno));
    if (fd >= 0) {
      close(fd);
    }
    return -1;
  }
  b->pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (b->pixels == MAP_FAILED) {
    b->pixels = NULL;
    close(fd);
    return -1;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(f->shm, fd, (int32_t)size);
  b->buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride,
                                        WL_SHM_FORMAT_XRGB8888);
  wl_shm_pool_destroy(pool);
  close(fd);
  wl_buffer_add_listener(b->buffer, &BUFFER_LISTENER, b);
  b->size = size;
  b->width = width;
  b->height = height;
  return 0;
}

/* --- drawing --- */

/* 0..1 of a pixel covered by a shape at signed distance d (inside < 0) */
static double coverage(double d) {
  return d <= -0.5 ? 1 : d >= 0.5 ? 0 : 0.5 - d;
}

static uint32_t blend(uint32_t px, const uint8_t rgb[3], double a) {
  uint32_t out = 0;
  for (int k = 0; k < 3; k++) {
    int sh = 16 - 8 * k;
    double v = ((px >> sh) & 0xff) * (1 - a) + rgb[k] * a;
    out |= (uint32_t)(v + 0.5) << sh;
  }
  return out;
}

/* distance from (x, y) to the segment (ax, ay)-(bx, by) */
static double seg_dist(double x, double y, double ax, double ay, double bx,
                       double by) {
  double dx = bx - ax, dy = by - ay;
  double t = ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  double ex = x - ax - t * dx, ey = y - ay - t * dy;
  return sqrt(ex * ex + ey * ey);
}

/* a traffic light: a filled circle of radius r at (cx, cy), antialiased,
 * with its sign (x - +) drawn dark on it */
static void paint_light(uint32_t *px, int stride, int w, int h, double cx,
                        double cy, double r, const CTUI_WM_RWM_LIGHT *l) {
  static const uint8_t INK[3] = {0x4d, 0x10, 0x08};
  double arm = r * 0.5, pen = r / 6 > 0.75 ? r / 6 : 0.75;
  double d45 = arm * 0.7071;
  for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) {
    for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
      if (x < 0 || y < 0 || x >= w || y >= h) {
        continue;
      }
      double fx = x + 0.5, fy = y + 0.5;
      double a = coverage(hypot(fx - cx, fy - cy) - r);
      if (a <= 0) {
        continue;
      }
      uint32_t *p = &px[y * stride + x];
      *p = blend(*p, l->rgb, a);
      double sd = 1e9;
      if (l->sign == 'x') {
        sd = fmin(seg_dist(fx, fy, cx - d45, cy - d45, cx + d45, cy + d45),
                  seg_dist(fx, fy, cx - d45, cy + d45, cx + d45, cy - d45));
      } else if (l->sign == '-' || l->sign == '+') {
        sd = seg_dist(fx, fy, cx - arm, cy, cx + arm, cy);
        if (l->sign == '+') {
          sd = fmin(sd, seg_dist(fx, fy, cx, cy - arm, cx, cy + arm));
        }
      }
      double ink = coverage(sd - pen / 2) * a * 0.8;
      if (ink > 0) {
        *p = blend(*p, INK, ink);
      }
    }
  }
}

/* a caption button: the look's BUTTON control painted into r of the bar
 * (pw px a row), over the caption where it leaves pixels clear */
static void paint_button(uint32_t *px, int pw, const CTUI_LOOK *l,
                         const CTUI_WM_RWM_RECT *r, CTUI_LOOK_GLYPH glyph,
                         unsigned flags) {
  unsigned char *rgba = malloc((size_t)r->w * (size_t)r->h * 4);
  if (!rgba) {
    return;
  }
  CTUI_LOOK_CONTROL c = {
      .kind = CTUI_LOOK_CTL_BUTTON, .flags = flags, .glyph = glyph};
  ctui_look_control_paint(&c, l, rgba, r->w, r->h);
  for (int y = 0; y < r->h; y++) {
    for (int x = 0; x < r->w; x++) {
      const unsigned char *q = rgba + ((size_t)y * (size_t)r->w + x) * 4;
      if (q[3]) {
        uint32_t *p = &px[(r->y + y) * pw + r->x + x];
        *p = blend(*p, q, q[3] / 255.0);
      }
    }
  }
  free(rgba);
}

/* the look's caption buttons, laid out in cap */
static void paint_buttons(const CTUI_WM_RWM_FRAME *fr, uint32_t *px, int pw,
                          const CTUI_WM_RWM_CAPTION *cap) {
  const CTUI_WM_RWM_TITLEBAR *bar = &fr->look;
  for (int i = 0; i < CTUI_WM_RWM_CAPTION_BUTTONS; i++) {
    if (cap->button[i].w <= 0) {
      continue;
    }
    CTUI_WM_RWM_PART part = ctui_wm_rwm_caption_part(i);
    CTUI_LOOK_GLYPH g = part == CTUI_WM_RWM_PART_MINIMIZE
                            ? CTUI_LOOK_GLYPH_MINIMIZE
                        : part == CTUI_WM_RWM_PART_CLOSE ? CTUI_LOOK_GLYPH_CLOSE
                        : bar->maximized ? CTUI_LOOK_GLYPH_RESTORE
                                         : CTUI_LOOK_GLYPH_MAXIMIZE;
    unsigned flags = 0;
    if (!(bar->buttons & ctui_wm_rwm_caption_flag(i))) {
      flags |= CTUI_LOOK_CTL_OFF;
    } else if (bar->pressed == part && bar->hover == part) {
      flags |= CTUI_LOOK_CTL_PRESSED;
    }
    paint_button(px, pw, bar->look, &cap->button[i], g, flags);
  }
}

/* the lights, each centered on its cells, as big as they allow */
static void paint_lights(const CTUI_WM_RWM_FRAME *fr, uint32_t *px, int pw,
                         int ph, int cw, int ch) {
  double span = CTUI_WM_RWM_LIGHT_CELLS * cw;
  double r = (span < ch ? span : ch) * 0.4;
  for (int i = 0; i < CTUI_WM_RWM_LIGHTS; i++) {
    CTUI_WM_RWM_LIGHT l;
    ctui_wm_rwm_titlebar_light(&fr->look, i, &l);
    if ((l.col + CTUI_WM_RWM_LIGHT_CELLS) * cw <= pw) {
      paint_light(px, pw, pw, ph, l.col * cw + span / 2, ph / 2.0, r, &l);
    }
  }
}

/* draws the bar at its size and scale and commits it (sync: as part of
 * the render sequence under way): 0, or -1 when it couldn't */
static int bar_draw(CTUI_WM_RWM_FRAME *fr, int sync) {
  CTUI_WM_RWM_FRAMES *f = fr->f;
  int lw = fr->bar_w, lh = f->title_h;
  int pw = (lw * fr->scale120 + 60) / 120, ph = (lh * fr->scale120 + 60) / 120;
  if (pw <= 0 || ph <= 0) {
    return -1;
  }
  BUF *b = !fr->bufs[0].busy   ? &fr->bufs[0]
           : !fr->bufs[1].busy ? &fr->bufs[1]
                               : NULL;
  if (!b) {
    return -1;
  }
  if ((b->width != pw || b->height != ph) && buf_make(f, b, pw, ph) != 0) {
    return -1;
  }
  if (!fr->raster || fr->raster_scale120 != fr->scale120) {
    ctui_wm_raster_free(fr->raster);
    fr->raster =
        ctui_wm_raster_open(f->family[0] ? f->family : NULL,
                            f->points * 96.0 / 72.0 * fr->scale120 / 120.0);
    fr->raster_scale120 = fr->scale120;
    if (!fr->raster) {
      return -1;
    }
  }
  int cw, ch;
  ctui_wm_raster_cell(fr->raster, &cw, &ch);
  CTUI_WM_RWM_CAPTION cap;
  int tx = 0, tw = pw;
  if (fr->look.look) {
    ctui_wm_rwm_caption_layout(pw, ph, fr->scale120, &cap);
    tx = cap.title.x, tw = cap.title.w;
  }
  int cols = tw / cw > 0 ? tw / cw : 1;
  if (!fr->screen || fr->screen->cols != cols) {
    /* not ctui_screen_resize(): that one clears the terminal */
    if (fr->screen) {
      ctui_screen_free(fr->screen);
    }
    fr->screen = ctui_screen_create(1, cols);
    if (!fr->screen) {
      return -1;
    }
  }
  ctui_wm_rwm_titlebar_render(fr->screen, &fr->look);
  uint8_t bg[3], fg[3];
  memcpy(bg, fr->look.bg, 3);
  if (fr->look.look) {
    ctui_wm_rwm_caption_colors(fr->look.look, fr->look.active, bg, fg);
  }
  ctui_wm_raster_fill(b->pixels, pw, pw, ph, 0, 0, pw, ph,
                      (uint32_t)bg[0] << 16 | (uint32_t)bg[1] << 8 | bg[2]);
  ctui_wm_raster_draw(fr->raster, fr->screen, NULL, &f->pal, b->pixels, pw, pw,
                      ph, tx, (ph - ch) / 2);
  if (fr->look.look) {
    paint_buttons(fr, b->pixels, pw, &cap);
  } else {
    paint_lights(fr, b->pixels, pw, ph, cw, ch);
  }
  if (sync) {
    river_decoration_v1_sync_next_commit(fr->bar);
  }
  wl_surface_attach(fr->bar_surface, b->buffer, 0, 0);
  wl_surface_damage_buffer(fr->bar_surface, 0, 0, pw, ph);
  if (fr->bar_viewport) {
    wp_viewport_set_destination(fr->bar_viewport, lw, lh);
  }
  wl_surface_commit(fr->bar_surface);
  b->busy = 1;
  fr->drawn = 1;
  return 0;
}

static void ring_size(CTUI_WM_RWM_FRAME *fr, int sync) {
  if (!fr->ring) {
    return;
  }
  if (sync) {
    river_decoration_v1_sync_next_commit(fr->ring);
  }
  wl_surface_attach(fr->ring_surface, fr->ring_buffer, 0, 0);
  wl_surface_damage_buffer(fr->ring_surface, 0, 0, 1, 1);
  wp_viewport_set_destination(fr->ring_viewport, fr->ring_w, fr->ring_h);
  wl_surface_commit(fr->ring_surface);
}

static void frame_hide(CTUI_WM_RWM_FRAME *fr) {
  wl_surface_attach(fr->bar_surface, NULL, 0, 0);
  wl_surface_commit(fr->bar_surface);
  if (fr->ring) {
    wl_surface_attach(fr->ring_surface, NULL, 0, 0);
    wl_surface_commit(fr->ring_surface);
  }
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
  if (bar->buttons != fr->look.buttons || bar->active != fr->look.active ||
      bar->maximized != fr->look.maximized || !bar->look != !fr->look.look ||
      (bar->look && memcmp(bar->look, &fr->caption, sizeof fr->caption)) ||
      memcmp(bar->bg, fr->look.bg, sizeof bar->bg) != 0) {
    fr->drawn = 0;
  }
  if (bar->look) {
    fr->caption = *bar->look;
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
    bar_draw(fr, 1);
  }
  if (sized) {
    ring_size(fr, 1);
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
      bar_draw(fr, 0);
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
  fr->bar_tag = (SURF_TAG){fr, 0};
  fr->ring_tag = (SURF_TAG){fr, 1};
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
  buf_free(&fr->bufs[0]);
  buf_free(&fr->bufs[1]);
  ctui_wm_raster_free(fr->raster);
  if (fr->screen) {
    ctui_screen_free(fr->screen);
  }
  free(fr->title);
  free(fr);
}

/* --- the pointer --- */

/* where on the ring (x, y in it): the edges a drag there resizes */
static uint32_t ring_edges(const CTUI_WM_RWM_FRAME *fr, double x, double y) {
  uint32_t e = 0;
  int w = fr->ring_w, h = fr->ring_h;
  int near_top = y < RING + CORNER, near_bottom = y >= h - RING - CORNER;
  int near_left = x < RING + CORNER, near_right = x >= w - RING - CORNER;
  if (y < RING || ((x < RING || x >= w - RING) && near_top)) {
    e |= RIVER_WINDOW_V1_EDGES_TOP;
  }
  if (y >= h - RING || ((x < RING || x >= w - RING) && near_bottom)) {
    e |= RIVER_WINDOW_V1_EDGES_BOTTOM;
  }
  if (x < RING || ((y < RING || y >= h - RING) && near_left)) {
    e |= RIVER_WINDOW_V1_EDGES_LEFT;
  }
  if (x >= w - RING || ((y < RING || y >= h - RING) && near_right)) {
    e |= RIVER_WINDOW_V1_EDGES_RIGHT;
  }
  return e;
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
    int pw = (fr->bar_w * fr->scale120 + 60) / 120;
    int ph = (fr->f->title_h * fr->scale120 + 60) / 120;
    CTUI_WM_RWM_CAPTION cap;
    ctui_wm_rwm_caption_layout(pw, ph, fr->scale120, &cap);
    return ctui_wm_rwm_caption_hit(&cap, pw, ph, fr->look.buttons,
                                   (int)(x * fr->scale120 / 120),
                                   (int)(y * fr->scale120 / 120));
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
  if (tag && tag->ring) {
    shape = edge_shape(ring_edges(tag->frame, f->px, f->py));
  } else if (tag) {
    hover = bar_part(tag->frame, f->px, f->py);
    if (hover == CTUI_WM_RWM_PART_TITLE) {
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
      bar_draw(tag->frame, 0);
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
    bar_draw(fr, 0);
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
      bar_draw(tag->frame, 0);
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
    if (tag->ring) {
      f->cb.press(f->ctx, fr->user, CTUI_WM_RWM_PART_NONE,
                  ring_edges(fr, f->px, f->py), 0);
      return;
    }
    CTUI_WM_RWM_PART part = bar_part(fr, f->px, f->py);
    if (part == CTUI_WM_RWM_PART_TITLE) {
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
