#ifndef CTUI_WM_TERM_GLIDE_H
#define CTUI_WM_TERM_GLIDE_H

/* The history's view gliding by pixels (notes/mouse.md s4): where it is
 * and where it's going, in pixels back from the bottom. A wheel moves the
 * aim (3 rows a click, a hi-res wheel's or a touchpad's share of it), the
 * view eases there -- a click's 3 rows over ~100 ms, a fine scroll's
 * small steps followed closely -- and each step is whole rows back (the
 * terminal's view) plus the pixels the screen is drawn up by (a scroll
 * layer's offset, ctui's core/screen.h). The ease is ctui's lists'
 * (core/glide.h: CTUI_GLIDE_TAU_MS). Pure, for the tests. */

#include <stdint.h>

typedef struct {
  double pos, to; /* pixels back from the bottom: shown, aimed at */
  uint64_t at_ns; /* the last step's time */
  int back;       /* the whole rows back the steps set */
} CTUI_WM_TERM_GLIDE;

/* a wheel's amount (120ths of a click, + down: towards the bottom) at
 * now_ns, a cell `cell_h` pixels high, the history most rows deep: the aim
 * moved, held between the bottom and the top */
void ctui_wm_term_glide_wheel(CTUI_WM_TERM_GLIDE *glide, int amount, int cell_h,
                              int most, uint64_t now_ns);

/* the view put back rows from the bottom by something else (a key, a
 * search, output): settled there, nothing moving */
void ctui_wm_term_glide_sync(CTUI_WM_TERM_GLIDE *glide, int back, int cell_h);

/* 1 while it moves (the aim not reached) */
int ctui_wm_term_glide_moving(const CTUI_WM_TERM_GLIDE *glide);

/* a step at now_ns: the view eased towards the aim; *back its whole rows
 * back (glide->back from here), *dy the pixels the screen is drawn up by
 * (0 .. cell_h - 1). 1 while it still moves */
int ctui_wm_term_glide_step(CTUI_WM_TERM_GLIDE *glide, uint64_t now_ns,
                            int cell_h, int *back, int *dy);

#endif
