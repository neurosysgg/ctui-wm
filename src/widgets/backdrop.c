/* ioctl(TIOCGWINSZ) isn't C11 */
#define _DEFAULT_SOURCE

#include "widgets/backdrop.h"

#include "base/winsize.h"

#include "look/icon.h"
#include "look/png.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* --- the lines --- */

static int vertical(const CTUI_WM_BD_LINE *line) {
  return line->x0 == line->x1;
}

static double dmax(double a, double b) { return a > b ? a : b; }
static double dmin(double a, double b) { return a < b ? a : b; }

int ctui_wm_backdrop_lines(const CTUI_WM_RECT *rects, int total, int gap,
                           CTUI_WM_BD_LINE *out, int max) {
  int count = 0;
  /* every pair facing across a gap: b right of a, or b below a */
  for (int i = 0; i < total; i++) {
    for (int j = 0; j < total && count < max; j++) {
      const CTUI_WM_RECT *a = &rects[i];
      const CTUI_WM_RECT *b = &rects[j];

      if (i == j) {
        continue;
      }

      double gain = b->x - (a->x + a->w);
      double lo = dmax(a->y, b->y);
      double hi = dmin(a->y + a->h, b->y + b->h);

      if (gain >= 0 && gain <= gap && hi > lo) {
        double x = a->x + a->w + gain / 2;
        out[count++] = (CTUI_WM_BD_LINE){x, lo, x, hi, 0};
      }

      gain = b->y - (a->y + a->h);
      lo = dmax(a->x, b->x);
      hi = dmin(a->x + a->w, b->x + b->w);

      if (count < max && gain >= 0 && gain <= gap && hi > lo) {
        double y = a->y + a->h + gain / 2;
        out[count++] = (CTUI_WM_BD_LINE){lo, y, hi, y, 0};
      }
    }
  }

  /* collinear lines that overlap or nearly meet become one */
  for (int merged = 1; merged;) {
    merged = 0;
    for (int i = 0; i < count && !merged; i++) {
      for (int j = i + 1; j < count && !merged; j++) {
        CTUI_WM_BD_LINE *a = &out[i];
        CTUI_WM_BD_LINE *b = &out[j];

        if (vertical(a) != vertical(b)) {
          continue;
        }

        int value = vertical(a);
        double pa = value ? a->x0 : a->y0;
        double pb = value ? b->x0 : b->y0;
        double a0 = value ? a->y0 : a->x0;
        double a1 = value ? a->y1 : a->x1;
        double b0 = value ? b->y0 : b->x0;
        double b1 = value ? b->y1 : b->x1;

        if (fabs(pa - pb) > 0.5 || b0 > a1 + gap || a0 > b1 + gap) {
          continue;
        }

        double lo = dmin(a0, b0);
        double hi = dmax(a1, b1);

        *a = value ? (CTUI_WM_BD_LINE){pa, lo, pa, hi, a->hl}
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
      const CTUI_WM_BD_LINE *line = &out[j];

      if (vertical(a) == vertical(line)) {
        continue;
      }

      if (vertical(a)) {
        /* `line` horizontal at line->y0 */
        if (a->x0 < line->x0 - 0.5 || a->x0 > line->x1 + 0.5) {
          continue;
        }

        if (line->y0 > a->y1 && line->y0 - a->y1 <= gap) {
          a->y1 = line->y0;
        }

        else if (line->y0 < a->y0 && a->y0 - line->y0 <= gap) {
          a->y0 = line->y0;
        }
      }

      else {
        /* `line` vertical at line->x0 */
        if (a->y0 < line->y0 - 0.5 || a->y0 > line->y1 + 0.5) {
          continue;
        }

        if (line->x0 > a->x1 && line->x0 - a->x1 <= gap) {
          a->x1 = line->x0;
        }

        else if (line->x0 < a->x0 && a->x0 - line->x0 <= gap) {
          a->x0 = line->x0;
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

static void canvas_fill(CANVAS *canvas, int x0, int y0, int x1, int y1,
                        unsigned char value) {
  x0 = x0 < 0 ? 0 : x0;
  y0 = y0 < 0 ? 0 : y0;
  x1 = x1 > canvas->w ? canvas->w : x1;
  y1 = y1 > canvas->h ? canvas->h : y1;

  for (int y = y0; y < y1; y++) {
    memset(canvas->px + (size_t)y * (size_t)canvas->w + (size_t)x0, value,
           x1 > x0 ? (size_t)(x1 - x0) : 0);
  }
}

/* one image: the cells device px [px0, px1) x [py0, py1) touch, `cell_w` x
 * `cell_h` px each, with whatever the canvas has there */
static void add_image(CTUI_WM_BACKDROP *backdrop, const CANVAS *canvas, int px0,
                      int py0, int px1, int py1, int cell_w, int cell_h) {
  int count = (int)(sizeof backdrop->imgs / sizeof *backdrop->imgs);
  if (backdrop->img_count >= count || px1 <= px0 || py1 <= py0) {
    return;
  }

  int col = px0 / cell_w;
  int row = py0 / cell_h;
  int cols = (px1 - 1) / cell_w - col + 1;
  int rows = (py1 - 1) / cell_h - row + 1;

  if (rows > CTUI_GFX_KITTY_MAX_ROWS) {
    return; /* the caller cuts long vertical lines up */
  }

  int w = cols * cell_w;
  int h = rows * cell_h;
  unsigned char *rgba = calloc((size_t)w * (size_t)h, 4);

  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      int cx = col * cell_w + x;
      int cy = row * cell_h + y;
      /* a line left or above the screen (a config's rect) has cells
       * there too */
      unsigned char value =
          cx >= 0 && cy >= 0 && cx < canvas->w && cy < canvas->h
              ? canvas->px[(size_t)cy * (size_t)canvas->w + (size_t)cx]
              : 0;

      if (!value) {
        continue;
      }

      const unsigned char *bytes = value == 3   ? backdrop->etch_rgb
                                   : value == 2 ? backdrop->hl_rgb
                                                : backdrop->rgb;
      unsigned char *px_at = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;

      px_at[0] = bytes[0];
      px_at[1] = bytes[1];
      px_at[2] = bytes[2];
      px_at[3] = 255;
    }
  }

  int i = backdrop->img_count++;
  char path[4096 + 256];

  snprintf(path, sizeof path, "%s/%s-%d.png", backdrop->dir, backdrop->name, i);
  if (ctui_look_png_write(path, rgba, w, h) == 0) {
    backdrop->imgs[i].id = BD_FIRST_ID + (unsigned)i;
    backdrop->imgs[i].row = row;
    backdrop->imgs[i].col = col;
    backdrop->imgs[i].rows = rows;
    backdrop->imgs[i].cols = cols;
    ctui_gfx_kitty_place_file(backdrop->imgs[i].id, path, cols, rows);
  }

  else {
    ctui_logf(E_WRN, "[CTUI_WM:BACKDROP] - can't write %s\n", path);
    backdrop->img_count--;
  }

  free(rgba);
}

/* a line's device px rect: [x0, x1) x [y0, y1), width px across */
static void line_px(const CTUI_WM_BACKDROP *backdrop,
                    const CTUI_WM_BD_LINE *line, int rect[4]) {
  int width =
      line->hl && backdrop->hl_width > 0 ? backdrop->hl_width : backdrop->width;
  int half = width / 2;
  int x0 = (int)lround(line->x0 * backdrop->scale);
  int y0 = (int)lround(line->y0 * backdrop->scale);
  int x1 = (int)lround(line->x1 * backdrop->scale);
  int y1 = (int)lround(line->y1 * backdrop->scale);

  if (vertical(line)) {
    rect[0] = x0 - half;
    rect[1] = y0;
    rect[2] = x0 - half + width;
    rect[3] = y1;
  }

  else {
    rect[0] = x0;
    rect[1] = y0 - half;
    rect[2] = x1;
    rect[3] = y0 - half + width;
  }
}

/* the line images for a cols x rows grid of `cell_w` x `cell_h` px cells */
static void make_images(CTUI_WM_BACKDROP *backdrop, int cols, int rows,
                        int cell_w, int cell_h) {
  backdrop->img_count = 0;
  CANVAS canvas = {calloc((size_t)(cols * cell_w) * (size_t)(rows * cell_h), 1),
                   cols * cell_w, rows * cell_h};
  int rect[4];

  /* an etched line's highlight first: every line is over it where they
   * cross */
  for (int i = 0; backdrop->etched && i < backdrop->line_count; i++) {
    if (!backdrop->lines[i].hl) {
      line_px(backdrop, &backdrop->lines[i], rect);
      int value = vertical(&backdrop->lines[i]);

      canvas_fill(&canvas, rect[0] + (value ? rect[2] - rect[0] : 0),
                  rect[1] + (value ? 0 : rect[3] - rect[1]), rect[2] + value,
                  rect[3] + !value, 3);
    }
  }

  /* the highlighted ones last: they win where lines cross */
  for (int highlight = 0; highlight < 2; highlight++) {
    for (int i = 0; i < backdrop->line_count; i++) {
      if (!backdrop->lines[i].hl == !highlight) {
        line_px(backdrop, &backdrop->lines[i], rect);
        canvas_fill(&canvas, rect[0], rect[1], rect[2], rect[3],
                    highlight ? 2 : 1);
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
  int step = 200 * cell_h;
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < backdrop->line_count; i++) {
      if (vertical(&backdrop->lines[i]) != (pass == 0)) {
        continue;
      }

      line_px(backdrop, &backdrop->lines[i], rect);
      /* with its etched highlight beside it */
      rect[2] += backdrop->etched && pass == 0;
      rect[3] += backdrop->etched && pass == 1;

      for (int y = rect[1]; y < rect[3]; y += step) {
        add_image(backdrop, &canvas, rect[0], y, rect[2],
                  y + step < rect[3] ? y + step : rect[3], cell_w, cell_h);
      }
    }
  }

  free(canvas.px);
  ctui_logf(E_INF,
            "[CTUI_WM:BACKDROP] - %d line(s) as %d image(s) on %dx%d "
            "px cells\n",
            backdrop->line_count, backdrop->img_count, cell_w, cell_h);
}

void ctui_wm_backdrop_invalidate(CTUI_WM_BACKDROP *backdrop) {
  backdrop->grid_cols = backdrop->grid_rows = 0;
}

void ctui_wm_backdrop_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_backdrop_draw(self->widget_data, self, comp);
}

void ctui_wm_backdrop_draw(CTUI_WM_BACKDROP *backdrop, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp) {
  if (!ctui_icon_enabled() || !backdrop->line_count) {
    return; /* no kitty graphics: just the fill */
  }

  if (backdrop->grid_cols != comp->cols || backdrop->grid_rows != comp->rows) {
    struct winsize size;
    if (ctui_wm_winsize(&size) != 0 || !size.ws_col || !size.ws_row ||
        !size.ws_xpixel || !size.ws_ypixel) {
      return;
    }

    backdrop->grid_cols = comp->cols;
    backdrop->grid_rows = comp->rows;
    make_images(backdrop, comp->cols, comp->rows, size.ws_xpixel / size.ws_col,
                size.ws_ypixel / size.ws_row);
  }

  for (int i = 0; i < backdrop->img_count; i++) {
    ctui_widget_put_kitty_placeholder(
        self, comp, backdrop->imgs[i].row, backdrop->imgs[i].col,
        backdrop->imgs[i].id, backdrop->imgs[i].cols, backdrop->imgs[i].rows,
        CTUI_COLOR_DEFAULT);
  }
}
