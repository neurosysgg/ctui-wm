#include "termglide.h"

#include "core/glide.h"

#include <math.h>

/* a click: 3 rows, as a terminal's wheel */
#define ROWS_A_CLICK 3

void ctui_wm_term_glide_wheel(CTUI_WM_TERM_GLIDE *glide, int amount, int cell_h,
                              int most, uint64_t now_ns) {
  if (!ctui_wm_term_glide_moving(glide)) {
    glide->at_ns = now_ns; /* easing from now, not from the last glide */
  }

  glide->to -= (double)amount * ROWS_A_CLICK * cell_h / 120.0;
  double top = (double)most * cell_h;

  glide->to = glide->to < 0 ? 0 : glide->to > top ? top : glide->to;
}

void ctui_wm_term_glide_sync(CTUI_WM_TERM_GLIDE *glide, int back, int cell_h) {
  glide->pos = glide->to = (double)back * cell_h;
  glide->back = back;
}

int ctui_wm_term_glide_moving(const CTUI_WM_TERM_GLIDE *glide) {
  return glide->pos != glide->to;
}

int ctui_wm_term_glide_step(CTUI_WM_TERM_GLIDE *glide, uint64_t now_ns,
                            int cell_h, int *back, int *dy) {
  glide->pos = ctui_glide_ease(
      glide->pos, glide->to, now_ns > glide->at_ns ? now_ns - glide->at_ns : 0);
  glide->at_ns = now_ns;
  long rounded = lround(glide->pos);

  cell_h = cell_h > 0 ? cell_h : 1;
  glide->back = (int)((rounded + cell_h - 1) / cell_h);
  *back = glide->back;
  *dy = (int)((long)glide->back * cell_h - rounded);

  return ctui_wm_term_glide_moving(glide);
}
