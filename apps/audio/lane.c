/* ctui-audio's lanes: columns from the summaries, the raster */
#include "lane.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* --- columns --- */

typedef struct {
  float lo, hi;
  double sq, band[3]; /* weighted by frames */
  double weight;
  int any;
} ACC;

static void acc_add(ACC *a, float lo, float hi, float rms, const float *band,
                    float g, double frames) {
  lo *= g;
  hi *= g;
  if (!a->any || lo < a->lo) {
    a->lo = lo;
  }
  if (!a->any || hi > a->hi) {
    a->hi = hi;
  }
  a->any = 1;
  double g2 = (double)g * g;
  a->sq += (double)rms * rms * g2 * frames;
  for (int k = 0; k < 3; k++) {
    a->band[k] += band[k] * g2 * frames;
  }
  a->weight += frames;
}

/* the source channels lane ch reads: a stereo source in a mono document
 * shows both */
static void chans(int doc_ch, int src_ch, int ch, int *c0, int *c1) {
  if (doc_ch == 1 && src_ch == 2) {
    *c0 = 0, *c1 = 1;
  } else {
    *c0 = *c1 = ch < src_ch ? ch : src_ch - 1;
  }
}

/* source frames [s0, s1) of one source at gain g into a */
static void segment(ACC *a, const CTUI_WM_AUDIO_SOURCE *s,
                    const CTUI_WM_AUDIO_SUMS *m, int c0, int c1, size_t s0,
                    size_t s1, float g) {
  size_t have = ctui_wm_audio_source_frames(s);
  s1 = s1 > have ? have : s1;
  if (s0 >= s1) {
    return;
  }
  size_t nb = ctui_wm_audio_sums_count(m);
  size_t b0 = s0 / CTUI_WM_AUDIO_BLOCK, b1 = (s1 - 1) / CTUI_WM_AUDIO_BLOCK;
  if (s1 - s0 >= CTUI_WM_AUDIO_BLOCK && b1 < nb) {
    /* whole blocks' worth: their summaries */
    for (size_t b = b0; b <= b1; b++) {
      const CTUI_WM_AUDIO_SUM *sum = ctui_wm_audio_sums_at(m, b);
      for (int c = c0; c <= c1; c++) {
        acc_add(a, sum[c].lo, sum[c].hi, sum[c].rms, sum[c].band, g,
                (double)CTUI_WM_AUDIO_BLOCK / (c1 - c0 + 1));
      }
    }
    return;
  }
  /* zoomed in: the samples, coloured by their block (if summarized) */
  static const float grey[3] = {1, 1, 1};
  const float *band = grey;
  if (b0 < nb) {
    band = ctui_wm_audio_sums_at(m, b0)[c0].band;
  }
  int sc = s->channels;
  for (int c = c0; c <= c1; c++) {
    const float *x = ctui_wm_audio_source_at(s, s0) + c;
    float lo = x[0], hi = x[0];
    double sq = 0;
    for (size_t i = 0; i < s1 - s0; i++) {
      float v = x[i * (size_t)sc];
      lo = v < lo ? v : lo;
      hi = v > hi ? v : hi;
      sq += (double)v * v;
    }
    double n = (double)(s1 - s0);
    acc_add(a, lo, hi, (float)sqrt(sq / n), band, g, n / (c1 - c0 + 1));
  }
}

/* the walk both kinds of column share: for column x, every piece that
 * plays in it handed to seg() with the source frames it covers there and
 * its gain at their middle; then done() says whether anything did. The
 * pieces are walked once across the columns. */
typedef void (*SEG_FN)(void *ctx, int x, const CTUI_WM_AUDIO_SOURCE *s,
                       const CTUI_WM_AUDIO_SUMS *m, int c0, int c1, size_t s0,
                       size_t s1, float g);
typedef int (*DONE_FN)(void *ctx, int x); /* 1: the column has something */

static void walk(const CTUI_WM_AUDIO_VIEWDOC *d, int ch, double from,
                 double fpp, int w, SEG_FN seg, DONE_FN done, void *ctx,
                 unsigned char *have) {
  const CTUI_WM_AUDIO_PIECES *l = d->pieces;
  int pi = 0;
  size_t pstart = 0; /* piece pi's first document frame */
  for (int x = 0; x < w; x++) {
    double a = from + x * fpp, b = from + (x + 1) * fpp;
    size_t f0 = a < 0 ? 0 : (size_t)a, f1 = b < 0 ? 0 : (size_t)b;
    f1 = f1 <= f0 ? f0 + 1 : f1;
    if (b <= 0) {
      have[x] = 0;
      continue;
    }
    /* back up only if the view starts before the piece we're on (never,
     * going left to right) */
    while (pi > 0 && f0 < pstart) {
      pi--;
      pstart -= l->p[pi].len;
    }
    int qi = pi;
    size_t qstart = pstart;
    while (qi < l->n && qstart < f1) {
      const CTUI_WM_AUDIO_PIECE *p = &l->p[qi];
      size_t pend = qstart + p->len;
      if (pend > f0) {
        size_t o0 = f0 > qstart ? f0 - qstart : 0;
        size_t o1 = (f1 < pend ? f1 : pend) - qstart;
        float g = ctui_wm_audio_piece_gain(p, (o0 + o1) / 2);
        const CTUI_WM_AUDIO_SOURCE *s = d->src[p->source];
        int c0, c1;
        chans(d->channels, s->channels, ch, &c0, &c1);
        seg(ctx, x, s, d->sums[p->source], c0, c1, p->start + o0, p->start + o1,
            g < 0 ? -g : g);
      }
      if (pend <= f0) { /* wholly left of this column: done with it */
        pi = qi + 1;
        pstart = pend;
      }
      qstart = pend;
      qi++;
    }
    have[x] = (unsigned char)done(ctx, x);
  }
}

typedef struct {
  ACC acc;
  CTUI_WM_AUDIO_SUM *cols;
} WAVE;

static void wave_seg(void *ctx, int x, const CTUI_WM_AUDIO_SOURCE *s,
                     const CTUI_WM_AUDIO_SUMS *m, int c0, int c1, size_t s0,
                     size_t s1, float g) {
  (void)x;
  segment(&((WAVE *)ctx)->acc, s, m, c0, c1, s0, s1, g);
}

static int wave_done(void *ctx, int x) {
  WAVE *wv = ctx;
  ACC acc = wv->acc;
  memset(&wv->acc, 0, sizeof wv->acc);
  if (!acc.any || acc.weight <= 0) {
    return 0;
  }
  CTUI_WM_AUDIO_SUM *c = &wv->cols[x];
  c->lo = acc.lo;
  c->hi = acc.hi;
  c->rms = (float)sqrt(acc.sq / acc.weight);
  for (int k = 0; k < 3; k++) {
    c->band[k] = (float)(acc.band[k] / acc.weight);
  }
  return 1;
}

void ctui_wm_audio_lane_columns(const CTUI_WM_AUDIO_VIEWDOC *d, int ch,
                                double from, double fpp, int w,
                                CTUI_WM_AUDIO_SUM *cols, unsigned char *have) {
  WAVE wv = {.cols = cols};
  walk(d, ch, from, fpp, w, wave_seg, wave_done, &wv, have);
}

/* --- the spectrogram's columns --- */

#define NB CTUI_WM_AUDIO_SPEC_BANDS

typedef struct {
  unsigned char *cols;
  int any; /* the column has been started */
} SPEC;

static void spec_seg(void *ctx, int x, const CTUI_WM_AUDIO_SOURCE *s,
                     const CTUI_WM_AUDIO_SUMS *m, int c0, int c1, size_t s0,
                     size_t s1, float g) {
  SPEC *sp = ctx;
  size_t have = ctui_wm_audio_source_frames(s);
  s1 = s1 > have ? have : s1;
  size_t nb = ctui_wm_audio_sums_count(m);
  if (s0 >= s1 || s0 / CTUI_WM_AUDIO_BLOCK >= nb) {
    return;
  }
  size_t b0 = s0 / CTUI_WM_AUDIO_BLOCK, b1 = (s1 - 1) / CTUI_WM_AUDIO_BLOCK;
  b1 = b1 >= nb ? nb - 1 : b1;
  unsigned char *out = sp->cols + (size_t)x * NB;
  if (!sp->any) {
    memset(out, 0, NB);
    sp->any = 1;
  }
  if (g <= 0) {
    return; /* silence: plays, shows nothing */
  }
  int off = (int)lrint(20.0 * log10(g) * CTUI_WM_AUDIO_SPEC_PER_DB);
  for (size_t b = b0; b <= b1; b++) {
    const unsigned char *q = ctui_wm_audio_sums_spec(m, b);
    for (int c = c0; c <= c1; c++) {
      const unsigned char *qc = q + (size_t)c * NB;
      for (int k = 0; k < NB; k++) {
        int v = qc[k] ? qc[k] + off : 0; /* nothing stays nothing */
        v = v < 0 ? 0 : v > 255 ? 255 : v;
        out[k] = (unsigned char)(v > out[k] ? v : out[k]);
      }
    }
  }
}

static int spec_done(void *ctx, int x) {
  (void)x;
  SPEC *sp = ctx;
  int any = sp->any;
  sp->any = 0;
  return any;
}

void ctui_wm_audio_lane_spectrum(const CTUI_WM_AUDIO_VIEWDOC *d, int ch,
                                 double from, double fpp, int w,
                                 unsigned char *cols, unsigned char *have) {
  SPEC sp = {.cols = cols};
  walk(d, ch, from, fpp, w, spec_seg, spec_done, &sp, have);
}

/* --- the raster --- */

void ctui_wm_audio_lane_colour(const CTUI_WM_AUDIO_SUM *c, uint8_t outer[3],
                               uint8_t inner[3]) {
  float sum = c->band[0] + c->band[1] + c->band[2] + 1e-20f;
  for (int k = 0; k < 3; k++) {
    float r = c->band[2 - k] / sum;
    r = r < 0 ? 0 : r > 1 ? 1 : r;
    outer[k] = (uint8_t)(80 + 175 * sqrtf(r));
    inner[k] = (uint8_t)((outer[k] + 255) / 2);
  }
}

static int32_t pack(const uint8_t rgb[3]) {
  uint8_t p[4] = {rgb[0], rgb[1], rgb[2], 255};
  int32_t v;
  memcpy(&v, p, 4);
  return v;
}

/* a select per pixel over whole vectors, row by row (wavebench's): per
 * column the spans and colours once, then sequential writes, no branches */
#if defined(__AVX2__)
#define PX_LANES 8
#else
#define PX_LANES 4
#endif
typedef int32_t PXV __attribute__((vector_size(PX_LANES * 4)));

void ctui_wm_audio_lane_raster(const CTUI_WM_AUDIO_SUM *cols,
                               const unsigned char *have, int w, int h,
                               int sel0, int sel1,
                               const CTUI_WM_AUDIO_LOOK *look,
                               unsigned char *rgba, size_t stride) {
  if (w <= 0 || h <= 0) {
    return;
  }
  static int32_t *spans;
  static int cap;
  int wp = (w + PX_LANES - 1) / PX_LANES * PX_LANES;
  if (wp > cap) {
    int32_t *ns = malloc((size_t)wp * 8 * sizeof *ns);
    if (!ns) {
      return;
    }
    free(spans);
    spans = ns;
    cap = wp;
  }
  if (!spans) {
    return;
  }
  int32_t *y0 = spans, *y1 = y0 + wp, *r0 = y1 + wp, *r1 = r0 + wp,
          *outer = r1 + wp, *inner = outer + wp, *bg = inner + wp,
          *line = bg + wp;
  int32_t c_bg = pack(look->bg), c_sel = pack(look->sel_bg),
          c_line = pack(look->line), c_empty = pack(look->empty);
  float mid = (float)(h - 1) / 2.0f;
  int midrow = (h - 1) / 2;
  for (int x = 0; x < wp; x++) {
    y0[x] = 1, y1[x] = 0, r0[x] = 1, r1[x] = 0; /* empty spans */
    outer[x] = inner[x] = 0;
    if (x >= w) {
      bg[x] = line[x] = 0;
      continue;
    }
    int sel = x >= sel0 && x < sel1;
    bg[x] = !have[x] ? c_empty : sel ? c_sel : c_bg;
    line[x] = have[x] ? c_line : bg[x];
    if (!have[x]) {
      continue;
    }
    const CTUI_WM_AUDIO_SUM *c = &cols[x];
    uint8_t o[3], in[3];
    ctui_wm_audio_lane_colour(c, o, in);
    outer[x] = pack(o);
    inner[x] = pack(in);
    float hi = c->hi > 1 ? 1 : c->hi < -1 ? -1 : c->hi;
    float lo = c->lo > 1 ? 1 : c->lo < -1 ? -1 : c->lo;
    float rms = c->rms > 1 ? 1 : c->rms;
    int a = (int)lrintf(mid - hi * mid), b = (int)lrintf(mid - lo * mid);
    y0[x] = a < 0 ? 0 : a;
    y1[x] = b >= h ? h - 1 : b;
    int ra = (int)lrintf(mid - rms * mid), rb = (int)lrintf(mid + rms * mid);
    /* the RMS span inside the envelope only */
    r0[x] = ra < y0[x] ? y0[x] : ra;
    r1[x] = rb > y1[x] ? y1[x] : rb;
  }
  int full = w / PX_LANES * PX_LANES;
  for (int y = 0; y < h; y++) {
    unsigned char *row = rgba + (size_t)y * stride;
    const int32_t *under = y == midrow ? line : bg;
    PXV yy = (PXV){0} + y;
    for (int x = 0; x < full; x += PX_LANES) {
      PXV a, b, c, d, o, in, u;
      memcpy(&a, y0 + x, sizeof a);
      memcpy(&b, y1 + x, sizeof b);
      memcpy(&c, r0 + x, sizeof c);
      memcpy(&d, r1 + x, sizeof d);
      memcpy(&o, outer + x, sizeof o);
      memcpy(&in, inner + x, sizeof in);
      memcpy(&u, under + x, sizeof u);
      PXV env = (yy >= a) & (yy <= b), rms = (yy >= c) & (yy <= d);
      PXV out = (env & ((rms & in) | (~rms & o))) | (~env & u);
      memcpy(row + (size_t)x * 4, &out, sizeof out);
    }
    for (int x = full; x < w; x++) {
      int32_t out = y >= y0[x] && y <= y1[x]
                        ? (y >= r0[x] && y <= r1[x] ? inner[x] : outer[x])
                        : under[x];
      memcpy(row + (size_t)x * 4, &out, 4);
    }
  }
}

/* --- the spectrogram's raster --- */

/* the palette from the floor up: the look's background, then purple, red,
 * orange, near white */
static const struct {
  float t;
  uint8_t rgb[3];
} g_spec_pal[] = {{0.12f, {38, 16, 82}},   {0.30f, {98, 24, 124}},
                  {0.48f, {176, 40, 104}}, {0.64f, {230, 82, 50}},
                  {0.80f, {250, 160, 30}}, {1.00f, {252, 250, 205}}};

static void spec_rgb(const uint8_t bg[3], unsigned char v, uint8_t out[3]) {
  double db = v / CTUI_WM_AUDIO_SPEC_PER_DB + CTUI_WM_AUDIO_SPEC_FLOOR_DB;
  float t =
      (float)((db - CTUI_WM_AUDIO_SPEC_SHOW_DB) / -CTUI_WM_AUDIO_SPEC_SHOW_DB);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  const uint8_t *a = bg;
  float ta = 0;
  for (size_t i = 0; i < sizeof g_spec_pal / sizeof *g_spec_pal; i++) {
    const uint8_t *b = g_spec_pal[i].rgb;
    float tb = g_spec_pal[i].t;
    if (t <= tb) {
      float f = (t - ta) / (tb - ta);
      for (int k = 0; k < 3; k++) {
        out[k] = (uint8_t)lrintf(a[k] + (b[k] - a[k]) * f);
      }
      return;
    }
    a = b;
    ta = tb;
  }
  memcpy(out, a, 3);
}

void ctui_wm_audio_lane_spec_colour(const CTUI_WM_AUDIO_LOOK *look,
                                    unsigned char v, uint8_t rgb[3]) {
  spec_rgb(look->bg, v, rgb);
}

void ctui_wm_audio_lane_spec_raster(const unsigned char *cols,
                                    const unsigned char *have, int w, int h,
                                    int sel0, int sel1,
                                    const CTUI_WM_AUDIO_LOOK *look,
                                    unsigned char *scratch, unsigned char *rgba,
                                    size_t stride) {
  if (w <= 0 || h <= 0) {
    return;
  }
  /* the colours: [0, 256) unselected, [256, 512) selected (the dark end
   * lifted to the selection's colour, fading out towards the top) */
  int32_t lut[512];
  for (int v = 0; v < 256; v++) {
    uint8_t c[3], sel[3];
    spec_rgb(look->bg, (unsigned char)v, c);
    for (int k = 0; k < 3; k++) {
      int d = (look->sel_bg[k] - look->bg[k]) * (255 - v) / 255;
      int s = c[k] + d;
      sel[k] = (uint8_t)(s < 0 ? 0 : s > 255 ? 255 : s);
    }
    lut[v] = pack(c);
    lut[256 + v] = pack(sel);
  }
  int32_t c_empty = pack(look->empty);
  /* band-major, so a row reads its two bands' levels in sequence */
  for (int x = 0; x < w; x++) {
    const unsigned char *q = cols + (size_t)x * NB;
    for (int k = 0; k < NB; k++) {
      scratch[(size_t)k * (size_t)w + (size_t)x] = have[x] ? q[k] : 0;
    }
  }
  for (int y = 0; y < h; y++) {
    /* row y's place among the bands: the top row the highest */
    float pos = ((float)(h - 1 - y) + 0.5f) * NB / (float)h - 0.5f;
    int k0 = (int)floorf(pos);
    int wt = (int)lrintf((pos - (float)k0) * 256.0f);
    if (k0 < 0) {
      k0 = 0, wt = 0;
    }
    int k1 = k0 + 1 < NB ? k0 + 1 : k0;
    const unsigned char *a = scratch + (size_t)k0 * (size_t)w,
                        *b = scratch + (size_t)k1 * (size_t)w;
    unsigned char *row = rgba + (size_t)y * stride;
    for (int x = 0; x < w; x++) {
      int32_t out = c_empty;
      if (have[x]) {
        int v = (a[x] * (256 - wt) + b[x] * wt) >> 8;
        out = lut[(x >= sel0 && x < sel1 ? 256 : 0) + v];
      }
      memcpy(row + (size_t)x * 4, &out, 4);
    }
  }
}
