/* ctui-photo's Image menu work the dialogs ask for (photo_internal.h):
 * a new picture, Image Size (resampled), Canvas Size (anchored), Select >
 * Modify, Edit > Fill -- each a history step. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_photo_image_new(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param) {
  int w = (int)param[0].value;
  int h = (int)param[1].value;
  int contents = (int)param[2].value;
  unsigned char *px = malloc((size_t)w * (size_t)h * 4);

  if (!px) {
    ctui_wm_photo_dlg_message(ui, "New", "Not enough memory for that size.",
                              NULL, NULL, NULL, NULL);
    return;
  }

  for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
    const unsigned char *bytes =
        contents == 1 ? ui->bg : (const unsigned char *)"\xff\xff\xff";
    px[i * 4] = bytes[0];
    px[i * 4 + 1] = bytes[1];
    px[i * 4 + 2] = bytes[2];
    px[i * 4 + 3] = contents == 2 ? 0 : 255;
  }

  ctui_wm_photo_set_doc(ui, px, w, h, NULL, "New");
}

/* area-average down, bilinear up (one pass each way) */
static unsigned char *resample(const unsigned char *src, int shown_w,
                               int shown_h, int dw, int dh) {
  unsigned char *buf = malloc((size_t)dw * (size_t)dh * 4);
  if (!buf) {
    return NULL;
  }

  double scale_x = (double)shown_w / dw;
  double scale_y = (double)shown_h / dh;

  for (int y = 0; y < dh; y++) {
    for (int x = 0; x < dw; x++) {
      double acc[4] = {0};
      double wsum = 0;

      if (scale_x > 1 || scale_y > 1) {
        int x0 = (int)(x * scale_x);
        int x1 = (int)ceil((x + 1) * scale_x);
        int y0 = (int)(y * scale_y);
        int y1 = (int)ceil((y + 1) * scale_y);

        x1 = x1 > shown_w ? shown_w : x1;
        y1 = y1 > shown_h ? shown_h : y1;

        for (int yy = y0; yy < y1; yy++) {
          for (int src_x = x0; src_x < x1; src_x++) {
            const unsigned char *bytes =
                src + ((size_t)yy * (size_t)shown_w + (size_t)src_x) * 4;
            for (int c = 0; c < 4; c++) {
              acc[c] += bytes[c];
            }

            wsum++;
          }
        }
      }

      else {
        double sx = (x + 0.5) * scale_x - 0.5;
        double sy = (y + 0.5) * scale_y - 0.5;
        int ax = (int)floor(sx);
        int ay = (int)floor(sy);
        double tx = sx - ax;
        double ty = sy - ay;

        for (int k = 0; k < 4; k++) {
          int src_x = ax + (k & 1);
          int yy = ay + (k >> 1);

          src_x = src_x < 0 ? 0 : src_x >= shown_w ? shown_w - 1 : src_x;
          yy = yy < 0 ? 0 : yy >= shown_h ? shown_h - 1 : yy;
          double wgt = ((k & 1) ? tx : 1 - tx) * ((k >> 1) ? ty : 1 - ty);
          const unsigned char *px_at =
              src + ((size_t)yy * (size_t)shown_w + (size_t)src_x) * 4;

          for (int c = 0; c < 4; c++) {
            acc[c] += px_at[c] * wgt;
          }

          wsum += wgt;
        }
      }

      unsigned char *out = buf + ((size_t)y * (size_t)dw + (size_t)x) * 4;
      for (int c = 0; c < 4; c++) {
        out[c] = (unsigned char)lround(wsum > 0 ? acc[c] / wsum : 0);
      }
    }
  }

  return buf;
}

void ctui_wm_photo_image_size(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param) {
  int w = (int)param[0].value;
  int h = (int)param[1].value;

  if (w == ui->doc.w && h == ui->doc.h) {
    return;
  }

  unsigned char *new_px = resample(ui->doc.px, ui->doc.w, ui->doc.h, w, h);
  if (!new_px || ctui_wm_photo_doc_begin_full(&ui->doc, "Image Size") != 0) {
    free(new_px);
    return;
  }

  free(ui->doc.px);
  free(ui->doc.mask);
  ui->doc.mask = NULL;
  ui->doc.px = new_px;
  ui->doc.w = w;
  ui->doc.h = h;
  ctui_wm_photo_doc_commit(&ui->doc);
  ctui_wm_photo_reset_view(ui);
  ctui_wm_photo_title_set(ui);
}

void ctui_wm_photo_canvas_size(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param) {
  int w = (int)param[0].value;
  int h = (int)param[1].value;
  const char *anchor = param[2].choice[(int)param[2].value][0];
  int dx = strchr(anchor, 'l')   ? 0
           : strchr(anchor, 'r') ? w - ui->doc.w
                                 : (w - ui->doc.w) / 2;
  int dy = strchr(anchor, 't')   ? 0
           : strchr(anchor, 'b') ? h - ui->doc.h
                                 : (h - ui->doc.h) / 2;

  if (w == ui->doc.w && h == ui->doc.h) {
    return;
  }

  unsigned char *buf = malloc((size_t)w * (size_t)h * 4);
  if (!buf || ctui_wm_photo_doc_begin_full(&ui->doc, "Canvas Size") != 0) {
    free(buf);
    return;
  }

  for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
    memcpy(buf + i * 4, ui->bg, 3);
    buf[i * 4 + 3] = 255;
  }

  for (int y = 0; y < ui->doc.h; y++) {
    int ty = y + dy;
    if (ty < 0 || ty >= h) {
      continue;
    }

    for (int x = 0; x < ui->doc.w; x++) {
      int tx = x + dx;
      if (tx >= 0 && tx < w) {
        memcpy(buf + ((size_t)ty * (size_t)w + (size_t)tx) * 4,
               ui->doc.px + ((size_t)y * (size_t)ui->doc.w + (size_t)x) * 4, 4);
      }
    }
  }

  free(ui->doc.px);
  free(ui->doc.mask);
  ui->doc.mask = NULL;
  ui->doc.px = buf;
  ui->doc.w = w;
  ui->doc.h = h;
  ctui_wm_photo_doc_commit(&ui->doc);
  ctui_wm_photo_reset_view(ui);
  ctui_wm_photo_title_set(ui);
}

void ctui_wm_photo_modify(PHOTO_UI *ui, int how, double radius) {
  static const char *const OPS[] = {"border", "smooth", "expand", "contract",
                                    "feather"};
  static const char *const LABELS[] = {"Border", "Smooth", "Expand", "Contract",
                                       "Feather"};
  size_t len = (size_t)ui->doc.w * (size_t)ui->doc.h;
  unsigned char *buf = ui->doc.mask ? malloc(len) : NULL;

  if (!buf) {
    return;
  }

  memcpy(buf, ui->doc.mask, len);
  if (ui->ops->modify(buf, ui->doc.w, ui->doc.h, OPS[how], radius, NULL, 0) ==
      0) {
    if (!ctui_wm_photo_sel_any(buf, ui->doc.w, ui->doc.h)) {
      free(buf);
      buf = NULL;
    }

    ctui_wm_photo_doc_select(&ui->doc, LABELS[how], buf);
  }

  else {
    free(buf);
  }
}

void ctui_wm_photo_fill_use(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param) {
  int use = (int)param[0].value;
  double op = param[1].value / 100;
  static const unsigned char BLACK[3] = {0, 0, 0};
  static const unsigned char GRAY[3] = {128, 128, 128};
  static const unsigned char WHITE[3] = {255, 255, 255};

  switch (use) {
  case 0:
    ctui_wm_photo_fill(ui, "Fill", ui->fg, op);
    break;
  case 1:
    ctui_wm_photo_fill(ui, "Fill", ui->bg, op);
    break;
  case 2:
    ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_FILL_AWARE, 0);
    break;
  case 3:
    ctui_wm_photo_fill(ui, "Fill", BLACK, op);
    break;
  case 4:
    ctui_wm_photo_fill(ui, "Fill", GRAY, op);
    break;
  default:
    ctui_wm_photo_fill(ui, "Fill", WHITE, op);
  }
}
