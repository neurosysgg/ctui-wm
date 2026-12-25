#ifndef CTUI_WM_AUDIO_SUMMARY_H
#define CTUI_WM_AUDIO_SUMMARY_H

#include "spool.h"

#include <stdatomic.h>
#include <stddef.h>

/* What the lanes draw from (wavebench's model, HISTORY.md session 71): per
 * source, per channel, per block of 2048 frames: min, max, RMS and three
 * band energies (below 250 Hz, 250 Hz-4 kHz, above: a column's colour),
 * and the spectrogram's column: SPEC_BANDS log-spaced bands, each its
 * loudest bin's level as a byte (SPEC_FLOOR_DB..0 dBFS -> 0..255).
 * Made incrementally as a source's frames are published (the decode pass,
 * a recording's drain), never again: an edit's gain is applied at draw
 * time. The blocks live in fixed chunks under a fixed table, so a reader
 * on another thread only has to respect the published block count. */

#define CTUI_WM_AUDIO_BLOCK 2048
#define CTUI_WM_AUDIO_CHUNK 4096  /* blocks per chunk */
#define CTUI_WM_AUDIO_CHUNKS 4096 /* ~200 h of 48 kHz */

#define CTUI_WM_AUDIO_SPEC_BANDS 128
#define CTUI_WM_AUDIO_SPEC_LO_HZ 40.0      /* the lowest band's bottom */
#define CTUI_WM_AUDIO_SPEC_FLOOR_DB -120.0 /* level byte 0 */
/* a level byte per dB */
#define CTUI_WM_AUDIO_SPEC_PER_DB (255.0 / -CTUI_WM_AUDIO_SPEC_FLOOR_DB)

typedef struct {
  float lo, hi; /* sample min/max */
  float rms;
  float band[3]; /* power below 250 Hz, 250 Hz-4 kHz, above (a ratio's
                    worth: the scale is the plan's) */
} CTUI_WM_AUDIO_SUM;

typedef struct CTUI_WM_AUDIO_ANALYSER CTUI_WM_AUDIO_ANALYSER;

typedef struct {
  int rate, channels;
  /* chunk k holds blocks [k*CHUNK, (k+1)*CHUNK), each block its channels'
   * summaries side by side */
  CTUI_WM_AUDIO_SUM *chunk[CTUI_WM_AUDIO_CHUNKS];
  /* ...and the same blocks' spectrogram columns, channel after channel */
  unsigned char *spec[CTUI_WM_AUDIO_CHUNKS];
  atomic_size_t blocks; /* published */
  int partial;          /* the last published block is a short one (finish()) */
  CTUI_WM_AUDIO_ANALYSER *an; /* the producer's */
} CTUI_WM_AUDIO_SUMS;

/* 0, or -1 out of memory */
int ctui_wm_audio_sums_init(CTUI_WM_AUDIO_SUMS *sums, int rate, int channels);
void ctui_wm_audio_sums_free(CTUI_WM_AUDIO_SUMS *sums);

/* the producer: summarizes every whole block of `source` published since the
 * last call. 0, or -1 out of memory (or past the table) */
int ctui_wm_audio_sums_feed(CTUI_WM_AUDIO_SUMS *sums,
                            const CTUI_WM_AUDIO_SOURCE *source);
/* ...and the short block at the end, once `source` is complete */
int ctui_wm_audio_sums_finish(CTUI_WM_AUDIO_SUMS *sums,
                              const CTUI_WM_AUDIO_SOURCE *source);

static inline size_t ctui_wm_audio_sums_count(const CTUI_WM_AUDIO_SUMS *m) {
  return atomic_load_explicit(&m->blocks, memory_order_acquire);
}

/* block b's channels' summaries (b below the published count) */
static inline const CTUI_WM_AUDIO_SUM *
ctui_wm_audio_sums_at(const CTUI_WM_AUDIO_SUMS *m, size_t b) {
  return m->chunk[b / CTUI_WM_AUDIO_CHUNK] +
         (b % CTUI_WM_AUDIO_CHUNK) * (size_t)m->channels;
}

/* block b's spectrogram columns: SPEC_BANDS bytes per channel, lowest
 * band first */
static inline const unsigned char *
ctui_wm_audio_sums_spec(const CTUI_WM_AUDIO_SUMS *m, size_t b) {
  return m->spec[b / CTUI_WM_AUDIO_CHUNK] + (b % CTUI_WM_AUDIO_CHUNK) *
                                                (size_t)m->channels *
                                                CTUI_WM_AUDIO_SPEC_BANDS;
}

/* one block's summary: `count` frames (up to a block) of one channel, stride
 * floats apart (the interleaved channel count); the spectrum over the
 * block zero-padded. For the tests and the column path's own use. */
void ctui_wm_audio_summarize(CTUI_WM_AUDIO_ANALYSER *analyser, const float *x,
                             size_t count, int stride, CTUI_WM_AUDIO_SUM *out,
                             unsigned char spec[CTUI_WM_AUDIO_SPEC_BANDS]);
/* band k's frequency range [lo, hi) in Hz at rate */
void ctui_wm_audio_spec_band_hz(int rate, int band, double *lo, double *hi);
CTUI_WM_AUDIO_ANALYSER *ctui_wm_audio_analyser_new(int rate);
void ctui_wm_audio_analyser_free(CTUI_WM_AUDIO_ANALYSER *analyser);

#endif
