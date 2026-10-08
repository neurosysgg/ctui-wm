/* ctui-photo's selection masks (photosel.h) */

#include "photosel.h"

#include <stdlib.h>
#include <string.h>

void ctui_wm_photo_sel_rect(unsigned char *out, int iw, int ih, int x, int y,
                            int w, int h) {
  memset(out, 0, (size_t)iw * (size_t)ih);
  int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
  int x1 = x + w > iw ? iw : x + w, y1 = y + h > ih ? ih : y + h;
  for (int r = y0; r < y1; r++) {
    if (x1 > x0) {
      memset(out + (size_t)r * (size_t)iw + (size_t)x0, 255, (size_t)(x1 - x0));
    }
  }
}

void ctui_wm_photo_sel_ellipse(unsigned char *out, int iw, int ih, int x, int y,
                               int w, int h) {
  memset(out, 0, (size_t)iw * (size_t)ih);
  if (w <= 0 || h <= 0) {
    return;
  }
  double cx = x + w / 2.0, cy = y + h / 2.0, rx = w / 2.0, ry = h / 2.0;
  int y0 = y < 0 ? 0 : y, y1 = y + h > ih ? ih : y + h;
  int x0 = x < 0 ? 0 : x, x1 = x + w > iw ? iw : x + w;
  for (int r = y0; r < y1; r++) {
    for (int c = x0; c < x1; c++) {
      int in = 0;
      for (int sy = 0; sy < 4; sy++) {
        for (int sx = 0; sx < 4; sx++) {
          double dx = (c + (sx + 0.5) / 4 - cx) / rx;
          double dy = (r + (sy + 0.5) / 4 - cy) / ry;
          in += dx * dx + dy * dy <= 1;
        }
      }
      out[(size_t)r * (size_t)iw + (size_t)c] = (unsigned char)(in * 255 / 16);
    }
  }
}

int ctui_wm_photo_sel_any(const unsigned char *m, int iw, int ih) {
  if (!m) {
    return 0;
  }
  size_t n = (size_t)iw * (size_t)ih;
  for (size_t i = 0; i < n; i++) {
    if (m[i]) {
      return 1;
    }
  }
  return 0;
}

unsigned char *ctui_wm_photo_sel_combine(const unsigned char *old,
                                         const unsigned char *add, int iw,
                                         int ih, CTUI_WM_PHOTO_SEL_MODE mode) {
  size_t n = (size_t)iw * (size_t)ih;
  unsigned char *out = malloc(n ? n : 1);
  if (!out) {
    return NULL;
  }
  for (size_t i = 0; i < n; i++) {
    int a = old ? old[i] : 0, b = add[i];
    int v;
    switch (mode) {
    case CTUI_WM_PHOTO_SEL_ADD:
      v = a > b ? a : b;
      break;
    case CTUI_WM_PHOTO_SEL_SUB:
      v = a * (255 - b) / 255;
      break;
    case CTUI_WM_PHOTO_SEL_AND:
      v = a < b ? a : b;
      break;
    default:
      v = b;
    }
    out[i] = (unsigned char)v;
  }
  if (!ctui_wm_photo_sel_any(out, iw, ih)) {
    free(out);
    return NULL;
  }
  return out;
}

unsigned char *ctui_wm_photo_sel_invert(const unsigned char *m, int iw,
                                        int ih) {
  size_t n = (size_t)iw * (size_t)ih;
  unsigned char *out = malloc(n ? n : 1);
  if (!out) {
    return NULL;
  }
  for (size_t i = 0; i < n; i++) {
    out[i] = (unsigned char)(255 - (m ? m[i] : 0));
  }
  if (!ctui_wm_photo_sel_any(out, iw, ih)) {
    free(out);
    return NULL;
  }
  return out;
}

CTUI_WM_PHOTO_SEL_MODE ctui_wm_photo_sel_mode(int shift, int alt) {
  return shift && alt ? CTUI_WM_PHOTO_SEL_AND
         : shift      ? CTUI_WM_PHOTO_SEL_ADD
         : alt        ? CTUI_WM_PHOTO_SEL_SUB
                      : CTUI_WM_PHOTO_SEL_NEW;
}
