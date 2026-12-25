/* a frameset document (src/web/frames.c) read into its tree and placed
 * at a few sizes: the tree's links within it, every pane inside the
 * room and none overlapping another */
#include "fuzz.h"

#include "web/frames.h"

#include <string.h>

static void check_tree(const CTUI_WM_FRAMES *frames) {
  FUZZ_CHECK(frames->n <= CTUI_WM_FRAMES_MAX, "%d nodes", frames->n);
  int panes = 0;

  for (int i = 0; i < frames->n; i++) {
    const CTUI_WM_FRAME *frame = &frames->f[i];
    FUZZ_CHECK((i == 0) == (frame->parent < 0) && frame->parent < i,
               "node %d's parent %d", i, frame->parent);
    FUZZ_CHECK(frame->first < 0 ||
                   (frame->first > i && frames->f[frame->first].parent == i),
               "node %d's first child", i);
    FUZZ_CHECK(
        frame->next < 0 ||
            (frame->next > i && frames->f[frame->next].parent == frame->parent),
        "node %d's next", i);
    FUZZ_CHECK(frame->nsizes >= 0 && frame->nsizes <= CTUI_WM_FRAMES_SIZES,
               "node %d's %d lengths", i, frame->nsizes);
    FUZZ_CHECK(frame->name < frames->pool.len + 1 &&
                   frame->src < frames->pool.len + 1,
               "node %d's strings", i);
    panes += frame->kind == CTUI_WM_FRAME_PANE;

    if (frame->kind == CTUI_WM_FRAME_PANE) {
      FUZZ_CHECK(ctui_wm_frames_named(
                     frames, ctui_wm_frames_str(frames, frame->name)) >= 0 ||
                     !frame->name,
                 "frame %d not found by its name", i);
    }
  }

  FUZZ_CHECK(panes == frames->panes, "%d frames, %d counted", panes,
             frames->panes);
}

static void check_place(const CTUI_WM_FRAMES *frames, int w, int h) {
  CTUI_WM_FRAME_PANE_AT at[CTUI_WM_FRAMES_MAX];
  int count = ctui_wm_frames_place(frames, w, h, at, CTUI_WM_FRAMES_MAX);

  FUZZ_CHECK(count <= frames->panes, "%d placed of %d", count, frames->panes);
  for (int i = 0; i < count; i++) {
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
  CTUI_WM_FRAMES frames;
  if (ctui_wm_frames_parse((const char *)data, size, &frames)) {
    check_tree(&frames);
    check_place(&frames, 120, 40);
    check_place(&frames, 7, 3);
    check_place(&frames, 1, 1);
    check_place(&frames, 0, 0);
  }

  ctui_wm_frames_free(&frames);
  return 0;
}
