/* ctui-photo's view of the picture (photoview.h) */

#include "photoview.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Photoshop's zoom steps (percent) */
static const double STEPS[] = {3.125, 4.167, 6.25,  8.333, 12.5, 16.67, 25,
                               33.33, 50,    66.67, 100,   200,  300,   400,
                               500,   600,   700,   800,   1200, 1600,  3200};
#define NSTEPS ((int)(sizeof STEPS / sizeof *STEPS))

double ctui_wm_photo_view_step(double z, int dir) {
  double percent = z * 100;
  if (dir > 0) {
    for (int i = 0; i < NSTEPS; i++) {
      if (STEPS[i] > percent * 1.001) {
        return STEPS[i] / 100;
      }
    }

    return STEPS[NSTEPS - 1] / 100;
  }

  for (int i = NSTEPS - 1; i >= 0; i--) {
    if (STEPS[i] < percent * 0.999) {
      return STEPS[i] / 100;
    }
  }

  return STEPS[0] / 100;
}

void ctui_wm_photo_view_fit(CTUI_WM_PHOTO_VIEW *view, int image_w,
                            int image_h) {
  double zoom_x = image_w > 0 ? (double)view->vw / image_w : 1;
  double zoom_y = image_h > 0 ? (double)view->vh / image_h : 1;
  double z = zoom_x < zoom_y ? zoom_x : zoom_y;

  view->zoom = z > 1 ? 1 : z > 0 ? z : 1;
  view->cx = image_w / 2.0;
  view->cy = image_h / 2.0;
}

void ctui_wm_photo_view_to_pic(const CTUI_WM_PHOTO_VIEW *view, double sx,
                               double sy, double *image_x, double *image_y) {
  *image_x = view->cx + (sx - view->vw / 2.0) / view->zoom;
  *image_y = view->cy + (sy - view->vh / 2.0) / view->zoom;
}

void ctui_wm_photo_view_to_screen(const CTUI_WM_PHOTO_VIEW *view,
                                  double image_x, double image_y, double *sx,
                                  double *sy) {
  *sx = (image_x - view->cx) * view->zoom + view->vw / 2.0;
  *sy = (image_y - view->cy) * view->zoom + view->vh / 2.0;
}

void ctui_wm_photo_view_zoom_at(CTUI_WM_PHOTO_VIEW *view, double z, double sx,
                                double sy) {
  double image_x;
  double image_y;
  ctui_wm_photo_view_to_pic(view, sx, sy, &image_x, &image_y);
  view->zoom = z;
  /* (`image_x`, `image_y`) stays under (sx, sy) */
  view->cx = image_x - (sx - view->vw / 2.0) / z;
  view->cy = image_y - (sy - view->vh / 2.0) / z;
}

/* one axis: centred when it fits, else no further out than its edge */
static double clamp_axis(double centre, int img, int view, double z) {
  double half = view / 2.0 / z;
  if (img * z <= view) {
    return img / 2.0;
  }

  if (centre < half) {
    return half;
  }

  if (centre > img - half) {
    return img - half;
  }

  return centre;
}

void ctui_wm_photo_view_clamp(CTUI_WM_PHOTO_VIEW *view, int image_w,
                              int image_h) {
  view->cx = clamp_axis(view->cx, image_w, view->vw, view->zoom);
  view->cy = clamp_axis(view->cy, image_h, view->vh, view->zoom);
}

/* level `slot`'s box r (in level slot - 1's pixels) halved into level `slot` */
static void halve(CTUI_WM_PHOTO_PYRAMID *pyramid, int slot, int x0, int y0,
                  int x1, int y1) {
  const unsigned char *bytes = pyramid->px[slot - 1];
  unsigned char *data = pyramid->px[slot];
  int shown_w = pyramid->w[slot - 1];
  int shown_h = pyramid->h[slot - 1];
  int dw = pyramid->w[slot];
  int dh = pyramid->h[slot];
  int dx0 = x0 / 2;
  int dy0 = y0 / 2;
  int dx1 = (x1 + 1) / 2;
  int dy1 = (y1 + 1) / 2;

  dx1 = dx1 > dw ? dw : dx1;
  dy1 = dy1 > dh ? dh : dy1;

  for (int y = dy0; y < dy1; y++) {
    int y_near = y * 2;
    int y_far = y_near + 1 < shown_h ? y_near + 1 : y_near;

    for (int x = dx0; x < dx1; x++) {
      int x_near = x * 2;
      int x_far = x_near + 1 < shown_w ? x_near + 1 : x_near;
      const unsigned char *a =
          bytes + ((size_t)y_near * (size_t)shown_w + (size_t)x_near) * 4;
      const unsigned char *b =
          bytes + ((size_t)y_near * (size_t)shown_w + (size_t)x_far) * 4;
      const unsigned char *corner_px =
          bytes + ((size_t)y_far * (size_t)shown_w + (size_t)x_near) * 4;
      const unsigned char *stop =
          bytes + ((size_t)y_far * (size_t)shown_w + (size_t)x_far) * 4;
      unsigned char *out = data + ((size_t)y * (size_t)dw + (size_t)x) * 4;

      for (int ch = 0; ch < 4; ch++) {
        out[ch] =
            (unsigned char)((a[ch] + b[ch] + corner_px[ch] + stop[ch] + 2) / 4);
      }
    }
  }
}

void ctui_wm_photo_pyramid_free(CTUI_WM_PHOTO_PYRAMID *pyramid) {
  for (int k = 1; k < pyramid->n; k++) {
    free(pyramid->px[k]);
  }

  memset(pyramid, 0, sizeof *pyramid);
}

void ctui_wm_photo_pyramid_build(CTUI_WM_PHOTO_PYRAMID *pyramid,
                                 const unsigned char *px, int w, int h) {
  ctui_wm_photo_pyramid_free(pyramid);
  pyramid->px[0] = (unsigned char *)(uintptr_t)px; /* not ours: the picture's */
  pyramid->w[0] = w;
  pyramid->h[0] = h;
  pyramid->n = 1;

  while (pyramid->n < CTUI_WM_PHOTO_LEVELS &&
         (pyramid->w[pyramid->n - 1] > 64 || pyramid->h[pyramid->n - 1] > 64)) {
    int slot = pyramid->n;
    pyramid->w[slot] = (pyramid->w[slot - 1] + 1) / 2;
    pyramid->h[slot] = (pyramid->h[slot - 1] + 1) / 2;
    pyramid->px[slot] =
        malloc((size_t)pyramid->w[slot] * (size_t)pyramid->h[slot] * 4);

    if (!pyramid->px[slot]) {
      break;
    }

    pyramid->n++;
    halve(pyramid, slot, 0, 0, pyramid->w[slot - 1], pyramid->h[slot - 1]);
  }
}

void ctui_wm_photo_pyramid_update(CTUI_WM_PHOTO_PYRAMID *pyramid,
                                  const unsigned char *px,
                                  CTUI_WM_PHOTO_RECT rect) {
  pyramid->px[0] = (unsigned char *)(uintptr_t)px;
  int x0 = rect.x;
  int y0 = rect.y;
  int x1 = rect.x + rect.w;
  int y1 = rect.y + rect.h;

  for (int k = 1; k < pyramid->n; k++) {
    /* whole pairs: the box widened to even edges */
    x0 &= ~1;
    y0 &= ~1;
    halve(pyramid, k, x0, y0, x1, y1);
    x0 /= 2;
    y0 /= 2;
    x1 = (x1 + 1) / 2;
    y1 = (y1 + 1) / 2;
  }
}

void ctui_wm_photo_view_render(const CTUI_WM_PHOTO_VIEW *view,
                               const CTUI_WM_PHOTO_PYRAMID *pyramid,
                               unsigned char *out, int ostride,
                               const unsigned char bg[3]) {
  int view_w = view->vw;
  int view_h = view->vh;

  if (view_w <= 0 || view_h <= 0) {
    return;
  }

  /* the level whose pixels are no smaller than the screen's */
  int slot = 0;
  while (slot + 1 < pyramid->n && view->zoom * (1 << (slot + 1)) <= 1.0001) {
    slot++;
  }

  const unsigned char *src = pyramid->px[slot];
  int line_w = pyramid->w[slot];
  int line_h = pyramid->h[slot];
  double scale = (double)(1 << slot);
  int *col = malloc((size_t)view_w * sizeof *col);

  if (!col || !src) {
    free(col);
    return;
  }

  for (int x = 0; x < view_w; x++) {
    double image_x = (view->cx + (x + 0.5 - view_w / 2.0) / view->zoom) / scale;
    col[x] = image_x < 0 || image_x >= line_w ? -1 : (int)image_x;
  }

  for (int y = 0; y < view_h; y++) {
    unsigned char *out_row = out + (size_t)y * (size_t)ostride;
    double image_y = (view->cy + (y + 0.5 - view_h / 2.0) / view->zoom) / scale;
    int row = image_y < 0 || image_y >= line_h ? -1 : (int)image_y;

    for (int x = 0; x < view_w; x++, out_row += 4) {
      if (row < 0 || col[x] < 0) {
        out_row[0] = bg[0];
        out_row[1] = bg[1];
        out_row[2] = bg[2];
        out_row[3] = 255;
        continue;
      }

      const unsigned char *bytes =
          src + ((size_t)row * (size_t)line_w + (size_t)col[x]) * 4;
      if (bytes[3] == 255) {
        memcpy(out_row, bytes, 3);
      }

      else {
        /* transparency over Photoshop's grey and white checks */
        int check = ((x >> 3) + (y >> 3)) & 1 ? 204 : 255;
        for (int c = 0; c < 3; c++) {
          out_row[c] = (unsigned char)((bytes[c] * bytes[3] +
                                        check * (255 - bytes[3]) + 127) /
                                       255);
        }
      }

      out_row[3] = 255;
    }
  }

  free(col);
}

void ctui_wm_photo_view_ants(const CTUI_WM_PHOTO_VIEW *view,
                             const unsigned char *mask, int image_w,
                             int image_h, unsigned char *out, int ostride,
                             int phase) {
  int view_w = view->vw;
  int view_h = view->vh;

  if (!mask || view_w <= 0 || view_h <= 0) {
    return;
  }

  int *col = malloc((size_t)view_w * sizeof *col);
  unsigned char *rows =
      malloc((size_t)view_w * 3); /* the row above, this, below */

  if (!col || !rows) {
    free(col);
    free(rows);
    return;
  }

  for (int x = 0; x < view_w; x++) {
    double image_x = view->cx + (x + 0.5 - view_w / 2.0) / view->zoom;
    col[x] = image_x < 0 || image_x >= image_w ? -1 : (int)image_x;
  }

  /* inside(row y) into buf */
  for (int y = -1; y <= view_h; y++) {
    unsigned char *line = rows + (size_t)((y + 3) % 3) * (size_t)view_w;
    double image_y = view->cy + (y + 1 + 0.5 - view_h / 2.0) / view->zoom;
    int img_row = image_y < 0 || image_y >= image_h ? -1 : (int)image_y;
    /* row y + 1 into its slot, then row y is complete */
    unsigned char *next = rows + (size_t)((y + 4) % 3) * (size_t)view_w;

    for (int x = 0; x < view_w; x++) {
      next[x] = img_row >= 0 && col[x] >= 0 &&
                mask[(size_t)img_row * (size_t)image_w + (size_t)col[x]] >= 128;
    }

    if (y < 0 || y >= view_h) {
      continue;
    }

    const unsigned char *up = rows + (size_t)((y + 2) % 3) * (size_t)view_w;
    unsigned char *out_row = out + (size_t)y * (size_t)ostride;

    for (int x = 0; x < view_w; x++) {
      if (!line[x]) {
        continue;
      }

      int edge = (y == 0 || !up[x]) || (y == view_h - 1 || !next[x]) ||
                 x == 0 || !line[x - 1] || x == view_w - 1 || !line[x + 1];
      if (edge) {
        unsigned char ch = ((x + y + phase) >> 2) & 1 ? 0 : 255;
        out_row[x * 4] = out_row[x * 4 + 1] = out_row[x * 4 + 2] = ch;
      }
    }
  }

  free(col);
  free(rows);
}
