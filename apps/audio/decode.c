/* ctui-audio opening a file: libsndfile into the spool, on a worker */
#define _GNU_SOURCE

#include "decode.h"

#include <errno.h>
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* frames read per round: a few blocks, so the summaries keep pace */
#define ROUND (CTUI_WM_AUDIO_BLOCK * 16)

static void fail(CTUI_WM_AUDIO_DECODE *d, const char *what) {
  snprintf(d->err, sizeof d->err, "%s", what);
  atomic_store_explicit(&d->state, CTUI_WM_AUDIO_JOB_FAILED,
                        memory_order_release);
}

/* "FLAC, Signed 24 bit PCM": libsndfile's names for the container (its
 * extension, upper-cased) and the sample format */
static void format_name(SNDFILE *sf, int format, char *out, size_t cap) {
  SF_FORMAT_INFO major = {.format = format & SF_FORMAT_TYPEMASK};
  SF_FORMAT_INFO sub = {.format = format & SF_FORMAT_SUBMASK};
  int hm = sf_command(sf, SFC_GET_FORMAT_INFO, &major, sizeof major) == 0;
  int hs = sf_command(sf, SFC_GET_FORMAT_INFO, &sub, sizeof sub) == 0;
  snprintf(out, cap, "%s, %s", hm && major.extension ? major.extension : "?",
           hs && sub.name ? sub.name : "?");
  for (char *p = out; *p && *p != ','; p++) {
    *p = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
  }
}

static int open_file(CTUI_WM_AUDIO_DECODE *d, const char *path, const char *dir,
                     char *err, size_t cap) {
  memset(d, 0, sizeof *d);
  SF_INFO info = {0};
  SNDFILE *sf = sf_open(path, SFM_READ, &info);
  if (!sf) {
    snprintf(err, cap, "%s", sf_strerror(NULL));
    return -1;
  }
  if (info.channels < 1 || info.samplerate <= 0) {
    snprintf(err, cap, "no audio in it");
    sf_close(sf);
    return -1;
  }
  d->file_channels = info.channels;
  int ch = info.channels > 2 ? 2 : info.channels;
  d->total = info.frames > 0 && info.frames < (sf_count_t)1 << 40
                 ? (size_t)info.frames
                 : 0;
  format_name(sf, info.format, d->format, sizeof d->format);
  /* the room: the frames it says it has (plus slack: some codecs miscount),
   * or the default for a stream of unknown length */
  size_t room = d->total ? d->total + d->total / 16 + 65536 : 0;
  if (ctui_wm_audio_source_create(&d->src, dir, info.samplerate, ch, path,
                                  room) != 0) {
    snprintf(err, cap, "can't make a spool file in %s: %s", dir,
             strerror(errno));
    sf_close(sf);
    return -1;
  }
  if (ctui_wm_audio_sums_init(&d->sums, info.samplerate, ch) != 0) {
    snprintf(err, cap, "out of memory");
    ctui_wm_audio_source_close(&d->src, 1);
    sf_close(sf);
    return -1;
  }
  d->sf = sf;
  return 0;
}

static void *work(void *arg) {
  CTUI_WM_AUDIO_DECODE *d = arg;
  SNDFILE *sf = d->sf;
  CTUI_WM_AUDIO_SOURCE *s = &d->src;
  int fc = d->file_channels;
  float *wide =
      fc > 2 ? malloc((size_t)ROUND * (size_t)fc * sizeof *wide) : NULL;
  if (fc > 2 && !wide) {
    fail(d, "out of memory");
    return NULL;
  }
  size_t n = 0;
  for (;;) {
    if (atomic_load_explicit(&d->cancel, memory_order_relaxed)) {
      free(wide);
      atomic_store_explicit(&d->state, CTUI_WM_AUDIO_JOB_CANCELLED,
                            memory_order_release);
      return NULL;
    }
    if (ctui_wm_audio_source_reserve(s, n + ROUND) != 0) {
      free(wide);
      fail(d, errno == EFBIG ? "longer than it said, past the room kept"
                             : "out of disk space for the spool");
      return NULL;
    }
    sf_count_t got;
    if (wide) {
      got = sf_readf_float(sf, wide, ROUND);
      float *o = ctui_wm_audio_source_at(s, n);
      for (sf_count_t i = 0; i < got; i++) {
        o[2 * i] = wide[i * fc];
        o[2 * i + 1] = wide[i * fc + 1];
      }
    } else {
      got = sf_readf_float(sf, ctui_wm_audio_source_at(s, n), ROUND);
    }
    if (got <= 0) {
      break;
    }
    n += (size_t)got;
    ctui_wm_audio_source_publish(s, n);
    if (ctui_wm_audio_sums_feed(&d->sums, s) != 0) {
      free(wide);
      fail(d, "out of memory");
      return NULL;
    }
  }
  free(wide);
  if (sf_error(sf) != SF_ERR_NO_ERROR) {
    fail(d, sf_strerror(sf));
    return NULL;
  }
  if (ctui_wm_audio_sums_finish(&d->sums, s) != 0) {
    fail(d, "out of memory");
    return NULL;
  }
  ctui_wm_audio_source_finish(s);
  atomic_store_explicit(&d->state, CTUI_WM_AUDIO_JOB_DONE,
                        memory_order_release);
  return NULL;
}

static void *recover_work(void *arg) {
  CTUI_WM_AUDIO_DECODE *d = arg;
  CTUI_WM_AUDIO_SOURCE *s = &d->src;
  for (size_t n = 0; n < d->total;) {
    if (atomic_load_explicit(&d->cancel, memory_order_relaxed)) {
      atomic_store_explicit(&d->state, CTUI_WM_AUDIO_JOB_CANCELLED,
                            memory_order_release);
      return NULL;
    }
    n = d->total - n < ROUND ? d->total : n + ROUND;
    ctui_wm_audio_source_publish(s, n);
    if (ctui_wm_audio_sums_feed(&d->sums, s) != 0) {
      fail(d, "out of memory");
      return NULL;
    }
  }
  if (ctui_wm_audio_sums_finish(&d->sums, s) != 0) {
    fail(d, "out of memory");
    return NULL;
  }
  atomic_store_explicit(&d->state, CTUI_WM_AUDIO_JOB_DONE,
                        memory_order_release);
  return NULL;
}

int ctui_wm_audio_decode_recover(CTUI_WM_AUDIO_DECODE *d, const char *side,
                                 char *err, size_t cap) {
  memset(d, 0, sizeof *d);
  if (ctui_wm_audio_source_open(&d->src, side) != 0) {
    snprintf(err, cap, "can't read it back");
    return -1;
  }
  if (ctui_wm_audio_source_adopt(&d->src) != 0) {
    snprintf(err, cap, "can't take it over: %s", strerror(errno));
    ctui_wm_audio_source_close(&d->src, 0);
    return -1;
  }
  d->total = ctui_wm_audio_source_frames(&d->src);
  d->file_channels = d->src.channels;
  snprintf(d->format, sizeof d->format, "recovered recording");
  if (ctui_wm_audio_sums_init(&d->sums, d->src.rate, d->src.channels) != 0) {
    snprintf(err, cap, "out of memory");
    ctui_wm_audio_source_close(&d->src, 0);
    return -1;
  }
  ctui_wm_audio_source_publish(&d->src, 0);
  if (pthread_create(&d->th, NULL, recover_work, d) != 0) {
    snprintf(err, cap, "can't start a thread");
    ctui_wm_audio_sums_free(&d->sums);
    ctui_wm_audio_source_close(&d->src, 0);
    return -1;
  }
  d->started = 1;
  return 0;
}

int ctui_wm_audio_decode_start(CTUI_WM_AUDIO_DECODE *d, const char *path,
                               const char *dir, char *err, size_t cap) {
  if (open_file(d, path, dir, err, cap) != 0) {
    return -1;
  }
  if (pthread_create(&d->th, NULL, work, d) != 0) {
    snprintf(err, cap, "can't start a thread");
    sf_close(d->sf);
    d->sf = NULL;
    ctui_wm_audio_sums_free(&d->sums);
    ctui_wm_audio_source_close(&d->src, 1);
    return -1;
  }
  d->started = 1;
  return 0;
}

int ctui_wm_audio_decode_run(CTUI_WM_AUDIO_DECODE *d, const char *path,
                             const char *dir, char *err, size_t cap) {
  if (open_file(d, path, dir, err, cap) != 0) {
    return -1;
  }
  work(d);
  sf_close(d->sf);
  d->sf = NULL;
  if (ctui_wm_audio_decode_state(d) != CTUI_WM_AUDIO_JOB_DONE) {
    snprintf(err, cap, "%s", d->err);
    return -1;
  }
  return 0;
}

void ctui_wm_audio_decode_join(CTUI_WM_AUDIO_DECODE *d, int cancel) {
  if (d->started) {
    if (cancel) {
      atomic_store_explicit(&d->cancel, 1, memory_order_relaxed);
    }
    pthread_join(d->th, NULL);
    d->started = 0;
  }
  if (d->sf) {
    sf_close(d->sf);
    d->sf = NULL;
  }
}
