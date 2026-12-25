#ifndef CTUI_WM_BACKDROP_H
#define CTUI_WM_BACKDROP_H

#include "base/config.h"
#include "ctui.h"

/* A screen's "backdrop" zone: the whole output on the background layer,
 * below every other zone. Its cells are kitty's background, so the space
 * between zones isn't the compositor's bare (black) background, and where
 * two zones face each other across a gap it draws a thin line down the
 * middle of that gap -- kitty's draw_minimal_borders, between zones
 * instead of windows. Lines that run into a perpendicular one are
 * extended to meet it, so the borders join up.
 *
 * The lines are pixel-exact: each is a small PNG (a cell wide or tall)
 * shown through kitty's Unicode placeholders, since a gap is usually
 * narrower than a cell. Settings: "color" ("#rrggbb", default the kitty's
 * color8), "width" (device px, 1), "gap" (the widest gap, in logical px,
 * that still gets a line: 64), "borders" (false: just the fill), "face"
 * (in a look, default on: the fill the look's face, the lines etched
 * grooves in its shadow and highlight unless "color" is given). */

/* a border line in logical px: vertical if x0 == x1, else horizontal
 * (y0 == y1); x0 <= x1, y0 <= y1 */
typedef struct {
  double x0, y0, x1, y1;
  int hl; /* drawn in hl_rgb, hl_width wide (the layout editor's pick) */
} CTUI_WM_BD_LINE;

#define CTUI_WM_BD_MAX_LINES 64

/* the border lines between `total` zone rects (logical px): one per pair facing
 * each other across a gap of 0..gap px, down its middle and along their
 * overlap; collinear ones within gap of each other merged, and ends within
 * gap of a crossing line extended to it. Returns the count (<= max). */
int ctui_wm_backdrop_lines(const CTUI_WM_RECT *rects, int total, int gap,
                           CTUI_WM_BD_LINE *out, int max);

typedef struct {
  CTUI_WM_BD_LINE lines[CTUI_WM_BD_MAX_LINES];
  int line_count;
  double scale; /* device px per logical px */
  unsigned char rgb[3];
  int width;               /* line width in device px */
  unsigned char hl_rgb[3]; /* the highlighted lines' */
  int hl_width;
  /* in a look: each line etched, a 1 px line in etch_rgb (the look's
   * highlight) beside it, right of / below it (95's groove) */
  int etched;
  unsigned char etch_rgb[3];
  char dir[4096]; /* where the line PNGs go */
  char name[128]; /* their file name prefix (screen) */
  /* the line images for the current cell grid */
  struct {
    unsigned int id;
    int row, col, rows, cols;
  } imgs[CTUI_WM_BD_MAX_LINES * 4];
  int img_count;
  int grid_cols, grid_rows; /* the grid they were made for, 0 = none */
} CTUI_WM_BACKDROP;

void ctui_wm_backdrop_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* the same for a CTUI_WM_BACKDROP that isn't self's widget_data (the
 * layout editor draws its handles with it): self is a full-output widget */
void ctui_wm_backdrop_draw(CTUI_WM_BACKDROP *backdrop, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp);

/* the lines changed: make the images again at the next render */
void ctui_wm_backdrop_invalidate(CTUI_WM_BACKDROP *backdrop);

#endif
