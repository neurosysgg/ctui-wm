/* clock_gettime() is POSIX, not C11; memfd_create() is Linux's (glibc
 * and musl alike behind _GNU_SOURCE) */
#define _GNU_SOURCE

#include "vizview.h"

#include "analysis/analyze.h"
#include "analysis/ballistics.h"
#include "widgets/runtime.h"

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

/* the kitty image ids this plugin uses (widgets/art.c and backdrop.c
 * have their own ranges) */
#define VIZ_FIRST_ID 0x7B0000u

/* how the shown values follow the measured ones, in seconds (and dB/s) */
#define BARS_ATTACK 0.015f
#define BARS_RELEASE 0.25f
#define METER_ATTACK 0.04f
#define METER_RELEASE 0.3f
#define PEAK_HOLD 0.7f
#define PEAK_FALL 30.0f
#define WAVE_FADE 0.12f
/* the waveform's gain follows its loudness: fast up, slow down */
#define WAVE_GAIN_ATTACK 0.05f
#define WAVE_GAIN_RELEASE 1.5f

/* below this a value counts as gone (dB over the floor, trace units) */
#define SHOWN_DB 0.5f
#define SHOWN_TRACE 0.002f

void ctui_wm_viz_init(CTUI_WM_VIZ *v) {
  memset(v, 0, sizeof *v);
  v->mode = CTUI_WM_VIZ_BARS;
  v->fps = 30;
  v->floor_db = UDSP_DBFS_FLOOR;
  v->top_db = 0.0f;
  static const unsigned char low[3] = {0x3d, 0x8e, 0xd6},
                             high[3] = {0xd0, 0x5c, 0xc0};
  memcpy(v->low, low, 3);
  memcpy(v->high, high, 3);
  v->bar_px = 3;
  v->gap_px = 1;
  v->peaks = 1;
  v->bg = CTUI_COLOR_DEFAULT;
  v->well = 1;
  for (int i = 0; i < CTUI_WM_VIZ_MAX_BARS; i++) {
    v->level[i] = v->peak[i] = UDSP_DBFS_FLOOR;
  }
  /* kitty's image ids are the terminal's: the process's to hand out */
  static unsigned int next_id = VIZ_FIRST_ID;
  v->image_id = next_id++;
}

#define RING_BYTES (CTUI_WM_VIZ_N * sizeof(float))

/* v->ring: one memfd mapped twice, back to back, where RING_BYTES is whole
 * pages; else a plain 2x buffer. 0, or -1 without memory */
static int ring_make(CTUI_WM_VIZ *v) {
  long page = sysconf(_SC_PAGESIZE);
  if (page > 0 && RING_BYTES % (size_t)page == 0) {
    int fd = memfd_create("ctui-wm-viz", MFD_CLOEXEC);
    void *base = MAP_FAILED;
    if (fd >= 0 && ftruncate(fd, (off_t)RING_BYTES) == 0) {
      base = mmap(NULL, 2 * RING_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS,
                  -1, 0);
    }
    if (base != MAP_FAILED &&
        mmap(base, RING_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED,
             fd, 0) != MAP_FAILED &&
        mmap((char *)base + RING_BYTES, RING_BYTES, PROT_READ | PROT_WRITE,
             MAP_SHARED | MAP_FIXED, fd, 0) != MAP_FAILED) {
      close(fd);
      v->ring = base;
      v->ring_mapped = 1;
      return 0;
    }
    if (base != MAP_FAILED) {
      munmap(base, 2 * RING_BYTES);
    }
    if (fd >= 0) {
      close(fd);
    }
  }
  v->ring = aligned_alloc(64, 2 * RING_BYTES);
  if (!v->ring) {
    return -1;
  }
  memset(v->ring, 0, 2 * RING_BYTES);
  v->ring_mapped = 0;
  return 0;
}

/* n (<= CTUI_WM_VIZ_N) samples into ring's half at pos, wrapping */
static void ring_put(float *half, int pos, const float *s, size_t n) {
  size_t first = (size_t)(CTUI_WM_VIZ_N - pos);
  first = first < n ? first : n;
  memcpy(half + pos, s, first * sizeof(float));
  memcpy(half, s + first, (n - first) * sizeof(float));
}

void ctui_wm_viz_feed(CTUI_WM_VIZ *v, const float *s, size_t n, int rate) {
  if (!v->ring && ring_make(v) < 0) {
    return;
  }
  if (rate != v->rate) {
    /* mapped, the halves are one: clearing the first clears both */
    memset(v->ring, 0, v->ring_mapped ? RING_BYTES : 2 * RING_BYTES);
    v->rate = rate;
  }
  if (!v->heard && udsp_analyze_dbfs(udsp_analyze_peak(s, n)) > v->floor_db) {
    v->heard = 1;
  }
  if (n > CTUI_WM_VIZ_N) {
    s += n - CTUI_WM_VIZ_N;
    n = CTUI_WM_VIZ_N;
  }
  if (v->ring_mapped) {
    /* past the end lands in the mirror: the start of the same memory */
    memcpy(v->ring + v->pos, s, n * sizeof(float));
  } else {
    ring_put(v->ring, v->pos, s, n);
    ring_put(v->ring + CTUI_WM_VIZ_N, v->pos, s, n);
  }
  v->pos = (int)(((size_t)v->pos + n) % CTUI_WM_VIZ_N);
}

int ctui_wm_viz_live(CTUI_WM_VIZ *v, int shown) {
  int heard = v->heard && v->capturing;
  v->heard = 0;
  return shown || heard;
}

int ctui_wm_viz_bars_px(const CTUI_WM_VIZ *v, int px_w) {
  int n = (px_w + v->gap_px) / (v->bar_px + v->gap_px);
  return n < 1 ? 1 : n > CTUI_WM_VIZ_MAX_BARS ? CTUI_WM_VIZ_MAX_BARS : n;
}

/* the last CTUI_WM_VIZ_N samples, oldest first */
static const float *tail(const CTUI_WM_VIZ *v) { return v->ring + v->pos; }

static int step_bars(CTUI_WM_VIZ *v, float dt, int n) {
  float target[CTUI_WM_VIZ_MAX_BARS] = {0};
  if (n != v->n_bars) {
    for (int i = 0; i < CTUI_WM_VIZ_MAX_BARS; i++) {
      v->level[i] = v->peak[i] = UDSP_DBFS_FLOOR;
      v->age[i] = 0.0f;
    }
    v->n_bars = n;
  }
  if (v->capturing && v->rate > 0) {
    if (v->plan.n != CTUI_WM_VIZ_N || v->plan.sample_rate != v->rate ||
        v->plan.n_bars != n) {
      udsp_spectrum_plan(&v->plan, CTUI_WM_VIZ_N, v->rate, n);
    }
    udsp_spectrum_bars_planned(&v->plan, tail(v), v->scratch, target);
  } else {
    for (int i = 0; i < n; i++) {
      target[i] = UDSP_DBFS_FLOOR;
    }
  }
  udsp_ballistics(v->level, target, (size_t)n, dt, BARS_ATTACK, BARS_RELEASE);
  udsp_peak_hold(v->peak, v->age, v->level, (size_t)n, dt, PEAK_HOLD,
                 PEAK_FALL);
  for (int i = 0; i < n; i++) {
    if (v->peak[i] > UDSP_DBFS_FLOOR + SHOWN_DB) {
      return 1;
    }
  }
  return 0;
}

/* level[0]: RMS, level[1]: peak, both dBFS over the last frame's samples;
 * peak[0] holds level[1] */
static int step_meter(CTUI_WM_VIZ *v, float dt) {
  float target[2] = {UDSP_DBFS_FLOOR, UDSP_DBFS_FLOOR};
  if (v->capturing && v->rate > 0) {
    int n = v->rate / (v->fps > 0 ? v->fps : 30);
    n = n < 256 ? 256 : n > CTUI_WM_VIZ_N ? CTUI_WM_VIZ_N : n;
    const float *last = tail(v) + CTUI_WM_VIZ_N - n;
    target[0] = udsp_analyze_dbfs(udsp_analyze_rms(last, (size_t)n));
    target[1] = udsp_analyze_dbfs(udsp_analyze_peak(last, (size_t)n));
  }
  udsp_ballistics(v->level, target, 2, dt, METER_ATTACK, METER_RELEASE);
  udsp_peak_hold(v->peak, v->age, &v->level[1], 1, dt, PEAK_HOLD, PEAK_FALL);
  v->n_bars = 1;
  return v->level[0] > UDSP_DBFS_FLOOR + SHOWN_DB ||
         v->peak[0] > UDSP_DBFS_FLOOR + SHOWN_DB;
}

/* trace: the triggered scope, scaled by a gain following its loudness
 * (level[0] is that loudness, linear) */
static int step_wave(CTUI_WM_VIZ *v, float dt) {
  float target[UDSP_SCOPE_POINTS] = {0};
  float loud = 0.0f;
  if (v->capturing && v->rate > 0) {
    udsp_scope_extract(tail(v), CTUI_WM_VIZ_N, target);
    loud = udsp_analyze_peak(target, UDSP_SCOPE_POINTS);
  }
  udsp_ballistics(&v->level[0], &loud, 1, dt, WAVE_GAIN_ATTACK,
                  WAVE_GAIN_RELEASE);
  float gain = 0.9f / (v->level[0] > 0.1f ? v->level[0] : 0.1f);
  for (int i = 0; i < UDSP_SCOPE_POINTS; i++) {
    target[i] *= gain;
    target[i] = target[i] > 1.0f ? 1.0f : target[i] < -1.0f ? -1.0f : target[i];
  }
  float fade = v->capturing ? 0.0f : WAVE_FADE;
  udsp_ballistics(v->trace, target, UDSP_SCOPE_POINTS, dt, fade, fade);
  for (int i = 0; i < UDSP_SCOPE_POINTS; i++) {
    if (fabsf(v->trace[i]) > SHOWN_TRACE) {
      return 1;
    }
  }
  return 0;
}

int ctui_wm_viz_step(CTUI_WM_VIZ *v, float dt, int n_bars) {
  switch (v->mode) {
  case CTUI_WM_VIZ_METER:
    return step_meter(v, dt);
  case CTUI_WM_VIZ_WAVE:
    return step_wave(v, dt);
  default:
    return step_bars(v, dt, n_bars);
  }
}

/* --- drawing, shared --- */

/* 0..1: where db sits between the floor and the top */
static float frac(const CTUI_WM_VIZ *v, float db) {
  float f = (db - v->floor_db) / (v->top_db - v->floor_db);
  return f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
}

static void gradient(const CTUI_WM_VIZ *v, float t, unsigned char rgb[3]) {
  t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
  for (int i = 0; i < 3; i++) {
    rgb[i] = (unsigned char)(v->low[i] + (v->high[i] - v->low[i]) * t + 0.5f);
  }
}

/* the trace at x of w (linear between its points) */
static float trace_at(const CTUI_WM_VIZ *v, int x, int w) {
  float p = w > 1 ? (float)x * (UDSP_SCOPE_POINTS - 1) / (float)(w - 1) : 0;
  int i = (int)p;
  if (i >= UDSP_SCOPE_POINTS - 1) {
    return v->trace[UDSP_SCOPE_POINTS - 1];
  }
  float t = p - (float)i;
  return v->trace[i] * (1.0f - t) + v->trace[i + 1] * t;
}

/* --- kitty: pixels --- */

static void px(unsigned char *rgba, int w, int x, int y,
               const unsigned char rgb[3]) {
  unsigned char *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
  p[0] = rgb[0];
  p[1] = rgb[1];
  p[2] = rgb[2];
  p[3] = 255;
}

/* the peak marks: the top colour, halfway to white */
static void peak_rgb(const CTUI_WM_VIZ *v, unsigned char rgb[3]) {
  for (int i = 0; i < 3; i++) {
    rgb[i] = (unsigned char)((v->high[i] + 255) / 2);
  }
}

/* 32-bit pixels, as many as the target's vector registers hold: 8 with
 * AVX2, 4 with SSE2/NEON (GCC vector extensions; one without them) */
#if defined(__GNUC__)
#if defined(__AVX2__)
#define PX_LANES 8
#else
#define PX_LANES 4
#endif
typedef int32_t PXV __attribute__((vector_size(PX_LANES * 4)));
#else
#define PX_LANES 1
typedef int32_t PXV;
#endif

static int32_t pack(const unsigned char rgb[3]) {
  unsigned char p[4] = {rgb[0], rgb[1], rgb[2], 255};
  int32_t v;
  memcpy(&v, p, 4);
  return v;
}

/* the tables for w x h and the bar layout: geo = [h] row colours, [w] the
 * bar each pixel column shows (-1: a gap), then [w] tops and [w] peak
 * marks, filled per frame. 0 if they stand, 1 if made anew, -1 without
 * memory */
static int bars_geometry(CTUI_WM_VIZ *v, int w, int h, int n) {
  if (v->geo && v->geo_w == w && v->geo_h == h && v->geo_n == n &&
      v->geo_bar == v->bar_px && v->geo_gap == v->gap_px &&
      !memcmp(v->geo_low, v->low, 3) && !memcmp(v->geo_high, v->high, 3)) {
    return 0;
  }
  v->painted = 0;
  /* each [w] run padded to whole vectors: the loads past w read padding */
  size_t wp = ((size_t)w + PX_LANES - 1) / PX_LANES * PX_LANES;
  int *geo = realloc(v->geo, ((size_t)h + 3 * wp) * sizeof(int));
  if (!geo) {
    return -1;
  }
  v->geo = geo;
  v->geo_w = w, v->geo_h = h, v->geo_n = n;
  v->geo_bar = v->bar_px, v->geo_gap = v->gap_px;
  memcpy(v->geo_low, v->low, 3);
  memcpy(v->geo_high, v->high, 3);
  for (int y = 0; y < h; y++) {
    unsigned char col[3];
    gradient(v, (float)(h - 1 - y) / (float)(h > 1 ? h - 1 : 1), col);
    geo[y] = pack(col);
  }
  int *bar = geo + h;
  int stride = v->bar_px + v->gap_px;
  int x0 = (w - (n * stride - v->gap_px)) / 2; /* centred */
  for (size_t x = 0; x < wp; x++) {
    int rel = (int)x - x0;
    int b = rel >= 0 ? rel / stride : -1;
    bar[x] = (int)x < w && b >= 0 && b < n && rel % stride < v->bar_px ? b : -1;
  }
  return 1;
}

/* each pixel row a select per pixel -- lit (row >= its bar's top): the
 * row's colour; its bar's peak mark: the mark's; else transparent -- over
 * whole vectors of pixels, the colours and the column-to-bar map worked
 * out once per size (bars_geometry()): no branches, every pixel written
 * once, nothing cleared first. only_changed: not at all when the tops and
 * marks are the ones rgba already shows (v->painted). 1 if it painted */
static int paint_bars(CTUI_WM_VIZ *v, unsigned char *rgba, int w, int h,
                      int only_changed) {
  int n = v->n_bars > 0 ? v->n_bars : 1;
  if (bars_geometry(v, w, h, n) < 0) {
    memset(rgba, 0, (size_t)w * (size_t)h * 4);
    v->painted = 0;
    return 1;
  }
  int btop[CTUI_WM_VIZ_MAX_BARS], bmark[CTUI_WM_VIZ_MAX_BARS];
  for (int b = 0; b < n; b++) {
    btop[b] = h - (int)(frac(v, v->level[b]) * (float)h + 0.5f);
    int py = h - 1 - (int)(frac(v, v->peak[b]) * (float)(h - 1) + 0.5f);
    bmark[b] = v->peaks && v->peak[b] > v->floor_db + SHOWN_DB && py < btop[b]
                   ? py
                   : -1;
  }
  size_t nb = (size_t)n * sizeof(int);
  if (only_changed && v->painted && !memcmp(btop, v->btop, nb) &&
      !memcmp(bmark, v->bmark, nb)) {
    return 0;
  }
  memcpy(v->btop, btop, nb);
  memcpy(v->bmark, bmark, nb);
  v->painted = 1;

  size_t wp = ((size_t)w + PX_LANES - 1) / PX_LANES * PX_LANES;
  const int *rowcol = v->geo, *bar = v->geo + h;
  int *top = v->geo + h + wp, *mark = top + wp;
  for (size_t x = 0; x < wp; x++) {
    top[x] = bar[x] < 0 ? INT_MAX : btop[bar[x]];
    mark[x] = bar[x] < 0 ? -1 : bmark[bar[x]];
  }
  unsigned char pkc[3];
  peak_rgb(v, pkc);
  int32_t pk = pack(pkc);
#if PX_LANES > 1
  size_t full = (size_t)w / PX_LANES * PX_LANES;
#else
  size_t full = 0; /* the masks below need all-ones compares: vectors only */
#endif
  for (int y = 0; y < h; y++) {
    unsigned char *row = rgba + (size_t)y * (size_t)w * 4;
#if PX_LANES > 1
    PXV yy = (PXV){0} + y, col = (PXV){0} + rowcol[y], pkv = (PXV){0} + pk;
    for (size_t x = 0; x < full; x += PX_LANES) {
      PXV t, m;
      memcpy(&t, top + x, sizeof t);
      memcpy(&m, mark + x, sizeof m);
      /* a mark sits above its bar's top, so the two never both hold */
      PXV out = ((yy >= t) & col) | ((yy == m) & pkv);
      memcpy(row + x * 4, &out, sizeof out);
    }
#endif
    for (size_t x = full; x < (size_t)w; x++) {
      int32_t out = y >= top[x] ? rowcol[y] : y == mark[x] ? pk : 0;
      memcpy(row + x * 4, &out, 4);
    }
  }
  return 1;
}

/* the first row, then copies of it */
static void paint_meter(const CTUI_WM_VIZ *v, unsigned char *rgba, int w,
                        int h) {
  int fill = (int)(frac(v, v->level[0]) * (float)w + 0.5f);
  fill = fill > w ? w : fill;
  unsigned char col[3], pk[3];
  for (int x = 0; x < fill; x++) {
    gradient(v, (float)x / (float)(w > 1 ? w - 1 : 1), col);
    px(rgba, w, x, 0, col);
  }
  if (v->peaks && v->peak[0] > v->floor_db + SHOWN_DB) {
    peak_rgb(v, pk);
    int x = (int)(frac(v, v->peak[0]) * (float)(w - 1) + 0.5f);
    for (int dx = x - 1; dx <= x; dx++) {
      if (dx >= 0) {
        px(rgba, w, dx, 0, pk);
      }
    }
  }
  for (int y = 1; y < h; y++) {
    memcpy(rgba + (size_t)y * (size_t)w * 4, rgba, (size_t)w * 4);
  }
}

static void paint_wave(const CTUI_WM_VIZ *v, unsigned char *rgba, int w,
                       int h) {
  float mid = (float)(h - 1) / 2.0f;
  int prev = -1;
  unsigned char col[3];
  for (int x = 0; x < w; x++) {
    float s = trace_at(v, x, w);
    int y = (int)(mid - s * mid + 0.5f);
    int y0 = prev < 0 ? y : prev < y ? prev + 1 : prev > y ? prev - 1 : y;
    int lo = y0 < y ? y0 : y, hi = y0 < y ? y : y0;
    for (int yy = lo; yy <= hi; yy++) {
      gradient(v, fabsf((float)yy - mid) / (mid > 0 ? mid : 1), col);
      px(rgba, w, x, yy, col);
      /* two pixels thick: one reads as a hairline in a panel */
      if (yy + 1 < h) {
        px(rgba, w, x, yy + 1, col);
      }
    }
    prev = y;
  }
}

void ctui_wm_viz_paint(CTUI_WM_VIZ *v, unsigned char *rgba, int px_w,
                       int px_h) {
  if (v->mode == CTUI_WM_VIZ_BARS) {
    paint_bars(v, rgba, px_w, px_h, 0); /* writes every pixel */
    v->painted = 0;                     /* v->rgba isn't what it painted */
    return;
  }
  memset(rgba, 0, (size_t)px_w * (size_t)px_h * 4);
  if (v->mode == CTUI_WM_VIZ_METER) {
    paint_meter(v, rgba, px_w, px_h);
  } else {
    paint_wave(v, rgba, px_w, px_h);
  }
}

int ctui_wm_viz_frame_image(CTUI_WM_VIZ *v, unsigned char *out, int px_w,
                            int px_h) {
  size_t need = (size_t)px_w * (size_t)px_h * 4;
  if (v->painted_w != px_w || v->painted_h != px_h) {
    v->painted = 0;
  }
  v->painted_w = px_w;
  v->painted_h = px_h;
  int own = v->mode != CTUI_WM_VIZ_BARS || !out;
  if (own && (need > v->rgba_cap || !v->rgba)) {
    free(v->rgba);
    free(v->spare);
    v->spare = NULL;
    v->rgba = malloc(need);
    v->rgba_cap = v->rgba ? need : 0;
    v->painted = 0;
    if (!v->rgba) {
      return 0;
    }
  }
  if (v->mode == CTUI_WM_VIZ_BARS) {
    return paint_bars(v, out ? out : v->rgba, px_w, px_h, 1);
  }
  /* the others paint into the spare and compare it with the current */
  if (!v->spare && !(v->spare = malloc(v->rgba_cap))) {
    return 0;
  }
  ctui_wm_viz_paint(v, v->spare, px_w, px_h);
  int differs = !v->painted || memcmp(v->spare, v->rgba, need) != 0;
  unsigned char *t = v->rgba;
  v->rgba = v->spare;
  v->spare = t;
  v->painted = 1;
  if (differs && out) {
    memcpy(out, v->rgba, need);
  }
  return differs;
}

CTUI_WM_VIZ *ctui_wm_viz_new(void) {
  CTUI_WM_VIZ *v = aligned_alloc(_Alignof(CTUI_WM_VIZ), sizeof *v);
  if (v) {
    ctui_wm_viz_init(v);
  }
  return v;
}

void ctui_wm_viz_release(CTUI_WM_VIZ *v) {
  ctui_gfx_kitty_image_free(v->img);
  v->img = NULL;
  ctui_drawn_under_clear(&v->under);
  free(v->under.put);
  free(v->under.next);
  v->under = (CTUI_DRAWN_UNDER){0};
  free(v->rgba);
  free(v->spare);
  free(v->geo);
  if (v->ring_mapped) {
    munmap(v->ring, 2 * RING_BYTES);
  } else {
    free(v->ring);
  }
  v->rgba = v->spare = NULL;
  v->geo = NULL;
  v->ring = NULL;
  v->rgba_cap = 0;
  v->painted = 0;
}

/* one cell's pixels: TIOCGWINSZ, or a guess where it says nothing */
static void cell_px(int *cw, int *ch) {
  struct winsize ws = {0};
  ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws);
  *cw = ws.ws_col && ws.ws_xpixel ? ws.ws_xpixel / ws.ws_col : 10;
  *ch = ws.ws_row && ws.ws_ypixel ? ws.ws_ypixel / ws.ws_row : 20;
}

int ctui_wm_viz_well(CTUI_WIDGET *self, CTUI_WM_VIZ *v) {
  const CTUI_LOOK *l = v->well && ctui_drawn_on() ? ctui_drawn_look() : NULL;
  CTUI_LOOK_CONTROL field = {.kind = CTUI_LOOK_CTL_FIELD};
  ctui_drawn_under_begin(&v->under);
  int drawn = l && ctui_drawn_under_z(&v->under, self, 0, 0, &field, self->w,
                                      self->h, CTUI_DRAWN_UNDER_Z);
  ctui_drawn_under_end(&v->under);
  /* the field's edge: as deep as its paint_field() makes it */
  return drawn ? (l->bevel > l->groove ? l->bevel : l->groove) : 0;
}

void ctui_wm_viz_gfx_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  CTUI_WM_VIZ *v = self->widget_data;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  int cw, ch;
  cell_px(&cw, &ch);
  int pw = self->w * cw, ph = self->h * ch;
  if (!v->img && !(v->img = ctui_gfx_kitty_image_new(v->image_id))) {
    return;
  }
  /* the last frame sent, to paint this one over */
  unsigned char *px = ctui_gfx_kitty_image_begin(v->img, pw, ph, 1);
  v->unsent = !px;
  if (!px) {
    return; /* the terminal hasn't read the frames before yet */
  }
  /* in the well: the frame painted inside its edge, the edge left clear
   * (the well shows there) */
  int in = ctui_wm_viz_well(self, v);
  int iw = pw - 2 * in, ih = ph - 2 * in;
  in = iw > 0 && ih > 0 ? in : 0;
  int send = in ? ctui_wm_viz_frame_image(v, NULL, iw, ih)
                : ctui_wm_viz_frame_image(v, px, pw, ph);
  if (!send && v->sent_pw == pw && v->sent_ph == ph && v->sent_x == self->x &&
      v->sent_y == self->y && v->sent_w == self->w && v->sent_h == self->h) {
    return;
  }
  if (in) {
    memset(px, 0, (size_t)pw * (size_t)ph * 4);
    for (int y = 0; y < ih; y++) {
      memcpy(px + ((size_t)(y + in) * (size_t)pw + (size_t)in) * 4,
             v->rgba + (size_t)y * (size_t)iw * 4, (size_t)iw * 4);
    }
  }
  ctui_gfx_kitty_image_commit(v->img, self->y + 1, self->x + 1, self->w,
                              self->h, 0);
  v->sent_pw = pw;
  v->sent_ph = ph;
  v->sent_x = self->x;
  v->sent_y = self->y;
  v->sent_w = self->w;
  v->sent_h = self->h;
}

/* --- text --- */

static void put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                uint32_t ch, const unsigned char rgb[3]) {
  const CTUI_WM_VIZ *v = self->widget_data;
  ctui_widget_putc_rgb_fg(self, comp, row, col, ch, rgb[0], rgb[1], rgb[2],
                          v->bg);
}

/* ▁..█ from the bottom, ▏..█ from the left: n eighths, 1..8 */
static uint32_t eighths_up(int n) { return 0x2580u + (uint32_t)n; }
static uint32_t eighths_left(int n) { return 0x2590u - (uint32_t)n; }

static void render_bars(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_WM_VIZ *v = self->widget_data;
  unsigned char col[3];
  for (int c = 0; c < self->w && c < v->n_bars; c++) {
    int e = (int)(frac(v, v->level[c]) * (float)(self->h * 8) + 0.5f);
    for (int r = 0; r < self->h; r++) { /* r: rows from the bottom */
      int n = e - r * 8;
      if (n <= 0) {
        break;
      }
      gradient(v, ((float)r + 0.5f) / (float)self->h, col);
      put(self, comp, self->h - 1 - r, c, eighths_up(n > 8 ? 8 : n), col);
    }
  }
}

static void render_meter(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_WM_VIZ *v = self->widget_data;
  int e = (int)(frac(v, v->level[0]) * (float)(self->w * 8) + 0.5f);
  int pc = v->peaks && v->peak[0] > v->floor_db + SHOWN_DB
               ? (int)(frac(v, v->peak[0]) * (float)(self->w - 1) + 0.5f)
               : -1;
  unsigned char col[3], pk[3];
  peak_rgb(v, pk);
  for (int c = 0; c < self->w; c++) {
    int n = e - c * 8;
    gradient(v, ((float)c + 0.5f) / (float)self->w, col);
    for (int r = 0; r < self->h; r++) {
      if (n > 0) {
        put(self, comp, r, c, eighths_left(n > 8 ? 8 : n), col);
      } else if (c == pc) {
        put(self, comp, r, c, 0x2595u /* ▕ */, pk);
      }
    }
  }
}

/* braille: 2x4 dots a cell, the bit of each */
static const unsigned char DOT[4][2] = {
    {0x01, 0x08}, {0x02, 0x10}, {0x04, 0x20}, {0x40, 0x80}};

static void render_wave(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_WM_VIZ *v = self->widget_data;
  int dw = self->w * 2, dh = self->h * 4;
  unsigned char *bits = calloc((size_t)self->w * (size_t)self->h, 1);
  float mid = (float)(dh - 1) / 2.0f;
  int prev = -1;
  for (int x = 0; x < dw; x++) {
    int y = (int)(mid - trace_at(v, x, dw) * mid + 0.5f);
    int y0 = prev < 0 ? y : prev < y ? prev + 1 : prev > y ? prev - 1 : y;
    int lo = y0 < y ? y0 : y, hi = y0 < y ? y : y0;
    for (int yy = lo; yy <= hi; yy++) {
      bits[(yy / 4) * self->w + x / 2] |= DOT[yy % 4][x % 2];
    }
    prev = y;
  }
  unsigned char col[3];
  for (int r = 0; r < self->h; r++) {
    /* the colour by how far the row is from the middle */
    float d = fabsf(((float)r + 0.5f) * 4.0f - (float)dh / 2.0f);
    gradient(v, d / ((float)dh / 2.0f), col);
    for (int c = 0; c < self->w; c++) {
      if (bits[r * self->w + c]) {
        put(self, comp, r, c, 0x2800u + bits[r * self->w + c], col);
      }
    }
  }
  free(bits);
}

void ctui_wm_viz_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_VIZ *v = self->widget_data;
  ctui_wm_viz_well(self, v);
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, r, c, ' ', CTUI_COLOR_DEFAULT, v->bg);
    }
  }
  if (v->mode == CTUI_WM_VIZ_METER) {
    render_meter(self, comp);
  } else if (v->mode == CTUI_WM_VIZ_WAVE) {
    render_wave(self, comp);
  } else {
    render_bars(self, comp);
  }
}

/* --- frames --- */

static long long now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int frame(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_VIZ *v = self->widget_data;
  long long t = now_ns();
  float dt = (float)(t - v->last_ns) / 1e9f;
  v->last_ns = t;
  int n = self->w;
  if (self->gfx_render && ctui_wm_zone_kitty()) {
    int cw, ch;
    cell_px(&cw, &ch);
    n = ctui_wm_viz_bars_px(v, self->w * cw);
  }
  n = n < 1 ? 1 : n > CTUI_WM_VIZ_MAX_BARS ? CTUI_WM_VIZ_MAX_BARS : n;
  int shown = ctui_wm_viz_step(v, dt > 0.5f ? 0.5f : dt, n);
  if (!ctui_wm_viz_live(v, shown) && !v->unsent) {
    /* flat and silent: the last frame until something loud enough
     * arrives (on_samples() starts them again) */
    ctui_timer_cancel(v->timer);
    v->timer = NULL;
    ctui_logf(E_INF, "[CTUI_WM:VIZ] - idle @ tick %d\n", ctui_tick_advance());
  }
  return 1;
}

static void start_frames(CTUI_WIDGET *self) {
  CTUI_WM_VIZ *v = self->widget_data;
  if (!v->timer) {
    v->last_ns = now_ns();
    v->timer = ctui_timer_register(1000 / v->fps, self, frame);
  }
}

static void on_samples(void *data, const float *s, size_t n, int rate) {
  CTUI_WIDGET *self = data;
  CTUI_WM_VIZ *v = self->widget_data;
  ctui_wm_viz_feed(v, s, n, rate);
  if (v->heard && v->capturing) {
    start_frames(self);
  }
}

/* frames start with the first block loud enough to show: a sink kept
 * running in silence never starts them */
static void on_capturing(void *data, int on) {
  ((CTUI_WM_VIZ *)((CTUI_WIDGET *)data)->widget_data)->capturing = on;
}

void ctui_wm_viz_setup(CTUI_WIDGET *self) {
  CTUI_WM_VIZ *v = self->widget_data;
  CTUI_WM_VIZ_PW_CB cb = {
      .samples = on_samples, .capturing = on_capturing, .data = self};
  v->pw = ctui_wm_viz_pw_start(v->source, &cb, self);
}
