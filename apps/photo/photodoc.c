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
  int x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
  int x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
  int y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
  return (CTUI_WM_PHOTO_RECT){x0, y0, x1 - x0, y1 - y0};
}

CTUI_WM_PHOTO_RECT ctui_wm_photo_rect_clip(CTUI_WM_PHOTO_RECT a, int w, int h) {
  int x0 = a.x < 0 ? 0 : a.x, y0 = a.y < 0 ? 0 : a.y;
  int x1 = a.x + a.w > w ? w : a.x + a.w, y1 = a.y + a.h > h ? h : a.y + a.h;
  if (x1 <= x0 || y1 <= y0) {
    return (CTUI_WM_PHOTO_RECT){0, 0, 0, 0};
  }
  return (CTUI_WM_PHOTO_RECT){x0, y0, x1 - x0, y1 - y0};
}

static unsigned char *dup_bytes(const unsigned char *p, size_t n) {
  if (!p) {
    return NULL;
  }
  unsigned char *q = malloc(n ? n : 1);
  if (q) {
    memcpy(q, p, n);
  }
  return q;
}

/* the box r of px (stride w) as its own buffer */
static unsigned char *cut(const unsigned char *px, int w,
                          CTUI_WM_PHOTO_RECT r) {
  unsigned char *out = malloc((size_t)r.w * (size_t)r.h * 4);
  if (!out) {
    return NULL;
  }
  for (int y = 0; y < r.h; y++) {
    memcpy(out + (size_t)y * (size_t)r.w * 4,
           px + ((size_t)(r.y + y) * (size_t)w + (size_t)r.x) * 4,
           (size_t)r.w * 4);
  }
  return out;
}

static void paste(unsigned char *px, int w, CTUI_WM_PHOTO_RECT r,
                  const unsigned char *box) {
  for (int y = 0; y < r.h; y++) {
    memcpy(px + ((size_t)(r.y + y) * (size_t)w + (size_t)r.x) * 4,
           box + (size_t)y * (size_t)r.w * 4, (size_t)r.w * 4);
  }
}

static void step_free(CTUI_WM_PHOTO_STEP *s) {
  free(s->before);
  free(s->after);
  free(s->sel_before);
  free(s->sel_after);
  memset(s, 0, sizeof *s);
}

void ctui_wm_photo_doc_init(CTUI_WM_PHOTO_DOC *d, unsigned char *px, int w,
                            int h, const char *first, size_t max_bytes) {
  memset(d, 0, sizeof *d);
  d->px = px;
  d->w = w;
  d->h = h;
  d->max_bytes = max_bytes ? max_bytes : (size_t)1 << 30;
  snprintf(d->first, sizeof d->first, "%s", first ? first : "Open");
}

void ctui_wm_photo_doc_free(CTUI_WM_PHOTO_DOC *d) {
  for (int i = 0; i < d->n; i++) {
    step_free(&d->steps[i]);
  }
  if (d->open) {
    step_free(&d->pending);
  }
  free(d->steps);
  free(d->px);
  free(d->mask);
  free(d->last_mask);
  memset(d, 0, sizeof *d);
}

static void start(CTUI_WM_PHOTO_DOC *d, const char *label) {
  if (d->open) {
    step_free(&d->pending);
  }
  memset(&d->pending, 0, sizeof d->pending);
  snprintf(d->pending.label, sizeof d->pending.label, "%s", label);
  d->open = 1;
}

int ctui_wm_photo_doc_begin(CTUI_WM_PHOTO_DOC *d, const char *label, int x,
                            int y, int w, int h) {
  start(d, label);
  CTUI_WM_PHOTO_STEP *s = &d->pending;
  s->r = ctui_wm_photo_rect_clip((CTUI_WM_PHOTO_RECT){x, y, w, h}, d->w, d->h);
  if (s->r.w > 0 && !(s->before = cut(d->px, d->w, s->r))) {
    d->open = 0;
    return -1;
  }
  return 0;
}

int ctui_wm_photo_doc_begin_full(CTUI_WM_PHOTO_DOC *d, const char *label) {
  start(d, label);
  CTUI_WM_PHOTO_STEP *s = &d->pending;
  s->full = 1;
  s->sel = 1;
  s->bw = d->w;
  s->bh = d->h;
  s->before = dup_bytes(d->px, (size_t)d->w * (size_t)d->h * 4);
  s->sel_before = dup_bytes(d->mask, (size_t)d->w * (size_t)d->h);
  if (!s->before || (d->mask && !s->sel_before)) {
    step_free(s);
    d->open = 0;
    return -1;
  }
  return 0;
}

int ctui_wm_photo_doc_grow(CTUI_WM_PHOTO_DOC *d, int x, int y, int w, int h) {
  CTUI_WM_PHOTO_STEP *s = &d->pending;
  if (!d->open || s->full) {
    return d->open ? 0 : -1;
  }
  CTUI_WM_PHOTO_RECT add =
      ctui_wm_photo_rect_clip((CTUI_WM_PHOTO_RECT){x, y, w, h}, d->w, d->h);
  CTUI_WM_PHOTO_RECT u = ctui_wm_photo_rect_union(s->r, add);
  if (u.w == s->r.w && u.h == s->r.h && u.x == s->r.x && u.y == s->r.y) {
    return 0;
  }
  /* what's outside the old box is still as it was: take it from the
   * picture, then the old box's "before" over it */
  unsigned char *nb = cut(d->px, d->w, u);
  if (!nb) {
    return -1;
  }
  if (s->before) {
    CTUI_WM_PHOTO_RECT in = {s->r.x - u.x, s->r.y - u.y, s->r.w, s->r.h};
    paste(nb, u.w, in, s->before);
    free(s->before);
  }
  s->before = nb;
  s->r = u;
  return 0;
}

/* the oldest steps dropped while over the cap (never the newest) */
static void trim(CTUI_WM_PHOTO_DOC *d) {
  while (d->bytes > d->max_bytes && d->n > 1 && d->at > 1) {
    d->bytes -= d->steps[0].bytes;
    step_free(&d->steps[0]);
    memmove(d->steps, d->steps + 1, (size_t)(d->n - 1) * sizeof *d->steps);
    d->n--;
    d->at--;
    d->saved_at = d->saved_at > 0 ? d->saved_at - 1 : -1;
    d->dropped++;
  }
}

/* the pending step onto the list, the undone ones dropped */
static int push(CTUI_WM_PHOTO_DOC *d) {
  for (int i = d->at; i < d->n; i++) {
    d->bytes -= d->steps[i].bytes;
    step_free(&d->steps[i]);
  }
  d->n = d->at;
  if (d->saved_at > d->n) {
    d->saved_at = -1; /* the saved state was undone and is gone now */
  }
  if (d->n == d->cap) {
    int cap = d->cap ? d->cap * 2 : 16;
    CTUI_WM_PHOTO_STEP *ns = realloc(d->steps, (size_t)cap * sizeof *ns);
    if (!ns) {
      return -1;
    }
    d->steps = ns;
    d->cap = cap;
  }
  d->steps[d->n++] = d->pending;
  d->at = d->n;
  d->bytes += d->pending.bytes;
  memset(&d->pending, 0, sizeof d->pending);
  d->open = 0;
  trim(d);
  return 0;
}

int ctui_wm_photo_doc_commit(CTUI_WM_PHOTO_DOC *d) {
  if (!d->open) {
    return -1;
  }
  CTUI_WM_PHOTO_STEP *s = &d->pending;
  if (s->full) {
    s->aw = d->w;
    s->ah = d->h;
    s->after = dup_bytes(d->px, (size_t)d->w * (size_t)d->h * 4);
    s->sel_after = dup_bytes(d->mask, (size_t)d->w * (size_t)d->h);
    if (!s->after || (d->mask && !s->sel_after)) {
      ctui_wm_photo_doc_cancel(d);
      return -1;
    }
    s->bytes = ((size_t)s->bw * (size_t)s->bh + (size_t)s->aw * (size_t)s->ah) *
               (4 + (s->sel_before || s->sel_after ? 1 : 0));
  } else {
    if (s->r.w > 0 && !(s->after = cut(d->px, d->w, s->r))) {
      ctui_wm_photo_doc_cancel(d);
      return -1;
    }
    s->bytes = (size_t)s->r.w * (size_t)s->r.h * 8 +
               (s->sel ? (size_t)d->w * (size_t)d->h * 2 : 0);
  }
  return push(d);
}

void ctui_wm_photo_doc_cancel(CTUI_WM_PHOTO_DOC *d) {
  if (!d->open) {
    return;
  }
  CTUI_WM_PHOTO_STEP *s = &d->pending;
  if (s->full) {
    free(d->px);
    free(d->mask);
    d->px = s->before;
    d->mask = s->sel_before;
    d->w = s->bw;
    d->h = s->bh;
    s->before = s->sel_before = NULL;
  } else if (s->before) {
    paste(d->px, d->w, s->r, s->before);
  }
  step_free(s);
  d->open = 0;
}

int ctui_wm_photo_doc_select(CTUI_WM_PHOTO_DOC *d, const char *label,
                             unsigned char *mask) {
  size_t n = (size_t)d->w * (size_t)d->h;
  start(d, label);
  CTUI_WM_PHOTO_STEP *s = &d->pending;
  s->sel = 1;
  s->sel_before = dup_bytes(d->mask, n);
  s->sel_after = dup_bytes(mask, n);
  if ((d->mask && !s->sel_before) || (mask && !s->sel_after)) {
    step_free(s);
    d->open = 0;
    free(mask);
    return -1;
  }
  if (d->mask && !mask) { /* deselected: Reselect brings it back */
    free(d->last_mask);
    d->last_mask = d->mask;
    d->last_w = d->w;
    d->last_h = d->h;
  } else {
    free(d->mask);
  }
  d->mask = mask;
  s->bytes = n * 2;
  return push(d);
}

/* the step's side (after or before) put in place */
static void apply_side(CTUI_WM_PHOTO_DOC *d, const CTUI_WM_PHOTO_STEP *s,
                       int after) {
  if (s->full) {
    int w = after ? s->aw : s->bw, h = after ? s->ah : s->bh;
    unsigned char *px =
        dup_bytes(after ? s->after : s->before, (size_t)w * (size_t)h * 4);
    if (!px) {
      return;
    }
    free(d->px);
    d->px = px;
    d->w = w;
    d->h = h;
  } else if (s->r.w > 0) {
    paste(d->px, d->w, s->r, after ? s->after : s->before);
  }
  if (s->sel) {
    const unsigned char *m = after ? s->sel_after : s->sel_before;
    free(d->mask);
    d->mask = dup_bytes(m, (size_t)d->w * (size_t)d->h);
  }
}

int ctui_wm_photo_doc_undo(CTUI_WM_PHOTO_DOC *d) {
  if (d->open || d->at == 0) {
    return -1;
  }
  apply_side(d, &d->steps[--d->at], 0);
  return 0;
}

int ctui_wm_photo_doc_redo(CTUI_WM_PHOTO_DOC *d) {
  if (d->open || d->at == d->n) {
    return -1;
  }
  apply_side(d, &d->steps[d->at++], 1);
  return 0;
}

void ctui_wm_photo_doc_goto(CTUI_WM_PHOTO_DOC *d, int i) {
  while (d->at > i && ctui_wm_photo_doc_undo(d) == 0) {
  }
  while (d->at < i && ctui_wm_photo_doc_redo(d) == 0) {
  }
}

const char *ctui_wm_photo_doc_state(const CTUI_WM_PHOTO_DOC *d, int i) {
  if (i == 0) {
    return d->dropped ? "(older steps dropped)" : d->first;
  }
  return i <= d->n ? d->steps[i - 1].label : "";
}

int ctui_wm_photo_doc_dirty(const CTUI_WM_PHOTO_DOC *d) {
  return d->at != d->saved_at;
}

void ctui_wm_photo_doc_saved(CTUI_WM_PHOTO_DOC *d) { d->saved_at = d->at; }

int ctui_wm_photo_doc_sel_box(const CTUI_WM_PHOTO_DOC *d,
                              CTUI_WM_PHOTO_RECT *r) {
  if (!d->mask) {
    return -1;
  }
  int x0 = d->w, y0 = d->h, x1 = -1, y1 = -1;
  for (int y = 0; y < d->h; y++) {
    const unsigned char *row = d->mask + (size_t)y * (size_t)d->w;
    int a = -1, b = -1;
    for (int x = 0; x < d->w; x++) {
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
  *r = (CTUI_WM_PHOTO_RECT){x0, y0, x1 - x0 + 1, y1 - y0 + 1};
  return 0;
}
