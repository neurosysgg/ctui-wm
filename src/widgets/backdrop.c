/* ioctl(TIOCGWINSZ) isn't C11 */
#define _DEFAULT_SOURCE

#include "widgets/backdrop.h"

#include "look/icon.h"
#include "look/png.h"
#include "xdg/icons.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* --- the lines --- */

static int vertical(const CTUI_WM_BD_LINE *l) { return l->x0 == l->x1; }

static double dmax(double a, double b) { return a > b ? a : b; }
static double dmin(double a, double b) { return a < b ? a : b; }

int ctui_wm_backdrop_lines(const CTUI_WM_RECT *rects, int n, int gap,
                           CTUI_WM_BD_LINE *out, int max) {
  int count = 0;
  /* every pair facing across a gap: b right of a, or b below a */
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < n && count < max; j++) {
      const CTUI_WM_RECT *a = &rects[i], *b = &rects[j];
      if (i == j) {
        continue;
      }
      double g = b->x - (a->x + a->w);
      double lo = dmax(a->y, b->y), hi = dmin(a->y + a->h, b->y + b->h);
      if (g >= 0 && g <= gap && hi > lo) {
        double x = a->x + a->w + g / 2;
        out[count++] = (CTUI_WM_BD_LINE){x, lo, x, hi, 0};
      }
      g = b->y - (a->y + a->h);
      lo = dmax(a->x, b->x);
      hi = dmin(a->x + a->w, b->x + b->w);
      if (count < max && g >= 0 && g <= gap && hi > lo) {
        double y = a->y + a->h + g / 2;
        out[count++] = (CTUI_WM_BD_LINE){lo, y, hi, y, 0};
      }
    }
  }

  /* collinear lines that overlap or nearly meet become one */
  for (int merged = 1; merged;) {
    merged = 0;
    for (int i = 0; i < count && !merged; i++) {
      for (int j = i + 1; j < count && !merged; j++) {
        CTUI_WM_BD_LINE *a = &out[i], *b = &out[j];
        if (vertical(a) != vertical(b)) {
          continue;
        }
        int v = vertical(a);
        double pa = v ? a->x0 : a->y0, pb = v ? b->x0 : b->y0;
        double a0 = v ? a->y0 : a->x0, a1 = v ? a->y1 : a->x1;
        double b0 = v ? b->y0 : b->x0, b1 = v ? b->y1 : b->x1;
        if (fabs(pa - pb) > 0.5 || b0 > a1 + gap || a0 > b1 + gap) {
          continue;
        }
        double lo = dmin(a0, b0), hi = dmax(a1, b1);
        *a = v ? (CTUI_WM_BD_LINE){pa, lo, pa, hi, a->hl}
               : (CTUI_WM_BD_LINE){lo, pa, hi, pa, a->hl};
        out[j] = out[--count];
        merged = 1;
      }
    }
  }

  /* ends that stop short of a crossing line reach it */
  for (int i = 0; i < count; i++) {
    for (int j = 0; j < count; j++) {
      CTUI_WM_BD_LINE *a = &out[i];
      const CTUI_WM_BD_LINE *c = &out[j];
      if (vertical(a) == vertical(c)) {
        continue;
      }
      if (vertical(a)) { /* c horizontal at c->y0 */
        if (a->x0 < c->x0 - 0.5 || a->x0 > c->x1 + 0.5) {
          continue;
        }
        if (c->y0 > a->y1 && c->y0 - a->y1 <= gap) {
          a->y1 = c->y0;
        } else if (c->y0 < a->y0 && a->y0 - c->y0 <= gap) {
          a->y0 = c->y0;
        }
      } else { /* c vertical at c->x0 */
        if (a->y0 < c->y0 - 0.5 || a->y0 > c->y1 + 0.5) {
          continue;
        }
        if (c->x0 > a->x1 && c->x0 - a->x1 <= gap) {
          a->x1 = c->x0;
        } else if (c->x0 < a->x0 && a->x0 - c->x0 <= gap) {
          a->x0 = c->x0;
        }
      }
    }
  }
  return count;
}

/* --- the images --- */

/* ids for the line images, above the art's and icons' */
#define BD_FIRST_ID 0x700000u

/* every line's pixels, 1 = drawn, 2 = drawn highlighted, 3 = an etched
 * line's highlight beside it: images copy
 * their cells from here, so two images sharing a cell (where lines cross)
 * agree on it */
typedef struct {
  unsigned char *px;
  int w, h;
} CANVAS;

static void canvas_fill(CANVAS *cv, int x0, int y0, int x1, int y1,
                        unsigned char value) {
  x0 = x0 < 0 ? 0 : x0;
  y0 = y0 < 0 ? 0 : y0;
  x1 = x1 > cv->w ? cv->w : x1;
  y1 = y1 > cv->h ? cv->h : y1;
  for (int y = y0; y < y1; y++) {
    memset(cv->px + (size_t)y * (size_t)cv->w + (size_t)x0, value,
           x1 > x0 ? (size_t)(x1 - x0) : 0);
  }
}

/* one image: the cells device px [px0, px1) x [py0, py1) touch, cw x ch
 * px each, with whatever the canvas has there */
static void add_image(CTUI_WM_BACKDROP *bd, const CANVAS *cv, int px0, int py0,
                      int px1, int py1, int cw, int ch) {
  int n = (int)(sizeof bd->imgs / sizeof *bd->imgs);
  if (bd->img_count >= n || px1 <= px0 || py1 <= py0) {
    return;
  }
  int col = px0 / cw, row = py0 / ch;
  int cols = (px1 - 1) / cw - col + 1, rows = (py1 - 1) / ch - row + 1;
  if (rows > CTUI_GFX_KITTY_MAX_ROWS) {
    return; /* the caller cuts long vertical lines up */
  }
  int w = cols * cw, h = rows * ch;
  unsigned char *rgba = calloc((size_t)w * (size_t)h, 4);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      int cx = col * cw + x, cy = row * ch + y;
      /* a line left or above the screen (a config's rect) has cells
       * there too */
      unsigned char v = cx >= 0 && cy >= 0 && cx < cv->w && cy < cv->h
                            ? cv->px[(size_t)cy * (size_t)cv->w + (size_t)cx]
                            : 0;
      if (!v) {
        continue;
      }
      const unsigned char *c = v == 3   ? bd->etch_rgb
                               : v == 2 ? bd->hl_rgb
                                        : bd->rgb;
      unsigned char *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
      p[0] = c[0];
      p[1] = c[1];
      p[2] = c[2];
      p[3] = 255;
    }
  }
  int i = bd->img_count++;
  char path[4096 + 256];
  snprintf(path, sizeof path, "%s/%s-%d.png", bd->dir, bd->name, i);
  if (ctui_look_png_write(path, rgba, w, h) == 0) {
    bd->imgs[i].id = BD_FIRST_ID + (unsigned)i;
    bd->imgs[i].row = row;
    bd->imgs[i].col = col;
    bd->imgs[i].rows = rows;
    bd->imgs[i].cols = cols;
    ctui_gfx_kitty_place_file(bd->imgs[i].id, path, cols, rows);
  } else {
    ctui_logf(E_WRN, "[CTUI_WM:BACKDROP] - can't write %s\n", path);
    bd->img_count--;
  }
  free(rgba);
}

/* a line's device px rect: [x0, x1) x [y0, y1), width px across */
static void line_px(const CTUI_WM_BACKDROP *bd, const CTUI_WM_BD_LINE *l,
                    int r[4]) {
  int width = l->hl && bd->hl_width > 0 ? bd->hl_width : bd->width;
  int half = width / 2;
  int x0 = (int)lround(l->x0 * bd->scale), y0 = (int)lround(l->y0 * bd->scale);
  int x1 = (int)lround(l->x1 * bd->scale), y1 = (int)lround(l->y1 * bd->scale);
  if (vertical(l)) {
    r[0] = x0 - half, r[1] = y0, r[2] = x0 - half + width, r[3] = y1;
  } else {
    r[0] = x0, r[1] = y0 - half, r[2] = x1, r[3] = y0 - half + width;
  }
}

/* the line images for a cols x rows grid of cw x ch px cells */
static void make_images(CTUI_WM_BACKDROP *bd, int cols, int rows, int cw,
                        int ch) {
  bd->img_count = 0;
  CANVAS cv = {calloc((size_t)(cols * cw) * (size_t)(rows * ch), 1), cols * cw,
               rows * ch};
  int r[4];
  /* an etched line's highlight first: every line is over it where they
   * cross */
  for (int i = 0; bd->etched && i < bd->line_count; i++) {
    if (!bd->lines[i].hl) {
      line_px(bd, &bd->lines[i], r);
      int v = vertical(&bd->lines[i]);
      canvas_fill(&cv, r[0] + (v ? r[2] - r[0] : 0),
                  r[1] + (v ? 0 : r[3] - r[1]), r[2] + v, r[3] + !v, 3);
    }
  }
  /* the highlighted ones last: they win where lines cross */
  for (int hl = 0; hl < 2; hl++) {
    for (int i = 0; i < bd->line_count; i++) {
      if (!bd->lines[i].hl == !hl) {
        line_px(bd, &bd->lines[i], r);
        canvas_fill(&cv, r[0], r[1], r[2], r[3], hl ? 2 : 1);
      }
    }
  }
  /* long vertical lines in pieces: placeholders address so many rows.
   * Vertical lines first, so horizontal ones are placed over them where
   * they cross: kitty counts a placeholder's image column along its run
   * of cells (there's no column diacritic), and a foreign cell in the
   * middle of a horizontal run would restart the image after it, drawn
   * shifted. A vertical image is a column or two wide with a row
   * diacritic per row, so losing the crossing cell costs it nothing: the
   * horizontal image has the vertical's pixels there too (canvas). */
  int step = 200 * ch;
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < bd->line_count; i++) {
      if (vertical(&bd->lines[i]) != (pass == 0)) {
        continue;
      }
      line_px(bd, &bd->lines[i], r);
      /* with its etched highlight beside it */
      r[2] += bd->etched && pass == 0;
      r[3] += bd->etched && pass == 1;
      for (int y = r[1]; y < r[3]; y += step) {
        add_image(bd, &cv, r[0], y, r[2], y + step < r[3] ? y + step : r[3], cw,
                  ch);
      }
    }
  }
  free(cv.px);
  ctui_logf(E_INF,
            "[CTUI_WM:BACKDROP] - %d line(s) as %d image(s) on %dx%d "
            "px cells\n",
            bd->line_count, bd->img_count, cw, ch);
}

void ctui_wm_backdrop_invalidate(CTUI_WM_BACKDROP *bd) {
  bd->grid_cols = bd->grid_rows = 0;
}

void ctui_wm_backdrop_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_backdrop_draw(self->widget_data, self, comp);
}

void ctui_wm_backdrop_draw(CTUI_WM_BACKDROP *bd, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp) {
  if (!ctui_icon_enabled() || !bd->line_count) {
    return; /* no kitty graphics: just the fill */
  }
  if (bd->grid_cols != comp->cols || bd->grid_rows != comp->rows) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0 || !ws.ws_col ||
        !ws.ws_row || !ws.ws_xpixel || !ws.ws_ypixel) {
      return;
    }
    bd->grid_cols = comp->cols;
    bd->grid_rows = comp->rows;
    make_images(bd, comp->cols, comp->rows, ws.ws_xpixel / ws.ws_col,
                ws.ws_ypixel / ws.ws_row);
  }
  for (int i = 0; i < bd->img_count; i++) {
    ctui_widget_put_kitty_placeholder(
        self, comp, bd->imgs[i].row, bd->imgs[i].col, bd->imgs[i].id,
        bd->imgs[i].cols, bd->imgs[i].rows, CTUI_COLOR_DEFAULT);
  }
}
