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

int ctui_wm_audio_pieces_insert(CTUI_WM_AUDIO_PIECES *l, size_t at,
                                const CTUI_WM_AUDIO_PIECE *p) {
  size_t off = 0;
  int i = ctui_wm_audio_pieces_find(l, at, &off);
  if (i < 0) {
    return ctui_wm_audio_pieces_add(l, p) == 0 ? l->n - 1 : -1;
  }
  int split = off > 0;
  if (room(l, 1 + split) != 0) {
    return -1;
  }
  memmove(&l->p[i + 1 + split], &l->p[i], (size_t)(l->n - i) * sizeof *l->p);
  l->n += 1 + split;
  if (split) {
    /* the halves keep the ramp they had, each its stretch of it (exact
     * for a linear one; an equal-power one is redrawn over each half) */
    CTUI_WM_AUDIO_PIECE *a = &l->p[i], *b = &l->p[i + 2];
    float end_a = ctui_wm_audio_piece_gain(a, off - 1);
    float start_b = ctui_wm_audio_piece_gain(a, off);
    a->len = off;
    a->gain_b = end_a;
    b->start += off;
    b->len -= off;
    b->gain_a = start_b;
  }
  l->p[i + split] = *p;
  return i + split;
}

float ctui_wm_audio_piece_gain(const CTUI_WM_AUDIO_PIECE *p, size_t i) {
  if (p->gain_a == p->gain_b || p->len < 2) {
    return p->gain_a;
  }
  double t = (double)i / (double)(p->len - 1);
  if (p->curve == CTUI_WM_AUDIO_EQUAL_POWER) {
    /* rising: up a sine's first quarter; falling: down a cosine's */
    if (p->gain_b > p->gain_a) {
      return (float)(p->gain_a + (p->gain_b - p->gain_a) * sin(t * M_PI / 2));
    }
    return (float)(p->gain_b + (p->gain_a - p->gain_b) * cos(t * M_PI / 2));
  }
  return (float)(p->gain_a + (p->gain_b - p->gain_a) * t);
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
    int flat = p->gain_a == p->gain_b;
    for (size_t k = 0; k < take; k++) {
      size_t f = p->start + off + k;
      float g = flat ? p->gain_a : ctui_wm_audio_piece_gain(p, off + k);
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
