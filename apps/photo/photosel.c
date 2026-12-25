/* ctui-photo's selection masks (photosel.h) */

#include "photosel.h"

#include <stdlib.h>
#include <string.h>

void ctui_wm_photo_sel_rect(unsigned char *out, int image_w, int image_h, int x,
                            int y, int w, int h) {
  memset(out, 0, (size_t)image_w * (size_t)image_h);
  int x0 = x < 0 ? 0 : x;
  int y0 = y < 0 ? 0 : y;
  int x1 = x + w > image_w ? image_w : x + w;
  int y1 = y + h > image_h ? image_h : y + h;

  for (int r = y0; r < y1; r++) {
    if (x1 > x0) {
      memset(out + (size_t)r * (size_t)image_w + (size_t)x0, 255,
             (size_t)(x1 - x0));
    }
  }
}

void ctui_wm_photo_sel_ellipse(unsigned char *out, int image_w, int image_h,
                               int x, int y, int w, int h) {
  memset(out, 0, (size_t)image_w * (size_t)image_h);
  if (w <= 0 || h <= 0) {
    return;
  }

  double cx = x + w / 2.0;
  double cy = y + h / 2.0;
  double radius_x = w / 2.0;
  double radius_y = h / 2.0;
  int y0 = y < 0 ? 0 : y;
  int y1 = y + h > image_h ? image_h : y + h;
  int x0 = x < 0 ? 0 : x;
  int x1 = x + w > image_w ? image_w : x + w;

  for (int r = y0; r < y1; r++) {
    for (int c = x0; c < x1; c++) {
      int in = 0;
      for (int sy = 0; sy < 4; sy++) {
        for (int sx = 0; sx < 4; sx++) {
          double dx = (c + (sx + 0.5) / 4 - cx) / radius_x;
          double dy = (r + (sy + 0.5) / 4 - cy) / radius_y;

          in += dx * dx + dy * dy <= 1;
        }
      }

      out[(size_t)r * (size_t)image_w + (size_t)c] =
          (unsigned char)(in * 255 / 16);
    }
  }
}

int ctui_wm_photo_sel_any(const unsigned char *mask, int image_w, int image_h) {
  if (!mask) {
    return 0;
  }

  size_t len = (size_t)image_w * (size_t)image_h;
  for (size_t i = 0; i < len; i++) {
    if (mask[i]) {
      return 1;
    }
  }

  return 0;
}

unsigned char *ctui_wm_photo_sel_combine(const unsigned char *old,
                                         const unsigned char *add, int image_w,
                                         int image_h,
                                         CTUI_WM_PHOTO_SEL_MODE mode) {
  size_t len = (size_t)image_w * (size_t)image_h;
  unsigned char *out = malloc(len ? len : 1);

  if (!out) {
    return NULL;
  }

  for (size_t i = 0; i < len; i++) {
    int a = old ? old[i] : 0;
    int b = add[i];
    int value;

    switch (mode) {
    case CTUI_WM_PHOTO_SEL_ADD:
      value = a > b ? a : b;
      break;
    case CTUI_WM_PHOTO_SEL_SUB:
      value = a * (255 - b) / 255;
      break;
    case CTUI_WM_PHOTO_SEL_AND:
      value = a < b ? a : b;
      break;
    default:
      value = b;
    }

    out[i] = (unsigned char)value;
  }

  if (!ctui_wm_photo_sel_any(out, image_w, image_h)) {
    free(out);
    return NULL;
  }

  return out;
}

unsigned char *ctui_wm_photo_sel_invert(const unsigned char *mask, int image_w,
                                        int image_h) {
  size_t len = (size_t)image_w * (size_t)image_h;
  unsigned char *out = malloc(len ? len : 1);

  if (!out) {
    return NULL;
  }

  for (size_t i = 0; i < len; i++) {
    out[i] = (unsigned char)(255 - (mask ? mask[i] : 0));
  }

  if (!ctui_wm_photo_sel_any(out, image_w, image_h)) {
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
