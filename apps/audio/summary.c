/* ctui-audio's block summaries: min/max/RMS and band energies per block */
#include "summary.h"

#include "analysis/analyze.h"
#include "analysis/spectrum.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct CTUI_WM_AUDIO_ANALYSER {
  UDSP_SPECTRUM_PLAN plan; /* first: the struct is 64-byte aligned */
  _Alignas(64) float mono[CTUI_WM_AUDIO_BLOCK];
  _Alignas(64) float scratch[UDSP_SPECTRUM_SCRATCH_N(CTUI_WM_AUDIO_BLOCK)];
  size_t b250, b4k; /* the bands' first bins */
  /* the spectrogram's bands: a wide one is its bins [s0, s1)'s loudest; one
   * narrower than two bins (the low end: a bin is 23 Hz at 48 kHz) reads
   * the power between bins s0 and s0 + 1 at its centre, t of the way */
  int s0[CTUI_WM_AUDIO_SPEC_BANDS], s1[CTUI_WM_AUDIO_SPEC_BANDS];
  float t[CTUI_WM_AUDIO_SPEC_BANDS];
};

void ctui_wm_audio_spec_band_hz(int rate, int k, double *lo, double *hi) {
  double nyq = rate / 2.0, bottom = CTUI_WM_AUDIO_SPEC_LO_HZ;
  bottom = bottom < nyq ? bottom : nyq / 2;
  double r = pow(nyq / bottom, 1.0 / CTUI_WM_AUDIO_SPEC_BANDS);
  *lo = bottom * pow(r, k);
  *hi = k == CTUI_WM_AUDIO_SPEC_BANDS - 1 ? nyq : bottom * pow(r, k + 1);
}

static void spec_bands(CTUI_WM_AUDIO_ANALYSER *an, int rate) {
  int half = CTUI_WM_AUDIO_BLOCK / 2;
  double per_hz = (double)CTUI_WM_AUDIO_BLOCK / rate;
  for (int k = 0; k < CTUI_WM_AUDIO_SPEC_BANDS; k++) {
    double lo, hi;
    ctui_wm_audio_spec_band_hz(rate, k, &lo, &hi);
    double a = lo * per_hz, b = hi * per_hz;
    if (b - a < 2) {
      double c = (a + b) / 2;
      int i = (int)c;
      i = i < 1 ? 1 : i > half - 1 ? half - 1 : i;
      an->s0[k] = i;
      an->s1[k] = 0;
      an->t[k] = (float)(c - i < 0 ? 0 : c - i > 1 ? 1 : c - i);
    } else {
      int i0 = (int)ceil(a), i1 = (int)ceil(b);
      i0 = i0 < 1 ? 1 : i0 > half ? half : i0;
      i1 = i1 > half + 1 ? half + 1 : i1 <= i0 ? i0 + 1 : i1;
      an->s0[k] = i0;
      an->s1[k] = i1;
      an->t[k] = 0;
    }
  }
}

/* log2(x) for x > 0 from its bits: the exponent plus a cubic on the
 * mantissa (a least-squares fit on [1, 2): within 0.004 dB, a level step
 * is 0.47). log10() per band cost more than the FFT's share */
static inline float fast_log2(float x) {
  uint32_t u;
  memcpy(&u, &x, 4);
  float e = (float)((int)(u >> 23) - 127);
  u = (u & 0x7fffffu) | 0x3f800000u;
  float m;
  memcpy(&m, &u, 4);
  return e - 2.133809519f +
         (3.010718211f + (-1.029486182f + 0.153912422f * m) * m) * m;
}

/* the bands' powers to level bytes. c-µdsp scales by 2/n, not by the Hann
 * window's coherent gain too (a half): its full-scale sine is -6 dB; here
 * it's 0 dBFS (power 1/4) */
static void spec_levels(const float *v, unsigned char *out) {
  const float per_log2 =
                  (float)(10.0 * 0.30102999566 * CTUI_WM_AUDIO_SPEC_PER_DB),
              base = (float)((6.02059991328 - CTUI_WM_AUDIO_SPEC_FLOOR_DB) *
                             CTUI_WM_AUDIO_SPEC_PER_DB);
  for (int k = 0; k < CTUI_WM_AUDIO_SPEC_BANDS; k++) {
    /* below 1e-30 (and 0, denormals): nothing */
    float x = v[k] > 1e-30f ? v[k] : 1e-30f;
    float q = fast_log2(x) * per_log2 + base + 0.5f;
    q = q < 0 ? 0 : q > 255 ? 255 : q;
    out[k] = (unsigned char)q;
  }
}

CTUI_WM_AUDIO_ANALYSER *ctui_wm_audio_analyser_new(int rate) {
  size_t sz = (sizeof(CTUI_WM_AUDIO_ANALYSER) + 63) / 64 * 64;
  CTUI_WM_AUDIO_ANALYSER *an = aligned_alloc(64, sz);
  if (!an) {
    return NULL;
  }
  memset(an, 0, sizeof *an);
  udsp_spectrum_plan(&an->plan, CTUI_WM_AUDIO_BLOCK, rate, 1);
  size_t half = CTUI_WM_AUDIO_BLOCK / 2;
  an->b250 = (size_t)(250.0 * CTUI_WM_AUDIO_BLOCK / rate);
  an->b4k = (size_t)(4000.0 * CTUI_WM_AUDIO_BLOCK / rate);
  /* at least a bin each, whatever the rate */
  an->b250 = an->b250 < 2 ? 2 : an->b250 > half - 2 ? half - 2 : an->b250;
  an->b4k = an->b4k <= an->b250  ? an->b250 + 1
            : an->b4k > half - 1 ? half - 1
                                 : an->b4k;
  spec_bands(an, rate);
  return an;
}

void ctui_wm_audio_analyser_free(CTUI_WM_AUDIO_ANALYSER *an) { free(an); }

void ctui_wm_audio_summarize(CTUI_WM_AUDIO_ANALYSER *an, const float *x,
                             size_t n, int stride, CTUI_WM_AUDIO_SUM *out,
                             unsigned char spec[CTUI_WM_AUDIO_SPEC_BANDS]) {
  n = n > CTUI_WM_AUDIO_BLOCK ? CTUI_WM_AUDIO_BLOCK : n;
  if (n == 0) {
    memset(out, 0, sizeof *out);
    memset(spec, 0, CTUI_WM_AUDIO_SPEC_BANDS);
    return;
  }
  float *m = an->mono;
  if (stride == 1) {
    memcpy(m, x, n * sizeof *m);
  } else {
    for (size_t i = 0; i < n; i++) {
      m[i] = x[i * (size_t)stride];
    }
  }
  memset(m + n, 0, (CTUI_WM_AUDIO_BLOCK - n) * sizeof *m);
  udsp_analyze_minmax(m, n, &out->lo, &out->hi);
  out->rms = udsp_analyze_rms(m, n);
  const float *p = udsp_spectrum_power(&an->plan, m, an->scratch);
  size_t half = CTUI_WM_AUDIO_BLOCK / 2;
  out->band[0] = (float)udsp_analyze_sum(p + 1, an->b250 - 1);
  out->band[1] = (float)udsp_analyze_sum(p + an->b250, an->b4k - an->b250);
  out->band[2] = (float)udsp_analyze_sum(p + an->b4k, half - an->b4k);
  float v[CTUI_WM_AUDIO_SPEC_BANDS];
  for (int k = 0; k < CTUI_WM_AUDIO_SPEC_BANDS; k++) {
    if (!an->s1[k]) {
      int i = an->s0[k];
      v[k] = p[i] + (p[i + 1] - p[i]) * an->t[k];
    } else {
      float peak = p[an->s0[k]];
      for (int i = an->s0[k] + 1; i < an->s1[k]; i++) {
        peak = p[i] > peak ? p[i] : peak;
      }
      v[k] = peak;
    }
  }
  spec_levels(v, spec);
}

int ctui_wm_audio_sums_init(CTUI_WM_AUDIO_SUMS *m, int rate, int channels) {
  memset(m, 0, sizeof *m);
  m->rate = rate;
  m->channels = channels;
  m->an = ctui_wm_audio_analyser_new(rate);
  return m->an ? 0 : -1;
}

void ctui_wm_audio_sums_free(CTUI_WM_AUDIO_SUMS *m) {
  for (int k = 0; k < CTUI_WM_AUDIO_CHUNKS && m->chunk[k]; k++) {
    free(m->chunk[k]);
    free(m->spec[k]);
  }
  ctui_wm_audio_analyser_free(m->an);
  memset(m, 0, sizeof *m);
}

/* block b summarized from frames [b*BLOCK, +n) of s, and published */
static int add(CTUI_WM_AUDIO_SUMS *m, const CTUI_WM_AUDIO_SOURCE *s, size_t b,
               size_t n) {
  size_t k = b / CTUI_WM_AUDIO_CHUNK;
  if (k >= CTUI_WM_AUDIO_CHUNKS) {
    return -1;
  }
  if (!m->chunk[k]) {
    /* the spectrogram's first: a chunk is only published with both */
    m->spec[k] = malloc(CTUI_WM_AUDIO_CHUNK * (size_t)m->channels *
                        CTUI_WM_AUDIO_SPEC_BANDS);
    if (!m->spec[k]) {
      return -1;
    }
    m->chunk[k] = malloc(CTUI_WM_AUDIO_CHUNK * (size_t)m->channels *
                         sizeof(CTUI_WM_AUDIO_SUM));
    if (!m->chunk[k]) {
      free(m->spec[k]);
      m->spec[k] = NULL;
      return -1;
    }
  }
  CTUI_WM_AUDIO_SUM *out =
      m->chunk[k] + (b % CTUI_WM_AUDIO_CHUNK) * (size_t)m->channels;
  unsigned char *spec = m->spec[k] + (b % CTUI_WM_AUDIO_CHUNK) *
                                         (size_t)m->channels *
                                         CTUI_WM_AUDIO_SPEC_BANDS;
  const float *x = ctui_wm_audio_source_at(s, b * CTUI_WM_AUDIO_BLOCK);
  for (int c = 0; c < m->channels; c++) {
    ctui_wm_audio_summarize(m->an, x + c, n, s->channels, &out[c],
                            spec + (size_t)c * CTUI_WM_AUDIO_SPEC_BANDS);
  }
  atomic_store_explicit(&m->blocks, b + 1, memory_order_release);
  return 0;
}

int ctui_wm_audio_sums_feed(CTUI_WM_AUDIO_SUMS *m,
                            const CTUI_WM_AUDIO_SOURCE *s) {
  size_t whole = ctui_wm_audio_source_frames(s) / CTUI_WM_AUDIO_BLOCK;
  size_t b = atomic_load_explicit(&m->blocks, memory_order_relaxed);
  if (m->partial) {
    return 0; /* finished */
  }
  for (; b < whole; b++) {
    if (add(m, s, b, CTUI_WM_AUDIO_BLOCK) != 0) {
      return -1;
    }
  }
  return 0;
}

int ctui_wm_audio_sums_finish(CTUI_WM_AUDIO_SUMS *m,
                              const CTUI_WM_AUDIO_SOURCE *s) {
  if (ctui_wm_audio_sums_feed(m, s) != 0) {
    return -1;
  }
  size_t rest = ctui_wm_audio_source_frames(s) % CTUI_WM_AUDIO_BLOCK;
  if (rest && !m->partial) {
    size_t b = atomic_load_explicit(&m->blocks, memory_order_relaxed);
    if (add(m, s, b, rest) != 0) {
      return -1;
    }
    m->partial = 1;
  }
  return 0;
}
