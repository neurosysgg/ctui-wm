#define _GNU_SOURCE /* M_PI */
/* ctui-photo's picture image (photo_internal.h): the view of the
 * picture over the pasteboard, the selection's marching ants, and what a
 * tool shows while it's used -- a marquee's box, a lasso's path, a
 * gradient's line, the crop box with the rest dimmed, the brush's
 * outline. */

#include "photo_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

PHOTO_OVER g_over;
double g_ox0, g_oy0, g_ox1, g_oy1;
double *g_path;
int g_npath, g_cappath;
int g_brush_x = -1, g_brush_y = -1;
int g_crop;

/* the view's raster, kept while nothing it shows changed: the brush's
 * outline moving over it is then a copy, not a render */
static unsigned char *g_base;
static int g_base_w, g_base_h, g_base_gen = -1;
static CTUI_WM_PHOTO_VIEW g_base_view;
static const unsigned char *g_base_px, *g_base_proxy;
static int g_gen; /* the picture's changes */

void ctui_wm_photo_canvas_resize(void) {
  int vw = g_lay.canvas.cols * g_cw, vh = g_lay.canvas.rows * g_ch;
  if (vw == g_view.vw && vh == g_view.vh) {
    return;
  }
  g_view.vw = vw;
  g_view.vh = vh;
  if (g_have_doc) {
    if (g_fitted) {
      ctui_wm_photo_view_fit(&g_view, g_doc.w, g_doc.h);
    } else {
      ctui_wm_photo_view_clamp(&g_view, g_doc.w, g_doc.h);
    }
  }
  g_pic_dirty = 1;
}

void ctui_wm_photo_reset_view(void) {
  g_gen++;
  ctui_wm_photo_pyramid_build(&g_pyr, g_doc.px, g_doc.w, g_doc.h);
  g_view.vw = g_lay.canvas.cols * g_cw;
  g_view.vh = g_lay.canvas.rows * g_ch;
  ctui_wm_photo_view_fit(&g_view, g_doc.w, g_doc.h);
  g_fitted = 1;
  g_pic_dirty = g_chrome_dirty = 1;
}

void ctui_wm_photo_changed(CTUI_WM_PHOTO_RECT r) {
  g_gen++;
  if (g_pyr.w[0] != g_doc.w || g_pyr.h[0] != g_doc.h ||
      g_pyr.px[0] != g_doc.px || r.w <= 0) {
    ctui_wm_photo_pyramid_build(&g_pyr, g_doc.px, g_doc.w, g_doc.h);
  } else {
    ctui_wm_photo_pyramid_update(&g_pyr, g_doc.px, r);
  }
  g_pic_dirty = g_chrome_dirty = 1;
}

void ctui_wm_photo_to_pic(int px, int py, double *ix, double *iy) {
  ctui_wm_photo_view_to_pic(&g_view, px - g_lay.canvas.col * g_cw,
                            py - g_lay.canvas.row * g_ch, ix, iy);
}

/* --- drawing over the view --- */

static unsigned char *g_px;
static int g_w, g_h;

/* a dashed pixel: black or white by its place along the line */
static void dot(int x, int y, int k) {
  if (x < 0 || y < 0 || x >= g_w || y >= g_h) {
    return;
  }
  unsigned char c = ((k + g_ants) >> 2) & 1 ? 0 : 255;
  unsigned char *p = g_px + ((size_t)y * (size_t)g_w + (size_t)x) * 4;
  p[0] = p[1] = p[2] = c;
}

static void line(double x0, double y0, double x1, double y1) {
  double dx = x1 - x0, dy = y1 - y0;
  int n = (int)ceil(fmax(fabs(dx), fabs(dy)));
  for (int i = 0; i <= n; i++) {
    double t = n ? (double)i / n : 0;
    dot((int)lround(x0 + dx * t), (int)lround(y0 + dy * t), i);
  }
}

/* picture -> image px */
static void scr(double ix, double iy, double *sx, double *sy) {
  ctui_wm_photo_view_to_screen(&g_view, ix, iy, sx, sy);
}

static void box_outline(double ax, double ay, double bx, double by) {
  double x0, y0, x1, y1;
  scr(fmin(ax, bx), fmin(ay, by), &x0, &y0);
  scr(fmax(ax, bx), fmax(ay, by), &x1, &y1);
  line(x0, y0, x1, y0);
  line(x1, y0, x1, y1);
  line(x1, y1, x0, y1);
  line(x0, y1, x0, y0);
}

static void ellipse_outline(double ax, double ay, double bx, double by) {
  double x0, y0, x1, y1;
  scr(fmin(ax, bx), fmin(ay, by), &x0, &y0);
  scr(fmax(ax, bx), fmax(ay, by), &x1, &y1);
  double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, rx = (x1 - x0) / 2,
         ry = (y1 - y0) / 2;
  int n = (int)(M_PI * (rx + ry)) + 8;
  double px = cx + rx, py = cy;
  for (int i = 1; i <= n; i++) {
    double a = 2 * M_PI * i / n;
    double qx = cx + rx * cos(a), qy = cy + ry * sin(a);
    line(px, py, qx, qy);
    px = qx;
    py = qy;
  }
}

static void circle(double cx, double cy, double r) {
  int n = (int)(2 * M_PI * r) + 8;
  for (int i = 0; i < n; i++) {
    double a = 2 * M_PI * i / n;
    dot((int)lround(cx + r * cos(a)), (int)lround(cy + r * sin(a)), i);
  }
}

/* the crop box: the rest of the picture dimmed, its outline */
static void crop_shade(void) {
  double x0, y0, x1, y1;
  scr(fmin(g_ox0, g_ox1), fmin(g_oy0, g_oy1), &x0, &y0);
  scr(fmax(g_ox0, g_ox1), fmax(g_oy0, g_oy1), &x1, &y1);
  for (int y = 0; y < g_h; y++) {
    for (int x = 0; x < g_w; x++) {
      if (x >= x0 && x < x1 && y >= y0 && y < y1) {
        continue;
      }
      unsigned char *p = g_px + ((size_t)y * (size_t)g_w + (size_t)x) * 4;
      p[0] = (unsigned char)(p[0] / 2);
      p[1] = (unsigned char)(p[1] / 2);
      p[2] = (unsigned char)(p[2] / 2);
    }
  }
  box_outline(g_ox0, g_oy0, g_ox1, g_oy1);
}

void ctui_wm_photo_canvas_paint(unsigned char *px, int w, int h) {
  CTUI_WM_PHOTO_VIEW v = g_view;
  v.vw = w;
  v.vh = h;
  size_t bytes = (size_t)w * (size_t)h * 4;
  int same = g_base && g_base_w == w && g_base_h == h && g_base_gen == g_gen &&
             g_base_px == g_doc.px && g_base_proxy == g_proxy &&
             !memcmp(&g_base_view, &v, sizeof v);
  if (!same) {
    if (g_base_w != w || g_base_h != h) {
      free(g_base);
      g_base = malloc(bytes);
    }
    if (!g_base) {
      g_base_w = g_base_h = 0;
      ctui_wm_photo_view_render(&v, &g_pyr, px, w * 4,
                                ctui_wm_photo_role(CTUI_LOOK_SHADOW));
    } else {
      if (g_proxy && g_proxy_w == w && g_proxy_h == h) {
        /* an adjustment's preview: the view's pixels adjusted */
        memcpy(g_base, g_proxy, bytes);
      } else {
        ctui_wm_photo_view_render(&v, &g_pyr, g_base, w * 4,
                                  ctui_wm_photo_role(CTUI_LOOK_SHADOW));
      }
      g_base_w = w;
      g_base_h = h;
      g_base_gen = g_gen;
      g_base_px = g_doc.px;
      g_base_proxy = g_proxy;
      g_base_view = v;
    }
  }
  if (g_base && g_base_w == w && g_base_h == h) {
    memcpy(px, g_base, bytes);
  }
  if (g_edges && g_doc.mask) {
    ctui_wm_photo_view_ants(&v, g_doc.mask, g_doc.w, g_doc.h, px, w * 4,
                            g_ants);
  }
  g_px = px;
  g_w = w;
  g_h = h;
  switch (g_over) {
  case PHOTO_OVER_RECT:
    if (g_crop) {
      crop_shade();
    } else {
      box_outline(g_ox0, g_oy0, g_ox1, g_oy1);
    }
    break;
  case PHOTO_OVER_ELLIPSE:
    ellipse_outline(g_ox0, g_oy0, g_ox1, g_oy1);
    break;
  case PHOTO_OVER_PATH:
    for (int i = 1; i < g_npath; i++) {
      double ax, ay, bx, by;
      scr(g_path[2 * (i - 1)], g_path[2 * (i - 1) + 1], &ax, &ay);
      scr(g_path[2 * i], g_path[2 * i + 1], &bx, &by);
      line(ax, ay, bx, by);
    }
    if (g_npath > 0) {
      /* the polygon's next side, to the pointer */
      double ax, ay, bx, by;
      scr(g_path[2 * (g_npath - 1)], g_path[2 * (g_npath - 1) + 1], &ax, &ay);
      scr(g_ox1, g_oy1, &bx, &by);
      line(ax, ay, bx, by);
    }
    break;
  case PHOTO_OVER_LINE: {
    double ax, ay, bx, by;
    scr(g_ox0, g_oy0, &ax, &ay);
    scr(g_ox1, g_oy1, &bx, &by);
    line(ax, ay, bx, by);
    break;
  }
  default:
    break;
  }
  /* the brush's size where the pointer is */
  /* the clone's source, following the brush: a small cross */
  if (g_brush_x >= 0 && g_tool == PHOTO_TOOL_CLONE && g_clone_set) {
    double sx = g_brush_x + g_clone_dx * g_view.zoom;
    double sy = g_brush_y + g_clone_dy * g_view.zoom;
    line(sx - 6, sy, sx + 6, sy);
    line(sx, sy - 6, sx, sy + 6);
  }
  if (g_brush_x >= 0 &&
      (g_tool == PHOTO_TOOL_BRUSH || g_tool == PHOTO_TOOL_PENCIL ||
       g_tool == PHOTO_TOOL_ERASER || g_tool == PHOTO_TOOL_HEAL ||
       g_tool == PHOTO_TOOL_CLONE || g_tool == PHOTO_TOOL_TONE)) {
    double r = ctui_wm_photo_opt(g_tool, "size", 20) / 2 * g_view.zoom;
    if (r >= 2) {
      circle(g_brush_x, g_brush_y, r);
    }
  }
  g_px = NULL;
}
