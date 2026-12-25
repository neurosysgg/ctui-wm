/* ctui-audio's piece list and its render */
#define _DEFAULT_SOURCE /* M_PI */
#include "doc.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

int ctui_wm_audio_pieces_add(CTUI_WM_AUDIO_PIECES *pieces,
                             const CTUI_WM_AUDIO_PIECE *piece) {
  if (pieces->n == pieces->cap) {
    int cap = pieces->cap ? pieces->cap * 2 : 8;
    CTUI_WM_AUDIO_PIECE *new_piece =
        realloc(pieces->p, (size_t)cap * sizeof *new_piece);

    if (!new_piece) {
      return -1;
    }

    pieces->p = new_piece;
    pieces->cap = cap;
  }

  pieces->p[pieces->n++] = *piece;
  return 0;
}

int ctui_wm_audio_pieces_copy(CTUI_WM_AUDIO_PIECES *dst,
                              const CTUI_WM_AUDIO_PIECES *src) {
  CTUI_WM_AUDIO_PIECE *new_piece = NULL;
  if (src->n) {
    new_piece = malloc((size_t)src->n * sizeof *new_piece);
    if (!new_piece) {
      return -1;
    }

    memcpy(new_piece, src->p, (size_t)src->n * sizeof *new_piece);
  }

  free(dst->p);
  dst->p = new_piece;
  dst->n = dst->cap = src->n;

  return 0;
}

void ctui_wm_audio_pieces_free(CTUI_WM_AUDIO_PIECES *pieces) {
  free(pieces->p);
  memset(pieces, 0, sizeof *pieces);
}

size_t ctui_wm_audio_pieces_frames(const CTUI_WM_AUDIO_PIECES *pieces) {
  size_t size = 0;
  for (int i = 0; i < pieces->n; i++) {
    size += pieces->p[i].len;
  }

  return size;
}

int ctui_wm_audio_pieces_find(const CTUI_WM_AUDIO_PIECES *pieces, size_t at,
                              size_t *offset) {
  for (int i = 0; i < pieces->n; i++) {
    if (at < pieces->p[i].len) {
      *offset = at;
      return i;
    }

    at -= pieces->p[i].len;
  }

  return -1;
}

/* room for `more` pieces: 0, or -1 */
static int room(CTUI_WM_AUDIO_PIECES *pieces, int more) {
  if (pieces->n + more <= pieces->cap) {
    return 0;
  }

  int cap = pieces->cap ? pieces->cap * 2 : 8;
  cap = cap < pieces->n + more ? pieces->n + more : cap;
  CTUI_WM_AUDIO_PIECE *new_piece =
      realloc(pieces->p, (size_t)cap * sizeof *new_piece);

  if (!new_piece) {
    return -1;
  }

  pieces->p = new_piece;
  pieces->cap = cap;
  return 0;
}

int ctui_wm_audio_pieces_split(CTUI_WM_AUDIO_PIECES *pieces, size_t at) {
  size_t off = 0;
  int i = ctui_wm_audio_pieces_find(pieces, at, &off);

  if (i < 0) {
    return pieces->n;
  }

  if (off == 0) {
    return i;
  }

  if (room(pieces, 1) != 0) {
    return -1;
  }

  memmove(&pieces->p[i + 1], &pieces->p[i],
          (size_t)(pieces->n - i) * sizeof *pieces->p);
  pieces->n++;
  CTUI_WM_AUDIO_PIECE *a = &pieces->p[i];
  CTUI_WM_AUDIO_PIECE *b = &pieces->p[i + 1];

  a->len = off;
  b->start += off;
  b->len -= off;

  for (int k = 0; k < b->nramp; k++) {
    b->ramp[k].at += off;
  }

  return i + 1;
}

int ctui_wm_audio_pieces_insert(CTUI_WM_AUDIO_PIECES *pieces, size_t at,
                                const CTUI_WM_AUDIO_PIECE *piece) {
  int i = ctui_wm_audio_pieces_split(pieces, at);
  if (i < 0 || room(pieces, 1) != 0) {
    return -1;
  }

  memmove(&pieces->p[i + 1], &pieces->p[i],
          (size_t)(pieces->n - i) * sizeof *pieces->p);
  pieces->n++;
  pieces->p[i] = *piece;

  return i;
}

/* `audio_piece` carries on from `piece`: one piece would play the same */
static int continues(const CTUI_WM_AUDIO_PIECE *piece,
                     const CTUI_WM_AUDIO_PIECE *audio_piece) {
  if (piece->source != audio_piece->source ||
      piece->start + piece->len != audio_piece->start ||
      piece->gain != audio_piece->gain || piece->nramp != audio_piece->nramp) {
    return 0;
  }

  for (int k = 0; k < piece->nramp; k++) {
    const CTUI_WM_AUDIO_RAMP *audio_ramp = &piece->ramp[k];
    const CTUI_WM_AUDIO_RAMP *ramp = &audio_piece->ramp[k];

    if (audio_ramp->a != ramp->a || audio_ramp->b != ramp->b ||
        audio_ramp->curve != ramp->curve || audio_ramp->len != ramp->len ||
        audio_ramp->at + piece->len != ramp->at) {
      return 0;
    }
  }

  return 1;
}

void ctui_wm_audio_pieces_merge(CTUI_WM_AUDIO_PIECES *pieces) {
  int count = 0;
  for (int i = 0; i < pieces->n; i++) {
    if (!pieces->p[i].len) {
      continue;
    }

    if (count > 0 && continues(&pieces->p[count - 1], &pieces->p[i])) {
      pieces->p[count - 1].len += pieces->p[i].len;
    }

    else {
      pieces->p[count++] = pieces->p[i];
    }
  }

  pieces->n = count;
}

int ctui_wm_audio_pieces_slice(const CTUI_WM_AUDIO_PIECES *pieces, size_t a,
                               size_t b, CTUI_WM_AUDIO_PIECES *out) {
  CTUI_WM_AUDIO_PIECES audio_pieces = {0};
  size_t at = 0;

  for (int i = 0; i < pieces->n && at < b; i++) {
    const CTUI_WM_AUDIO_PIECE *piece = &pieces->p[i];
    size_t end = at + piece->len;

    if (end > a && piece->len) {
      size_t off_from = a > at ? a - at : 0;
      size_t off_to = (b < end ? b : end) - at;
      CTUI_WM_AUDIO_PIECE audio_piece = *piece;

      audio_piece.start += off_from;
      audio_piece.len = off_to - off_from;

      for (int k = 0; k < audio_piece.nramp; k++) {
        audio_piece.ramp[k].at += off_from;
      }

      if (ctui_wm_audio_pieces_add(&audio_pieces, &audio_piece) != 0) {
        ctui_wm_audio_pieces_free(&audio_pieces);
        return -1;
      }
    }

    at = end;
  }

  ctui_wm_audio_pieces_free(out);
  *out = audio_pieces;
  return 0;
}

/* the pieces covering [a, b) split out: [*i, *j). 0, or -1 */
static int span(CTUI_WM_AUDIO_PIECES *pieces, size_t a, size_t b, int *i,
                int *j) {
  *i = ctui_wm_audio_pieces_split(pieces, a);
  *j = *i < 0 ? -1 : ctui_wm_audio_pieces_split(pieces, b);
  return *j < 0 ? -1 : 0;
}

int ctui_wm_audio_pieces_delete(CTUI_WM_AUDIO_PIECES *pieces, size_t a,
                                size_t b) {
  int i;
  int j;

  if (b <= a) {
    return 0;
  }

  if (span(pieces, a, b, &i, &j) != 0) {
    return -1;
  }

  memmove(&pieces->p[i], &pieces->p[j],
          (size_t)(pieces->n - j) * sizeof *pieces->p);
  pieces->n -= j - i;
  ctui_wm_audio_pieces_merge(pieces);

  return 0;
}

int ctui_wm_audio_pieces_paste(CTUI_WM_AUDIO_PIECES *pieces, size_t at,
                               const CTUI_WM_AUDIO_PIECES *ins) {
  if (!ins->n) {
    return 0;
  }

  int i = ctui_wm_audio_pieces_split(pieces, at);
  if (i < 0 || room(pieces, ins->n) != 0) {
    return -1;
  }

  memmove(&pieces->p[i + ins->n], &pieces->p[i],
          (size_t)(pieces->n - i) * sizeof *pieces->p);
  memcpy(&pieces->p[i], ins->p, (size_t)ins->n * sizeof *pieces->p);
  pieces->n += ins->n;
  ctui_wm_audio_pieces_merge(pieces);

  return 0;
}

int ctui_wm_audio_pieces_gain(CTUI_WM_AUDIO_PIECES *pieces, size_t a, size_t b,
                              float gain) {
  int i;
  int j;

  if (b <= a) {
    return 0;
  }

  if (span(pieces, a, b, &i, &j) != 0) {
    return -1;
  }

  for (int k = i; k < j; k++) {
    pieces->p[k].gain *= gain;
  }

  ctui_wm_audio_pieces_merge(pieces);
  return 0;
}

int ctui_wm_audio_pieces_fade(CTUI_WM_AUDIO_PIECES *pieces, size_t a, size_t b,
                              float gain_from, float gain_to, int curve) {
  int i;
  int j;

  if (b <= a) {
    return 0;
  }

  if (span(pieces, a, b, &i, &j) != 0) {
    return -1;
  }

  int full = 0;
  for (int k = i; k < j; k++) {
    full |= pieces->p[k].nramp >= CTUI_WM_AUDIO_RAMPS;
  }

  if (!full) {
    size_t at = 0;
    for (int k = i; k < j; k++) {
      CTUI_WM_AUDIO_PIECE *piece = &pieces->p[k];
      piece->ramp[piece->nramp++] = (CTUI_WM_AUDIO_RAMP){
          .a = gain_from, .b = gain_to, .curve = curve, .len = b - a, .at = at};
      at += piece->len;
    }
  }

  ctui_wm_audio_pieces_merge(pieces);
  return full ? -2 : 0;
}

float ctui_wm_audio_ramp_gain(const CTUI_WM_AUDIO_RAMP *ramp, size_t i) {
  if (ramp->a == ramp->b || ramp->len < 2) {
    return ramp->a;
  }

  double frac = (double)(ramp->at + i) / (double)(ramp->len - 1);
  if (ramp->curve == CTUI_WM_AUDIO_EQUAL_POWER) {
    /* rising: up a sine's first quarter; falling: down a cosine's */
    if (ramp->b > ramp->a) {
      return (float)(ramp->a + (ramp->b - ramp->a) * sin(frac * M_PI / 2));
    }

    return (float)(ramp->b + (ramp->a - ramp->b) * cos(frac * M_PI / 2));
  }

  return (float)(ramp->a + (ramp->b - ramp->a) * frac);
}

float ctui_wm_audio_piece_gain(const CTUI_WM_AUDIO_PIECE *piece, size_t i) {
  float gain = piece->gain;
  for (int k = 0; k < piece->nramp; k++) {
    gain *= ctui_wm_audio_ramp_gain(&piece->ramp[k], i);
  }

  return gain;
}

/* --- undo --- */

#define HISTORY_CAP 100

static void state_free(CTUI_WM_AUDIO_STATE *state) {
  ctui_wm_audio_pieces_free(&state->pieces);
}

int ctui_wm_audio_history_push(CTUI_WM_AUDIO_HISTORY *h,
                               const CTUI_WM_AUDIO_PIECES *audio_pieces,
                               size_t a, size_t b) {
  if (!h->undo) {
    h->cap = h->cap > 0 ? h->cap : HISTORY_CAP;
    h->undo = calloc((size_t)h->cap, sizeof *h->undo);
    h->redo = calloc((size_t)h->cap, sizeof *h->redo);

    if (!h->undo || !h->redo) {
      /* nothing kept yet */
      free(h->undo);
      free(h->redo);
      h->undo = h->redo = NULL;

      return -1;
    }
  }

  CTUI_WM_AUDIO_STATE state = {.a = a, .b = b};
  if (ctui_wm_audio_pieces_copy(&state.pieces, audio_pieces) != 0) {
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

  h->undo[h->nundo++] = state;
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
                      CTUI_WM_AUDIO_STATE *to, int *to_count,
                      CTUI_WM_AUDIO_PIECES *audio_pieces, size_t *a,
                      size_t *b) {
  if (!*nfrom) {
    return 0;
  }

  CTUI_WM_AUDIO_STATE state = from[--*nfrom];
  to[(*to_count)++] =
      (CTUI_WM_AUDIO_STATE){.pieces = *audio_pieces, .a = *a, .b = *b};
  *audio_pieces = state.pieces;
  *a = state.a;
  *b = state.b;

  return 1;
}

int ctui_wm_audio_history_undo(CTUI_WM_AUDIO_HISTORY *h,
                               CTUI_WM_AUDIO_PIECES *pieces, size_t *a,
                               size_t *b) {
  return swap_state(h->undo, &h->nundo, h->redo, &h->nredo, pieces, a, b);
}

int ctui_wm_audio_history_redo(CTUI_WM_AUDIO_HISTORY *h,
                               CTUI_WM_AUDIO_PIECES *pieces, size_t *a,
                               size_t *b) {
  return swap_state(h->redo, &h->nredo, h->undo, &h->nundo, pieces, a, b);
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

size_t ctui_wm_audio_render(const CTUI_WM_AUDIO_PIECES *pieces,
                            CTUI_WM_AUDIO_SOURCE *const *src, int channels,
                            size_t from, float *out, size_t count) {
  size_t done = 0;
  size_t inside = 0;
  size_t off = 0;
  int i = ctui_wm_audio_pieces_find(pieces, from, &off);

  while (i >= 0 && i < pieces->n && done < count) {
    const CTUI_WM_AUDIO_PIECE *piece = &pieces->p[i];
    const CTUI_WM_AUDIO_SOURCE *audio_source = src[piece->source];
    size_t take = piece->len - off;
    take = take > count - done ? count - done : take;
    size_t have = ctui_wm_audio_source_frames(audio_source);
    float *samples_out = out + done * (size_t)channels;
    int scaled = audio_source->channels;
    int flat = !piece->nramp;

    for (size_t k = 0; k < take; k++) {
      size_t frame = piece->start + off + k;
      float gain =
          flat ? piece->gain : ctui_wm_audio_piece_gain(piece, off + k);
      float a = 0;
      float b = 0;

      if (frame < have) {
        /* never past the published frames: maybe no file */
        const float *x = ctui_wm_audio_source_at(audio_source, frame);
        a = x[0];
        b = scaled > 1 ? x[1] : a;
      }

      if (channels == 1) {
        samples_out[k] = gain * (scaled > 1 ? (a + b) * 0.5f : a);
      }

      else {
        samples_out[2 * k] = gain * a;
        samples_out[2 * k + 1] = gain * b;
      }
    }

    done += take;
    inside += take;
    off = 0;
    i++;
  }

  memset(out + done * (size_t)channels, 0,
         (count - done) * (size_t)channels * sizeof *out);
  return inside;
}

/* the peak |x| * |gain| of source frames [`frame_from`, `frame_to`) of
 * `piece` (its frame `off` at `frame_from`), sample by sample */
static float peak_samples(const CTUI_WM_AUDIO_PIECE *piece,
                          const CTUI_WM_AUDIO_SOURCE *source, size_t frame_from,
                          size_t frame_to, size_t off) {
  size_t have = ctui_wm_audio_source_frames(source);
  frame_to = frame_to < have ? frame_to : have;
  int scaled = source->channels > 2 ? 2 : source->channels;
  float peak = 0;

  for (size_t frame = frame_from; frame < frame_to; frame++) {
    const float *x = ctui_wm_audio_source_at(source, frame);
    float gain =
        fabsf(piece->nramp
                  ? ctui_wm_audio_piece_gain(piece, off + (frame - frame_from))
                  : piece->gain);

    for (int c = 0; c < scaled; c++) {
      float value = fabsf(x[c]) * gain;
      peak = value > peak ? value : peak;
    }
  }

  return peak;
}

float ctui_wm_audio_pieces_peak(const CTUI_WM_AUDIO_PIECES *pieces,
                                CTUI_WM_AUDIO_SOURCE *const *src,
                                CTUI_WM_AUDIO_SUMS *const *sums, size_t a,
                                size_t b) {
  float peak = 0;
  size_t at = 0;

  for (int i = 0; i < pieces->n && at < b; i++) {
    const CTUI_WM_AUDIO_PIECE *piece = &pieces->p[i];
    size_t end = at + piece->len;

    if (end <= a || !piece->len) {
      at = end;
      continue;
    }

    size_t off_from = a > at ? a - at : 0;
    size_t off_to = (b < end ? b : end) - at;
    const CTUI_WM_AUDIO_SOURCE *audio_source = src[piece->source];
    size_t src_from = piece->start + off_from;
    size_t src_to = piece->start + off_to;
    const CTUI_WM_AUDIO_SUMS *audio_sums = sums ? sums[piece->source] : NULL;
    /* whole blocks inside, summarized: [b0, b1) */
    size_t b0 = (src_from + CTUI_WM_AUDIO_BLOCK - 1) / CTUI_WM_AUDIO_BLOCK;
    size_t b1 = src_to / CTUI_WM_AUDIO_BLOCK;

    if (audio_sums && !piece->nramp && b1 > b0) {
      size_t done = ctui_wm_audio_sums_count(audio_sums);
      b1 = b1 < done ? b1 : done;
    }

    if (!audio_sums || piece->nramp || b1 <= b0) {
      float value =
          peak_samples(piece, audio_source, src_from, src_to, off_from);
      peak = value > peak ? value : peak;
      at = end;
      continue;
    }

    size_t edge_from = b0 * CTUI_WM_AUDIO_BLOCK;
    size_t edge_to = b1 * CTUI_WM_AUDIO_BLOCK;
    float level =
        peak_samples(piece, audio_source, src_from, edge_from, off_from);
    float w = peak_samples(piece, audio_source, edge_to, src_to,
                           off_from + (edge_to - src_from));

    peak = level > peak ? level : peak;
    peak = w > peak ? w : peak;
    int scaled = audio_sums->channels > 2 ? 2 : audio_sums->channels;
    float gain = fabsf(piece->gain);
    float top = 0;

    for (size_t k = b0; k < b1; k++) {
      const CTUI_WM_AUDIO_SUM *sum = ctui_wm_audio_sums_at(audio_sums, k);
      for (int ch = 0; ch < scaled; ch++) {
        float lo = -sum[ch].lo;
        float hi = sum[ch].hi;

        top = lo > top ? lo : top;
        top = hi > top ? hi : top;
      }
    }

    peak = top * gain > peak ? top * gain : peak;
    at = end;
  }

  return peak;
}
