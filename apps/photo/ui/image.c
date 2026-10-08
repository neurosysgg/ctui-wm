/* ctui-photo's Image menu work the dialogs ask for (photo_internal.h):
 * a new picture, Image Size (resampled), Canvas Size (anchored), Select >
 * Modify, Edit > Fill -- each a history step. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_photo_image_new(const CTUI_WM_PHOTO_PARAM *P) {
  int w = (int)P[0].value, h = (int)P[1].value;
  int contents = (int)P[2].value;
  unsigned char *px = malloc((size_t)w * (size_t)h * 4);
  if (!px) {
    ctui_wm_photo_dlg_message("New", "Not enough memory for that size.", NULL,
                              NULL, NULL, NULL);
    return;
  }
  for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
    const unsigned char *c =
        contents == 1 ? g_bg : (const unsigned char *)"\xff\xff\xff";
    px[i * 4] = c[0];
    px[i * 4 + 1] = c[1];
    px[i * 4 + 2] = c[2];
    px[i * 4 + 3] = contents == 2 ? 0 : 255;
  }
  ctui_wm_photo_set_doc(px, w, h, NULL, "New");
}

/* area-average down, bilinear up (one pass each way) */
static unsigned char *resample(const unsigned char *src, int sw, int sh, int dw,
                               int dh) {
  unsigned char *d = malloc((size_t)dw * (size_t)dh * 4);
  if (!d) {
    return NULL;
  }
  double fx = (double)sw / dw, fy = (double)sh / dh;
  for (int y = 0; y < dh; y++) {
    for (int x = 0; x < dw; x++) {
      double acc[4] = {0};
      double wsum = 0;
      if (fx > 1 || fy > 1) {
        int x0 = (int)(x * fx), x1 = (int)ceil((x + 1) * fx);
        int y0 = (int)(y * fy), y1 = (int)ceil((y + 1) * fy);
        x1 = x1 > sw ? sw : x1;
        y1 = y1 > sh ? sh : y1;
        for (int yy = y0; yy < y1; yy++) {
          for (int xx = x0; xx < x1; xx++) {
            const unsigned char *p =
                src + ((size_t)yy * (size_t)sw + (size_t)xx) * 4;
            for (int c = 0; c < 4; c++) {
              acc[c] += p[c];
            }
            wsum++;
          }
        }
      } else {
        double sx = (x + 0.5) * fx - 0.5, sy = (y + 0.5) * fy - 0.5;
        int ax = (int)floor(sx), ay = (int)floor(sy);
        double tx = sx - ax, ty = sy - ay;
        for (int k = 0; k < 4; k++) {
          int xx = ax + (k & 1), yy = ay + (k >> 1);
          xx = xx < 0 ? 0 : xx >= sw ? sw - 1 : xx;
          yy = yy < 0 ? 0 : yy >= sh ? sh - 1 : yy;
          double wgt = ((k & 1) ? tx : 1 - tx) * ((k >> 1) ? ty : 1 - ty);
          const unsigned char *p =
              src + ((size_t)yy * (size_t)sw + (size_t)xx) * 4;
          for (int c = 0; c < 4; c++) {
            acc[c] += p[c] * wgt;
          }
          wsum += wgt;
        }
      }
      unsigned char *o = d + ((size_t)y * (size_t)dw + (size_t)x) * 4;
      for (int c = 0; c < 4; c++) {
        o[c] = (unsigned char)lround(wsum > 0 ? acc[c] / wsum : 0);
      }
    }
  }
  return d;
}

void ctui_wm_photo_image_size(const CTUI_WM_PHOTO_PARAM *P) {
  int w = (int)P[0].value, h = (int)P[1].value;
  if (w == g_doc.w && h == g_doc.h) {
    return;
  }
  unsigned char *np = resample(g_doc.px, g_doc.w, g_doc.h, w, h);
  if (!np || ctui_wm_photo_doc_begin_full(&g_doc, "Image Size") != 0) {
    free(np);
    return;
  }
  free(g_doc.px);
  free(g_doc.mask);
  g_doc.mask = NULL;
  g_doc.px = np;
  g_doc.w = w;
  g_doc.h = h;
  ctui_wm_photo_doc_commit(&g_doc);
  ctui_wm_photo_reset_view();
  ctui_wm_photo_title_set();
}

void ctui_wm_photo_canvas_size(const CTUI_WM_PHOTO_PARAM *P) {
  int w = (int)P[0].value, h = (int)P[1].value;
  const char *a = P[2].choice[(int)P[2].value][0];
  int dx = strchr(a, 'l')   ? 0
           : strchr(a, 'r') ? w - g_doc.w
                            : (w - g_doc.w) / 2;
  int dy = strchr(a, 't')   ? 0
           : strchr(a, 'b') ? h - g_doc.h
                            : (h - g_doc.h) / 2;
  if (w == g_doc.w && h == g_doc.h) {
    return;
  }
  unsigned char *np = malloc((size_t)w * (size_t)h * 4);
  if (!np || ctui_wm_photo_doc_begin_full(&g_doc, "Canvas Size") != 0) {
    free(np);
    return;
  }
  for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
    memcpy(np + i * 4, g_bg, 3);
    np[i * 4 + 3] = 255;
  }
  for (int y = 0; y < g_doc.h; y++) {
    int ty = y + dy;
    if (ty < 0 || ty >= h) {
      continue;
    }
    for (int x = 0; x < g_doc.w; x++) {
      int tx = x + dx;
      if (tx >= 0 && tx < w) {
        memcpy(np + ((size_t)ty * (size_t)w + (size_t)tx) * 4,
               g_doc.px + ((size_t)y * (size_t)g_doc.w + (size_t)x) * 4, 4);
      }
    }
  }
  free(g_doc.px);
  free(g_doc.mask);
  g_doc.mask = NULL;
  g_doc.px = np;
  g_doc.w = w;
  g_doc.h = h;
  ctui_wm_photo_doc_commit(&g_doc);
  ctui_wm_photo_reset_view();
  ctui_wm_photo_title_set();
}

void ctui_wm_photo_modify(int how, double r) {
  static const char *const OPS[] = {"border", "smooth", "expand", "contract",
                                    "feather"};
  static const char *const L[] = {"Border", "Smooth", "Expand", "Contract",
                                  "Feather"};
  size_t n = (size_t)g_doc.w * (size_t)g_doc.h;
  unsigned char *m = g_doc.mask ? malloc(n) : NULL;
  if (!m) {
    return;
  }
  memcpy(m, g_doc.mask, n);
  if (g_ops->modify(m, g_doc.w, g_doc.h, OPS[how], r, NULL, 0) == 0) {
    if (!ctui_wm_photo_sel_any(m, g_doc.w, g_doc.h)) {
      free(m);
      m = NULL;
    }
    ctui_wm_photo_doc_select(&g_doc, L[how], m);
  } else {
    free(m);
  }
}

void ctui_wm_photo_fill_use(const CTUI_WM_PHOTO_PARAM *P) {
  int use = (int)P[0].value;
  double op = P[1].value / 100;
  static const unsigned char BLACK[3] = {0, 0, 0}, GRAY[3] = {128, 128, 128},
                             WHITE[3] = {255, 255, 255};
  switch (use) {
  case 0:
    ctui_wm_photo_fill("Fill", g_fg, op);
    break;
  case 1:
    ctui_wm_photo_fill("Fill", g_bg, op);
    break;
  case 2:
    ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_FILL_AWARE, 0);
    break;
  case 3:
    ctui_wm_photo_fill("Fill", BLACK, op);
    break;
  case 4:
    ctui_wm_photo_fill("Fill", GRAY, op);
    break;
  default:
    ctui_wm_photo_fill("Fill", WHITE, op);
  }
}
