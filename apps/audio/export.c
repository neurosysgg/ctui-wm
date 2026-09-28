/* ctui-audio saving: the piece list rendered into a file, on a worker */
#define _GNU_SOURCE

#include "export.h"
#include "decode.h"

#include <errno.h>
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define ROUND 65536 /* frames rendered and written at a time */

const char *const ctui_wm_audio_format_names[CTUI_WM_AUDIO_FORMATS] = {
    "WAV 32-bit float", "WAV 24-bit", "WAV 16-bit", "FLAC 24-bit",
    "FLAC 16-bit"};

static const int sf_formats[CTUI_WM_AUDIO_FORMATS] = {
    SF_FORMAT_WAV | SF_FORMAT_FLOAT, SF_FORMAT_WAV | SF_FORMAT_PCM_24,
    SF_FORMAT_WAV | SF_FORMAT_PCM_16, SF_FORMAT_FLAC | SF_FORMAT_PCM_24,
    SF_FORMAT_FLAC | SF_FORMAT_PCM_16};

int ctui_wm_audio_format_for(const char *path) {
  const char *dot = strrchr(path, '.');
  if (dot && !strchr(dot, '/') && !strcasecmp(dot, ".flac")) {
    return CTUI_WM_AUDIO_FLAC_24;
  }
  return CTUI_WM_AUDIO_WAV_24;
}

static void finish(CTUI_WM_AUDIO_EXPORT *e, int state, const char *err) {
  if (err) {
    snprintf(e->err, sizeof e->err, "%s", err);
  }
  atomic_store_explicit(&e->state, state, memory_order_release);
}

static void *work(void *arg) {
  CTUI_WM_AUDIO_EXPORT *e = arg;
  char part[4200];
  snprintf(part, sizeof part, "%s.part", e->path);
  SF_INFO info = {.samplerate = e->rate,
                  .channels = e->channels,
                  .format = sf_formats[e->format]};
  SNDFILE *sf = sf_open(part, SFM_WRITE, &info);
  if (!sf) {
    char why[256];
    snprintf(why, sizeof why, "%s", sf_strerror(NULL));
    finish(e, CTUI_WM_AUDIO_JOB_FAILED, why);
    return NULL;
  }
  sf_command(sf, SFC_SET_CLIPPING, NULL, SF_TRUE);
  float *buf = malloc((size_t)ROUND * (size_t)e->channels * sizeof *buf);
  const char *why = buf ? NULL : "out of memory";
  int state = CTUI_WM_AUDIO_JOB_DONE;
  for (size_t at = 0; buf && at < e->total;) {
    if (atomic_load_explicit(&e->cancel, memory_order_relaxed)) {
      state = CTUI_WM_AUDIO_JOB_CANCELLED;
      break;
    }
    size_t n = e->total - at < ROUND ? e->total - at : ROUND;
    ctui_wm_audio_render(&e->pieces, e->src, e->channels, at, buf, n);
    if (sf_writef_float(sf, buf, (sf_count_t)n) != (sf_count_t)n) {
      why = sf_strerror(sf);
      break;
    }
    at += n;
    atomic_store_explicit(&e->done, at, memory_order_relaxed);
  }
  free(buf);
  char msg[256] = "";
  if (why) {
    snprintf(msg, sizeof msg, "%s", why);
  }
  if (sf_close(sf) != 0 && !why) {
    snprintf(msg, sizeof msg, "can't finish the file");
    why = msg;
  }
  if (why || state != CTUI_WM_AUDIO_JOB_DONE) {
    unlink(part);
    finish(e, why ? CTUI_WM_AUDIO_JOB_FAILED : state, why ? msg : NULL);
    return NULL;
  }
  if (rename(part, e->path) != 0) {
    snprintf(msg, sizeof msg, "can't put it in place: %s", strerror(errno));
    unlink(part);
    finish(e, CTUI_WM_AUDIO_JOB_FAILED, msg);
    return NULL;
  }
  finish(e, CTUI_WM_AUDIO_JOB_DONE, NULL);
  return NULL;
}

static int setup(CTUI_WM_AUDIO_EXPORT *e, const CTUI_WM_AUDIO_PIECES *pieces,
                 CTUI_WM_AUDIO_SOURCE *const *src, int rate, int channels,
                 int format, const char *path) {
  memset(e, 0, sizeof *e);
  if (format < 0 || format >= CTUI_WM_AUDIO_FORMATS || channels < 1 ||
      channels > 2 || rate <= 0) {
    snprintf(e->err, sizeof e->err, "bad format");
    return -1;
  }
  if (strlen(path) >= sizeof e->path) {
    snprintf(e->err, sizeof e->err, "name too long");
    return -1;
  }
  if (ctui_wm_audio_pieces_copy(&e->pieces, pieces) != 0) {
    snprintf(e->err, sizeof e->err, "out of memory");
    return -1;
  }
  e->src = src;
  e->rate = rate;
  e->channels = channels;
  e->format = format;
  snprintf(e->path, sizeof e->path, "%s", path);
  e->total = ctui_wm_audio_pieces_frames(pieces);
  return 0;
}

int ctui_wm_audio_export_start(CTUI_WM_AUDIO_EXPORT *e,
                               const CTUI_WM_AUDIO_PIECES *pieces,
                               CTUI_WM_AUDIO_SOURCE *const *src, int rate,
                               int channels, int format, const char *path) {
  if (setup(e, pieces, src, rate, channels, format, path) != 0) {
    return -1;
  }
  if (pthread_create(&e->th, NULL, work, e) != 0) {
    snprintf(e->err, sizeof e->err, "can't start a thread");
    ctui_wm_audio_pieces_free(&e->pieces);
    return -1;
  }
  e->started = 1;
  return 0;
}

int ctui_wm_audio_export_run(CTUI_WM_AUDIO_EXPORT *e,
                             const CTUI_WM_AUDIO_PIECES *pieces,
                             CTUI_WM_AUDIO_SOURCE *const *src, int rate,
                             int channels, int format, const char *path) {
  if (setup(e, pieces, src, rate, channels, format, path) != 0) {
    return -1;
  }
  work(e);
  ctui_wm_audio_pieces_free(&e->pieces);
  return atomic_load(&e->state) == CTUI_WM_AUDIO_JOB_DONE ? 0 : -1;
}

void ctui_wm_audio_export_join(CTUI_WM_AUDIO_EXPORT *e, int cancel) {
  if (e->started) {
    if (cancel) {
      atomic_store_explicit(&e->cancel, 1, memory_order_relaxed);
    }
    pthread_join(e->th, NULL);
    e->started = 0;
  }
  ctui_wm_audio_pieces_free(&e->pieces);
}
