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

static void finish(CTUI_WM_AUDIO_EXPORT *export, int state, const char *err) {
  if (err) {
    snprintf(export->err, sizeof export->err, "%s", err);
  }

  atomic_store_explicit(&export->state, state, memory_order_release);
}

static void *work(void *arg) {
  CTUI_WM_AUDIO_EXPORT *export = arg;
  char part[4200];
  snprintf(part, sizeof part, "%s.part", export->path);
  SF_INFO info = {.samplerate = export->rate,
                  .channels = export->channels,
                  .format = sf_formats[export->format]};
  SNDFILE *sound = sf_open(part, SFM_WRITE, &info);

  if (!sound) {
    char why[256];
    snprintf(why, sizeof why, "%s", sf_strerror(NULL));
    finish(export, CTUI_WM_AUDIO_JOB_FAILED, why);

    return NULL;
  }

  sf_command(sound, SFC_SET_CLIPPING, NULL, SF_TRUE);
  float *buf = malloc((size_t)ROUND * (size_t)export->channels * sizeof *buf);
  const char *why = buf ? NULL : "out of memory";
  int state = CTUI_WM_AUDIO_JOB_DONE;

  for (size_t at = 0; buf && at < export->total;) {
    if (atomic_load_explicit(&export->cancel, memory_order_relaxed)) {
      state = CTUI_WM_AUDIO_JOB_CANCELLED;
      break;
    }

    size_t len = export->total - at < ROUND ? export->total - at : ROUND;
    ctui_wm_audio_render(&export->pieces, export->src, export->channels, at,
                         buf, len);

    if (sf_writef_float(sound, buf, (sf_count_t)len) != (sf_count_t)len) {
      why = sf_strerror(sound);
      break;
    }

    at += len;
    atomic_store_explicit(&export->done, at, memory_order_relaxed);
  }

  free(buf);
  char msg[256] = "";

  if (why) {
    snprintf(msg, sizeof msg, "%s", why);
  }

  if (sf_close(sound) != 0 && !why) {
    snprintf(msg, sizeof msg, "can't finish the file");
    why = msg;
  }

  if (why || state != CTUI_WM_AUDIO_JOB_DONE) {
    unlink(part);
    finish(export, why ? CTUI_WM_AUDIO_JOB_FAILED : state, why ? msg : NULL);
    return NULL;
  }

  if (rename(part, export->path) != 0) {
    snprintf(msg, sizeof msg, "can't put it in place: %s", strerror(errno));
    unlink(part);
    finish(export, CTUI_WM_AUDIO_JOB_FAILED, msg);

    return NULL;
  }

  finish(export, CTUI_WM_AUDIO_JOB_DONE, NULL);
  return NULL;
}

static int setup(CTUI_WM_AUDIO_EXPORT *export,
                 const CTUI_WM_AUDIO_PIECES *pieces,
                 CTUI_WM_AUDIO_SOURCE *const *src, int rate, int channels,
                 int format, const char *path) {
  memset(export, 0, sizeof *export);
  if (format < 0 || format >= CTUI_WM_AUDIO_FORMATS || channels < 1 ||
      channels > 2 || rate <= 0) {
    snprintf(export->err, sizeof export->err, "bad format");
    return -1;
  }

  if (strlen(path) >= sizeof export->path) {
    snprintf(export->err, sizeof export->err, "name too long");
    return -1;
  }

  if (ctui_wm_audio_pieces_copy(&export->pieces, pieces) != 0) {
    snprintf(export->err, sizeof export->err, "out of memory");
    return -1;
  }

  export->src = src;
  export->rate = rate;
  export->channels = channels;
  export->format = format;
  snprintf(export->path, sizeof export->path, "%s", path);
  export->total = ctui_wm_audio_pieces_frames(pieces);

  return 0;
}

int ctui_wm_audio_export_start(CTUI_WM_AUDIO_EXPORT *export,
                               const CTUI_WM_AUDIO_PIECES *pieces,
                               CTUI_WM_AUDIO_SOURCE *const *src, int rate,
                               int channels, int format, const char *path) {
  if (setup(export, pieces, src, rate, channels, format, path) != 0) {
    return -1;
  }

  if (pthread_create(&export->th, NULL, work, export) != 0) {
    snprintf(export->err, sizeof export->err, "can't start a thread");
    ctui_wm_audio_pieces_free(&export->pieces);
    return -1;
  }

  export->started = 1;
  return 0;
}

int ctui_wm_audio_export_run(CTUI_WM_AUDIO_EXPORT *export,
                             const CTUI_WM_AUDIO_PIECES *pieces,
                             CTUI_WM_AUDIO_SOURCE *const *src, int rate,
                             int channels, int format, const char *path) {
  if (setup(export, pieces, src, rate, channels, format, path) != 0) {
    return -1;
  }

  work(export);
  ctui_wm_audio_pieces_free(&export->pieces);
  return atomic_load(&export->state) == CTUI_WM_AUDIO_JOB_DONE ? 0 : -1;
}

void ctui_wm_audio_export_join(CTUI_WM_AUDIO_EXPORT *export, int cancel) {
  if (export->started) {
    if (cancel) {
      atomic_store_explicit(&export->cancel, 1, memory_order_relaxed);
    }

    pthread_join(export->th, NULL);
    export->started = 0;
  }

  ctui_wm_audio_pieces_free(&export->pieces);
}
