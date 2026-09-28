#ifndef CTUI_WM_AUDIO_SUMMARY_H
#define CTUI_WM_AUDIO_SUMMARY_H

#include "spool.h"

#include <stdatomic.h>
#include <stddef.h>

/* What the lanes draw from (wavebench's model, HISTORY.md session 71): per
 * source, per channel, per block of 2048 frames: min, max, RMS and three
 * band energies (below 250 Hz, 250 Hz-4 kHz, above: a column's colour).
 * Made incrementally as a source's frames are published (the decode pass,
 * a recording's drain), never again: an edit's gain is applied at draw
 * time. The blocks live in fixed chunks under a fixed table, so a reader
 * on another thread only has to respect the published block count. */

#define CTUI_WM_AUDIO_BLOCK 2048
#define CTUI_WM_AUDIO_CHUNK 4096  /* blocks per chunk */
#define CTUI_WM_AUDIO_CHUNKS 4096 /* ~200 h of 48 kHz */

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
  atomic_size_t blocks; /* published */
  int partial;          /* the last published block is a short one (finish()) */
  CTUI_WM_AUDIO_ANALYSER *an; /* the producer's */
} CTUI_WM_AUDIO_SUMS;

/* 0, or -1 out of memory */
int ctui_wm_audio_sums_init(CTUI_WM_AUDIO_SUMS *m, int rate, int channels);
void ctui_wm_audio_sums_free(CTUI_WM_AUDIO_SUMS *m);

/* the producer: summarizes every whole block of s published since the last
 * call. 0, or -1 out of memory (or past the table) */
int ctui_wm_audio_sums_feed(CTUI_WM_AUDIO_SUMS *m,
                            const CTUI_WM_AUDIO_SOURCE *s);
/* ...and the short block at the end, once s is complete */
int ctui_wm_audio_sums_finish(CTUI_WM_AUDIO_SUMS *m,
                              const CTUI_WM_AUDIO_SOURCE *s);

static inline size_t ctui_wm_audio_sums_count(const CTUI_WM_AUDIO_SUMS *m) {
  return atomic_load_explicit(&m->blocks, memory_order_acquire);
}

/* block b's channels' summaries (b below the published count) */
static inline const CTUI_WM_AUDIO_SUM *
ctui_wm_audio_sums_at(const CTUI_WM_AUDIO_SUMS *m, size_t b) {
  return m->chunk[b / CTUI_WM_AUDIO_CHUNK] +
         (b % CTUI_WM_AUDIO_CHUNK) * (size_t)m->channels;
}

/* one block's summary: n frames (up to a block) of one channel, stride
 * floats apart (the interleaved channel count); the spectrum over the
 * block zero-padded. For the tests and the column path's own use. */
void ctui_wm_audio_summarize(CTUI_WM_AUDIO_ANALYSER *an, const float *x,
                             size_t n, int stride, CTUI_WM_AUDIO_SUM *out);
CTUI_WM_AUDIO_ANALYSER *ctui_wm_audio_analyser_new(int rate);
void ctui_wm_audio_analyser_free(CTUI_WM_AUDIO_ANALYSER *an);

#endif
