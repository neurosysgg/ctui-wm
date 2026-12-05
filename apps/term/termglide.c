#include "termglide.h"

#include <math.h>

/* a click: 3 rows, as a terminal's wheel */
#define ROWS_A_CLICK 3

void ctui_wm_term_glide_wheel(CTUI_WM_TERM_GLIDE *g, int amount, int ch,
                              int most, uint64_t now_ns) {
  if (!ctui_wm_term_glide_moving(g)) {
    g->at_ns = now_ns; /* easing from now, not from the last glide */
  }
  g->to -= (double)amount * ROWS_A_CLICK * ch / 120.0;
  double top = (double)most * ch;
  g->to = g->to < 0 ? 0 : g->to > top ? top : g->to;
}

void ctui_wm_term_glide_sync(CTUI_WM_TERM_GLIDE *g, int back, int ch) {
  g->pos = g->to = (double)back * ch;
  g->back = back;
}

int ctui_wm_term_glide_moving(const CTUI_WM_TERM_GLIDE *g) {
  return g->pos != g->to;
}

int ctui_wm_term_glide_step(CTUI_WM_TERM_GLIDE *g, uint64_t now_ns, int ch,
                            int *back, int *dy) {
  double dt = now_ns > g->at_ns ? (double)(now_ns - g->at_ns) / 1e6 : 0;
  g->at_ns = now_ns;
  g->pos += (g->to - g->pos) * (1.0 - exp(-dt / CTUI_WM_TERM_GLIDE_TAU_MS));
  if (fabs(g->to - g->pos) < 0.5) {
    g->pos = g->to;
  }
  long p = lround(g->pos);
  ch = ch > 0 ? ch : 1;
  g->back = (int)((p + ch - 1) / ch);
  *back = g->back;
  *dy = (int)((long)g->back * ch - p);
  return ctui_wm_term_glide_moving(g);
}
