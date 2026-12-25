#ifndef CTUI_WM_PHOTO_DOC_H
#define CTUI_WM_PHOTO_DOC_H

#include <stddef.h>

/* ctui-photo's document: one picture (w x h straight 8-bit sRGB RGBA, no
 * layers: the user's call), its selection (w x h bytes of coverage, NULL =
 * none) and its history, Photoshop's History palette: a list of states,
 * the first the opened picture, each later one a step that changed it.
 *
 * A step keeps only what it changed: the box of pixels before and after
 * (a brush stroke's few hundred pixels, a filter inside a selection its
 * box), the whole picture when its size changed (a crop), the selection
 * before and after when that changed. Undo puts "before" back, redo
 * "after"; a new step drops the undone ones. Steps past max_bytes are
 * dropped from the oldest (the first state then can't be gone back to:
 * Photoshop's "History States" limit, in bytes). */

#define CTUI_WM_PHOTO_PATH 4096

typedef struct {
  int x, y, w, h;
} CTUI_WM_PHOTO_RECT;

typedef struct {
  char label[48];
  int full; /* the whole picture: before / after hold w x h each */
  CTUI_WM_PHOTO_RECT r;
  int bw, bh, aw, ah; /* full: the sizes before and after */
  unsigned char *before, *after;
  /* the selection changed: before / after (NULL = none then) */
  int sel;
  unsigned char *sel_before, *sel_after;
  size_t bytes;
} CTUI_WM_PHOTO_STEP;

typedef struct {
  unsigned char *px; /* w x h x 4 */
  int w, h;
  unsigned char *mask; /* w x h, or NULL: nothing selected */
  /* the history: steps[0..at) done, steps[at..n) undone (redo) */
  CTUI_WM_PHOTO_STEP *steps;
  int n, at, cap;
  char first[48]; /* the first state's label: "Open", "New" */
  int dropped;    /* steps dropped from the front (the cap) */
  size_t bytes, max_bytes;
  int saved_at; /* `at` when it was last saved; -1: never matched */
  /* the step being made (begin .. commit) */
  CTUI_WM_PHOTO_STEP pending;
  int open;
  /* the last selection deselected (Select > Reselect) */
  unsigned char *last_mask;
  int last_w, last_h;
  char path[CTUI_WM_PHOTO_PATH]; /* "" until opened or saved */
} CTUI_WM_PHOTO_DOC;

/* a document over px (w x h, taken over: free()`photo` with it), its first
 * state called first ("Open"); max_bytes the history's cap (0: 1 GiB) */
void ctui_wm_photo_doc_init(CTUI_WM_PHOTO_DOC *photo, unsigned char *px, int w,
                            int h, const char *first, size_t max_bytes);
void ctui_wm_photo_doc_free(CTUI_WM_PHOTO_DOC *photo);

/* a new step called label about to change the box x, y, w, h (clamped to
 * the picture): its pixels and the selection kept as they are now. 0, or
 * -1 (out of memory; nothing begun) */
int ctui_wm_photo_doc_begin(CTUI_WM_PHOTO_DOC *photo, const char *label, int x,
                            int y, int w, int h);
/* the same for the whole picture, whose size may change before commit
 * (photo->px, w, h replaced: the old buffer is the step's) */
int ctui_wm_photo_doc_begin_full(CTUI_WM_PHOTO_DOC *photo, const char *label);
/* the box the stroke reached is wider than begun with: grow it (pixels
 * outside the old box are still as they were). 0, or -1 */
int ctui_wm_photo_doc_grow(CTUI_WM_PHOTO_DOC *photo, int x, int y, int w,
                           int h);
/* the change made: the step kept (the undone ones dropped). 0, or -1 */
int ctui_wm_photo_doc_commit(CTUI_WM_PHOTO_DOC *photo);
/* the change abandoned: the pixels and selection put back */
void ctui_wm_photo_doc_cancel(CTUI_WM_PHOTO_DOC *photo);

/* the selection replaced by mask (taken over; NULL: deselect) as a step
 * called label. 0, or -1 */
int ctui_wm_photo_doc_select(CTUI_WM_PHOTO_DOC *photo, const char *label,
                             unsigned char *mask);

/* back / forward one step: 0, or -1 (nothing that way) */
int ctui_wm_photo_doc_undo(CTUI_WM_PHOTO_DOC *photo);
int ctui_wm_photo_doc_redo(CTUI_WM_PHOTO_DOC *photo);
/* to state i (0 the first, i steps done) */
void ctui_wm_photo_doc_goto(CTUI_WM_PHOTO_DOC *photo, int i);

/* a state's label: 0 the first, i the i-th step's */
const char *ctui_wm_photo_doc_state(const CTUI_WM_PHOTO_DOC *photo, int i);
/* changed since it was saved (or opened) */
int ctui_wm_photo_doc_dirty(const CTUI_WM_PHOTO_DOC *photo);
void ctui_wm_photo_doc_saved(CTUI_WM_PHOTO_DOC *photo);

/* the selection's bounding box (coverage >= 1): 0, or -1 (none) */
int ctui_wm_photo_doc_sel_box(const CTUI_WM_PHOTO_DOC *photo,
                              CTUI_WM_PHOTO_RECT *rect);

/* a's and b's union / intersection; an empty one has w or h 0 */
CTUI_WM_PHOTO_RECT ctui_wm_photo_rect_union(CTUI_WM_PHOTO_RECT a,
                                            CTUI_WM_PHOTO_RECT b);
CTUI_WM_PHOTO_RECT ctui_wm_photo_rect_clip(CTUI_WM_PHOTO_RECT rect, int w,
                                           int h);

#endif
