/* ctui-photo's Curves graph (photo_internal.h): every channel's points
 * in levels (0-255) -- RGB, red, green, blue, each kept while another is
 * shown -- drawn as a monotone cubic over Photoshop's quarter grid;
 * clicks add points, drags move them, a drag off the graph drops one. */

#include "photo_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_photo_curves_reset(PHOTO_UI *ui) {
  for (int c = 0; c < 4; c++) {
    ui->curves.npts[c] = 2;
    ui->curves.pts[c][0][0] = ui->curves.pts[c][0][1] = 0;
    ui->curves.pts[c][1][0] = ui->curves.pts[c][1][1] = 255;
  }

  ui->curves.pt = -1;
}

void ctui_wm_photo_curves_json(PHOTO_UI *ui, CTUI_BUF *buf) {
  static const char *const NAMES[4] = {"rgb", "red", "green", "blue"};
  buf->len = 0;
  ctui_buf_printf(buf, "{\"adjust\":\"curves\",\"points\":{");

  for (int c = 0; c < 4; c++) {
    ctui_buf_printf(buf, "%s\"%s\":[", c ? "," : "", NAMES[c]);
    for (int k = 0; k < ui->curves.npts[c]; k++) {
      ctui_buf_printf(buf, "%s[%d,%d]", k ? "," : "", ui->curves.pts[c][k][0],
                      ui->curves.pts[c][k][1]);
    }

    ctui_buf_printf(buf, "]");
  }

  ctui_buf_printf(buf, "}}");
}

/* the curve through the points at x (levels), Fritsch-Carlson's monotone
 * cubic between them (the engine's curve, near enough to draw) */
static double curve_at(const int (*points)[2], int count, double x) {
  if (x <= points[0][0]) {
    return points[0][1];
  }

  if (x >= points[count - 1][0]) {
    return points[count - 1][1];
  }

  int slot = 0;
  while (slot + 1 < count - 1 && x > points[slot + 1][0]) {
    slot++;
  }

  double delta[16] = {0};
  double slope[16] = {0};

  for (int i = 0; i + 1 < count; i++) {
    double dx = points[i + 1][0] - points[i][0];
    delta[i] = dx > 0 ? (points[i + 1][1] - points[i][1]) / dx : 0;
  }

  slope[0] = delta[0];
  slope[count - 1] = delta[count - 2];

  for (int i = 1; i + 1 < count; i++) {
    slope[i] = delta[i - 1] * delta[i] <= 0 ? 0 : (delta[i - 1] + delta[i]) / 2;
  }

  for (int i = 0; i + 1 < count; i++) {
    if (delta[i] == 0) {
      slope[i] = slope[i + 1] = 0;
      continue;
    }

    double a = slope[i] / delta[i];
    double bb = slope[i + 1] / delta[i];
    double h = a * a + bb * bb;

    if (h > 9) {
      double frac = 3 / sqrt(h);
      slope[i] = frac * a * delta[i];
      slope[i + 1] = frac * bb * delta[i];
    }
  }

  double h = points[slot + 1][0] - points[slot][0];
  double seconds = (x - points[slot][0]) / h;
  double t_sq = seconds * seconds;
  double t_cube = t_sq * seconds;

  return (2 * t_cube - 3 * t_sq + 1) * points[slot][1] +
         (t_cube - 2 * t_sq + seconds) * h * slope[slot] +
         (-2 * t_cube + 3 * t_sq) * points[slot + 1][1] +
         (t_cube - t_sq) * h * slope[slot + 1];
}

/* the graph's inside (px) */
static void graph_px(PHOTO_UI *ui, const PHOTO_BOX *box, int *x, int *y, int *w,
                     int *h) {
  PHOTO_BOX page_box = *box;
  *x = page_box.col * ui->cw + 4;
  *y = page_box.row * ui->ch + 4;
  *w = page_box.cols * ui->cw - 8;
  *h = page_box.rows * ui->ch - 8;
}

void ctui_wm_photo_curves_paint(PHOTO_UI *ui, const PHOTO_BOX *box,
                                int channel) {
  PHOTO_BOX page_box = *box;
  ctui_look_paint_box(ui->cv, page_box.col * ui->cw, page_box.row * ui->ch,
                      page_box.cols * ui->cw, page_box.rows * ui->ch, &ui->look,
                      CTUI_LOOK_PAINT_SUNKEN, 2, 0,
                      ctui_wm_photo_role(ui, CTUI_LOOK_GROOVE));
  int x;
  int y;
  int w;
  int h;
  graph_px(ui, box, &x, &y, &w, &h);

  static const unsigned char WHITE[3] = {255, 255, 255};
  ctui_look_paint_rect(ui->cv, x, y, w, h, WHITE);
  const unsigned char *grid = ctui_wm_photo_role(ui, CTUI_LOOK_LIGHT);

  for (int quarter = 1; quarter < 4; quarter++) {
    ctui_look_paint_rect(ui->cv, x + w * quarter / 4, y, 1, h, grid);
    ctui_look_paint_rect(ui->cv, x, y + h * quarter / 4, w, 1, grid);
  }

  for (int k = 0; k < w; k++) {
    /* the straight line, faint */
    ctui_look_paint_px(ui->cv, x + k, y + h - 1 - k * (h - 1) / (w - 1), grid);
  }

  static const unsigned char INK[4][3] = {
      {0, 0, 0}, {200, 0, 0}, {0, 150, 0}, {0, 0, 210}};
  int prev = -1;

  for (int k = 0; k < w; k++) {
    double found = curve_at((const int (*)[2])ui->curves.pts[channel],
                            ui->curves.npts[channel], k * 255.0 / (w - 1));
    found = found < 0 ? 0 : found > 255 ? 255 : found;
    int yy = y + h - 1 - (int)lround(found * (h - 1) / 255);
    int from = prev < 0 ? yy : prev;
    int to = yy;

    for (int r = from < to ? from : to; r <= (from < to ? to : from); r++) {
      ctui_look_paint_px(ui->cv, x + k, r, INK[channel]);
    }

    prev = yy;
  }

  for (int k = 0; k < ui->curves.npts[channel]; k++) {
    int px = x + ui->curves.pts[channel][k][0] * (w - 1) / 255;
    int py = y + h - 1 - ui->curves.pts[channel][k][1] * (h - 1) / 255;

    ctui_look_paint_box(ui->cv, px - 3, py - 3, 7, 7, &ui->look,
                        CTUI_LOOK_PAINT_FLAT, 0, 1,
                        k == ui->curves.pt ? INK[channel] : WHITE);
  }
}

/* a press / drag on the graph: a point picked, added, moved, dropped */
void ctui_wm_photo_curves_mouse(PHOTO_UI *ui, const PHOTO_BOX *box, int channel,
                                int mx, int my, int press) {
  int x;
  int y;
  int w;
  int h;
  graph_px(ui, box, &x, &y, &w, &h);

  int npt = ui->curves.npts[channel];
  int left_x = (int)lround((mx - x) * 255.0 / (w - 1));
  int level_y = (int)lround((y + h - 1 - my) * 255.0 / (h - 1));

  if (press) {
    ui->curves.pt = -1;
    for (int k = 0; k < npt; k++) {
      int px = x + ui->curves.pts[channel][k][0] * (w - 1) / 255;
      int py = y + h - 1 - ui->curves.pts[channel][k][1] * (h - 1) / 255;

      if (abs(px - mx) <= 5 && abs(py - my) <= 5) {
        ui->curves.pt = k;
      }
    }

    if (ui->curves.pt < 0 && npt < 16 && left_x > 0 && left_x < 255) {
      int slot = 1;
      while (slot < npt && ui->curves.pts[channel][slot][0] < left_x) {
        slot++;
      }

      memmove(ui->curves.pts[channel][slot + 1], ui->curves.pts[channel][slot],
              (size_t)(npt - slot) * sizeof ui->curves.pts[channel][0]);
      ui->curves.pts[channel][slot][0] = left_x;
      ui->curves.pts[channel][slot][1] = level_y < 0     ? 0
                                         : level_y > 255 ? 255
                                                         : level_y;
      ui->curves.npts[channel]++;
      ui->curves.pt = slot;
    }

    return;
  }

  int index_at = ui->curves.pt;
  if (index_at < 0 || index_at >= npt) {
    return;
  }

  /* dragged well off the graph: an inner point goes */
  if (index_at > 0 && index_at < npt - 1 &&
      (mx < x - 12 || mx > x + w + 12 || my < y - 12 || my > y + h + 12)) {
    memmove(ui->curves.pts[channel][index_at],
            ui->curves.pts[channel][index_at + 1],
            (size_t)(npt - index_at - 1) * sizeof ui->curves.pts[channel][0]);
    ui->curves.npts[channel]--;
    ui->curves.pt = -1;

    return;
  }

  /* the ends stay at their ends; the rest between their neighbours */
  if (index_at > 0 && index_at < npt - 1) {
    int lo = ui->curves.pts[channel][index_at - 1][0] + 1;
    int hi = ui->curves.pts[channel][index_at + 1][0] - 1;

    ui->curves.pts[channel][index_at][0] = left_x < lo   ? lo
                                           : left_x > hi ? hi
                                                         : left_x;
  }

  ui->curves.pts[channel][index_at][1] = level_y < 0     ? 0
                                         : level_y > 255 ? 255
                                                         : level_y;
}
