/* ctui-audio's piece list and its render */
#define _DEFAULT_SOURCE /* M_PI */
#include "doc.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

int ctui_wm_audio_pieces_add(CTUI_WM_AUDIO_PIECES *l,
                             const CTUI_WM_AUDIO_PIECE *p) {
  if (l->n == l->cap) {
    int cap = l->cap ? l->cap * 2 : 8;
    CTUI_WM_AUDIO_PIECE *np = realloc(l->p, (size_t)cap * sizeof *np);
    if (!np) {
      return -1;
    }
    l->p = np;
    l->cap = cap;
  }
  l->p[l->n++] = *p;
  return 0;
}

int ctui_wm_audio_pieces_copy(CTUI_WM_AUDIO_PIECES *dst,
                              const CTUI_WM_AUDIO_PIECES *src) {
  CTUI_WM_AUDIO_PIECE *np = NULL;
  if (src->n) {
    np = malloc((size_t)src->n * sizeof *np);
    if (!np) {
      return -1;
    }
    memcpy(np, src->p, (size_t)src->n * sizeof *np);
  }
  free(dst->p);
  dst->p = np;
  dst->n = dst->cap = src->n;
  return 0;
}

void ctui_wm_audio_pieces_free(CTUI_WM_AUDIO_PIECES *l) {
  free(l->p);
  memset(l, 0, sizeof *l);
}

size_t ctui_wm_audio_pieces_frames(const CTUI_WM_AUDIO_PIECES *l) {
  size_t n = 0;
  for (int i = 0; i < l->n; i++) {
    n += l->p[i].len;
  }
  return n;
}

int ctui_wm_audio_pieces_find(const CTUI_WM_AUDIO_PIECES *l, size_t at,
                              size_t *offset) {
  for (int i = 0; i < l->n; i++) {
    if (at < l->p[i].len) {
      *offset = at;
      return i;
    }
    at -= l->p[i].len;
  }
  return -1;
}

/* room for k more pieces: 0, or -1 */
static int room(CTUI_WM_AUDIO_PIECES *l, int k) {
  if (l->n + k <= l->cap) {
    return 0;
  }
  int cap = l->cap ? l->cap * 2 : 8;
  cap = cap < l->n + k ? l->n + k : cap;
  CTUI_WM_AUDIO_PIECE *np = realloc(l->p, (size_t)cap * sizeof *np);
  if (!np) {
    return -1;
  }
  l->p = np;
  l->cap = cap;
  return 0;
}

int ctui_wm_audio_pieces_split(CTUI_WM_AUDIO_PIECES *l, size_t at) {
  size_t off = 0;
  int i = ctui_wm_audio_pieces_find(l, at, &off);
  if (i < 0) {
    return l->n;
  }
  if (off == 0) {
    return i;
  }
  if (room(l, 1) != 0) {
    return -1;
  }
  memmove(&l->p[i + 1], &l->p[i], (size_t)(l->n - i) * sizeof *l->p);
  l->n++;
  CTUI_WM_AUDIO_PIECE *a = &l->p[i], *b = &l->p[i + 1];
  a->len = off;
  b->start += off;
  b->len -= off;
  for (int k = 0; k < b->nramp; k++) {
    b->ramp[k].at += off;
  }
  return i + 1;
}

int ctui_wm_audio_pieces_insert(CTUI_WM_AUDIO_PIECES *l, size_t at,
                                const CTUI_WM_AUDIO_PIECE *p) {
  int i = ctui_wm_audio_pieces_split(l, at);
  if (i < 0 || room(l, 1) != 0) {
    return -1;
  }
  memmove(&l->p[i + 1], &l->p[i], (size_t)(l->n - i) * sizeof *l->p);
  l->n++;
  l->p[i] = *p;
  return i;
}

/* q carries on from p: one piece would play the same */
static int continues(const CTUI_WM_AUDIO_PIECE *p,
                     const CTUI_WM_AUDIO_PIECE *q) {
  if (p->source != q->source || p->start + p->len != q->start ||
      p->gain != q->gain || p->nramp != q->nramp) {
    return 0;
  }
  for (int k = 0; k < p->nramp; k++) {
    const CTUI_WM_AUDIO_RAMP *r = &p->ramp[k], *t = &q->ramp[k];
    if (r->a != t->a || r->b != t->b || r->curve != t->curve ||
        r->len != t->len || r->at + p->len != t->at) {
      return 0;
    }
  }
  return 1;
}

void ctui_wm_audio_pieces_merge(CTUI_WM_AUDIO_PIECES *l) {
  int n = 0;
  for (int i = 0; i < l->n; i++) {
    if (!l->p[i].len) {
      continue;
    }
    if (n > 0 && continues(&l->p[n - 1], &l->p[i])) {
      l->p[n - 1].len += l->p[i].len;
    } else {
      l->p[n++] = l->p[i];
    }
  }
  l->n = n;
}

int ctui_wm_audio_pieces_slice(const CTUI_WM_AUDIO_PIECES *l, size_t a,
                               size_t b, CTUI_WM_AUDIO_PIECES *out) {
  CTUI_WM_AUDIO_PIECES t = {0};
  size_t at = 0;
  for (int i = 0; i < l->n && at < b; i++) {
    const CTUI_WM_AUDIO_PIECE *p = &l->p[i];
    size_t end = at + p->len;
    if (end > a && p->len) {
      size_t o0 = a > at ? a - at : 0, o1 = (b < end ? b : end) - at;
      CTUI_WM_AUDIO_PIECE q = *p;
      q.start += o0;
      q.len = o1 - o0;
      for (int k = 0; k < q.nramp; k++) {
        q.ramp[k].at += o0;
      }
      if (ctui_wm_audio_pieces_add(&t, &q) != 0) {
        ctui_wm_audio_pieces_free(&t);
        return -1;
      }
    }
    at = end;
  }
  ctui_wm_audio_pieces_free(out);
  *out = t;
  return 0;
}

/* the pieces covering [a, b) split out: [*i, *j). 0, or -1 */
static int span(CTUI_WM_AUDIO_PIECES *l, size_t a, size_t b, int *i, int *j) {
  *i = ctui_wm_audio_pieces_split(l, a);
  *j = *i < 0 ? -1 : ctui_wm_audio_pieces_split(l, b);
  return *j < 0 ? -1 : 0;
}

int ctui_wm_audio_pieces_delete(CTUI_WM_AUDIO_PIECES *l, size_t a, size_t b) {
  int i, j;
  if (b <= a) {
    return 0;
  }
  if (span(l, a, b, &i, &j) != 0) {
    return -1;
  }
  memmove(&l->p[i], &l->p[j], (size_t)(l->n - j) * sizeof *l->p);
  l->n -= j - i;
  ctui_wm_audio_pieces_merge(l);
  return 0;
}

int ctui_wm_audio_pieces_paste(CTUI_WM_AUDIO_PIECES *l, size_t at,
                               const CTUI_WM_AUDIO_PIECES *ins) {
  if (!ins->n) {
    return 0;
  }
  int i = ctui_wm_audio_pieces_split(l, at);
  if (i < 0 || room(l, ins->n) != 0) {
    return -1;
  }
  memmove(&l->p[i + ins->n], &l->p[i], (size_t)(l->n - i) * sizeof *l->p);
  memcpy(&l->p[i], ins->p, (size_t)ins->n * sizeof *l->p);
  l->n += ins->n;
  ctui_wm_audio_pieces_merge(l);
  return 0;
}

int ctui_wm_audio_pieces_gain(CTUI_WM_AUDIO_PIECES *l, size_t a, size_t b,
                              float g) {
  int i, j;
  if (b <= a) {
    return 0;
  }
  if (span(l, a, b, &i, &j) != 0) {
    return -1;
  }
  for (int k = i; k < j; k++) {
    l->p[k].gain *= g;
  }
  ctui_wm_audio_pieces_merge(l);
  return 0;
}

int ctui_wm_audio_pieces_fade(CTUI_WM_AUDIO_PIECES *l, size_t a, size_t b,
                              float ga, float gb, int curve) {
  int i, j;
  if (b <= a) {
    return 0;
  }
  if (span(l, a, b, &i, &j) != 0) {
    return -1;
  }
  int full = 0;
  for (int k = i; k < j; k++) {
    full |= l->p[k].nramp >= CTUI_WM_AUDIO_RAMPS;
  }
  if (!full) {
    size_t at = 0;
    for (int k = i; k < j; k++) {
      CTUI_WM_AUDIO_PIECE *p = &l->p[k];
      p->ramp[p->nramp++] = (CTUI_WM_AUDIO_RAMP){
          .a = ga, .b = gb, .curve = curve, .len = b - a, .at = at};
      at += p->len;
    }
  }
  ctui_wm_audio_pieces_merge(l);
  return full ? -2 : 0;
}

float ctui_wm_audio_ramp_gain(const CTUI_WM_AUDIO_RAMP *r, size_t i) {
  if (r->a == r->b || r->len < 2) {
    return r->a;
  }
  double t = (double)(r->at + i) / (double)(r->len - 1);
  if (r->curve == CTUI_WM_AUDIO_EQUAL_POWER) {
    /* rising: up a sine's first quarter; falling: down a cosine's */
    if (r->b > r->a) {
      return (float)(r->a + (r->b - r->a) * sin(t * M_PI / 2));
    }
    return (float)(r->b + (r->a - r->b) * cos(t * M_PI / 2));
  }
  return (float)(r->a + (r->b - r->a) * t);
}

float ctui_wm_audio_piece_gain(const CTUI_WM_AUDIO_PIECE *p, size_t i) {
  float g = p->gain;
  for (int k = 0; k < p->nramp; k++) {
    g *= ctui_wm_audio_ramp_gain(&p->ramp[k], i);
  }
  return g;
}

/* --- undo --- */

#define HISTORY_CAP 100

static void state_free(CTUI_WM_AUDIO_STATE *s) {
  ctui_wm_audio_pieces_free(&s->pieces);
}

int ctui_wm_audio_history_push(CTUI_WM_AUDIO_HISTORY *h,
                               const CTUI_WM_AUDIO_PIECES *l, size_t a,
                               size_t b) {
  if (!h->undo) {
    h->cap = h->cap > 0 ? h->cap : HISTORY_CAP;
    h->undo = calloc((size_t)h->cap, sizeof *h->undo);
    h->redo = calloc((size_t)h->cap, sizeof *h->redo);
    if (!h->undo || !h->redo) { /* nothing kept yet */
      free(h->undo);
      free(h->redo);
      h->undo = h->redo = NULL;
      return -1;
    }
  }
  CTUI_WM_AUDIO_STATE s = {.a = a, .b = b};
  if (ctui_wm_audio_pieces_copy(&s.pieces, l) != 0) {
    return -1;
  }
  while (h->nredo > 0) {
    state_free(&h->redo[--h->nredo]);
  }
  if (h->nundo == h->cap) {
    state_free(&h->undo[0]);
    memmove(&h->undo[0], &h->undo[1], (size_t)(h->cap - 1) * sizeof *h->undo);
    h->nundo--;
  }
  h->undo[h->nundo++] = s;
  return 0;
}

void ctui_wm_audio_history_drop(CTUI_WM_AUDIO_HISTORY *h) {
  if (h->nundo > 0) {
    state_free(&h->undo[--h->nundo]);
  }
}

/* the top of from becomes the state, the state goes on top of to (both
 * hold at most cap: to has room, every entry came from the other) */
static int swap_state(CTUI_WM_AUDIO_STATE *from, int *nfrom,
                      CTUI_WM_AUDIO_STATE *to, int *nto,
                      CTUI_WM_AUDIO_PIECES *l, size_t *a, size_t *b) {
  if (!*nfrom) {
    return 0;
  }
  CTUI_WM_AUDIO_STATE s = from[--*nfrom];
  to[(*nto)++] = (CTUI_WM_AUDIO_STATE){.pieces = *l, .a = *a, .b = *b};
  *l = s.pieces;
  *a = s.a;
  *b = s.b;
  return 1;
}

int ctui_wm_audio_history_undo(CTUI_WM_AUDIO_HISTORY *h,
                               CTUI_WM_AUDIO_PIECES *l, size_t *a, size_t *b) {
  return swap_state(h->undo, &h->nundo, h->redo, &h->nredo, l, a, b);
}

int ctui_wm_audio_history_redo(CTUI_WM_AUDIO_HISTORY *h,
                               CTUI_WM_AUDIO_PIECES *l, size_t *a, size_t *b) {
  return swap_state(h->redo, &h->nredo, h->undo, &h->nundo, l, a, b);
}

void ctui_wm_audio_history_free(CTUI_WM_AUDIO_HISTORY *h) {
  for (int i = 0; i < h->nundo; i++) {
    state_free(&h->undo[i]);
  }
  for (int i = 0; i < h->nredo; i++) {
    state_free(&h->redo[i]);
  }
  free(h->undo);
  free(h->redo);
  int cap = h->cap;
  memset(h, 0, sizeof *h);
  h->cap = cap;
}

size_t ctui_wm_audio_render(const CTUI_WM_AUDIO_PIECES *l,
                            CTUI_WM_AUDIO_SOURCE *const *src, int channels,
                            size_t from, float *out, size_t n) {
  size_t done = 0, inside = 0, off = 0;
  int i = ctui_wm_audio_pieces_find(l, from, &off);
  while (i >= 0 && i < l->n && done < n) {
    const CTUI_WM_AUDIO_PIECE *p = &l->p[i];
    const CTUI_WM_AUDIO_SOURCE *s = src[p->source];
    size_t take = p->len - off;
    take = take > n - done ? n - done : take;
    size_t have = ctui_wm_audio_source_frames(s);
    float *o = out + done * (size_t)channels;
    int sc = s->channels;
    int flat = !p->nramp;
    for (size_t k = 0; k < take; k++) {
      size_t f = p->start + off + k;
      float g = flat ? p->gain : ctui_wm_audio_piece_gain(p, off + k);
      float a = 0, b = 0;
      if (f < have) { /* never past the published frames: maybe no file */
        const float *x = ctui_wm_audio_source_at(s, f);
        a = x[0];
        b = sc > 1 ? x[1] : a;
      }
      if (channels == 1) {
        o[k] = g * (sc > 1 ? (a + b) * 0.5f : a);
      } else {
        o[2 * k] = g * a;
        o[2 * k + 1] = g * b;
      }
    }
    done += take;
    inside += take;
    off = 0;
    i++;
  }
  memset(out + done * (size_t)channels, 0,
         (n - done) * (size_t)channels * sizeof *out);
  return inside;
}

/* the peak |x| * |gain| of source frames [f0, f1) of p (its frame o at f0),
 * sample by sample */
static float peak_samples(const CTUI_WM_AUDIO_PIECE *p,
                          const CTUI_WM_AUDIO_SOURCE *s, size_t f0, size_t f1,
                          size_t o) {
  size_t have = ctui_wm_audio_source_frames(s);
  f1 = f1 < have ? f1 : have;
  int sc = s->channels > 2 ? 2 : s->channels;
  float peak = 0;
  for (size_t f = f0; f < f1; f++) {
    const float *x = ctui_wm_audio_source_at(s, f);
    float g =
        fabsf(p->nramp ? ctui_wm_audio_piece_gain(p, o + (f - f0)) : p->gain);
    for (int c = 0; c < sc; c++) {
      float v = fabsf(x[c]) * g;
      peak = v > peak ? v : peak;
    }
  }
  return peak;
}

float ctui_wm_audio_pieces_peak(const CTUI_WM_AUDIO_PIECES *l,
                                CTUI_WM_AUDIO_SOURCE *const *src,
                                CTUI_WM_AUDIO_SUMS *const *sums, size_t a,
                                size_t b) {
  float peak = 0;
  size_t at = 0;
  for (int i = 0; i < l->n && at < b; i++) {
    const CTUI_WM_AUDIO_PIECE *p = &l->p[i];
    size_t end = at + p->len;
    if (end <= a || !p->len) {
      at = end;
      continue;
    }
    size_t o0 = a > at ? a - at : 0, o1 = (b < end ? b : end) - at;
    const CTUI_WM_AUDIO_SOURCE *s = src[p->source];
    size_t s0 = p->start + o0, s1 = p->start + o1;
    const CTUI_WM_AUDIO_SUMS *m = sums ? sums[p->source] : NULL;
    /* whole blocks inside, summarized: [b0, b1) */
    size_t b0 = (s0 + CTUI_WM_AUDIO_BLOCK - 1) / CTUI_WM_AUDIO_BLOCK;
    size_t b1 = s1 / CTUI_WM_AUDIO_BLOCK;
    if (m && !p->nramp && b1 > b0) {
      size_t done = ctui_wm_audio_sums_count(m);
      b1 = b1 < done ? b1 : done;
    }
    if (!m || p->nramp || b1 <= b0) {
      float v = peak_samples(p, s, s0, s1, o0);
      peak = v > peak ? v : peak;
      at = end;
      continue;
    }
    size_t e0 = b0 * CTUI_WM_AUDIO_BLOCK, e1 = b1 * CTUI_WM_AUDIO_BLOCK;
    float v = peak_samples(p, s, s0, e0, o0);
    float w = peak_samples(p, s, e1, s1, o0 + (e1 - s0));
    peak = v > peak ? v : peak;
    peak = w > peak ? w : peak;
    int sc = m->channels > 2 ? 2 : m->channels;
    float g = fabsf(p->gain), top = 0;
    for (size_t k = b0; k < b1; k++) {
      const CTUI_WM_AUDIO_SUM *c = ctui_wm_audio_sums_at(m, k);
      for (int ch = 0; ch < sc; ch++) {
        float lo = -c[ch].lo, hi = c[ch].hi;
        top = lo > top ? lo : top;
        top = hi > top ? hi : top;
      }
    }
    peak = top * g > peak ? top * g : peak;
    at = end;
  }
  return peak;
}
