/* vizbench: what the visualizer's frames cost, in CPU per second at its
 * frame rate, on a music-like signal.
 *
 * Runs the viz widget's own per-frame work (plugins/viz/vizview.c) the way
 * its timer does, as fast as it goes: the 1/fps of new samples in
 * (ctui_wm_viz_feed), a step (the spectrum/level/trace and ballistics),
 * then, as in kitty mode, the frame's image made at the widget's pixel
 * size (ctui_wm_viz_frame_image(): what the widget runs). The transmit itself
 * (base64/deflate or shm, the write, kitty decoding it) isn't in here: that's
 * the terminal's side, the same before and after a DSP change; memprobe's viz
 * scenario measures the whole thing. Frames that differ from the last are
 * counted: those are the ones that would be sent.
 *
 *   make tools/vizbench
 *   tools/vizbench [-m bars|meter|wave] [-W PX] [-H PX] [-f FPS] [-s SECS]
 *                  [-c KB]
 *
 * -c KB: before each frame, write KB of something else, as the rest of the
 * machine does in the 33 ms between two frames: 1024 evicts what L1/L2
 * held (the frame starts from L3), 65536 all of it (from RAM). Without
 * it every frame finds the last one's data hot, which real frames don't.
 *
 * Prints per frame: step, paint + compare, total (median of 7 runs), and
 * what that is at FPS: % of one core. Defaults: bars, 216x20 px (24 cells
 * of a 9 px font: DP-1's top bar), 30 fps, 60 s of audio per run. */
#define _DEFAULT_SOURCE

#include "vizview.h"
#include "widgets/runtime.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RATE 48000

/* vizview.c asks the zone what it negotiated; kitty, here */
int ctui_wm_zone_kitty(void) { return 1; }

static double now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

static unsigned int g_seed = 12345;
static float noise(void) {
  g_seed = g_seed * 1103515245u + 12345u;
  return (float)((g_seed >> 8) & 0xffff) / 32768.0f - 1.0f;
}

/* music-ish, changing every beat: a bass line, a wobbling melody, hi-hat
 * noise bursts, a chord swell -- so the bars move as with a song, not a
 * steady tone (which viz stops re-sending) */
static void music(float *s, size_t n) {
  static const double BASS[4] = {55.0, 65.4, 49.0, 73.4};
  double ph1 = 0, ph2 = 0, ph3 = 0;
  for (size_t i = 0; i < n; i++) {
    double t = (double)i / RATE;
    int beat = (int)(t * 2.0);           /* 120 bpm */
    double in_beat = fmod(t * 2.0, 1.0); /* 0..1 through the beat */
    double env = exp(-4.0 * in_beat);
    ph1 += 2 * M_PI * BASS[(beat / 4) % 4] / RATE;
    ph2 += 2 * M_PI * (440.0 + 110.0 * sin(t * 1.7) + 55.0 * (beat % 3)) / RATE;
    ph3 += 2 * M_PI * 1318.5 / RATE;
    double hat = fmod(t * 4.0, 1.0) < 0.08 ? 0.25 * noise() : 0.0;
    double swell = 0.15 * (0.5 + 0.5 * sin(t * 0.4)) * sin(ph3);
    s[i] = (float)(0.45 * env * sin(ph1) + 0.25 * sin(ph2) + hat + swell);
  }
}

static int cmp(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return x < y ? -1 : x > y;
}

int main(int argc, char **argv) {
  const char *mode = "bars";
  int pw = 216, ph = 20, fps = 30, secs = 60, evict_kb = 0;
  for (int i = 1; i + 1 < argc; i += 2) {
    if (!strcmp(argv[i], "-m")) {
      mode = argv[i + 1];
    } else if (!strcmp(argv[i], "-W")) {
      pw = atoi(argv[i + 1]);
    } else if (!strcmp(argv[i], "-H")) {
      ph = atoi(argv[i + 1]);
    } else if (!strcmp(argv[i], "-f")) {
      fps = atoi(argv[i + 1]);
    } else if (!strcmp(argv[i], "-s")) {
      secs = atoi(argv[i + 1]);
    } else if (!strcmp(argv[i], "-c")) {
      evict_kb = atoi(argv[i + 1]);
    } else {
      fprintf(stderr,
              "usage: %s [-m bars|meter|wave] [-W PX] [-H PX] [-f FPS] "
              "[-s SECS] [-c KB]\n",
              argv[0]);
      return 2;
    }
  }
  if (pw < 1 || ph < 1 || fps < 1 || secs < 1) {
    fprintf(stderr, "vizbench: sizes, fps and secs must be positive\n");
    return 2;
  }
  size_t per = (size_t)(RATE / fps), frames = (size_t)secs * (size_t)fps;
  float *audio = malloc(per * frames * sizeof(float));
  music(audio, per * frames);

  size_t evict_n = (size_t)(evict_kb > 0 ? evict_kb : 0) * 1024;
  volatile unsigned char *evict = evict_n ? calloc(1, evict_n) : NULL;
  static CTUI_WM_VIZ v;
  double step_ns[7], paint_ns[7];
  size_t changed = 0;
  int n_bars = 1;
  for (int run = 0; run < 7; run++) {
    ctui_wm_viz_release(&v);
    ctui_wm_viz_init(&v);
    v.mode = !strcmp(mode, "meter")  ? CTUI_WM_VIZ_METER
             : !strcmp(mode, "wave") ? CTUI_WM_VIZ_WAVE
                                     : CTUI_WM_VIZ_BARS;
    v.capturing = 1;
    n_bars = ctui_wm_viz_bars_px(&v, pw);
    n_bars = n_bars < 1                      ? 1
             : n_bars > CTUI_WM_VIZ_MAX_BARS ? CTUI_WM_VIZ_MAX_BARS
                                             : n_bars;
    double t_step = 0, t_paint = 0;
    changed = 0;
    for (size_t f = 0; f < frames; f++) {
      /* untimed; a read-modify-write per cache line: memset() of this
       * much goes non-temporal (past the caches) and would evict nothing */
      for (size_t i = 0; i < evict_n; i += 64) {
        evict[i]++;
      }
      double t0 = now_ns();
      ctui_wm_viz_feed(&v, audio + f * per, per, RATE);
      ctui_wm_viz_step(&v, 1.0f / (float)fps, n_bars);
      double t1 = now_ns();
      changed += (size_t)ctui_wm_viz_frame_image(&v, NULL, pw, ph);
      t_paint += now_ns() - t1;
      t_step += t1 - t0;
    }
    step_ns[run] = t_step / (double)frames;
    paint_ns[run] = t_paint / (double)frames;
  }
  qsort(step_ns, 7, sizeof(double), cmp);
  qsort(paint_ns, 7, sizeof(double), cmp);
  double total = step_ns[3] + paint_ns[3];
  printf(
      "%s%s %dx%d px, %d bars, %d fps: step %.2f us + paint/compare %.2f us = "
      "%.2f us/frame -> %.3f%% of a core; %zu of %zu frames changed\n",
      evict_kb ? (evict_kb >= 32768 ? "[cold] " : "[L3] ") : "", mode, pw, ph,
      v.mode == CTUI_WM_VIZ_BARS ? n_bars : 0, fps, step_ns[3] / 1e3,
      paint_ns[3] / 1e3, total / 1e3, total * fps / 1e9 * 100.0, changed,
      frames);
  free((void *)evict);
  ctui_wm_viz_release(&v);
  free(audio);
  return 0;
}
