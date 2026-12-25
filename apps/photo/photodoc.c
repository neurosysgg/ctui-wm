/* ctui-photo's document and its history (photodoc.h) */

#include "photodoc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

CTUI_WM_PHOTO_RECT ctui_wm_photo_rect_union(CTUI_WM_PHOTO_RECT a,
                                            CTUI_WM_PHOTO_RECT b) {
  if (a.w <= 0 || a.h <= 0) {
    return b;
  }

  if (b.w <= 0 || b.h <= 0) {
    return a;
  }

  int x0 = a.x < b.x ? a.x : b.x;
  int y0 = a.y < b.y ? a.y : b.y;
  int x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
  int y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;

  return (CTUI_WM_PHOTO_RECT){x0, y0, x1 - x0, y1 - y0};
}

CTUI_WM_PHOTO_RECT ctui_wm_photo_rect_clip(CTUI_WM_PHOTO_RECT rect, int w,
                                           int h) {
  int x0 = rect.x < 0 ? 0 : rect.x;
  int y0 = rect.y < 0 ? 0 : rect.y;
  int x1 = rect.x + rect.w > w ? w : rect.x + rect.w;
  int y1 = rect.y + rect.h > h ? h : rect.y + rect.h;

  if (x1 <= x0 || y1 <= y0) {
    return (CTUI_WM_PHOTO_RECT){0, 0, 0, 0};
  }

  return (CTUI_WM_PHOTO_RECT){x0, y0, x1 - x0, y1 - y0};
}

static unsigned char *dup_bytes(const unsigned char *bytes, size_t len) {
  if (!bytes) {
    return NULL;
  }

  unsigned char *buf = malloc(len ? len : 1);
  if (buf) {
    memcpy(buf, bytes, len);
  }

  return buf;
}

/* the box `rect` of px (stride w) as its own buffer */
static unsigned char *cut(const unsigned char *px, int w,
                          CTUI_WM_PHOTO_RECT rect) {
  unsigned char *out = malloc((size_t)rect.w * (size_t)rect.h * 4);
  if (!out) {
    return NULL;
  }

  for (int y = 0; y < rect.h; y++) {
    memcpy(out + (size_t)y * (size_t)rect.w * 4,
           px + ((size_t)(rect.y + y) * (size_t)w + (size_t)rect.x) * 4,
           (size_t)rect.w * 4);
  }

  return out;
}

static void paste(unsigned char *px, int w, CTUI_WM_PHOTO_RECT rect,
                  const unsigned char *box) {
  for (int y = 0; y < rect.h; y++) {
    memcpy(px + ((size_t)(rect.y + y) * (size_t)w + (size_t)rect.x) * 4,
           box + (size_t)y * (size_t)rect.w * 4, (size_t)rect.w * 4);
  }
}

static void step_free(CTUI_WM_PHOTO_STEP *step) {
  free(step->before);
  free(step->after);
  free(step->sel_before);
  free(step->sel_after);
  memset(step, 0, sizeof *step);
}

void ctui_wm_photo_doc_init(CTUI_WM_PHOTO_DOC *photo, unsigned char *px, int w,
                            int h, const char *first, size_t max_bytes) {
  memset(photo, 0, sizeof *photo);
  photo->px = px;
  photo->w = w;
  photo->h = h;
  photo->max_bytes = max_bytes ? max_bytes : (size_t)1 << 30;
  snprintf(photo->first, sizeof photo->first, "%s", first ? first : "Open");
}

void ctui_wm_photo_doc_free(CTUI_WM_PHOTO_DOC *photo) {
  for (int i = 0; i < photo->n; i++) {
    step_free(&photo->steps[i]);
  }

  if (photo->open) {
    step_free(&photo->pending);
  }

  free(photo->steps);
  free(photo->px);
  free(photo->mask);
  free(photo->last_mask);
  memset(photo, 0, sizeof *photo);
}

static void start(CTUI_WM_PHOTO_DOC *photo, const char *label) {
  if (photo->open) {
    step_free(&photo->pending);
  }

  memset(&photo->pending, 0, sizeof photo->pending);
  snprintf(photo->pending.label, sizeof photo->pending.label, "%s", label);
  photo->open = 1;
}

int ctui_wm_photo_doc_begin(CTUI_WM_PHOTO_DOC *photo, const char *label, int x,
                            int y, int w, int h) {
  start(photo, label);
  CTUI_WM_PHOTO_STEP *step = &photo->pending;

  step->r = ctui_wm_photo_rect_clip((CTUI_WM_PHOTO_RECT){x, y, w, h}, photo->w,
                                    photo->h);
  if (step->r.w > 0 && !(step->before = cut(photo->px, photo->w, step->r))) {
    photo->open = 0;
    return -1;
  }

  return 0;
}

int ctui_wm_photo_doc_begin_full(CTUI_WM_PHOTO_DOC *photo, const char *label) {
  start(photo, label);
  CTUI_WM_PHOTO_STEP *step = &photo->pending;

  step->full = 1;
  step->sel = 1;
  step->bw = photo->w;
  step->bh = photo->h;
  step->before = dup_bytes(photo->px, (size_t)photo->w * (size_t)photo->h * 4);
  step->sel_before =
      dup_bytes(photo->mask, (size_t)photo->w * (size_t)photo->h);

  if (!step->before || (photo->mask && !step->sel_before)) {
    step_free(step);
    photo->open = 0;
    return -1;
  }

  return 0;
}

int ctui_wm_photo_doc_grow(CTUI_WM_PHOTO_DOC *photo, int x, int y, int w,
                           int h) {
  CTUI_WM_PHOTO_STEP *step = &photo->pending;
  if (!photo->open || step->full) {
    return photo->open ? 0 : -1;
  }

  CTUI_WM_PHOTO_RECT add = ctui_wm_photo_rect_clip(
      (CTUI_WM_PHOTO_RECT){x, y, w, h}, photo->w, photo->h);
  CTUI_WM_PHOTO_RECT rect = ctui_wm_photo_rect_union(step->r, add);

  if (rect.w == step->r.w && rect.h == step->r.h && rect.x == step->r.x &&
      rect.y == step->r.y) {
    return 0;
  }

  /* what's outside the old box is still as it was: take it from the
   * picture, then the old box's "before" over it */
  unsigned char *new_px = cut(photo->px, photo->w, rect);
  if (!new_px) {
    return -1;
  }

  if (step->before) {
    CTUI_WM_PHOTO_RECT in = {step->r.x - rect.x, step->r.y - rect.y, step->r.w,
                             step->r.h};
    paste(new_px, rect.w, in, step->before);
    free(step->before);
  }

  step->before = new_px;
  step->r = rect;
  return 0;
}

/* the oldest steps dropped while over the cap (never the newest) */
static void trim(CTUI_WM_PHOTO_DOC *photo) {
  while (photo->bytes > photo->max_bytes && photo->n > 1 && photo->at > 1) {
    photo->bytes -= photo->steps[0].bytes;
    step_free(&photo->steps[0]);
    memmove(photo->steps, photo->steps + 1,
            (size_t)(photo->n - 1) * sizeof *photo->steps);
    photo->n--;
    photo->at--;
    photo->saved_at = photo->saved_at > 0 ? photo->saved_at - 1 : -1;
    photo->dropped++;
  }
}

/* the pending step onto the list, the undone ones dropped */
static int push(CTUI_WM_PHOTO_DOC *photo) {
  for (int i = photo->at; i < photo->n; i++) {
    photo->bytes -= photo->steps[i].bytes;
    step_free(&photo->steps[i]);
  }

  photo->n = photo->at;
  if (photo->saved_at > photo->n) {
    photo->saved_at = -1; /* the saved state was undone and is gone now */
  }

  if (photo->n == photo->cap) {
    int cap = photo->cap ? photo->cap * 2 : 16;
    CTUI_WM_PHOTO_STEP *ns = realloc(photo->steps, (size_t)cap * sizeof *ns);

    if (!ns) {
      return -1;
    }

    photo->steps = ns;
    photo->cap = cap;
  }

  photo->steps[photo->n++] = photo->pending;
  photo->at = photo->n;
  photo->bytes += photo->pending.bytes;
  memset(&photo->pending, 0, sizeof photo->pending);
  photo->open = 0;
  trim(photo);

  return 0;
}

int ctui_wm_photo_doc_commit(CTUI_WM_PHOTO_DOC *photo) {
  if (!photo->open) {
    return -1;
  }

  CTUI_WM_PHOTO_STEP *step = &photo->pending;
  if (step->full) {
    step->aw = photo->w;
    step->ah = photo->h;
    step->after = dup_bytes(photo->px, (size_t)photo->w * (size_t)photo->h * 4);
    step->sel_after =
        dup_bytes(photo->mask, (size_t)photo->w * (size_t)photo->h);

    if (!step->after || (photo->mask && !step->sel_after)) {
      ctui_wm_photo_doc_cancel(photo);
      return -1;
    }

    step->bytes = ((size_t)step->bw * (size_t)step->bh +
                   (size_t)step->aw * (size_t)step->ah) *
                  (4 + (step->sel_before || step->sel_after ? 1 : 0));
  }

  else {
    if (step->r.w > 0 && !(step->after = cut(photo->px, photo->w, step->r))) {
      ctui_wm_photo_doc_cancel(photo);
      return -1;
    }

    step->bytes = (size_t)step->r.w * (size_t)step->r.h * 8 +
                  (step->sel ? (size_t)photo->w * (size_t)photo->h * 2 : 0);
  }

  return push(photo);
}

void ctui_wm_photo_doc_cancel(CTUI_WM_PHOTO_DOC *photo) {
  if (!photo->open) {
    return;
  }

  CTUI_WM_PHOTO_STEP *step = &photo->pending;
  if (step->full) {
    free(photo->px);
    free(photo->mask);
    photo->px = step->before;
    photo->mask = step->sel_before;
    photo->w = step->bw;
    photo->h = step->bh;
    step->before = step->sel_before = NULL;
  }

  else if (step->before) {
    paste(photo->px, photo->w, step->r, step->before);
  }

  step_free(step);
  photo->open = 0;
}

int ctui_wm_photo_doc_select(CTUI_WM_PHOTO_DOC *photo, const char *label,
                             unsigned char *mask) {
  size_t len = (size_t)photo->w * (size_t)photo->h;
  start(photo, label);
  CTUI_WM_PHOTO_STEP *step = &photo->pending;

  step->sel = 1;
  step->sel_before = dup_bytes(photo->mask, len);
  step->sel_after = dup_bytes(mask, len);

  if ((photo->mask && !step->sel_before) || (mask && !step->sel_after)) {
    step_free(step);
    photo->open = 0;
    free(mask);

    return -1;
  }

  if (photo->mask && !mask) {
    /* deselected: Reselect brings it back */
    free(photo->last_mask);
    photo->last_mask = photo->mask;
    photo->last_w = photo->w;
    photo->last_h = photo->h;
  }

  else {
    free(photo->mask);
  }

  photo->mask = mask;
  step->bytes = len * 2;
  return push(photo);
}

/* the step's side (after or before) put in place */
static void apply_side(CTUI_WM_PHOTO_DOC *photo, const CTUI_WM_PHOTO_STEP *step,
                       int after) {
  if (step->full) {
    int w = after ? step->aw : step->bw;
    int h = after ? step->ah : step->bh;
    unsigned char *px = dup_bytes(after ? step->after : step->before,
                                  (size_t)w * (size_t)h * 4);

    if (!px) {
      return;
    }

    free(photo->px);
    photo->px = px;
    photo->w = w;
    photo->h = h;
  }

  else if (step->r.w > 0) {
    paste(photo->px, photo->w, step->r, after ? step->after : step->before);
  }

  if (step->sel) {
    const unsigned char *mask = after ? step->sel_after : step->sel_before;
    free(photo->mask);
    photo->mask = dup_bytes(mask, (size_t)photo->w * (size_t)photo->h);
  }
}

int ctui_wm_photo_doc_undo(CTUI_WM_PHOTO_DOC *photo) {
  if (photo->open || photo->at == 0) {
    return -1;
  }

  apply_side(photo, &photo->steps[--photo->at], 0);
  return 0;
}

int ctui_wm_photo_doc_redo(CTUI_WM_PHOTO_DOC *photo) {
  if (photo->open || photo->at == photo->n) {
    return -1;
  }

  apply_side(photo, &photo->steps[photo->at++], 1);
  return 0;
}

void ctui_wm_photo_doc_goto(CTUI_WM_PHOTO_DOC *photo, int i) {
  while (photo->at > i && ctui_wm_photo_doc_undo(photo) == 0) {
  }

  while (photo->at < i && ctui_wm_photo_doc_redo(photo) == 0) {
  }
}

const char *ctui_wm_photo_doc_state(const CTUI_WM_PHOTO_DOC *photo, int i) {
  if (i == 0) {
    return photo->dropped ? "(older steps dropped)" : photo->first;
  }

  return i <= photo->n ? photo->steps[i - 1].label : "";
}

int ctui_wm_photo_doc_dirty(const CTUI_WM_PHOTO_DOC *photo) {
  return photo->at != photo->saved_at;
}

void ctui_wm_photo_doc_saved(CTUI_WM_PHOTO_DOC *photo) {
  photo->saved_at = photo->at;
}

int ctui_wm_photo_doc_sel_box(const CTUI_WM_PHOTO_DOC *photo,
                              CTUI_WM_PHOTO_RECT *rect) {
  if (!photo->mask) {
    return -1;
  }

  int x0 = photo->w;
  int y0 = photo->h;
  int x1 = -1;
  int y1 = -1;

  for (int y = 0; y < photo->h; y++) {
    const unsigned char *row = photo->mask + (size_t)y * (size_t)photo->w;
    int a = -1;
    int b = -1;

    for (int x = 0; x < photo->w; x++) {
      if (row[x]) {
        a = a < 0 ? x : a;
        b = x;
      }
    }

    if (a >= 0) {
      x0 = a < x0 ? a : x0;
      x1 = b > x1 ? b : x1;
      y0 = y < y0 ? y : y0;
      y1 = y;
    }
  }

  if (x1 < 0) {
    return -1;
  }

  *rect = (CTUI_WM_PHOTO_RECT){x0, y0, x1 - x0 + 1, y1 - y0 + 1};
  return 0;
}
