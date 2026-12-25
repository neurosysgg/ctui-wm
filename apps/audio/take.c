/* ctui-audio recording: the spool as the ring, the meter */
#include "take.h"

#include <math.h>
#include <string.h>

static unsigned bits(float frac) {
  unsigned raw;
  memcpy(&raw, &frac, sizeof raw);
  return raw;
}

static float unbits(unsigned raw) {
  float frac;
  memcpy(&frac, &raw, sizeof frac);
  return frac;
}

void ctui_wm_audio_take_init(CTUI_WM_AUDIO_TAKE *take,
                             CTUI_WM_AUDIO_SOURCE *source, int channels) {
  memset(take, 0, sizeof *take);
  take->s = source;
  take->channels = source         ? source->channels
                   : channels < 1 ? 1
                   : channels > 2 ? 2
                                  : channels;
  atomic_store(&take->ready, source ? ctui_wm_audio_source_frames(source) : 0);
}

static void meter(CTUI_WM_AUDIO_TAKE *take, const float *x, size_t count) {
  int ch = take->channels;
  for (int c = 0; c < ch; c++) {
    float peak = 0;
    double sum_sq = 0;

    for (size_t i = 0; i < count; i++) {
      float value = x[i * (size_t)ch + (size_t)c];
      float level = fabsf(value);

      peak = level > peak ? level : peak;
      sum_sq += (double)value * value;
    }

    /* the UI only ever resets it: a peak lost to that race is one buffer's */
    float held =
        unbits(atomic_load_explicit(&take->peak[c], memory_order_relaxed));
    if (peak > held) {
      atomic_store_explicit(&take->peak[c], bits(peak), memory_order_relaxed);
    }

    float rms = count ? (float)sqrt(sum_sq / (double)count) : 0;
    atomic_store_explicit(&take->rms[c], bits(rms), memory_order_relaxed);
  }
}

size_t ctui_wm_audio_take_write(CTUI_WM_AUDIO_TAKE *take, const float *x,
                                size_t count) {
  meter(take, x, count);
  if (!take->s) {
    return 0;
  }

  size_t w =
      ctui_wm_audio_source_frames(take->s); /* only this thread moves it */
  size_t ready = atomic_load_explicit(&take->ready, memory_order_acquire);
  size_t fit = ready > w ? ready - w : 0;

  fit = fit < count ? fit : count;
  if (fit) {
    memcpy(ctui_wm_audio_source_at(take->s, w), x,
           fit * (size_t)take->channels * sizeof *x);
    ctui_wm_audio_source_publish(take->s, w + fit);
  }

  if (fit < count) {
    atomic_fetch_add_explicit(&take->dropped, count - fit,
                              memory_order_relaxed);
    atomic_fetch_add_explicit(&take->drops, 1, memory_order_relaxed);
  }

  return fit;
}

int ctui_wm_audio_take_prepare(CTUI_WM_AUDIO_TAKE *take, size_t ahead) {
  if (!take->s) {
    return 0;
  }

  size_t w = ctui_wm_audio_source_frames(take->s);
  size_t ready = atomic_load_explicit(&take->ready, memory_order_relaxed);

  if (ready >= w + ahead / 2) {
    return 0;
  }

  size_t want = w + ahead;
  if (want > take->s->map_frames) {
    want = take->s->map_frames;
  }

  if (want <= ready ||
      ctui_wm_audio_source_prefault(take->s, ready, want) != 0) {
    return -1;
  }

  atomic_store_explicit(&take->ready, want, memory_order_release);
  return 0;
}

void ctui_wm_audio_take_meter(CTUI_WM_AUDIO_TAKE *take, float peak[2],
                              float rms[2]) {
  for (int c = 0; c < take->channels; c++) {
    peak[c] = unbits(atomic_exchange(&take->peak[c], 0));
    rms[c] = unbits(atomic_load(&take->rms[c]));
  }

  if (take->channels == 1) {
    /* mono: the same on both */
    peak[1] = peak[0];
    rms[1] = rms[0];
  }
}
