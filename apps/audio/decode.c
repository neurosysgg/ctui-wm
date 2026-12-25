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

static void fail(CTUI_WM_AUDIO_DECODE *decode, const char *what) {
  snprintf(decode->err, sizeof decode->err, "%s", what);
  atomic_store_explicit(&decode->state, CTUI_WM_AUDIO_JOB_FAILED,
                        memory_order_release);
}

/* "FLAC, Signed 24 bit PCM": libsndfile's names for the container (its
 * extension, upper-cased) and the sample format */
static void format_name(SNDFILE *sound, int format, char *out, size_t cap) {
  SF_FORMAT_INFO major = {.format = format & SF_FORMAT_TYPEMASK};
  SF_FORMAT_INFO sub = {.format = format & SF_FORMAT_SUBMASK};
  int has_major =
      sf_command(sound, SFC_GET_FORMAT_INFO, &major, sizeof major) == 0;
  int has_sub = sf_command(sound, SFC_GET_FORMAT_INFO, &sub, sizeof sub) == 0;

  snprintf(out, cap, "%s, %s",
           has_major && major.extension ? major.extension : "?",
           has_sub && sub.name ? sub.name : "?");
  for (char *cur = out; *cur && *cur != ','; cur++) {
    *cur = (char)(*cur >= 'a' && *cur <= 'z' ? *cur - 32 : *cur);
  }
}

static int open_file(CTUI_WM_AUDIO_DECODE *decode, const char *path,
                     const char *dir, char *err, size_t cap) {
  memset(decode, 0, sizeof *decode);
  SF_INFO info = {0};
  SNDFILE *sound = sf_open(path, SFM_READ, &info);

  if (!sound) {
    snprintf(err, cap, "%s", sf_strerror(NULL));
    return -1;
  }

  if (info.channels < 1 || info.samplerate <= 0) {
    snprintf(err, cap, "no audio in it");
    sf_close(sound);
    return -1;
  }

  decode->file_channels = info.channels;
  int ch = info.channels > 2 ? 2 : info.channels;

  decode->total = info.frames > 0 && info.frames < (sf_count_t)1 << 40
                      ? (size_t)info.frames
                      : 0;
  format_name(sound, info.format, decode->format, sizeof decode->format);
  /* the room: the frames it says it has (plus slack: some codecs miscount),
   * or the default for a stream of unknown length */
  size_t room = decode->total ? decode->total + decode->total / 16 + 65536 : 0;

  if (ctui_wm_audio_source_create(&decode->src, dir, info.samplerate, ch, path,
                                  room) != 0) {
    snprintf(err, cap, "can't make a spool file in %s: %s", dir,
             strerror(errno));
    sf_close(sound);
    return -1;
  }

  if (ctui_wm_audio_sums_init(&decode->sums, info.samplerate, ch) != 0) {
    snprintf(err, cap, "out of memory");
    ctui_wm_audio_source_close(&decode->src, 1);
    sf_close(sound);

    return -1;
  }

  decode->sf = sound;
  return 0;
}

static void *work(void *arg) {
  CTUI_WM_AUDIO_DECODE *decode = arg;
  SNDFILE *sound = decode->sf;
  CTUI_WM_AUDIO_SOURCE *source = &decode->src;
  int file_ch = decode->file_channels;
  float *wide = file_ch > 2
                    ? malloc((size_t)ROUND * (size_t)file_ch * sizeof *wide)
                    : NULL;

  if (file_ch > 2 && !wide) {
    fail(decode, "out of memory");
    return NULL;
  }

  size_t len = 0;
  for (;;) {
    if (atomic_load_explicit(&decode->cancel, memory_order_relaxed)) {
      free(wide);
      atomic_store_explicit(&decode->state, CTUI_WM_AUDIO_JOB_CANCELLED,
                            memory_order_release);
      return NULL;
    }

    if (ctui_wm_audio_source_reserve(source, len + ROUND) != 0) {
      free(wide);
      fail(decode, errno == EFBIG ? "longer than it said, past the room kept"
                                  : "out of disk space for the spool");
      return NULL;
    }

    sf_count_t got;
    if (wide) {
      got = sf_readf_float(sound, wide, ROUND);
      float *samples_out = ctui_wm_audio_source_at(source, len);

      for (sf_count_t i = 0; i < got; i++) {
        samples_out[2 * i] = wide[i * file_ch];
        samples_out[2 * i + 1] = wide[i * file_ch + 1];
      }
    }

    else {
      got = sf_readf_float(sound, ctui_wm_audio_source_at(source, len), ROUND);
    }

    if (got <= 0) {
      break;
    }

    len += (size_t)got;
    ctui_wm_audio_source_publish(source, len);

    if (ctui_wm_audio_sums_feed(&decode->sums, source) != 0) {
      free(wide);
      fail(decode, "out of memory");
      return NULL;
    }
  }

  free(wide);
  if (sf_error(sound) != SF_ERR_NO_ERROR) {
    fail(decode, sf_strerror(sound));
    return NULL;
  }

  if (ctui_wm_audio_sums_finish(&decode->sums, source) != 0) {
    fail(decode, "out of memory");
    return NULL;
  }

  ctui_wm_audio_source_finish(source);
  atomic_store_explicit(&decode->state, CTUI_WM_AUDIO_JOB_DONE,
                        memory_order_release);
  return NULL;
}

static void *recover_work(void *arg) {
  CTUI_WM_AUDIO_DECODE *decode = arg;
  CTUI_WM_AUDIO_SOURCE *source = &decode->src;

  for (size_t len = 0; len < decode->total;) {
    if (atomic_load_explicit(&decode->cancel, memory_order_relaxed)) {
      atomic_store_explicit(&decode->state, CTUI_WM_AUDIO_JOB_CANCELLED,
                            memory_order_release);
      return NULL;
    }

    len = decode->total - len < ROUND ? decode->total : len + ROUND;
    ctui_wm_audio_source_publish(source, len);

    if (ctui_wm_audio_sums_feed(&decode->sums, source) != 0) {
      fail(decode, "out of memory");
      return NULL;
    }
  }

  if (ctui_wm_audio_sums_finish(&decode->sums, source) != 0) {
    fail(decode, "out of memory");
    return NULL;
  }

  atomic_store_explicit(&decode->state, CTUI_WM_AUDIO_JOB_DONE,
                        memory_order_release);
  return NULL;
}

int ctui_wm_audio_decode_recover(CTUI_WM_AUDIO_DECODE *decode, const char *side,
                                 char *err, size_t cap) {
  memset(decode, 0, sizeof *decode);
  if (ctui_wm_audio_source_open(&decode->src, side) != 0) {
    snprintf(err, cap, "can't read it back");
    return -1;
  }

  if (ctui_wm_audio_source_adopt(&decode->src) != 0) {
    snprintf(err, cap, "can't take it over: %s", strerror(errno));
    ctui_wm_audio_source_close(&decode->src, 0);
    return -1;
  }

  decode->total = ctui_wm_audio_source_frames(&decode->src);
  decode->file_channels = decode->src.channels;
  snprintf(decode->format, sizeof decode->format, "recovered recording");

  if (ctui_wm_audio_sums_init(&decode->sums, decode->src.rate,
                              decode->src.channels) != 0) {
    snprintf(err, cap, "out of memory");
    ctui_wm_audio_source_close(&decode->src, 0);
    return -1;
  }

  ctui_wm_audio_source_publish(&decode->src, 0);
  if (pthread_create(&decode->th, NULL, recover_work, decode) != 0) {
    snprintf(err, cap, "can't start a thread");
    ctui_wm_audio_sums_free(&decode->sums);
    ctui_wm_audio_source_close(&decode->src, 0);

    return -1;
  }

  decode->started = 1;
  return 0;
}

int ctui_wm_audio_decode_start(CTUI_WM_AUDIO_DECODE *decode, const char *path,
                               const char *dir, char *err, size_t cap) {
  if (open_file(decode, path, dir, err, cap) != 0) {
    return -1;
  }

  if (pthread_create(&decode->th, NULL, work, decode) != 0) {
    snprintf(err, cap, "can't start a thread");
    sf_close(decode->sf);
    decode->sf = NULL;
    ctui_wm_audio_sums_free(&decode->sums);
    ctui_wm_audio_source_close(&decode->src, 1);

    return -1;
  }

  decode->started = 1;
  return 0;
}

int ctui_wm_audio_decode_run(CTUI_WM_AUDIO_DECODE *decode, const char *path,
                             const char *dir, char *err, size_t cap) {
  if (open_file(decode, path, dir, err, cap) != 0) {
    return -1;
  }

  work(decode);
  sf_close(decode->sf);
  decode->sf = NULL;

  if (ctui_wm_audio_decode_state(decode) != CTUI_WM_AUDIO_JOB_DONE) {
    snprintf(err, cap, "%s", decode->err);
    return -1;
  }

  return 0;
}

void ctui_wm_audio_decode_join(CTUI_WM_AUDIO_DECODE *decode, int cancel) {
  if (decode->started) {
    if (cancel) {
      atomic_store_explicit(&decode->cancel, 1, memory_order_relaxed);
    }

    pthread_join(decode->th, NULL);
    decode->started = 0;
  }

  if (decode->sf) {
    sf_close(decode->sf);
    decode->sf = NULL;
  }
}
