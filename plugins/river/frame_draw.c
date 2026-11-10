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

void ctui_wm_rwm_frame_buf_free(BUF *b) {
  if (b->buffer) {
    wl_buffer_destroy(b->buffer);
  }
  if (b->pixels) {
    munmap(b->pixels, b->size);
  }
  *b = (BUF){0};
}

static int buf_make(CTUI_WM_RWM_FRAMES *f, BUF *b, int width, int height) {
  ctui_wm_rwm_frame_buf_free(b);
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

/* the bar's height: the caption, and in a look the frame's top above it */
int ctui_wm_rwm_frame_bar_h(const CTUI_WM_RWM_FRAME *fr) {
  return fr->f->title_h + (fr->look.look ? fr->border : 0);
}

/* logical px at the frame's scale, whole device px */
int ctui_wm_rwm_frame_dev(const CTUI_WM_RWM_FRAME *fr, int v) {
  return (v * fr->scale120 + 60) / 120;
}

/* 95's window frame: one raised box of the whole frame (fw x fh device
 * px) with the face inside, the part of it at (ox, oy) painted into px
 * (pw x ph). Paint clips to the canvas, so every side is the same call
 * and the corners meet. */
static void paint_frame(uint32_t *px, int pw, int ph, int ox, int oy, int fw,
                        int fh, const CTUI_LOOK *l) {
  unsigned char *rgba = calloc((size_t)pw * (size_t)ph, 4);
  if (!rgba) {
    return;
  }
  CTUI_LOOK_CANVAS cv = {rgba, pw, ph};
  /* the look's bevel in device px at any scale: whole lines, 95's 2 */
  ctui_look_paint_box(&cv, -ox, -oy, fw, fh, l, CTUI_LOOK_PAINT_RAISED,
                      l->bevel, l->outline, l->color[CTUI_LOOK_FACE]);
  for (int i = 0; i < pw * ph; i++) {
    const unsigned char *q = rgba + (size_t)i * 4;
    px[i] = (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2];
  }
  free(rgba);
}

void ctui_wm_rwm_frame_icon_load(CTUI_WM_RWM_FRAME *fr) {
  if (fr->icon_scale == fr->scale120) {
    return;
  }
  free(fr->icon_px);
  fr->icon_px = NULL;
  fr->icon_w = fr->icon_h = 0;
  fr->icon_scale = fr->scale120;
  if (!fr->icon_path) {
    return;
  }
  /* 16 px, or the supervisor's sibling half again as big where 16 px
   * would come out at 24 device px or more */
  char big[4096 + 64];
  int big_side = ctui_wm_icons_big_path(fr->icon_path, 16, big, sizeof big);
  const char *path = big_side && ctui_wm_rwm_frame_dev(fr, 16) >= big_side
                         ? big
                         : fr->icon_path;
  if (ctui_look_png_load(path, &fr->icon_px, &fr->icon_w, &fr->icon_h) != 0 &&
      (path == fr->icon_path ||
       ctui_look_png_load(fr->icon_path, &fr->icon_px, &fr->icon_w,
                          &fr->icon_h) != 0)) {
    fr->icon_px = NULL;
    fr->icon_w = fr->icon_h = 0;
  }
}

/* the icon's RGBA over the caption at r */
static void paint_icon(const CTUI_WM_RWM_FRAME *fr, uint32_t *px, int pw,
                       int ph, const CTUI_WM_RWM_RECT *r) {
  if (!fr->icon_px) {
    return;
  }
  for (int y = 0; y < fr->icon_h && r->y + y < ph; y++) {
    for (int x = 0; x < fr->icon_w && r->x + x < pw; x++) {
      const unsigned char *q =
          fr->icon_px + ((size_t)y * (size_t)fr->icon_w + (size_t)x) * 4;
      if (q[3]) {
        uint32_t *p = &px[(r->y + y) * pw + r->x + x];
        *p = blend(*p, q, q[3] / 255.0);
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
int ctui_wm_rwm_frame_bar_draw(CTUI_WM_RWM_FRAME *fr, int sync) {
  CTUI_WM_RWM_FRAMES *f = fr->f;
  int lw = fr->bar_w, lh = ctui_wm_rwm_frame_bar_h(fr);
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
  /* the caption's box: the whole bar, or inside the frame's top */
  int bd = fr->look.look ? ctui_wm_rwm_frame_dev(fr, fr->border) : 0;
  int cx = bd, cy = bd, cpw = pw - 2 * bd, cph = ph - bd;
  int tx = 0, tw = pw;
  if (fr->look.look) {
    ctui_wm_rwm_frame_icon_load(fr);
    ctui_wm_rwm_caption_layout(cpw, cph, fr->scale120,
                               fr->icon_px ? fr->icon_w : 0, &cap);
    for (int i = 0; i < CTUI_WM_RWM_CAPTION_BUTTONS; i++) {
      cap.button[i].x += cx, cap.button[i].y += cy;
    }
    cap.icon.x += cx, cap.icon.y += cy;
    tx = cx + cap.title.x, tw = cap.title.w;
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
  if (fr->look.look) {
    int fh = ph + ctui_wm_rwm_frame_dev(fr, fr->h) + bd;
    paint_frame(b->pixels, pw, ph, 0, 0, pw, fh, fr->look.look);
  }
  ctui_wm_raster_fill(b->pixels, pw, pw, ph, cx, cy, cpw, cph,
                      (uint32_t)bg[0] << 16 | (uint32_t)bg[1] << 8 | bg[2]);
  ctui_wm_raster_draw(fr->raster, fr->screen, NULL, &f->pal, b->pixels, pw, pw,
                      ph, tx, cy + (cph - ch) / 2);
  if (fr->look.look) {
    paint_buttons(fr, b->pixels, pw, &cap);
    if (cap.icon.w > 0) {
      paint_icon(fr, b->pixels, pw, ph, &cap.icon);
    }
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

void ctui_wm_rwm_frame_ring_size(CTUI_WM_RWM_FRAME *fr, int sync) {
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

/* --- the frame's sides, in a look --- */

static int strips_make(CTUI_WM_RWM_FRAME *fr) {
  CTUI_WM_RWM_FRAMES *f = fr->f;
  if (fr->strips[0].surface) {
    return 0;
  }
  if (!f->viewporter) {
    return -1;
  }
  for (int i = 0; i < STRIPS; i++) {
    STRIP *st = &fr->strips[i];
    st->tag = (SURF_TAG){fr, 1, i};
    st->surface = wl_compositor_create_surface(f->compositor);
    wl_surface_set_user_data(st->surface, &st->tag);
    st->deco = river_window_v1_get_decoration_above(fr->win, st->surface);
    st->viewport = wp_viewporter_get_viewport(f->viewporter, st->surface);
  }
  return 0;
}

void ctui_wm_rwm_frame_strips_free(CTUI_WM_RWM_FRAME *fr) {
  for (int i = 0; i < STRIPS; i++) {
    STRIP *st = &fr->strips[i];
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

void ctui_wm_rwm_frame_strips_hide(CTUI_WM_RWM_FRAME *fr) {
  for (int i = 0; i < STRIPS; i++) {
    STRIP *st = &fr->strips[i];
    if (st->shown) {
      wl_surface_attach(st->surface, NULL, 0, 0);
      wl_surface_commit(st->surface);
      st->shown = 0;
    }
  }
  fr->strips_drawn = 0;
}

/* side i of the frame round a w x h window, border px wide: placed (moved)
 * and drawn (drawn: its look and size changed) */
static void strip_draw(CTUI_WM_RWM_FRAME *fr, int i, int sync, int moved,
                       int draw) {
  STRIP *st = &fr->strips[i];
  CTUI_WM_RWM_SIDE sd;
  ctui_wm_rwm_frame_side(i, fr->w, fr->h, fr->border, fr->f->title_h,
                         fr->scale120, &sd);
  if (sd.pw <= 0 || sd.ph <= 0 || sd.lh <= 0) {
    return;
  }
  if (sync) {
    river_decoration_v1_sync_next_commit(st->deco);
  }
  if (moved || !st->shown) {
    river_decoration_v1_set_offset(st->deco, sd.x, sd.y);
  }
  if (draw || !st->shown) {
    BUF *b = !st->bufs[0].busy   ? &st->bufs[0]
             : !st->bufs[1].busy ? &st->bufs[1]
                                 : NULL;
    if (!b || ((b->width != sd.pw || b->height != sd.ph) &&
               buf_make(fr->f, b, sd.pw, sd.ph))) {
      return;
    }
    paint_frame(b->pixels, sd.pw, sd.ph, sd.ox, sd.oy, sd.fw, sd.fh,
                fr->look.look);
    wl_surface_attach(st->surface, b->buffer, 0, 0);
    wl_surface_damage_buffer(st->surface, 0, 0, sd.pw, sd.ph);
    b->busy = 1;
  }
  wp_viewport_set_destination(st->viewport, sd.lw, sd.lh);
  wl_surface_commit(st->surface);
  st->shown = 1;
}

void ctui_wm_rwm_frame_strips_render(CTUI_WM_RWM_FRAME *fr, int sync, int moved,
                                     int sized) {
  if (strips_make(fr) != 0) {
    return;
  }
  int draw = sized || !fr->strips_drawn;
  if (!moved && !draw) {
    return;
  }
  for (int i = 0; i < STRIPS; i++) {
    strip_draw(fr, i, sync, moved || sized, draw);
  }
  fr->strips_drawn = 1;
}
