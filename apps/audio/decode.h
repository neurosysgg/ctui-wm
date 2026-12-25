#ifndef CTUI_WM_AUDIO_DECODE_H
#define CTUI_WM_AUDIO_DECODE_H

#include "spool.h"
#include "summary.h"

#include <pthread.h>
#include <stdatomic.h>

/* Opening a file: libsndfile decodes it (WAV, FLAC, mp3, ogg, opus, ...)
 * once, on a worker thread, straight into a new source's mapped spool,
 * and the summaries are made in the same pass. The source and summaries
 * are readable while it runs (their published counts grow); no codec
 * seeks later. More than two channels: the first two are kept. */

enum {
  CTUI_WM_AUDIO_JOB_RUNNING = 0,
  CTUI_WM_AUDIO_JOB_DONE,
  CTUI_WM_AUDIO_JOB_FAILED,
  CTUI_WM_AUDIO_JOB_CANCELLED,
};

typedef struct {
  CTUI_WM_AUDIO_SOURCE src;
  CTUI_WM_AUDIO_SUMS sums;
  size_t total; /* frames the file says it has; 0 = unknown */
  int file_channels;
  char format[64];  /* "FLAC 24-bit", ... */
  atomic_int state; /* CTUI_WM_AUDIO_JOB_* */
  atomic_int cancel;
  char err[256]; /* a failure's reason, once state says so */
  /* internal */
  void *sf;
  pthread_t th;
  int started;
} CTUI_WM_AUDIO_DECODE;

/* opens path (here: "not an audio file" comes back at once, in err) and
 * starts the worker, the source in dir: 0, or -1 with err set */
int ctui_wm_audio_decode_start(CTUI_WM_AUDIO_DECODE *decode, const char *path,
                               const char *dir, char *err, size_t cap);

/* the same, on the calling thread (the tests): 0, or -1 with err set */
int ctui_wm_audio_decode_run(CTUI_WM_AUDIO_DECODE *decode, const char *path,
                             const char *dir, char *err, size_t cap);

/* a recording left behind (its sidecar, spool.h's sweep): its source
 * opened again and summarized on the worker, its frames published as they
 * are, the way a file comes in. 0, or -1 with err set */
int ctui_wm_audio_decode_recover(CTUI_WM_AUDIO_DECODE *decode, const char *side,
                                 char *err, size_t cap);

static inline int ctui_wm_audio_decode_state(CTUI_WM_AUDIO_DECODE *d) {
  return atomic_load_explicit(&d->state, memory_order_acquire);
}

/* waits for the worker (cancel: asks it to stop first) */
void ctui_wm_audio_decode_join(CTUI_WM_AUDIO_DECODE *decode, int cancel);

#endif
