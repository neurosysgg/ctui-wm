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

void ctui_wm_photo_canvas_resize(PHOTO_UI *ui) {
  int view_w = ui->lay.canvas.cols * ui->cw;
  int view_h = ui->lay.canvas.rows * ui->ch;

  if (view_w == ui->view.vw && view_h == ui->view.vh) {
    return;
  }

  ui->view.vw = view_w;
  ui->view.vh = view_h;

  if (ui->have_doc) {
    if (ui->fitted) {
      ctui_wm_photo_view_fit(&ui->view, ui->doc.w, ui->doc.h);
    }

    else {
      ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
    }
  }

  ui->pic_dirty = 1;
}

void ctui_wm_photo_reset_view(PHOTO_UI *ui) {
  ui->canvas.gen++;
  ctui_wm_photo_pyramid_build(&ui->pyr, ui->doc.px, ui->doc.w, ui->doc.h);
  ui->view.vw = ui->lay.canvas.cols * ui->cw;
  ui->view.vh = ui->lay.canvas.rows * ui->ch;
  ctui_wm_photo_view_fit(&ui->view, ui->doc.w, ui->doc.h);
  ui->fitted = 1;
  ui->pic_dirty = ui->chrome_dirty = 1;
}

void ctui_wm_photo_changed(PHOTO_UI *ui, CTUI_WM_PHOTO_RECT rect) {
  ui->canvas.gen++;
  if (ui->pyr.w[0] != ui->doc.w || ui->pyr.h[0] != ui->doc.h ||
      ui->pyr.px[0] != ui->doc.px || rect.w <= 0) {
    ctui_wm_photo_pyramid_build(&ui->pyr, ui->doc.px, ui->doc.w, ui->doc.h);
  }

  else {
    ctui_wm_photo_pyramid_update(&ui->pyr, ui->doc.px, rect);
  }

  ui->pic_dirty = ui->chrome_dirty = 1;
}

void ctui_wm_photo_to_pic(PHOTO_UI *ui, int px, int py, double *image_x,
                          double *image_y) {
  ctui_wm_photo_view_to_pic(&ui->view, px - ui->lay.canvas.col * ui->cw,
                            py - ui->lay.canvas.row * ui->ch, image_x, image_y);
}

/* --- drawing over the view --- */

/* a dashed pixel: black or white by its place along the line */
static void dot(PHOTO_UI *ui, int x, int y, int along) {
  if (x < 0 || y < 0 || x >= ui->canvas.w || y >= ui->canvas.h) {
    return;
  }

  unsigned char ch = ((along + ui->ants) >> 2) & 1 ? 0 : 255;
  unsigned char *bytes =
      ui->canvas.px + ((size_t)y * (size_t)ui->canvas.w + (size_t)x) * 4;

  bytes[0] = bytes[1] = bytes[2] = ch;
}

static void line(PHOTO_UI *ui, double x0, double y0, double x1, double y1) {
  double dx = x1 - x0;
  double dy = y1 - y0;
  int count = (int)ceil(fmax(fabs(dx), fabs(dy)));

  for (int i = 0; i <= count; i++) {
    double frac = count ? (double)i / count : 0;
    dot(ui, (int)lround(x0 + dx * frac), (int)lround(y0 + dy * frac), i);
  }
}

/* picture -> image px */
static void scr(PHOTO_UI *ui, double image_x, double image_y, double *sx,
                double *sy) {
  ctui_wm_photo_view_to_screen(&ui->view, image_x, image_y, sx, sy);
}

static void box_outline(PHOTO_UI *ui, double ax, double ay, double bx,
                        double by) {
  double x0;
  double y0;
  double x1;
  double y1;

  scr(ui, fmin(ax, bx), fmin(ay, by), &x0, &y0);
  scr(ui, fmax(ax, bx), fmax(ay, by), &x1, &y1);
  line(ui, x0, y0, x1, y0);
  line(ui, x1, y0, x1, y1);
  line(ui, x1, y1, x0, y1);
  line(ui, x0, y1, x0, y0);
}

static void ellipse_outline(PHOTO_UI *ui, double ax, double ay, double bx,
                            double by) {
  double x0;
  double y0;
  double x1;
  double y1;

  scr(ui, fmin(ax, bx), fmin(ay, by), &x0, &y0);
  scr(ui, fmax(ax, bx), fmax(ay, by), &x1, &y1);
  double cx = (x0 + x1) / 2;
  double cy = (y0 + y1) / 2;
  double radius_x = (x1 - x0) / 2;
  double radius_y = (y1 - y0) / 2;
  int count = (int)(M_PI * (radius_x + radius_y)) + 8;
  double px = cx + radius_x;
  double py = cy;

  for (int i = 1; i <= count; i++) {
    double angle = 2 * M_PI * i / count;
    double qx = cx + radius_x * cos(angle);
    double qy = cy + radius_y * sin(angle);

    line(ui, px, py, qx, qy);
    px = qx;
    py = qy;
  }
}

static void circle(PHOTO_UI *ui, double cx, double cy, double radius) {
  int count = (int)(2 * M_PI * radius) + 8;
  for (int i = 0; i < count; i++) {
    double angle = 2 * M_PI * i / count;
    dot(ui, (int)lround(cx + radius * cos(angle)),
        (int)lround(cy + radius * sin(angle)), i);
  }
}

/* the crop box: the rest of the picture dimmed, its outline */
static void crop_shade(PHOTO_UI *ui) {
  double x0;
  double y0;
  double x1;
  double y1;

  scr(ui, fmin(ui->ox0, ui->ox1), fmin(ui->oy0, ui->oy1), &x0, &y0);
  scr(ui, fmax(ui->ox0, ui->ox1), fmax(ui->oy0, ui->oy1), &x1, &y1);

  for (int y = 0; y < ui->canvas.h; y++) {
    for (int x = 0; x < ui->canvas.w; x++) {
      if (x >= x0 && x < x1 && y >= y0 && y < y1) {
        continue;
      }

      unsigned char *bytes =
          ui->canvas.px + ((size_t)y * (size_t)ui->canvas.w + (size_t)x) * 4;
      bytes[0] = (unsigned char)(bytes[0] / 2);
      bytes[1] = (unsigned char)(bytes[1] / 2);
      bytes[2] = (unsigned char)(bytes[2] / 2);
    }
  }

  box_outline(ui, ui->ox0, ui->oy0, ui->ox1, ui->oy1);
}

void ctui_wm_photo_canvas_paint(PHOTO_UI *ui, unsigned char *px, int w, int h) {
  CTUI_WM_PHOTO_VIEW photo_view = ui->view;
  photo_view.vw = w;
  photo_view.vh = h;
  size_t bytes = (size_t)w * (size_t)h * 4;
  int same = ui->canvas.base && ui->canvas.base_w == w &&
             ui->canvas.base_h == h && ui->canvas.base_gen == ui->canvas.gen &&
             ui->canvas.base_px == ui->doc.px &&
             ui->canvas.base_proxy == ui->proxy &&
             !memcmp(&ui->canvas.base_view, &photo_view, sizeof photo_view);

  if (!same) {
    if (ui->canvas.base_w != w || ui->canvas.base_h != h) {
      free(ui->canvas.base);
      ui->canvas.base = malloc(bytes);
    }

    if (!ui->canvas.base) {
      ui->canvas.base_w = ui->canvas.base_h = 0;
      ctui_wm_photo_view_render(&photo_view, &ui->pyr, px, w * 4,
                                ctui_wm_photo_role(ui, CTUI_LOOK_SHADOW));
    }

    else {
      if (ui->proxy && ui->proxy_w == w && ui->proxy_h == h) {
        /* an adjustment's preview: the view's pixels adjusted */
        memcpy(ui->canvas.base, ui->proxy, bytes);
      }

      else {
        ctui_wm_photo_view_render(&photo_view, &ui->pyr, ui->canvas.base, w * 4,
                                  ctui_wm_photo_role(ui, CTUI_LOOK_SHADOW));
      }

      ui->canvas.base_w = w;
      ui->canvas.base_h = h;
      ui->canvas.base_gen = ui->canvas.gen;
      ui->canvas.base_px = ui->doc.px;
      ui->canvas.base_proxy = ui->proxy;
      ui->canvas.base_view = photo_view;
    }
  }

  if (ui->canvas.base && ui->canvas.base_w == w && ui->canvas.base_h == h) {
    memcpy(px, ui->canvas.base, bytes);
  }

  if (ui->edges && ui->doc.mask) {
    ctui_wm_photo_view_ants(&photo_view, ui->doc.mask, ui->doc.w, ui->doc.h, px,
                            w * 4, ui->ants);
  }

  ui->canvas.px = px;
  ui->canvas.w = w;
  ui->canvas.h = h;

  switch (ui->over) {
  case PHOTO_OVER_RECT:
    if (ui->crop) {
      crop_shade(ui);
    }

    else {
      box_outline(ui, ui->ox0, ui->oy0, ui->ox1, ui->oy1);
    }

    break;
  case PHOTO_OVER_ELLIPSE:
    ellipse_outline(ui, ui->ox0, ui->oy0, ui->ox1, ui->oy1);
    break;
  case PHOTO_OVER_PATH:
    for (int i = 1; i < ui->npath; i++) {
      double ax;
      double ay;
      double bx;
      double by;

      scr(ui, ui->path[2 * (i - 1)], ui->path[2 * (i - 1) + 1], &ax, &ay);
      scr(ui, ui->path[2 * i], ui->path[2 * i + 1], &bx, &by);
      line(ui, ax, ay, bx, by);
    }

    if (ui->npath > 0) {
      /* the polygon's next side, to the pointer */
      double ax;
      double ay;
      double bx;
      double by;

      scr(ui, ui->path[2 * (ui->npath - 1)], ui->path[2 * (ui->npath - 1) + 1],
          &ax, &ay);
      scr(ui, ui->ox1, ui->oy1, &bx, &by);
      line(ui, ax, ay, bx, by);
    }

    break;
  case PHOTO_OVER_LINE: {
    double ax;
    double ay;
    double bx;
    double by;

    scr(ui, ui->ox0, ui->oy0, &ax, &ay);
    scr(ui, ui->ox1, ui->oy1, &bx, &by);
    line(ui, ax, ay, bx, by);
    break;
  }

  default:
    break;
  }

  /* the brush's size where the pointer is */
  /* the clone's source, following the brush: a small cross */
  if (ui->brush_x >= 0 && ui->tool == PHOTO_TOOL_CLONE && ui->clone_set) {
    double sx = ui->brush_x + ui->clone_dx * ui->view.zoom;
    double sy = ui->brush_y + ui->clone_dy * ui->view.zoom;

    line(ui, sx - 6, sy, sx + 6, sy);
    line(ui, sx, sy - 6, sx, sy + 6);
  }

  if (ui->brush_x >= 0 &&
      (ui->tool == PHOTO_TOOL_BRUSH || ui->tool == PHOTO_TOOL_PENCIL ||
       ui->tool == PHOTO_TOOL_ERASER || ui->tool == PHOTO_TOOL_HEAL ||
       ui->tool == PHOTO_TOOL_CLONE || ui->tool == PHOTO_TOOL_TONE)) {
    double radius =
        ctui_wm_photo_opt(ui, ui->tool, "size", 20) / 2 * ui->view.zoom;
    if (radius >= 2) {
      circle(ui, ui->brush_x, ui->brush_y, radius);
    }
  }

  ui->canvas.px = NULL;
}
