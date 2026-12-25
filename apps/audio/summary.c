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

void ctui_wm_audio_spec_band_hz(int rate, int band, double *lo, double *hi) {
  double nyq = rate / 2.0;
  double bottom = CTUI_WM_AUDIO_SPEC_LO_HZ;
  bottom = bottom < nyq ? bottom : nyq / 2;
  double ratio = pow(nyq / bottom, 1.0 / CTUI_WM_AUDIO_SPEC_BANDS);

  *lo = bottom * pow(ratio, band);
  *hi = band == CTUI_WM_AUDIO_SPEC_BANDS - 1 ? nyq
                                             : bottom * pow(ratio, band + 1);
}

static void spec_bands(CTUI_WM_AUDIO_ANALYSER *analyser, int rate) {
  int half = CTUI_WM_AUDIO_BLOCK / 2;
  double per_hz = (double)CTUI_WM_AUDIO_BLOCK / rate;

  for (int k = 0; k < CTUI_WM_AUDIO_SPEC_BANDS; k++) {
    double lo;
    double hi;
    ctui_wm_audio_spec_band_hz(rate, k, &lo, &hi);

    double a = lo * per_hz;
    double b = hi * per_hz;

    if (b - a < 2) {
      double centre = (a + b) / 2;
      int i = (int)centre;

      i = i < 1 ? 1 : i > half - 1 ? half - 1 : i;
      analyser->s0[k] = i;
      analyser->s1[k] = 0;
      analyser->t[k] = (float)(centre - i < 0   ? 0
                               : centre - i > 1 ? 1
                                                : centre - i);
    }

    else {
      int bin_from = (int)ceil(a);
      int bin_to = (int)ceil(b);

      bin_from = bin_from < 1 ? 1 : bin_from > half ? half : bin_from;
      bin_to = bin_to > half + 1    ? half + 1
               : bin_to <= bin_from ? bin_from + 1
                                    : bin_to;
      analyser->s0[k] = bin_from;
      analyser->s1[k] = bin_to;
      analyser->t[k] = 0;
    }
  }
}

/* log2(x) for x > 0 from its bits: the exponent plus a cubic on the
 * mantissa (a least-squares fit on [1, 2): within 0.004 dB, a level step
 * is 0.47). log10() per band cost more than the FFT's share */
static inline float fast_log2(float x) {
  uint32_t bits;
  memcpy(&bits, &x, 4);

  float exponent = (float)((int)(bits >> 23) - 127);
  bits = (bits & 0x7fffffu) | 0x3f800000u;
  float mantissa;
  memcpy(&mantissa, &bits, 4);

  return exponent - 2.133809519f +
         (3.010718211f + (-1.029486182f + 0.153912422f * mantissa) * mantissa) *
             mantissa;
}

/* the bands' powers to level bytes. c-µdsp scales by 2/n, not by the Hann
 * window's coherent gain too (a half): its full-scale sine is -6 dB; here
 * it's 0 dBFS (power 1/4) */
static void spec_levels(const float *power, unsigned char *out) {
  const float per_log2 =
      (float)(10.0 * 0.30102999566 * CTUI_WM_AUDIO_SPEC_PER_DB);
  const float base = (float)((6.02059991328 - CTUI_WM_AUDIO_SPEC_FLOOR_DB) *
                             CTUI_WM_AUDIO_SPEC_PER_DB);

  for (int k = 0; k < CTUI_WM_AUDIO_SPEC_BANDS; k++) {
    /* below 1e-30 (and 0, denormals): nothing */
    float x = power[k] > 1e-30f ? power[k] : 1e-30f;
    float level = fast_log2(x) * per_log2 + base + 0.5f;

    level = level < 0 ? 0 : level > 255 ? 255 : level;
    out[k] = (unsigned char)level;
  }
}

CTUI_WM_AUDIO_ANALYSER *ctui_wm_audio_analyser_new(int rate) {
  size_t size = (sizeof(CTUI_WM_AUDIO_ANALYSER) + 63) / 64 * 64;
  CTUI_WM_AUDIO_ANALYSER *analyser = aligned_alloc(64, size);

  if (!analyser) {
    return NULL;
  }

  memset(analyser, 0, sizeof *analyser);
  udsp_spectrum_plan(&analyser->plan, CTUI_WM_AUDIO_BLOCK, rate, 1);
  size_t half = CTUI_WM_AUDIO_BLOCK / 2;

  analyser->b250 = (size_t)(250.0 * CTUI_WM_AUDIO_BLOCK / rate);
  analyser->b4k = (size_t)(4000.0 * CTUI_WM_AUDIO_BLOCK / rate);
  /* at least a bin each, whatever the rate */
  analyser->b250 = analyser->b250 < 2          ? 2
                   : analyser->b250 > half - 2 ? half - 2
                                               : analyser->b250;
  analyser->b4k = analyser->b4k <= analyser->b250 ? analyser->b250 + 1
                  : analyser->b4k > half - 1      ? half - 1
                                                  : analyser->b4k;
  spec_bands(analyser, rate);

  return analyser;
}

void ctui_wm_audio_analyser_free(CTUI_WM_AUDIO_ANALYSER *analyser) {
  free(analyser);
}

void ctui_wm_audio_summarize(CTUI_WM_AUDIO_ANALYSER *analyser, const float *x,
                             size_t count, int stride, CTUI_WM_AUDIO_SUM *out,
                             unsigned char spec[CTUI_WM_AUDIO_SPEC_BANDS]) {
  count = count > CTUI_WM_AUDIO_BLOCK ? CTUI_WM_AUDIO_BLOCK : count;
  if (count == 0) {
    memset(out, 0, sizeof *out);
    memset(spec, 0, CTUI_WM_AUDIO_SPEC_BANDS);
    return;
  }

  float *mono = analyser->mono;
  if (stride == 1) {
    memcpy(mono, x, count * sizeof *mono);
  }

  else {
    for (size_t i = 0; i < count; i++) {
      mono[i] = x[i * (size_t)stride];
    }
  }

  memset(mono + count, 0, (CTUI_WM_AUDIO_BLOCK - count) * sizeof *mono);
  udsp_analyze_minmax(mono, count, &out->lo, &out->hi);
  out->rms = udsp_analyze_rms(mono, count);
  const float *power =
      udsp_spectrum_power(&analyser->plan, mono, analyser->scratch);
  size_t half = CTUI_WM_AUDIO_BLOCK / 2;

  out->band[0] = (float)udsp_analyze_sum(power + 1, analyser->b250 - 1);
  out->band[1] = (float)udsp_analyze_sum(power + analyser->b250,
                                         analyser->b4k - analyser->b250);
  out->band[2] =
      (float)udsp_analyze_sum(power + analyser->b4k, half - analyser->b4k);
  float peaks[CTUI_WM_AUDIO_SPEC_BANDS];

  for (int k = 0; k < CTUI_WM_AUDIO_SPEC_BANDS; k++) {
    if (!analyser->s1[k]) {
      int i = analyser->s0[k];
      peaks[k] = power[i] + (power[i + 1] - power[i]) * analyser->t[k];
    }

    else {
      float peak = power[analyser->s0[k]];
      for (int i = analyser->s0[k] + 1; i < analyser->s1[k]; i++) {
        peak = power[i] > peak ? power[i] : peak;
      }

      peaks[k] = peak;
    }
  }

  spec_levels(peaks, spec);
}

int ctui_wm_audio_sums_init(CTUI_WM_AUDIO_SUMS *sums, int rate, int channels) {
  memset(sums, 0, sizeof *sums);
  sums->rate = rate;
  sums->channels = channels;
  sums->an = ctui_wm_audio_analyser_new(rate);

  return sums->an ? 0 : -1;
}

void ctui_wm_audio_sums_free(CTUI_WM_AUDIO_SUMS *sums) {
  for (int k = 0; k < CTUI_WM_AUDIO_CHUNKS && sums->chunk[k]; k++) {
    free(sums->chunk[k]);
    free(sums->spec[k]);
  }

  ctui_wm_audio_analyser_free(sums->an);
  memset(sums, 0, sizeof *sums);
}

/* block b summarized from frames [b*BLOCK, +`count`) of `source`, and
 * published */
static int add(CTUI_WM_AUDIO_SUMS *sums, const CTUI_WM_AUDIO_SOURCE *source,
               size_t block, size_t count) {
  size_t slot = block / CTUI_WM_AUDIO_CHUNK;
  if (slot >= CTUI_WM_AUDIO_CHUNKS) {
    return -1;
  }

  if (!sums->chunk[slot]) {
    /* the spectrogram's first: a chunk is only published with both */
    sums->spec[slot] = malloc(CTUI_WM_AUDIO_CHUNK * (size_t)sums->channels *
                              CTUI_WM_AUDIO_SPEC_BANDS);
    if (!sums->spec[slot]) {
      return -1;
    }

    sums->chunk[slot] = malloc(CTUI_WM_AUDIO_CHUNK * (size_t)sums->channels *
                               sizeof(CTUI_WM_AUDIO_SUM));
    if (!sums->chunk[slot]) {
      free(sums->spec[slot]);
      sums->spec[slot] = NULL;
      return -1;
    }
  }

  CTUI_WM_AUDIO_SUM *out = sums->chunk[slot] + (block % CTUI_WM_AUDIO_CHUNK) *
                                                   (size_t)sums->channels;
  unsigned char *spec = sums->spec[slot] + (block % CTUI_WM_AUDIO_CHUNK) *
                                               (size_t)sums->channels *
                                               CTUI_WM_AUDIO_SPEC_BANDS;
  const float *x = ctui_wm_audio_source_at(source, block * CTUI_WM_AUDIO_BLOCK);

  for (int c = 0; c < sums->channels; c++) {
    ctui_wm_audio_summarize(sums->an, x + c, count, source->channels, &out[c],
                            spec + (size_t)c * CTUI_WM_AUDIO_SPEC_BANDS);
  }

  atomic_store_explicit(&sums->blocks, block + 1, memory_order_release);
  return 0;
}

int ctui_wm_audio_sums_feed(CTUI_WM_AUDIO_SUMS *sums,
                            const CTUI_WM_AUDIO_SOURCE *source) {
  size_t whole = ctui_wm_audio_source_frames(source) / CTUI_WM_AUDIO_BLOCK;
  size_t block = atomic_load_explicit(&sums->blocks, memory_order_relaxed);

  if (sums->partial) {
    return 0; /* finished */
  }

  for (; block < whole; block++) {
    if (add(sums, source, block, CTUI_WM_AUDIO_BLOCK) != 0) {
      return -1;
    }
  }

  return 0;
}

int ctui_wm_audio_sums_finish(CTUI_WM_AUDIO_SUMS *sums,
                              const CTUI_WM_AUDIO_SOURCE *source) {
  if (ctui_wm_audio_sums_feed(sums, source) != 0) {
    return -1;
  }

  size_t rest = ctui_wm_audio_source_frames(source) % CTUI_WM_AUDIO_BLOCK;
  if (rest && !sums->partial) {
    size_t block = atomic_load_explicit(&sums->blocks, memory_order_relaxed);
    if (add(sums, source, block, rest) != 0) {
      return -1;
    }

    sums->partial = 1;
  }

  return 0;
}
