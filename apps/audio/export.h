#ifndef CTUI_WM_AUDIO_EXPORT_H
#define CTUI_WM_AUDIO_EXPORT_H

#include "doc.h"

#include <pthread.h>
#include <stdatomic.h>

/* Saving: the piece list rendered (doc.h) into a WAV or FLAC file by
 * libsndfile, on a worker thread, into NAME.part beside the target and
 * renamed over it once whole (a failed save leaves the old file). Integer
 * formats clip what's over full scale instead of wrapping. */

enum {
  CTUI_WM_AUDIO_WAV_F32 = 0,
  CTUI_WM_AUDIO_WAV_24,
  CTUI_WM_AUDIO_WAV_16,
  CTUI_WM_AUDIO_FLAC_24,
  CTUI_WM_AUDIO_FLAC_16,
  CTUI_WM_AUDIO_FORMATS
};

/* "WAV 32-bit float", ... */
extern const char *const ctui_wm_audio_format_names[CTUI_WM_AUDIO_FORMATS];

/* the format a name's extension suggests (.flac: FLAC 24, else WAV 24) */
int ctui_wm_audio_format_for(const char *path);

typedef struct {
  CTUI_WM_AUDIO_PIECES pieces; /* a snapshot, the job's own */
  CTUI_WM_AUDIO_SOURCE *const *src;
  int rate, channels, format;
  char path[4096];
  size_t total;
  atomic_size_t done; /* frames written */
  atomic_int state;   /* CTUI_WM_AUDIO_JOB_* (decode.h) */
  atomic_int cancel;
  char err[256];
  pthread_t th;
  int started;
} CTUI_WM_AUDIO_EXPORT;

/* starts saving pieces (copied) to path: 0, or -1 with export->err set */
int ctui_wm_audio_export_start(CTUI_WM_AUDIO_EXPORT *export,
                               const CTUI_WM_AUDIO_PIECES *pieces,
                               CTUI_WM_AUDIO_SOURCE *const *src, int rate,
                               int channels, int format, const char *path);

/* the same on the calling thread (the tests): 0, or -1 with export->err set */
int ctui_wm_audio_export_run(CTUI_WM_AUDIO_EXPORT *export,
                             const CTUI_WM_AUDIO_PIECES *pieces,
                             CTUI_WM_AUDIO_SOURCE *const *src, int rate,
                             int channels, int format, const char *path);

/* waits for it (cancel: asks it to stop first; the .part is removed) and
 * frees the snapshot */
void ctui_wm_audio_export_join(CTUI_WM_AUDIO_EXPORT *export, int cancel);

#endif
