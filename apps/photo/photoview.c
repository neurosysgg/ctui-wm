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
  double pc = z * 100;
  if (dir > 0) {
    for (int i = 0; i < NSTEPS; i++) {
      if (STEPS[i] > pc * 1.001) {
        return STEPS[i] / 100;
      }
    }
    return STEPS[NSTEPS - 1] / 100;
  }
  for (int i = NSTEPS - 1; i >= 0; i--) {
    if (STEPS[i] < pc * 0.999) {
      return STEPS[i] / 100;
    }
  }
  return STEPS[0] / 100;
}

void ctui_wm_photo_view_fit(CTUI_WM_PHOTO_VIEW *v, int iw, int ih) {
  double zx = iw > 0 ? (double)v->vw / iw : 1,
         zy = ih > 0 ? (double)v->vh / ih : 1;
  double z = zx < zy ? zx : zy;
  v->zoom = z > 1 ? 1 : z > 0 ? z : 1;
  v->cx = iw / 2.0;
  v->cy = ih / 2.0;
}

void ctui_wm_photo_view_to_pic(const CTUI_WM_PHOTO_VIEW *v, double sx,
                               double sy, double *ix, double *iy) {
  *ix = v->cx + (sx - v->vw / 2.0) / v->zoom;
  *iy = v->cy + (sy - v->vh / 2.0) / v->zoom;
}

void ctui_wm_photo_view_to_screen(const CTUI_WM_PHOTO_VIEW *v, double ix,
                                  double iy, double *sx, double *sy) {
  *sx = (ix - v->cx) * v->zoom + v->vw / 2.0;
  *sy = (iy - v->cy) * v->zoom + v->vh / 2.0;
}

void ctui_wm_photo_view_zoom_at(CTUI_WM_PHOTO_VIEW *v, double z, double sx,
                                double sy) {
  double ix, iy;
  ctui_wm_photo_view_to_pic(v, sx, sy, &ix, &iy);
  v->zoom = z;
  /* (ix, iy) stays under (sx, sy) */
  v->cx = ix - (sx - v->vw / 2.0) / z;
  v->cy = iy - (sy - v->vh / 2.0) / z;
}

/* one axis: centred when it fits, else no further out than its edge */
static double clamp_axis(double c, int img, int view, double z) {
  double half = view / 2.0 / z;
  if (img * z <= view) {
    return img / 2.0;
  }
  if (c < half) {
    return half;
  }
  if (c > img - half) {
    return img - half;
  }
  return c;
}

void ctui_wm_photo_view_clamp(CTUI_WM_PHOTO_VIEW *v, int iw, int ih) {
  v->cx = clamp_axis(v->cx, iw, v->vw, v->zoom);
  v->cy = clamp_axis(v->cy, ih, v->vh, v->zoom);
}

/* level k's box r (in level k - 1's pixels) halved into level k */
static void halve(CTUI_WM_PHOTO_PYRAMID *p, int k, int x0, int y0, int x1,
                  int y1) {
  const unsigned char *s = p->px[k - 1];
  unsigned char *d = p->px[k];
  int sw = p->w[k - 1], sh = p->h[k - 1], dw = p->w[k], dh = p->h[k];
  int dx0 = x0 / 2, dy0 = y0 / 2, dx1 = (x1 + 1) / 2, dy1 = (y1 + 1) / 2;
  dx1 = dx1 > dw ? dw : dx1;
  dy1 = dy1 > dh ? dh : dy1;
  for (int y = dy0; y < dy1; y++) {
    int ya = y * 2, yb = ya + 1 < sh ? ya + 1 : ya;
    for (int x = dx0; x < dx1; x++) {
      int xa = x * 2, xb = xa + 1 < sw ? xa + 1 : xa;
      const unsigned char *a = s + ((size_t)ya * (size_t)sw + (size_t)xa) * 4;
      const unsigned char *b = s + ((size_t)ya * (size_t)sw + (size_t)xb) * 4;
      const unsigned char *c = s + ((size_t)yb * (size_t)sw + (size_t)xa) * 4;
      const unsigned char *e = s + ((size_t)yb * (size_t)sw + (size_t)xb) * 4;
      unsigned char *o = d + ((size_t)y * (size_t)dw + (size_t)x) * 4;
      for (int ch = 0; ch < 4; ch++) {
        o[ch] = (unsigned char)((a[ch] + b[ch] + c[ch] + e[ch] + 2) / 4);
      }
    }
  }
}

void ctui_wm_photo_pyramid_free(CTUI_WM_PHOTO_PYRAMID *p) {
  for (int k = 1; k < p->n; k++) {
    free(p->px[k]);
  }
  memset(p, 0, sizeof *p);
}

void ctui_wm_photo_pyramid_build(CTUI_WM_PHOTO_PYRAMID *p,
                                 const unsigned char *px, int w, int h) {
  ctui_wm_photo_pyramid_free(p);
  p->px[0] = (unsigned char *)(uintptr_t)px; /* not ours: the picture's */
  p->w[0] = w;
  p->h[0] = h;
  p->n = 1;
  while (p->n < CTUI_WM_PHOTO_LEVELS &&
         (p->w[p->n - 1] > 64 || p->h[p->n - 1] > 64)) {
    int k = p->n;
    p->w[k] = (p->w[k - 1] + 1) / 2;
    p->h[k] = (p->h[k - 1] + 1) / 2;
    p->px[k] = malloc((size_t)p->w[k] * (size_t)p->h[k] * 4);
    if (!p->px[k]) {
      break;
    }
    p->n++;
    halve(p, k, 0, 0, p->w[k - 1], p->h[k - 1]);
  }
}

void ctui_wm_photo_pyramid_update(CTUI_WM_PHOTO_PYRAMID *p,
                                  const unsigned char *px,
                                  CTUI_WM_PHOTO_RECT r) {
  p->px[0] = (unsigned char *)(uintptr_t)px;
  int x0 = r.x, y0 = r.y, x1 = r.x + r.w, y1 = r.y + r.h;
  for (int k = 1; k < p->n; k++) {
    /* whole pairs: the box widened to even edges */
    x0 &= ~1;
    y0 &= ~1;
    halve(p, k, x0, y0, x1, y1);
    x0 /= 2;
    y0 /= 2;
    x1 = (x1 + 1) / 2;
    y1 = (y1 + 1) / 2;
  }
}

void ctui_wm_photo_view_render(const CTUI_WM_PHOTO_VIEW *v,
                               const CTUI_WM_PHOTO_PYRAMID *p,
                               unsigned char *out, int ostride,
                               const unsigned char bg[3]) {
  int vw = v->vw, vh = v->vh;
  if (vw <= 0 || vh <= 0) {
    return;
  }
  /* the level whose pixels are no smaller than the screen's */
  int k = 0;
  while (k + 1 < p->n && v->zoom * (1 << (k + 1)) <= 1.0001) {
    k++;
  }
  const unsigned char *src = p->px[k];
  int lw = p->w[k], lh = p->h[k];
  double scale = (double)(1 << k);
  int *col = malloc((size_t)vw * sizeof *col);
  if (!col || !src) {
    free(col);
    return;
  }
  for (int x = 0; x < vw; x++) {
    double ix = (v->cx + (x + 0.5 - vw / 2.0) / v->zoom) / scale;
    col[x] = ix < 0 || ix >= lw ? -1 : (int)ix;
  }
  for (int y = 0; y < vh; y++) {
    unsigned char *o = out + (size_t)y * (size_t)ostride;
    double iy = (v->cy + (y + 0.5 - vh / 2.0) / v->zoom) / scale;
    int row = iy < 0 || iy >= lh ? -1 : (int)iy;
    for (int x = 0; x < vw; x++, o += 4) {
      if (row < 0 || col[x] < 0) {
        o[0] = bg[0];
        o[1] = bg[1];
        o[2] = bg[2];
        o[3] = 255;
        continue;
      }
      const unsigned char *s =
          src + ((size_t)row * (size_t)lw + (size_t)col[x]) * 4;
      if (s[3] == 255) {
        memcpy(o, s, 3);
      } else {
        /* transparency over Photoshop's grey and white checks */
        int check = ((x >> 3) + (y >> 3)) & 1 ? 204 : 255;
        for (int c = 0; c < 3; c++) {
          o[c] =
              (unsigned char)((s[c] * s[3] + check * (255 - s[3]) + 127) / 255);
        }
      }
      o[3] = 255;
    }
  }
  free(col);
}

void ctui_wm_photo_view_ants(const CTUI_WM_PHOTO_VIEW *v,
                             const unsigned char *mask, int iw, int ih,
                             unsigned char *out, int ostride, int phase) {
  int vw = v->vw, vh = v->vh;
  if (!mask || vw <= 0 || vh <= 0) {
    return;
  }
  int *col = malloc((size_t)vw * sizeof *col);
  unsigned char *rows = malloc((size_t)vw * 3); /* the row above, this, below */
  if (!col || !rows) {
    free(col);
    free(rows);
    return;
  }
  for (int x = 0; x < vw; x++) {
    double ix = v->cx + (x + 0.5 - vw / 2.0) / v->zoom;
    col[x] = ix < 0 || ix >= iw ? -1 : (int)ix;
  }
  /* inside(row y) into buf */
  for (int y = -1; y <= vh; y++) {
    unsigned char *line = rows + (size_t)((y + 3) % 3) * (size_t)vw;
    double iy = v->cy + (y + 1 + 0.5 - vh / 2.0) / v->zoom;
    int r = iy < 0 || iy >= ih ? -1 : (int)iy;
    /* row y + 1 into its slot, then row y is complete */
    unsigned char *next = rows + (size_t)((y + 4) % 3) * (size_t)vw;
    for (int x = 0; x < vw; x++) {
      next[x] = r >= 0 && col[x] >= 0 &&
                mask[(size_t)r * (size_t)iw + (size_t)col[x]] >= 128;
    }
    if (y < 0 || y >= vh) {
      continue;
    }
    const unsigned char *up = rows + (size_t)((y + 2) % 3) * (size_t)vw;
    unsigned char *o = out + (size_t)y * (size_t)ostride;
    for (int x = 0; x < vw; x++) {
      if (!line[x]) {
        continue;
      }
      int edge = (y == 0 || !up[x]) || (y == vh - 1 || !next[x]) || x == 0 ||
                 !line[x - 1] || x == vw - 1 || !line[x + 1];
      if (edge) {
        unsigned char c = ((x + y + phase) >> 2) & 1 ? 0 : 255;
        o[x * 4] = o[x * 4 + 1] = o[x * 4 + 2] = c;
      }
    }
  }
  free(col);
  free(rows);
}
