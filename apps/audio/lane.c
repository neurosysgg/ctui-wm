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

static void acc_add(ACC *acc, float lo, float hi, float rms, const float *band,
                    float gain, double frames) {
  lo *= gain;
  hi *= gain;

  if (!acc->any || lo < acc->lo) {
    acc->lo = lo;
  }

  if (!acc->any || hi > acc->hi) {
    acc->hi = hi;
  }

  acc->any = 1;
  double gain_sq = (double)gain * gain;

  acc->sq += (double)rms * rms * gain_sq * frames;
  for (int k = 0; k < 3; k++) {
    acc->band[k] += band[k] * gain_sq * frames;
  }

  acc->weight += frames;
}

/* the source channels lane ch reads: a stereo source in a mono document
 * shows both */
static void chans(int doc_ch, int src_ch, int ch, int *first_ch, int *last_ch) {
  if (doc_ch == 1 && src_ch == 2) {
    *first_ch = 0;
    *last_ch = 1;
  }

  else {
    *first_ch = *last_ch = ch < src_ch ? ch : src_ch - 1;
  }
}

/* source frames [`src_from`, `src_to`) of one source at `gain` into a */
static void segment(ACC *acc, const CTUI_WM_AUDIO_SOURCE *source,
                    const CTUI_WM_AUDIO_SUMS *sums, int first_ch, int last_ch,
                    size_t src_from, size_t src_to, float gain) {
  size_t have = ctui_wm_audio_source_frames(source);
  src_to = src_to > have ? have : src_to;

  if (src_from >= src_to) {
    return;
  }

  size_t count = ctui_wm_audio_sums_count(sums);
  size_t b0 = src_from / CTUI_WM_AUDIO_BLOCK;
  size_t b1 = (src_to - 1) / CTUI_WM_AUDIO_BLOCK;

  if (src_to - src_from >= CTUI_WM_AUDIO_BLOCK && b1 < count) {
    /* whole blocks' worth: their summaries */
    for (size_t block = b0; block <= b1; block++) {
      const CTUI_WM_AUDIO_SUM *sum = ctui_wm_audio_sums_at(sums, block);
      for (int c = first_ch; c <= last_ch; c++) {
        acc_add(acc, sum[c].lo, sum[c].hi, sum[c].rms, sum[c].band, gain,
                (double)CTUI_WM_AUDIO_BLOCK / (last_ch - first_ch + 1));
      }
    }

    return;
  }

  /* zoomed in: the samples, coloured by their block (if summarized) */
  static const float grey[3] = {1, 1, 1};
  const float *band = grey;

  if (b0 < count) {
    band = ctui_wm_audio_sums_at(sums, b0)[first_ch].band;
  }

  int scaled = source->channels;
  for (int c = first_ch; c <= last_ch; c++) {
    const float *x = ctui_wm_audio_source_at(source, src_from) + c;
    float lo = x[0];
    float hi = x[0];
    double sum_sq = 0;

    for (size_t i = 0; i < src_to - src_from; i++) {
      float value = x[i * (size_t)scaled];
      lo = value < lo ? value : lo;
      hi = value > hi ? value : hi;
      sum_sq += (double)value * value;
    }

    double sample_count = (double)(src_to - src_from);
    acc_add(acc, lo, hi, (float)sqrt(sum_sq / sample_count), band, gain,
            sample_count / (last_ch - first_ch + 1));
  }
}

/* the walk both kinds of column share: for column x, every piece that
 * plays in it handed to seg() with the source frames it covers there and
 * its gain at their middle; then done() says whether anything did. The
 * pieces are walked once across the columns. */
typedef void (*SEG_FN)(void *ctx, int x, const CTUI_WM_AUDIO_SOURCE *source,
                       const CTUI_WM_AUDIO_SUMS *sums, int first_ch,
                       int last_ch, size_t src_from, size_t src_to, float gain);
typedef int (*DONE_FN)(void *ctx, int x); /* 1: the column has something */

static void walk(const CTUI_WM_AUDIO_VIEWDOC *viewdoc, int ch, double from,
                 double fpp, int w, SEG_FN seg, DONE_FN done, void *ctx,
                 unsigned char *have) {
  const CTUI_WM_AUDIO_PIECES *audio_pieces = viewdoc->pieces;
  int piece_at = 0;
  size_t pstart = 0; /* piece `piece_at`'s first document frame */

  for (int x = 0; x < w; x++) {
    double a = from + x * fpp;
    double b = from + (x + 1) * fpp;
    size_t frame_from = a < 0 ? 0 : (size_t)a;
    size_t frame_to = b < 0 ? 0 : (size_t)b;

    frame_to = frame_to <= frame_from ? frame_from + 1 : frame_to;
    if (b <= 0) {
      have[x] = 0;
      continue;
    }

    /* back up only if the view starts before the piece we're on (never,
     * going left to right) */
    while (piece_at > 0 && frame_from < pstart) {
      piece_at--;
      pstart -= audio_pieces->p[piece_at].len;
    }

    int next_piece = piece_at;
    size_t qstart = pstart;

    while (next_piece < audio_pieces->n && qstart < frame_to) {
      const CTUI_WM_AUDIO_PIECE *piece = &audio_pieces->p[next_piece];
      size_t pend = qstart + piece->len;

      if (pend > frame_from) {
        size_t off_from = frame_from > qstart ? frame_from - qstart : 0;
        size_t off_to = (frame_to < pend ? frame_to : pend) - qstart;
        float gain = ctui_wm_audio_piece_gain(piece, (off_from + off_to) / 2);
        const CTUI_WM_AUDIO_SOURCE *audio_source = viewdoc->src[piece->source];
        int first_ch;
        int last_ch;
        chans(viewdoc->channels, audio_source->channels, ch, &first_ch,
              &last_ch);
        seg(ctx, x, audio_source, viewdoc->sums[piece->source], first_ch,
            last_ch, piece->start + off_from, piece->start + off_to,
            gain < 0 ? -gain : gain);
      }

      if (pend <= frame_from) {
        /* wholly left of this column: done with it */
        piece_at = next_piece + 1;
        pstart = pend;
      }

      qstart = pend;
      next_piece++;
    }

    have[x] = (unsigned char)done(ctx, x);
  }
}

typedef struct {
  ACC acc;
  CTUI_WM_AUDIO_SUM *cols;
} WAVE;

static void wave_seg(void *ctx, int x, const CTUI_WM_AUDIO_SOURCE *source,
                     const CTUI_WM_AUDIO_SUMS *sums, int first_ch, int last_ch,
                     size_t src_from, size_t src_to, float gain) {
  (void)x;
  segment(&((WAVE *)ctx)->acc, source, sums, first_ch, last_ch, src_from,
          src_to, gain);
}

static int wave_done(void *ctx, int x) {
  WAVE *wave = ctx;
  ACC acc = wave->acc;

  memset(&wave->acc, 0, sizeof wave->acc);
  if (!acc.any || acc.weight <= 0) {
    return 0;
  }

  CTUI_WM_AUDIO_SUM *col = &wave->cols[x];
  col->lo = acc.lo;
  col->hi = acc.hi;
  col->rms = (float)sqrt(acc.sq / acc.weight);

  for (int k = 0; k < 3; k++) {
    col->band[k] = (float)(acc.band[k] / acc.weight);
  }

  return 1;
}

void ctui_wm_audio_lane_columns(const CTUI_WM_AUDIO_VIEWDOC *viewdoc, int ch,
                                double from, double fpp, int w,
                                CTUI_WM_AUDIO_SUM *cols, unsigned char *have) {
  WAVE wave = {.cols = cols};
  walk(viewdoc, ch, from, fpp, w, wave_seg, wave_done, &wave, have);
}

/* --- the spectrogram's columns --- */

#define NB CTUI_WM_AUDIO_SPEC_BANDS

typedef struct {
  unsigned char *cols;
  int any; /* the column has been started */
} SPEC;

static void spec_seg(void *ctx, int x, const CTUI_WM_AUDIO_SOURCE *source,
                     const CTUI_WM_AUDIO_SUMS *sums, int first_ch, int last_ch,
                     size_t src_from, size_t src_to, float gain) {
  SPEC *spec = ctx;
  size_t have = ctui_wm_audio_source_frames(source);
  src_to = src_to > have ? have : src_to;
  size_t count = ctui_wm_audio_sums_count(sums);

  if (src_from >= src_to || src_from / CTUI_WM_AUDIO_BLOCK >= count) {
    return;
  }

  size_t b0 = src_from / CTUI_WM_AUDIO_BLOCK;
  size_t b1 = (src_to - 1) / CTUI_WM_AUDIO_BLOCK;
  b1 = b1 >= count ? count - 1 : b1;
  unsigned char *out = spec->cols + (size_t)x * NB;

  if (!spec->any) {
    memset(out, 0, NB);
    spec->any = 1;
  }

  if (gain <= 0) {
    return; /* silence: plays, shows nothing */
  }

  int off = (int)lrint(20.0 * log10(gain) * CTUI_WM_AUDIO_SPEC_PER_DB);
  for (size_t block = b0; block <= b1; block++) {
    const unsigned char *cur = ctui_wm_audio_sums_spec(sums, block);
    for (int c = first_ch; c <= last_ch; c++) {
      const unsigned char *levels = cur + (size_t)c * NB;
      for (int k = 0; k < NB; k++) {
        int value = levels[k] ? levels[k] + off : 0; /* nothing stays nothing */
        value = value < 0 ? 0 : value > 255 ? 255 : value;
        out[k] = (unsigned char)(value > out[k] ? value : out[k]);
      }
    }
  }
}

static int spec_done(void *ctx, int x) {
  (void)x;
  SPEC *spec = ctx;
  int any = spec->any;

  spec->any = 0;
  return any;
}

void ctui_wm_audio_lane_spectrum(const CTUI_WM_AUDIO_VIEWDOC *viewdoc, int ch,
                                 double from, double fpp, int w,
                                 unsigned char *cols, unsigned char *have) {
  SPEC spec = {.cols = cols};
  walk(viewdoc, ch, from, fpp, w, spec_seg, spec_done, &spec, have);
}

/* --- the raster --- */

void ctui_wm_audio_lane_colour(const CTUI_WM_AUDIO_SUM *audio_sum,
                               uint8_t outer[3], uint8_t inner[3]) {
  float sum =
      audio_sum->band[0] + audio_sum->band[1] + audio_sum->band[2] + 1e-20f;
  for (int k = 0; k < 3; k++) {
    float share = audio_sum->band[2 - k] / sum;
    share = share < 0 ? 0 : share > 1 ? 1 : share;
    outer[k] = (uint8_t)(80 + 175 * sqrtf(share));
    inner[k] = (uint8_t)((outer[k] + 255) / 2);
  }
}

static int32_t pack(const uint8_t rgb[3]) {
  uint8_t bytes[4] = {rgb[0], rgb[1], rgb[2], 255};
  int32_t value;
  memcpy(&value, bytes, 4);

  return value;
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

  int padded_w = (w + PX_LANES - 1) / PX_LANES * PX_LANES;
  int32_t *spans = malloc((size_t)padded_w * 8 * sizeof *spans);

  if (!spans) {
    return;
  }

  int32_t *y0 = spans;
  int32_t *y1 = y0 + padded_w;
  int32_t *rms_top = y1 + padded_w;
  int32_t *rms_bottom = rms_top + padded_w;
  int32_t *outer = rms_bottom + padded_w;
  int32_t *inner = outer + padded_w;
  int32_t *bg = inner + padded_w;
  int32_t *line = bg + padded_w;
  int32_t c_bg = pack(look->bg);
  int32_t c_sel = pack(look->sel_bg);
  int32_t c_line = pack(look->line);
  int32_t c_empty = pack(look->empty);
  float mid = (float)(h - 1) / 2.0f;
  int midrow = (h - 1) / 2;

  for (int x = 0; x < padded_w; x++) {
    /* empty spans */
    y0[x] = 1;
    y1[x] = 0;
    rms_top[x] = 1;
    rms_bottom[x] = 0;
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

    const CTUI_WM_AUDIO_SUM *col = &cols[x];
    uint8_t o[3];
    uint8_t in[3];

    ctui_wm_audio_lane_colour(col, o, in);
    outer[x] = pack(o);
    inner[x] = pack(in);
    float hi = col->hi > 1 ? 1 : col->hi < -1 ? -1 : col->hi;
    float lo = col->lo > 1 ? 1 : col->lo < -1 ? -1 : col->lo;
    float rms = col->rms > 1 ? 1 : col->rms;
    int a = (int)lrintf(mid - hi * mid);
    int b = (int)lrintf(mid - lo * mid);

    y0[x] = a < 0 ? 0 : a;
    y1[x] = b >= h ? h - 1 : b;
    int rms_from = (int)lrintf(mid - rms * mid);
    int rms_to = (int)lrintf(mid + rms * mid);

    /* the RMS span inside the envelope only */
    rms_top[x] = rms_from < y0[x] ? y0[x] : rms_from;
    rms_bottom[x] = rms_to > y1[x] ? y1[x] : rms_to;
  }

  int full = w / PX_LANES * PX_LANES;
  for (int y = 0; y < h; y++) {
    unsigned char *row = rgba + (size_t)y * stride;
    const int32_t *under = y == midrow ? line : bg;
    PXV yy = (PXV){0} + y;

    for (int x = 0; x < full; x += PX_LANES) {
      PXV a;
      PXV b;
      PXV pixels;
      PXV pxv;
      PXV o;
      PXV in;
      PXV u;

      memcpy(&a, y0 + x, sizeof a);
      memcpy(&b, y1 + x, sizeof b);
      memcpy(&pixels, rms_top + x, sizeof pixels);
      memcpy(&pxv, rms_bottom + x, sizeof pxv);
      memcpy(&o, outer + x, sizeof o);
      memcpy(&in, inner + x, sizeof in);
      memcpy(&u, under + x, sizeof u);
      PXV env = (yy >= a) & (yy <= b);
      PXV rms = (yy >= pixels) & (yy <= pxv);
      PXV out = (env & ((rms & in) | (~rms & o))) | (~env & u);

      memcpy(row + (size_t)x * 4, &out, sizeof out);
    }

    for (int x = full; x < w; x++) {
      int32_t out =
          y >= y0[x] && y <= y1[x]
              ? (y >= rms_top[x] && y <= rms_bottom[x] ? inner[x] : outer[x])
              : under[x];
      memcpy(row + (size_t)x * 4, &out, 4);
    }
  }

  free(spans);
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

static void spec_rgb(const uint8_t bg[3], unsigned char value, uint8_t out[3]) {
  double db = value / CTUI_WM_AUDIO_SPEC_PER_DB + CTUI_WM_AUDIO_SPEC_FLOOR_DB;
  float frac =
      (float)((db - CTUI_WM_AUDIO_SPEC_SHOW_DB) / -CTUI_WM_AUDIO_SPEC_SHOW_DB);
  frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
  const uint8_t *a = bg;
  float stop_from = 0;

  for (size_t i = 0; i < sizeof g_spec_pal / sizeof *g_spec_pal; i++) {
    const uint8_t *b = g_spec_pal[i].rgb;
    float stop_to = g_spec_pal[i].t;

    if (frac <= stop_to) {
      float between = (frac - stop_from) / (stop_to - stop_from);
      for (int k = 0; k < 3; k++) {
        out[k] = (uint8_t)lrintf(a[k] + (b[k] - a[k]) * between);
      }

      return;
    }

    a = b;
    stop_from = stop_to;
  }

  memcpy(out, a, 3);
}

void ctui_wm_audio_lane_spec_colour(const CTUI_WM_AUDIO_LOOK *look,
                                    unsigned char value, uint8_t rgb[3]) {
  spec_rgb(look->bg, value, rgb);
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
  for (int value = 0; value < 256; value++) {
    uint8_t bytes[3];
    uint8_t sel[3];

    spec_rgb(look->bg, (unsigned char)value, bytes);
    for (int k = 0; k < 3; k++) {
      int delta = (look->sel_bg[k] - look->bg[k]) * (255 - value) / 255;
      int level = bytes[k] + delta;

      sel[k] = (uint8_t)(level < 0 ? 0 : level > 255 ? 255 : level);
    }

    lut[value] = pack(bytes);
    lut[256 + value] = pack(sel);
  }

  int32_t c_empty = pack(look->empty);
  /* band-major, so a row reads its two bands' levels in sequence */
  for (int x = 0; x < w; x++) {
    const unsigned char *cur = cols + (size_t)x * NB;
    for (int k = 0; k < NB; k++) {
      scratch[(size_t)k * (size_t)w + (size_t)x] = have[x] ? cur[k] : 0;
    }
  }

  for (int y = 0; y < h; y++) {
    /* row y's place among the bands: the top row the highest */
    float pos = ((float)(h - 1 - y) + 0.5f) * NB / (float)h - 0.5f;
    int band_low = (int)floorf(pos);
    int weight = (int)lrintf((pos - (float)band_low) * 256.0f);

    if (band_low < 0) {
      band_low = 0;
      weight = 0;
    }

    int band_high = band_low + 1 < NB ? band_low + 1 : band_low;
    const unsigned char *a = scratch + (size_t)band_low * (size_t)w;
    const unsigned char *b = scratch + (size_t)band_high * (size_t)w;
    unsigned char *row = rgba + (size_t)y * stride;

    for (int x = 0; x < w; x++) {
      int32_t out = c_empty;
      if (have[x]) {
        int number = (a[x] * (256 - weight) + b[x] * weight) >> 8;
        out = lut[(x >= sel0 && x < sel1 ? 256 : 0) + number];
      }

      memcpy(row + (size_t)x * 4, &out, 4);
    }
  }
}
