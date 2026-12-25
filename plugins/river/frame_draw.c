/* memfd_create(): not C11 */
#define _GNU_SOURCE

#include "frame_internal.h"

#include "river-window-management-v1-client-protocol.h"
#include "viewporter-client-protocol.h"

#include "look/control.h"
#include "look/png.h"
#include "xdg/icons.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* --- buffers --- */

static void buffer_release(void *data, struct wl_buffer *buffer) {
  (void)buffer;
  ((BUF *)data)->busy = 0;
}

static const struct wl_buffer_listener BUFFER_LISTENER = {.release =
                                                              buffer_release};

void ctui_wm_rwm_frame_buf_free(BUF *buf) {
  if (buf->buffer) {
    wl_buffer_destroy(buf->buffer);
  }

  if (buf->pixels) {
    munmap(buf->pixels, buf->size);
  }

  *buf = (BUF){0};
}

static int buf_make(CTUI_WM_RWM_FRAMES *frames, BUF *buf, int width,
                    int height) {
  ctui_wm_rwm_frame_buf_free(buf);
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

  buf->pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (buf->pixels == MAP_FAILED) {
    buf->pixels = NULL;
    close(fd);
    return -1;
  }

  struct wl_shm_pool *pool = wl_shm_create_pool(frames->shm, fd, (int32_t)size);
  buf->buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride,
                                          WL_SHM_FORMAT_XRGB8888);
  wl_shm_pool_destroy(pool);
  close(fd);
  wl_buffer_add_listener(buf->buffer, &BUFFER_LISTENER, buf);
  buf->size = size;
  buf->width = width;
  buf->height = height;

  return 0;
}

/* --- drawing --- */

/* 0..1 of a pixel covered by a shape at signed `distance` (inside < 0) */
static double coverage(double distance) {
  return distance <= -0.5 ? 1 : distance >= 0.5 ? 0 : 0.5 - distance;
}

static uint32_t blend(uint32_t px, const uint8_t rgb[3], double alpha) {
  uint32_t out = 0;
  for (int k = 0; k < 3; k++) {
    int shown_h = 16 - 8 * k;
    double value = ((px >> shown_h) & 0xff) * (1 - alpha) + rgb[k] * alpha;

    out |= (uint32_t)(value + 0.5) << shown_h;
  }

  return out;
}

/* distance from (x, y) to the segment (ax, ay)-(bx, by) */
static double seg_dist(double x, double y, double ax, double ay, double bx,
                       double by) {
  double dx = bx - ax;
  double dy = by - ay;
  double frac = ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy);
  frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
  double ex = x - ax - frac * dx;
  double ey = y - ay - frac * dy;

  return sqrt(ex * ex + ey * ey);
}

/* a traffic light: a filled circle of `radius` at (cx, cy), antialiased,
 * with its sign (x - +) drawn dark on it */
static void paint_light(uint32_t *px, int stride, int w, int h, double cx,
                        double cy, double radius,
                        const CTUI_WM_RWM_LIGHT *light) {
  static const uint8_t INK[3] = {0x4d, 0x10, 0x08};
  double arm = radius * 0.5;
  double pen = radius / 6 > 0.75 ? radius / 6 : 0.75;
  double d45 = arm * 0.7071;

  for (int y = (int)(cy - radius - 1); y <= (int)(cy + radius + 1); y++) {
    for (int x = (int)(cx - radius - 1); x <= (int)(cx + radius + 1); x++) {
      if (x < 0 || y < 0 || x >= w || y >= h) {
        continue;
      }

      double px_x = x + 0.5;
      double px_y = y + 0.5;
      double alpha = coverage(hypot(px_x - cx, px_y - cy) - radius);

      if (alpha <= 0) {
        continue;
      }

      uint32_t *pixel = &px[y * stride + x];
      *pixel = blend(*pixel, light->rgb, alpha);
      double sign_dist = 1e9;

      if (light->sign == 'x') {
        sign_dist =
            fmin(seg_dist(px_x, px_y, cx - d45, cy - d45, cx + d45, cy + d45),
                 seg_dist(px_x, px_y, cx - d45, cy + d45, cx + d45, cy - d45));
      }

      else if (light->sign == '-' || light->sign == '+') {
        sign_dist = seg_dist(px_x, px_y, cx - arm, cy, cx + arm, cy);
        if (light->sign == '+') {
          sign_dist =
              fmin(sign_dist, seg_dist(px_x, px_y, cx, cy - arm, cx, cy + arm));
        }
      }

      double ink = coverage(sign_dist - pen / 2) * alpha * 0.8;
      if (ink > 0) {
        *pixel = blend(*pixel, INK, ink);
      }
    }
  }
}

/* the bar's height: the caption, and in a look the frame's top above it */
int ctui_wm_rwm_frame_bar_h(const CTUI_WM_RWM_FRAME *frame) {
  return frame->f->title_h + (frame->look.look ? frame->border : 0);
}

/* logical px at the frame's scale, whole device px */
int ctui_wm_rwm_frame_dev(const CTUI_WM_RWM_FRAME *frame, int value) {
  return (value * frame->scale120 + 60) / 120;
}

/* 95's window frame: one raised box of the whole frame (`frame_w` x `frame_h`
 * device px) with the face inside, the part of it at (ox, oy) painted into px
 * (`px_w` x `px_h`). Paint clips to the canvas, so every side is the same
 * call and the corners meet. */
static void paint_frame(uint32_t *px, int px_w, int px_h, int ox, int oy,
                        int frame_w, int frame_h, const CTUI_LOOK *look) {
  unsigned char *rgba = calloc((size_t)px_w * (size_t)px_h, 4);
  if (!rgba) {
    return;
  }

  CTUI_LOOK_CANVAS canvas = {rgba, px_w, px_h};
  /* the look's bevel in device px at any scale: whole lines, 95's 2 */
  ctui_look_paint_box(&canvas, -ox, -oy, frame_w, frame_h, look,
                      CTUI_LOOK_PAINT_RAISED, look->bevel, look->outline,
                      look->color[CTUI_LOOK_FACE]);

  for (int i = 0; i < px_w * px_h; i++) {
    const unsigned char *cur = rgba + (size_t)i * 4;
    px[i] = (uint32_t)cur[0] << 16 | (uint32_t)cur[1] << 8 | cur[2];
  }

  free(rgba);
}

void ctui_wm_rwm_frame_icon_load(CTUI_WM_RWM_FRAME *frame) {
  if (frame->icon_scale == frame->scale120) {
    return;
  }

  free(frame->icon_px);
  frame->icon_px = NULL;
  frame->icon_w = frame->icon_h = 0;
  frame->icon_scale = frame->scale120;

  if (!frame->icon_path) {
    return;
  }

  /* 16 px, or the supervisor's sibling half again as big where 16 px
   * would come out at 24 device px or more */
  char big[4096 + 64];
  int big_side = ctui_wm_icons_big_path(frame->icon_path, 16, big, sizeof big);
  const char *path = big_side && ctui_wm_rwm_frame_dev(frame, 16) >= big_side
                         ? big
                         : frame->icon_path;

  if (ctui_look_png_load(path, &frame->icon_px, &frame->icon_w,
                         &frame->icon_h) != 0 &&
      (path == frame->icon_path ||
       ctui_look_png_load(frame->icon_path, &frame->icon_px, &frame->icon_w,
                          &frame->icon_h) != 0)) {
    frame->icon_px = NULL;
    frame->icon_w = frame->icon_h = 0;
  }
}

/* the icon's RGBA over the caption at `rect` */
static void paint_icon(const CTUI_WM_RWM_FRAME *frame, uint32_t *px, int px_w,
                       int px_h, const CTUI_WM_RWM_RECT *rect) {
  if (!frame->icon_px) {
    return;
  }

  for (int y = 0; y < frame->icon_h && rect->y + y < px_h; y++) {
    for (int x = 0; x < frame->icon_w && rect->x + x < px_w; x++) {
      const unsigned char *cur =
          frame->icon_px + ((size_t)y * (size_t)frame->icon_w + (size_t)x) * 4;
      if (cur[3]) {
        uint32_t *pixel = &px[(rect->y + y) * px_w + rect->x + x];
        *pixel = blend(*pixel, cur, cur[3] / 255.0);
      }
    }
  }
}

/* a caption button: the look's BUTTON control painted into `rect` of the bar
 * (`px_w` px a row), over the caption where it leaves pixels clear */
static void paint_button(uint32_t *px, int px_w, const CTUI_LOOK *look,
                         const CTUI_WM_RWM_RECT *rect, CTUI_LOOK_GLYPH glyph,
                         unsigned flags) {
  unsigned char *rgba = malloc((size_t)rect->w * (size_t)rect->h * 4);
  if (!rgba) {
    return;
  }

  CTUI_LOOK_CONTROL control = {
      .kind = CTUI_LOOK_CTL_BUTTON, .flags = flags, .glyph = glyph};
  ctui_look_control_paint(&control, look, rgba, rect->w, rect->h);

  for (int y = 0; y < rect->h; y++) {
    for (int x = 0; x < rect->w; x++) {
      const unsigned char *cur = rgba + ((size_t)y * (size_t)rect->w + x) * 4;
      if (cur[3]) {
        uint32_t *pixel = &px[(rect->y + y) * px_w + rect->x + x];
        *pixel = blend(*pixel, cur, cur[3] / 255.0);
      }
    }
  }

  free(rgba);
}

/* the look's caption buttons, laid out in cap */
static void paint_buttons(const CTUI_WM_RWM_FRAME *frame, uint32_t *px,
                          int px_w, const CTUI_WM_RWM_CAPTION *cap) {
  const CTUI_WM_RWM_TITLEBAR *bar = &frame->look;
  for (int i = 0; i < CTUI_WM_RWM_CAPTION_BUTTONS; i++) {
    if (cap->button[i].w <= 0) {
      continue;
    }

    CTUI_WM_RWM_PART part = ctui_wm_rwm_caption_part(i);
    CTUI_LOOK_GLYPH glyph =
        part == CTUI_WM_RWM_PART_MINIMIZE ? CTUI_LOOK_GLYPH_MINIMIZE
        : part == CTUI_WM_RWM_PART_CLOSE  ? CTUI_LOOK_GLYPH_CLOSE
        : bar->maximized                  ? CTUI_LOOK_GLYPH_RESTORE
                                          : CTUI_LOOK_GLYPH_MAXIMIZE;
    unsigned flags = 0;

    if (!(bar->buttons & ctui_wm_rwm_caption_flag(i))) {
      flags |= CTUI_LOOK_CTL_OFF;
    }

    else if (bar->pressed == part && bar->hover == part) {
      flags |= CTUI_LOOK_CTL_PRESSED;
    }

    paint_button(px, px_w, bar->look, &cap->button[i], glyph, flags);
  }
}

/* the lights, each centered on its cells, as big as they allow */
static void paint_lights(const CTUI_WM_RWM_FRAME *frame, uint32_t *px, int px_w,
                         int px_h, int cell_w, int cell_h) {
  double span = CTUI_WM_RWM_LIGHT_CELLS * cell_w;
  double radius = (span < cell_h ? span : cell_h) * 0.4;

  for (int i = 0; i < CTUI_WM_RWM_LIGHTS; i++) {
    CTUI_WM_RWM_LIGHT light;
    ctui_wm_rwm_titlebar_light(&frame->look, i, &light);

    if ((light.col + CTUI_WM_RWM_LIGHT_CELLS) * cell_w <= px_w) {
      paint_light(px, px_w, px_w, px_h, light.col * cell_w + span / 2,
                  px_h / 2.0, radius, &light);
    }
  }
}

/* draws the bar at its size and scale and commits it (sync: as part of
 * the render sequence under way): 0, or -1 when it couldn't */
int ctui_wm_rwm_frame_bar_draw(CTUI_WM_RWM_FRAME *frame, int sync) {
  CTUI_WM_RWM_FRAMES *frames = frame->f;
  int line_w = frame->bar_w;
  int line_h = ctui_wm_rwm_frame_bar_h(frame);
  int px_w = (line_w * frame->scale120 + 60) / 120;
  int px_h = (line_h * frame->scale120 + 60) / 120;

  if (px_w <= 0 || px_h <= 0) {
    return -1;
  }

  BUF *buf = !frame->bufs[0].busy   ? &frame->bufs[0]
             : !frame->bufs[1].busy ? &frame->bufs[1]
                                    : NULL;
  if (!buf) {
    return -1;
  }

  if ((buf->width != px_w || buf->height != px_h) &&
      buf_make(frames, buf, px_w, px_h) != 0) {
    return -1;
  }

  if (!frame->raster || frame->raster_scale120 != frame->scale120) {
    ctui_wm_raster_free(frame->raster);
    frame->raster = ctui_wm_raster_open(
        frames->family[0] ? frames->family : NULL,
        frames->points * 96.0 / 72.0 * frame->scale120 / 120.0);
    frame->raster_scale120 = frame->scale120;

    if (!frame->raster) {
      return -1;
    }
  }

  int cell_w;
  int cell_h;
  ctui_wm_raster_cell(frame->raster, &cell_w, &cell_h);

  CTUI_WM_RWM_CAPTION cap;
  /* the caption's box: the whole bar, or inside the frame's top */
  int border_px =
      frame->look.look ? ctui_wm_rwm_frame_dev(frame, frame->border) : 0;
  int cx = border_px;
  int cy = border_px;
  int cpw = px_w - 2 * border_px;
  int cph = px_h - border_px;
  int tx = 0;
  int text_w = px_w;

  if (frame->look.look) {
    ctui_wm_rwm_frame_icon_load(frame);
    ctui_wm_rwm_caption_layout(cpw, cph, frame->scale120,
                               frame->icon_px ? frame->icon_w : 0, &cap);

    for (int i = 0; i < CTUI_WM_RWM_CAPTION_BUTTONS; i++) {
      cap.button[i].x += cx;
      cap.button[i].y += cy;
    }

    cap.icon.x += cx;
    cap.icon.y += cy;
    tx = cx + cap.title.x;
    text_w = cap.title.w;
  }

  int cols = text_w / cell_w > 0 ? text_w / cell_w : 1;
  if (!frame->screen || frame->screen->cols != cols) {
    /* not ctui_screen_resize(): that one clears the terminal */
    if (frame->screen) {
      ctui_screen_free(frame->screen);
    }

    frame->screen = ctui_screen_create(1, cols);
    if (!frame->screen) {
      return -1;
    }
  }

  ctui_wm_rwm_titlebar_render(frame->screen, &frame->look);
  uint8_t bg[3];
  uint8_t fg[3];

  memcpy(bg, frame->look.bg, 3);
  if (frame->look.look) {
    ctui_wm_rwm_caption_colors(frame->look.look, frame->look.active, bg, fg);
  }

  if (frame->look.look) {
    int frame_h = px_h + ctui_wm_rwm_frame_dev(frame, frame->h) + border_px;
    paint_frame(buf->pixels, px_w, px_h, 0, 0, px_w, frame_h, frame->look.look);
  }

  ctui_wm_raster_fill(buf->pixels, px_w, px_w, px_h, cx, cy, cpw, cph,
                      (uint32_t)bg[0] << 16 | (uint32_t)bg[1] << 8 | bg[2]);
  ctui_wm_raster_draw(frame->raster, frame->screen, NULL, &frames->pal,
                      buf->pixels, px_w, px_w, px_h, tx,
                      cy + (cph - cell_h) / 2);

  if (frame->look.look) {
    paint_buttons(frame, buf->pixels, px_w, &cap);
    if (cap.icon.w > 0) {
      paint_icon(frame, buf->pixels, px_w, px_h, &cap.icon);
    }
  }

  else {
    paint_lights(frame, buf->pixels, px_w, px_h, cell_w, cell_h);
  }

  if (sync) {
    river_decoration_v1_sync_next_commit(frame->bar);
  }

  wl_surface_attach(frame->bar_surface, buf->buffer, 0, 0);
  wl_surface_damage_buffer(frame->bar_surface, 0, 0, px_w, px_h);

  if (frame->bar_viewport) {
    wp_viewport_set_destination(frame->bar_viewport, line_w, line_h);
  }

  wl_surface_commit(frame->bar_surface);
  buf->busy = 1;
  frame->drawn = 1;

  return 0;
}

void ctui_wm_rwm_frame_ring_size(CTUI_WM_RWM_FRAME *frame, int sync) {
  if (!frame->ring) {
    return;
  }

  if (sync) {
    river_decoration_v1_sync_next_commit(frame->ring);
  }

  wl_surface_attach(frame->ring_surface, frame->ring_buffer, 0, 0);
  wl_surface_damage_buffer(frame->ring_surface, 0, 0, 1, 1);
  wp_viewport_set_destination(frame->ring_viewport, frame->ring_w,
                              frame->ring_h);
  wl_surface_commit(frame->ring_surface);
}

/* --- the frame's sides, in a look --- */

static int strips_make(CTUI_WM_RWM_FRAME *frame) {
  CTUI_WM_RWM_FRAMES *frames = frame->f;
  if (frame->strips[0].surface) {
    return 0;
  }

  if (!frames->viewporter) {
    return -1;
  }

  for (int i = 0; i < STRIPS; i++) {
    STRIP *st = &frame->strips[i];
    st->tag = (SURF_TAG){frame, 1, i};
    st->surface = wl_compositor_create_surface(frames->compositor);
    wl_surface_set_user_data(st->surface, &st->tag);
    st->deco = river_window_v1_get_decoration_above(frame->win, st->surface);
    st->viewport = wp_viewporter_get_viewport(frames->viewporter, st->surface);
  }

  return 0;
}

void ctui_wm_rwm_frame_strips_free(CTUI_WM_RWM_FRAME *frame) {
  for (int i = 0; i < STRIPS; i++) {
    STRIP *st = &frame->strips[i];
    if (!st->surface) {
      continue;
    }

    wp_viewport_destroy(st->viewport);
    river_decoration_v1_destroy(st->deco);
    wl_surface_destroy(st->surface);
    ctui_wm_rwm_frame_buf_free(&st->bufs[0]);
    ctui_wm_rwm_frame_buf_free(&st->bufs[1]);
    *st = (STRIP){0};
  }
}

void ctui_wm_rwm_frame_strips_hide(CTUI_WM_RWM_FRAME *frame) {
  for (int i = 0; i < STRIPS; i++) {
    STRIP *st = &frame->strips[i];
    if (st->shown) {
      wl_surface_attach(st->surface, NULL, 0, 0);
      wl_surface_commit(st->surface);
      st->shown = 0;
    }
  }

  frame->strips_drawn = 0;
}

/* side i of the frame round a w x h window, border px wide: placed (moved)
 * and drawn (drawn: its look and size changed) */
static void strip_draw(CTUI_WM_RWM_FRAME *frame, int i, int sync, int moved,
                       int draw) {
  STRIP *st = &frame->strips[i];
  CTUI_WM_RWM_SIDE side;
  ctui_wm_rwm_frame_side(i, frame->w, frame->h, frame->border,
                         frame->f->title_h, frame->scale120, &side);

  if (side.pw <= 0 || side.ph <= 0 || side.lh <= 0) {
    return;
  }

  if (sync) {
    river_decoration_v1_sync_next_commit(st->deco);
  }

  if (moved || !st->shown) {
    river_decoration_v1_set_offset(st->deco, side.x, side.y);
  }

  if (draw || !st->shown) {
    BUF *buf = !st->bufs[0].busy   ? &st->bufs[0]
               : !st->bufs[1].busy ? &st->bufs[1]
                                   : NULL;
    if (!buf || ((buf->width != side.pw || buf->height != side.ph) &&
                 buf_make(frame->f, buf, side.pw, side.ph))) {
      return;
    }

    paint_frame(buf->pixels, side.pw, side.ph, side.ox, side.oy, side.fw,
                side.fh, frame->look.look);
    wl_surface_attach(st->surface, buf->buffer, 0, 0);
    wl_surface_damage_buffer(st->surface, 0, 0, side.pw, side.ph);
    buf->busy = 1;
  }

  wp_viewport_set_destination(st->viewport, side.lw, side.lh);
  wl_surface_commit(st->surface);
  st->shown = 1;
}

void ctui_wm_rwm_frame_strips_render(CTUI_WM_RWM_FRAME *frame, int sync,
                                     int moved, int sized) {
  if (strips_make(frame) != 0) {
    return;
  }

  int draw = sized || !frame->strips_drawn;
  if (!moved && !draw) {
    return;
  }

  for (int i = 0; i < STRIPS; i++) {
    strip_draw(frame, i, sync, moved || sized, draw);
  }

  frame->strips_drawn = 1;
}
