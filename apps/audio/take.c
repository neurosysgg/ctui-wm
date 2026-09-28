/* ctui-audio recording: the spool as the ring, the meter */
#include "take.h"

#include <math.h>
#include <string.h>

static unsigned bits(float f) {
  unsigned u;
  memcpy(&u, &f, sizeof u);
  return u;
}

static float unbits(unsigned u) {
  float f;
  memcpy(&f, &u, sizeof f);
  return f;
}

void ctui_wm_audio_take_init(CTUI_WM_AUDIO_TAKE *t, CTUI_WM_AUDIO_SOURCE *s,
                             int channels) {
  memset(t, 0, sizeof *t);
  t->s = s;
  t->channels = s              ? s->channels
                : channels < 1 ? 1
                : channels > 2 ? 2
                               : channels;
  atomic_store(&t->ready, s ? ctui_wm_audio_source_frames(s) : 0);
}

static void meter(CTUI_WM_AUDIO_TAKE *t, const float *x, size_t n) {
  int ch = t->channels;
  for (int c = 0; c < ch; c++) {
    float pk = 0;
    double sq = 0;
    for (size_t i = 0; i < n; i++) {
      float v = x[i * (size_t)ch + (size_t)c];
      float a = fabsf(v);
      pk = a > pk ? a : pk;
      sq += (double)v * v;
    }
    /* the UI only ever resets it: a peak lost to that race is one buffer's */
    float held =
        unbits(atomic_load_explicit(&t->peak[c], memory_order_relaxed));
    if (pk > held) {
      atomic_store_explicit(&t->peak[c], bits(pk), memory_order_relaxed);
    }
    float rms = n ? (float)sqrt(sq / (double)n) : 0;
    atomic_store_explicit(&t->rms[c], bits(rms), memory_order_relaxed);
  }
}

size_t ctui_wm_audio_take_write(CTUI_WM_AUDIO_TAKE *t, const float *x,
                                size_t n) {
  meter(t, x, n);
  if (!t->s) {
    return 0;
  }
  size_t w = ctui_wm_audio_source_frames(t->s); /* only this thread moves it */
  size_t ready = atomic_load_explicit(&t->ready, memory_order_acquire);
  size_t fit = ready > w ? ready - w : 0;
  fit = fit < n ? fit : n;
  if (fit) {
    memcpy(ctui_wm_audio_source_at(t->s, w), x,
           fit * (size_t)t->channels * sizeof *x);
    ctui_wm_audio_source_publish(t->s, w + fit);
  }
  if (fit < n) {
    atomic_fetch_add_explicit(&t->dropped, n - fit, memory_order_relaxed);
    atomic_fetch_add_explicit(&t->drops, 1, memory_order_relaxed);
  }
  return fit;
}

int ctui_wm_audio_take_prepare(CTUI_WM_AUDIO_TAKE *t, size_t ahead) {
  if (!t->s) {
    return 0;
  }
  size_t w = ctui_wm_audio_source_frames(t->s);
  size_t ready = atomic_load_explicit(&t->ready, memory_order_relaxed);
  if (ready >= w + ahead / 2) {
    return 0;
  }
  size_t want = w + ahead;
  if (want > t->s->map_frames) {
    want = t->s->map_frames;
  }
  if (want <= ready || ctui_wm_audio_source_prefault(t->s, ready, want) != 0) {
    return -1;
  }
  atomic_store_explicit(&t->ready, want, memory_order_release);
  return 0;
}

void ctui_wm_audio_take_meter(CTUI_WM_AUDIO_TAKE *t, float peak[2],
                              float rms[2]) {
  for (int c = 0; c < t->channels; c++) {
    peak[c] = unbits(atomic_exchange(&t->peak[c], 0));
    rms[c] = unbits(atomic_load(&t->rms[c]));
  }
  if (t->channels == 1) { /* mono: the same on both */
    peak[1] = peak[0];
    rms[1] = rms[0];
  }
}
