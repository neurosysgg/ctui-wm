/* a frameset document (src/web/frames.c) read into its tree and placed
 * at a few sizes: the tree's links within it, every pane inside the
 * room and none overlapping another */
#include "fuzz.h"

#include "web/frames.h"

#include <string.h>

static void check_tree(const CTUI_WM_FRAMES *f) {
  FUZZ_CHECK(f->n <= CTUI_WM_FRAMES_MAX, "%d nodes", f->n);
  int panes = 0;
  for (int i = 0; i < f->n; i++) {
    const CTUI_WM_FRAME *e = &f->f[i];
    FUZZ_CHECK((i == 0) == (e->parent < 0) && e->parent < i,
               "node %d's parent %d", i, e->parent);
    FUZZ_CHECK(e->first < 0 || (e->first > i && f->f[e->first].parent == i),
               "node %d's first child", i);
    FUZZ_CHECK(e->next < 0 || (e->next > i && f->f[e->next].parent ==
                                                  e->parent),
               "node %d's next", i);
    FUZZ_CHECK(e->nsizes >= 0 && e->nsizes <= CTUI_WM_FRAMES_SIZES,
               "node %d's %d lengths", i, e->nsizes);
    FUZZ_CHECK(e->name < f->pool.len + 1 && e->src < f->pool.len + 1,
               "node %d's strings", i);
    panes += e->kind == CTUI_WM_FRAME_PANE;
    if (e->kind == CTUI_WM_FRAME_PANE) {
      FUZZ_CHECK(ctui_wm_frames_named(f, ctui_wm_frames_str(f, e->name)) >= 0 ||
                     !e->name,
                 "frame %d not found by its name", i);
    }
  }
  FUZZ_CHECK(panes == f->panes, "%d frames, %d counted", panes, f->panes);
}

static void check_place(const CTUI_WM_FRAMES *f, int w, int h) {
  CTUI_WM_FRAME_PANE_AT at[CTUI_WM_FRAMES_MAX];
  int n = ctui_wm_frames_place(f, w, h, at, CTUI_WM_FRAMES_MAX);
  FUZZ_CHECK(n <= f->panes, "%d placed of %d", n, f->panes);
  for (int i = 0; i < n; i++) {
    const CTUI_WM_FRAME_PANE_AT *a = &at[i];
    FUZZ_CHECK(a->w >= 0 && a->h >= 0 && a->x >= 0 && a->y >= 0 &&
                   a->x + a->w <= w && a->y + a->h <= h,
               "pane %d at %d,%d %dx%d outside %dx%d", i, a->x, a->y, a->w,
               a->h, w, h);
    for (int j = 0; j < i; j++) {
      const CTUI_WM_FRAME_PANE_AT *b = &at[j];
      FUZZ_CHECK(!a->w || !a->h || !b->w || !b->h || a->x >= b->x + b->w ||
                     b->x >= a->x + a->w || a->y >= b->y + b->h ||
                     b->y >= a->y + a->h,
                 "panes %d and %d overlap", j, i);
    }
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  CTUI_WM_FRAMES f;
  if (ctui_wm_frames_parse((const char *)data, size, &f)) {
    check_tree(&f);
    check_place(&f, 120, 40);
    check_place(&f, 7, 3);
    check_place(&f, 1, 1);
    check_place(&f, 0, 0);
  }
  ctui_wm_frames_free(&f);
  return 0;
}
