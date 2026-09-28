/* ctui-audio's block summaries: min/max/RMS and band energies per block */
#include "summary.h"

#include "analyze.h"
#include "spectrum.h"

#include <stdlib.h>
#include <string.h>

struct CTUI_WM_AUDIO_ANALYSER {
  UDSP_SPECTRUM_PLAN plan; /* first: the struct is 64-byte aligned */
  _Alignas(64) float mono[CTUI_WM_AUDIO_BLOCK];
  _Alignas(64) float scratch[UDSP_SPECTRUM_SCRATCH_N(CTUI_WM_AUDIO_BLOCK)];
  size_t b250, b4k; /* the bands' first bins */
};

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
  return an;
}

void ctui_wm_audio_analyser_free(CTUI_WM_AUDIO_ANALYSER *an) { free(an); }

void ctui_wm_audio_summarize(CTUI_WM_AUDIO_ANALYSER *an, const float *x,
                             size_t n, int stride, CTUI_WM_AUDIO_SUM *out) {
  n = n > CTUI_WM_AUDIO_BLOCK ? CTUI_WM_AUDIO_BLOCK : n;
  if (n == 0) {
    memset(out, 0, sizeof *out);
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
    m->chunk[k] = malloc(CTUI_WM_AUDIO_CHUNK * (size_t)m->channels *
                         sizeof(CTUI_WM_AUDIO_SUM));
    if (!m->chunk[k]) {
      return -1;
    }
  }
  CTUI_WM_AUDIO_SUM *out =
      m->chunk[k] + (b % CTUI_WM_AUDIO_CHUNK) * (size_t)m->channels;
  const float *x = ctui_wm_audio_source_at(s, b * CTUI_WM_AUDIO_BLOCK);
  for (int c = 0; c < m->channels; c++) {
    ctui_wm_audio_summarize(m->an, x + c, n, s->channels, &out[c]);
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
