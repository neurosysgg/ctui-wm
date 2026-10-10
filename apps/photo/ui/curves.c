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

void ctui_wm_photo_curves_json(PHOTO_UI *ui, CTUI_BUF *b) {
  static const char *const N[4] = {"rgb", "red", "green", "blue"};
  b->len = 0;
  ctui_buf_printf(b, "{\"adjust\":\"curves\",\"points\":{");
  for (int c = 0; c < 4; c++) {
    ctui_buf_printf(b, "%s\"%s\":[", c ? "," : "", N[c]);
    for (int k = 0; k < ui->curves.npts[c]; k++) {
      ctui_buf_printf(b, "%s[%d,%d]", k ? "," : "", ui->curves.pts[c][k][0],
                      ui->curves.pts[c][k][1]);
    }
    ctui_buf_printf(b, "]");
  }
  ctui_buf_printf(b, "}}");
}

/* the curve through the points at x (levels), Fritsch-Carlson's monotone
 * cubic between them (the engine's curve, near enough to draw) */
static double curve_at(const int (*p)[2], int n, double x) {
  if (x <= p[0][0]) {
    return p[0][1];
  }
  if (x >= p[n - 1][0]) {
    return p[n - 1][1];
  }
  int k = 0;
  while (k + 1 < n - 1 && x > p[k + 1][0]) {
    k++;
  }
  double d[16] = {0}, m[16] = {0};
  for (int i = 0; i + 1 < n; i++) {
    double dx = p[i + 1][0] - p[i][0];
    d[i] = dx > 0 ? (p[i + 1][1] - p[i][1]) / dx : 0;
  }
  m[0] = d[0];
  m[n - 1] = d[n - 2];
  for (int i = 1; i + 1 < n; i++) {
    m[i] = d[i - 1] * d[i] <= 0 ? 0 : (d[i - 1] + d[i]) / 2;
  }
  for (int i = 0; i + 1 < n; i++) {
    if (d[i] == 0) {
      m[i] = m[i + 1] = 0;
      continue;
    }
    double a = m[i] / d[i], bb = m[i + 1] / d[i], h = a * a + bb * bb;
    if (h > 9) {
      double t = 3 / sqrt(h);
      m[i] = t * a * d[i];
      m[i + 1] = t * bb * d[i];
    }
  }
  double h = p[k + 1][0] - p[k][0], t = (x - p[k][0]) / h;
  double t2 = t * t, t3 = t2 * t;
  return (2 * t3 - 3 * t2 + 1) * p[k][1] + (t3 - 2 * t2 + t) * h * m[k] +
         (-2 * t3 + 3 * t2) * p[k + 1][1] + (t3 - t2) * h * m[k + 1];
}

/* the graph's inside (px) */
static void graph_px(PHOTO_UI *ui, const PHOTO_BOX *b, int *x, int *y, int *w,
                     int *h) {
  PHOTO_BOX pb = *b;
  *x = pb.col * ui->cw + 4;
  *y = pb.row * ui->ch + 4;
  *w = pb.cols * ui->cw - 8;
  *h = pb.rows * ui->ch - 8;
}

void ctui_wm_photo_curves_paint(PHOTO_UI *ui, const PHOTO_BOX *b, int c) {
  PHOTO_BOX pb = *b;
  ctui_look_paint_box(ui->cv, pb.col * ui->cw, pb.row * ui->ch,
                      pb.cols * ui->cw, pb.rows * ui->ch, &ui->look,
                      CTUI_LOOK_PAINT_SUNKEN, 2, 0,
                      ctui_wm_photo_role(ui, CTUI_LOOK_GROOVE));
  int x, y, w, h;
  graph_px(ui, b, &x, &y, &w, &h);
  static const unsigned char WHITE[3] = {255, 255, 255};
  ctui_look_paint_rect(ui->cv, x, y, w, h, WHITE);
  const unsigned char *grid = ctui_wm_photo_role(ui, CTUI_LOOK_LIGHT);
  for (int q = 1; q < 4; q++) {
    ctui_look_paint_rect(ui->cv, x + w * q / 4, y, 1, h, grid);
    ctui_look_paint_rect(ui->cv, x, y + h * q / 4, w, 1, grid);
  }
  for (int k = 0; k < w; k++) { /* the straight line, faint */
    ctui_look_paint_px(ui->cv, x + k, y + h - 1 - k * (h - 1) / (w - 1), grid);
  }
  static const unsigned char INK[4][3] = {
      {0, 0, 0}, {200, 0, 0}, {0, 150, 0}, {0, 0, 210}};
  int prev = -1;
  for (int k = 0; k < w; k++) {
    double v = curve_at((const int (*)[2])ui->curves.pts[c], ui->curves.npts[c],
                        k * 255.0 / (w - 1));
    v = v < 0 ? 0 : v > 255 ? 255 : v;
    int yy = y + h - 1 - (int)lround(v * (h - 1) / 255);
    int from = prev < 0 ? yy : prev, to = yy;
    for (int r = from < to ? from : to; r <= (from < to ? to : from); r++) {
      ctui_look_paint_px(ui->cv, x + k, r, INK[c]);
    }
    prev = yy;
  }
  for (int k = 0; k < ui->curves.npts[c]; k++) {
    int px = x + ui->curves.pts[c][k][0] * (w - 1) / 255;
    int py = y + h - 1 - ui->curves.pts[c][k][1] * (h - 1) / 255;
    ctui_look_paint_box(ui->cv, px - 3, py - 3, 7, 7, &ui->look,
                        CTUI_LOOK_PAINT_FLAT, 0, 1,
                        k == ui->curves.pt ? INK[c] : WHITE);
  }
}

/* a press / drag on the graph: a point picked, added, moved, dropped */
void ctui_wm_photo_curves_mouse(PHOTO_UI *ui, const PHOTO_BOX *b, int c, int mx,
                                int my, int press) {
  int x, y, w, h;
  graph_px(ui, b, &x, &y, &w, &h);
  int n = ui->curves.npts[c];
  int lx = (int)lround((mx - x) * 255.0 / (w - 1));
  int ly = (int)lround((y + h - 1 - my) * 255.0 / (h - 1));
  if (press) {
    ui->curves.pt = -1;
    for (int k = 0; k < n; k++) {
      int px = x + ui->curves.pts[c][k][0] * (w - 1) / 255;
      int py = y + h - 1 - ui->curves.pts[c][k][1] * (h - 1) / 255;
      if (abs(px - mx) <= 5 && abs(py - my) <= 5) {
        ui->curves.pt = k;
      }
    }
    if (ui->curves.pt < 0 && n < 16 && lx > 0 && lx < 255) {
      int k = 1;
      while (k < n && ui->curves.pts[c][k][0] < lx) {
        k++;
      }
      memmove(ui->curves.pts[c][k + 1], ui->curves.pts[c][k],
              (size_t)(n - k) * sizeof ui->curves.pts[c][0]);
      ui->curves.pts[c][k][0] = lx;
      ui->curves.pts[c][k][1] = ly < 0 ? 0 : ly > 255 ? 255 : ly;
      ui->curves.npts[c]++;
      ui->curves.pt = k;
    }
    return;
  }
  int k = ui->curves.pt;
  if (k < 0 || k >= n) {
    return;
  }
  /* dragged well off the graph: an inner point goes */
  if (k > 0 && k < n - 1 &&
      (mx < x - 12 || mx > x + w + 12 || my < y - 12 || my > y + h + 12)) {
    memmove(ui->curves.pts[c][k], ui->curves.pts[c][k + 1],
            (size_t)(n - k - 1) * sizeof ui->curves.pts[c][0]);
    ui->curves.npts[c]--;
    ui->curves.pt = -1;
    return;
  }
  /* the ends stay at their ends; the rest between their neighbours */
  if (k > 0 && k < n - 1) {
    int lo = ui->curves.pts[c][k - 1][0] + 1,
        hi = ui->curves.pts[c][k + 1][0] - 1;
    ui->curves.pts[c][k][0] = lx < lo ? lo : lx > hi ? hi : lx;
  }
  ui->curves.pts[c][k][1] = ly < 0 ? 0 : ly > 255 ? 255 : ly;
}
