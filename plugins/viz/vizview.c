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

void ctui_wm_viz_init(CTUI_WM_VIZ *viz) {
  memset(viz, 0, sizeof *viz);
  viz->mode = CTUI_WM_VIZ_BARS;
  viz->fps = 30;
  viz->floor_db = UDSP_DBFS_FLOOR;
  viz->top_db = 0.0f;
  static const unsigned char low[3] = {0x3d, 0x8e, 0xd6};
  static const unsigned char high[3] = {0xd0, 0x5c, 0xc0};

  memcpy(viz->low, low, 3);
  memcpy(viz->high, high, 3);
  viz->bar_px = 3;
  viz->gap_px = 1;
  viz->peaks = 1;
  viz->bg = CTUI_COLOR_DEFAULT;
  viz->well = 1;

  for (int i = 0; i < CTUI_WM_VIZ_MAX_BARS; i++) {
    viz->level[i] = viz->peak[i] = UDSP_DBFS_FLOOR;
  }

  /* kitty's image ids are the terminal's: the process's to hand out */
  static unsigned int next_id = VIZ_FIRST_ID;
  viz->image_id = next_id++;
}

#define RING_BYTES (CTUI_WM_VIZ_N * sizeof(float))

/* viz->ring: one memfd mapped twice, back to back, where RING_BYTES is whole
 * pages; else a plain 2x buffer. 0, or -1 without memory */
static int ring_make(CTUI_WM_VIZ *viz) {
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
      viz->ring = base;
      viz->ring_mapped = 1;

      return 0;
    }

    if (base != MAP_FAILED) {
      munmap(base, 2 * RING_BYTES);
    }

    if (fd >= 0) {
      close(fd);
    }
  }

  viz->ring = aligned_alloc(64, 2 * RING_BYTES);
  if (!viz->ring) {
    return -1;
  }

  memset(viz->ring, 0, 2 * RING_BYTES);
  viz->ring_mapped = 0;
  return 0;
}

/* `count` (<= CTUI_WM_VIZ_N) samples into ring's half at pos, wrapping */
static void ring_put(float *half, int pos, const float *samples, size_t count) {
  size_t first = (size_t)(CTUI_WM_VIZ_N - pos);
  first = first < count ? first : count;
  memcpy(half + pos, samples, first * sizeof(float));
  memcpy(half, samples + first, (count - first) * sizeof(float));
}

void ctui_wm_viz_feed(CTUI_WM_VIZ *viz, const float *samples, size_t count,
                      int rate) {
  if (!viz->ring && ring_make(viz) < 0) {
    return;
  }

  if (rate != viz->rate) {
    /* mapped, the halves are one: clearing the first clears both */
    memset(viz->ring, 0, viz->ring_mapped ? RING_BYTES : 2 * RING_BYTES);
    viz->rate = rate;
  }

  if (!viz->heard &&
      udsp_analyze_dbfs(udsp_analyze_peak(samples, count)) > viz->floor_db) {
    viz->heard = 1;
  }

  if (count > CTUI_WM_VIZ_N) {
    samples += count - CTUI_WM_VIZ_N;
    count = CTUI_WM_VIZ_N;
  }

  if (viz->ring_mapped) {
    /* past the end lands in the mirror: the start of the same memory */
    memcpy(viz->ring + viz->pos, samples, count * sizeof(float));
  }

  else {
    ring_put(viz->ring, viz->pos, samples, count);
    ring_put(viz->ring + CTUI_WM_VIZ_N, viz->pos, samples, count);
  }

  viz->pos = (int)(((size_t)viz->pos + count) % CTUI_WM_VIZ_N);
}

int ctui_wm_viz_live(CTUI_WM_VIZ *viz, int shown) {
  int heard = viz->heard && viz->capturing;
  viz->heard = 0;
  return shown || heard;
}

int ctui_wm_viz_bars_px(const CTUI_WM_VIZ *viz, int px_w) {
  int count = (px_w + viz->gap_px) / (viz->bar_px + viz->gap_px);
  return count < 1                      ? 1
         : count > CTUI_WM_VIZ_MAX_BARS ? CTUI_WM_VIZ_MAX_BARS
                                        : count;
}

/* the last CTUI_WM_VIZ_N samples, oldest first */
static const float *tail(const CTUI_WM_VIZ *viz) {
  return viz->ring + viz->pos;
}

static int step_bars(CTUI_WM_VIZ *viz, float dt, int count) {
  float target[CTUI_WM_VIZ_MAX_BARS] = {0};
  if (count != viz->n_bars) {
    for (int i = 0; i < CTUI_WM_VIZ_MAX_BARS; i++) {
      viz->level[i] = viz->peak[i] = UDSP_DBFS_FLOOR;
      viz->age[i] = 0.0f;
    }

    viz->n_bars = count;
  }

  if (viz->capturing && viz->rate > 0) {
    if (viz->plan.n != CTUI_WM_VIZ_N || viz->plan.sample_rate != viz->rate ||
        viz->plan.n_bars != count) {
      udsp_spectrum_plan(&viz->plan, CTUI_WM_VIZ_N, viz->rate, count);
    }

    udsp_spectrum_bars_planned(&viz->plan, tail(viz), viz->scratch, target);
  }

  else {
    for (int i = 0; i < count; i++) {
      target[i] = UDSP_DBFS_FLOOR;
    }
  }

  udsp_ballistics(viz->level, target, (size_t)count, dt, BARS_ATTACK,
                  BARS_RELEASE);
  udsp_peak_hold(viz->peak, viz->age, viz->level, (size_t)count, dt, PEAK_HOLD,
                 PEAK_FALL);

  for (int i = 0; i < count; i++) {
    if (viz->peak[i] > UDSP_DBFS_FLOOR + SHOWN_DB) {
      return 1;
    }
  }

  return 0;
}

/* level[0]: RMS, level[1]: peak, both dBFS over the last frame's samples;
 * peak[0] holds level[1] */
static int step_meter(CTUI_WM_VIZ *viz, float dt) {
  float target[2] = {UDSP_DBFS_FLOOR, UDSP_DBFS_FLOOR};
  if (viz->capturing && viz->rate > 0) {
    int count = viz->rate / (viz->fps > 0 ? viz->fps : 30);
    count = count < 256 ? 256 : count > CTUI_WM_VIZ_N ? CTUI_WM_VIZ_N : count;
    const float *last = tail(viz) + CTUI_WM_VIZ_N - count;

    target[0] = udsp_analyze_dbfs(udsp_analyze_rms(last, (size_t)count));
    target[1] = udsp_analyze_dbfs(udsp_analyze_peak(last, (size_t)count));
  }

  udsp_ballistics(viz->level, target, 2, dt, METER_ATTACK, METER_RELEASE);
  udsp_peak_hold(viz->peak, viz->age, &viz->level[1], 1, dt, PEAK_HOLD,
                 PEAK_FALL);
  viz->n_bars = 1;

  return viz->level[0] > UDSP_DBFS_FLOOR + SHOWN_DB ||
         viz->peak[0] > UDSP_DBFS_FLOOR + SHOWN_DB;
}

/* trace: the triggered scope, scaled by a gain following its loudness
 * (level[0] is that loudness, linear) */
static int step_wave(CTUI_WM_VIZ *viz, float dt) {
  float target[UDSP_SCOPE_POINTS] = {0};
  float loud = 0.0f;

  if (viz->capturing && viz->rate > 0) {
    udsp_scope_extract(tail(viz), CTUI_WM_VIZ_N, target);
    loud = udsp_analyze_peak(target, UDSP_SCOPE_POINTS);
  }

  udsp_ballistics(&viz->level[0], &loud, 1, dt, WAVE_GAIN_ATTACK,
                  WAVE_GAIN_RELEASE);
  float gain = 0.9f / (viz->level[0] > 0.1f ? viz->level[0] : 0.1f);

  for (int i = 0; i < UDSP_SCOPE_POINTS; i++) {
    target[i] *= gain;
    target[i] = target[i] > 1.0f ? 1.0f : target[i] < -1.0f ? -1.0f : target[i];
  }

  float fade = viz->capturing ? 0.0f : WAVE_FADE;
  udsp_ballistics(viz->trace, target, UDSP_SCOPE_POINTS, dt, fade, fade);

  for (int i = 0; i < UDSP_SCOPE_POINTS; i++) {
    if (fabsf(viz->trace[i]) > SHOWN_TRACE) {
      return 1;
    }
  }

  return 0;
}

int ctui_wm_viz_step(CTUI_WM_VIZ *viz, float dt, int n_bars) {
  switch (viz->mode) {
  case CTUI_WM_VIZ_METER:
    return step_meter(viz, dt);
  case CTUI_WM_VIZ_WAVE:
    return step_wave(viz, dt);
  default:
    return step_bars(viz, dt, n_bars);
  }
}

/* --- drawing, shared --- */

/* 0..1: where db sits between the floor and the top */
static float frac(const CTUI_WM_VIZ *viz, float db) {
  float share = (db - viz->floor_db) / (viz->top_db - viz->floor_db);
  return share < 0.0f ? 0.0f : share > 1.0f ? 1.0f : share;
}

static void gradient(const CTUI_WM_VIZ *viz, float seconds,
                     unsigned char rgb[3]) {
  seconds = seconds < 0.0f ? 0.0f : seconds > 1.0f ? 1.0f : seconds;
  for (int i = 0; i < 3; i++) {
    rgb[i] = (unsigned char)(viz->low[i] +
                             (viz->high[i] - viz->low[i]) * seconds + 0.5f);
  }
}

/* the trace at x of w (linear between its points) */
static float trace_at(const CTUI_WM_VIZ *viz, int x, int w) {
  float point_at =
      w > 1 ? (float)x * (UDSP_SCOPE_POINTS - 1) / (float)(w - 1) : 0;
  int i = (int)point_at;

  if (i >= UDSP_SCOPE_POINTS - 1) {
    return viz->trace[UDSP_SCOPE_POINTS - 1];
  }

  float seconds = point_at - (float)i;
  return viz->trace[i] * (1.0f - seconds) + viz->trace[i + 1] * seconds;
}

/* --- kitty: pixels --- */

static void px(unsigned char *rgba, int w, int x, int y,
               const unsigned char rgb[3]) {
  unsigned char *bytes = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
  bytes[0] = rgb[0];
  bytes[1] = rgb[1];
  bytes[2] = rgb[2];
  bytes[3] = 255;
}

/* the peak marks: the top colour, halfway to white */
static void peak_rgb(const CTUI_WM_VIZ *viz, unsigned char rgb[3]) {
  for (int i = 0; i < 3; i++) {
    rgb[i] = (unsigned char)((viz->high[i] + 255) / 2);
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
  unsigned char bytes[4] = {rgb[0], rgb[1], rgb[2], 255};
  int32_t value;
  memcpy(&value, bytes, 4);

  return value;
}

/* the tables for w x h and the bar layout: geo = [h] row colours, [w] the
 * bar each pixel column shows (-1: a gap), then [w] tops and [w] peak
 * marks, filled per frame. 0 if they stand, 1 if made anew, -1 without
 * memory */
static int bars_geometry(CTUI_WM_VIZ *viz, int w, int h, int count) {
  if (viz->geo && viz->geo_w == w && viz->geo_h == h && viz->geo_n == count &&
      viz->geo_bar == viz->bar_px && viz->geo_gap == viz->gap_px &&
      !memcmp(viz->geo_low, viz->low, 3) &&
      !memcmp(viz->geo_high, viz->high, 3)) {
    return 0;
  }

  viz->painted = 0;
  /* each [w] run padded to whole vectors: the loads past w read padding */
  size_t write_pos = ((size_t)w + PX_LANES - 1) / PX_LANES * PX_LANES;
  int *geo = realloc(viz->geo, ((size_t)h + 3 * write_pos) * sizeof(int));

  if (!geo) {
    return -1;
  }

  viz->geo = geo;
  viz->geo_w = w;
  viz->geo_h = h;
  viz->geo_n = count;
  viz->geo_bar = viz->bar_px;
  viz->geo_gap = viz->gap_px;
  memcpy(viz->geo_low, viz->low, 3);
  memcpy(viz->geo_high, viz->high, 3);

  for (int y = 0; y < h; y++) {
    unsigned char col[3];
    gradient(viz, (float)(h - 1 - y) / (float)(h > 1 ? h - 1 : 1), col);
    geo[y] = pack(col);
  }

  int *bar = geo + h;
  int stride = viz->bar_px + viz->gap_px;
  int x0 = (w - (count * stride - viz->gap_px)) / 2; /* centred */

  for (size_t x = 0; x < write_pos; x++) {
    int rel = (int)x - x0;
    int bar_at = rel >= 0 ? rel / stride : -1;

    bar[x] = (int)x < w && bar_at >= 0 && bar_at < count &&
                     rel % stride < viz->bar_px
                 ? bar_at
                 : -1;
  }

  return 1;
}

/* each pixel row a select per pixel -- lit (row >= its bar's top): the
 * row's colour; its bar's peak mark: the mark's; else transparent -- over
 * whole vectors of pixels, the colours and the column-to-bar map worked
 * out once per size (bars_geometry()): no branches, every pixel written
 * once, nothing cleared first. only_changed: not at all when the tops and
 * marks are the ones rgba already shows (viz->painted). 1 if it painted */
static int paint_bars(CTUI_WM_VIZ *viz, unsigned char *rgba, int w, int h,
                      int only_changed) {
  int count = viz->n_bars > 0 ? viz->n_bars : 1;
  if (bars_geometry(viz, w, h, count) < 0) {
    memset(rgba, 0, (size_t)w * (size_t)h * 4);
    viz->painted = 0;
    return 1;
  }

  int btop[CTUI_WM_VIZ_MAX_BARS];
  int bmark[CTUI_WM_VIZ_MAX_BARS];

  for (int bar = 0; bar < count; bar++) {
    btop[bar] = h - (int)(frac(viz, viz->level[bar]) * (float)h + 0.5f);
    int py = h - 1 - (int)(frac(viz, viz->peak[bar]) * (float)(h - 1) + 0.5f);

    bmark[bar] = viz->peaks && viz->peak[bar] > viz->floor_db + SHOWN_DB &&
                         py < btop[bar]
                     ? py
                     : -1;
  }

  size_t byte_count = (size_t)count * sizeof(int);
  if (only_changed && viz->painted && !memcmp(btop, viz->btop, byte_count) &&
      !memcmp(bmark, viz->bmark, byte_count)) {
    return 0;
  }

  memcpy(viz->btop, btop, byte_count);
  memcpy(viz->bmark, bmark, byte_count);
  viz->painted = 1;

  size_t write_pos = ((size_t)w + PX_LANES - 1) / PX_LANES * PX_LANES;
  const int *rowcol = viz->geo;
  const int *bar = viz->geo + h;
  int *top = viz->geo + h + write_pos;
  int *mark = top + write_pos;

  for (size_t x = 0; x < write_pos; x++) {
    top[x] = bar[x] < 0 ? INT_MAX : btop[bar[x]];
    mark[x] = bar[x] < 0 ? -1 : bmark[bar[x]];
  }

  unsigned char pkc[3];
  peak_rgb(viz, pkc);
  int32_t peak_px = pack(pkc);
#if PX_LANES > 1
  size_t full = (size_t)w / PX_LANES * PX_LANES;
#else
  size_t full = 0; /* the masks below need all-ones compares: vectors only */
#endif
  for (int y = 0; y < h; y++) {
    unsigned char *row = rgba + (size_t)y * (size_t)w * 4;
#if PX_LANES > 1
    PXV yy = (PXV){0} + y;
    PXV col = (PXV){0} + rowcol[y];
    PXV pkv = (PXV){0} + peak_px;

    for (size_t x = 0; x < full; x += PX_LANES) {
      PXV pixels;
      PXV pxv;

      memcpy(&pixels, top + x, sizeof pixels);
      memcpy(&pxv, mark + x, sizeof pxv);
      /* a mark sits above its bar's top, so the two never both hold */
      PXV out = ((yy >= pixels) & col) | ((yy == pxv) & pkv);

      memcpy(row + x * 4, &out, sizeof out);
    }
#endif
    for (size_t x = full; x < (size_t)w; x++) {
      int32_t out = y >= top[x] ? rowcol[y] : y == mark[x] ? peak_px : 0;
      memcpy(row + x * 4, &out, 4);
    }
  }

  return 1;
}

/* the first row, then copies of it */
static void paint_meter(const CTUI_WM_VIZ *viz, unsigned char *rgba, int w,
                        int h) {
  int fill = (int)(frac(viz, viz->level[0]) * (float)w + 0.5f);
  fill = fill > w ? w : fill;
  unsigned char col[3];
  unsigned char peak_px[3];

  for (int x = 0; x < fill; x++) {
    gradient(viz, (float)x / (float)(w > 1 ? w - 1 : 1), col);
    px(rgba, w, x, 0, col);
  }

  if (viz->peaks && viz->peak[0] > viz->floor_db + SHOWN_DB) {
    peak_rgb(viz, peak_px);
    int x = (int)(frac(viz, viz->peak[0]) * (float)(w - 1) + 0.5f);

    for (int dx = x - 1; dx <= x; dx++) {
      if (dx >= 0) {
        px(rgba, w, dx, 0, peak_px);
      }
    }
  }

  for (int y = 1; y < h; y++) {
    memcpy(rgba + (size_t)y * (size_t)w * 4, rgba, (size_t)w * 4);
  }
}

static void paint_wave(const CTUI_WM_VIZ *viz, unsigned char *rgba, int w,
                       int h) {
  float mid = (float)(h - 1) / 2.0f;
  int prev = -1;
  unsigned char col[3];

  for (int x = 0; x < w; x++) {
    float found = trace_at(viz, x, w);
    int y = (int)(mid - found * mid + 0.5f);
    int y0 = prev < 0 ? y : prev < y ? prev + 1 : prev > y ? prev - 1 : y;
    int lo = y0 < y ? y0 : y;
    int hi = y0 < y ? y : y0;

    for (int yy = lo; yy <= hi; yy++) {
      gradient(viz, fabsf((float)yy - mid) / (mid > 0 ? mid : 1), col);
      px(rgba, w, x, yy, col);

      /* two pixels thick: one reads as a hairline in a panel */
      if (yy + 1 < h) {
        px(rgba, w, x, yy + 1, col);
      }
    }

    prev = y;
  }
}

void ctui_wm_viz_paint(CTUI_WM_VIZ *viz, unsigned char *rgba, int px_w,
                       int px_h) {
  if (viz->mode == CTUI_WM_VIZ_BARS) {
    paint_bars(viz, rgba, px_w, px_h, 0); /* writes every pixel */
    viz->painted = 0;                     /* viz->rgba isn't what it painted */
    return;
  }

  memset(rgba, 0, (size_t)px_w * (size_t)px_h * 4);
  if (viz->mode == CTUI_WM_VIZ_METER) {
    paint_meter(viz, rgba, px_w, px_h);
  }

  else {
    paint_wave(viz, rgba, px_w, px_h);
  }
}

int ctui_wm_viz_frame_image(CTUI_WM_VIZ *viz, unsigned char *out, int px_w,
                            int px_h) {
  size_t need = (size_t)px_w * (size_t)px_h * 4;
  if (viz->painted_w != px_w || viz->painted_h != px_h) {
    viz->painted = 0;
  }

  viz->painted_w = px_w;
  viz->painted_h = px_h;
  int own = viz->mode != CTUI_WM_VIZ_BARS || !out;

  if (own && (need > viz->rgba_cap || !viz->rgba)) {
    free(viz->rgba);
    free(viz->spare);
    viz->spare = NULL;
    viz->rgba = malloc(need);
    viz->rgba_cap = viz->rgba ? need : 0;
    viz->painted = 0;

    if (!viz->rgba) {
      return 0;
    }
  }

  if (viz->mode == CTUI_WM_VIZ_BARS) {
    return paint_bars(viz, out ? out : viz->rgba, px_w, px_h, 1);
  }

  /* the others paint into the spare and compare it with the current */
  if (!viz->spare && !(viz->spare = malloc(viz->rgba_cap))) {
    return 0;
  }

  ctui_wm_viz_paint(viz, viz->spare, px_w, px_h);
  int differs = !viz->painted || memcmp(viz->spare, viz->rgba, need) != 0;
  unsigned char *trie_at = viz->rgba;

  viz->rgba = viz->spare;
  viz->spare = trie_at;
  viz->painted = 1;

  if (differs && out) {
    memcpy(out, viz->rgba, need);
  }

  return differs;
}

CTUI_WM_VIZ *ctui_wm_viz_new(void) {
  CTUI_WM_VIZ *viz = aligned_alloc(_Alignof(CTUI_WM_VIZ), sizeof *viz);
  if (viz) {
    ctui_wm_viz_init(viz);
  }

  return viz;
}

void ctui_wm_viz_release(CTUI_WM_VIZ *viz) {
  ctui_gfx_kitty_image_free(viz->img);
  viz->img = NULL;
  ctui_drawn_under_clear(&viz->under);
  free(viz->under.put);
  free(viz->under.next);
  viz->under = (CTUI_DRAWN_UNDER){0};
  free(viz->rgba);
  free(viz->spare);
  free(viz->geo);

  if (viz->ring_mapped) {
    munmap(viz->ring, 2 * RING_BYTES);
  }

  else {
    free(viz->ring);
  }

  viz->rgba = viz->spare = NULL;
  viz->geo = NULL;
  viz->ring = NULL;
  viz->rgba_cap = 0;
  viz->painted = 0;
}

/* one cell's pixels: ctui's (a link's host says them, a terminal its
 * TIOCGWINSZ), or a guess where neither does */
static void cell_px(int *cell_w, int *cell_h) {
  if (ctui_cell_px(cell_w, cell_h) != 0) {
    *cell_w = 10;
    *cell_h = 20;
  }
}

int ctui_wm_viz_well(CTUI_WIDGET *self, CTUI_WM_VIZ *viz) {
  const CTUI_LOOK *look =
      viz->well && ctui_drawn_on() ? ctui_drawn_look() : NULL;
  CTUI_LOOK_CONTROL field = {.kind = CTUI_LOOK_CTL_FIELD};
  ctui_drawn_under_begin(&viz->under);
  int drawn = look && ctui_drawn_under_z(&viz->under, self, 0, 0, &field,
                                         self->w, self->h, CTUI_DRAWN_UNDER_Z);

  ctui_drawn_under_end(&viz->under);
  /* the field's edge: as deep as its paint_field() makes it */
  return drawn ? (look->bevel > look->groove ? look->bevel : look->groove) : 0;
}

void ctui_wm_viz_gfx_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  CTUI_WM_VIZ *viz = self->widget_data;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  int cell_w;
  int cell_h;
  cell_px(&cell_w, &cell_h);

  int px_w = self->w * cell_w;
  int px_h = self->h * cell_h;

  if (!viz->img && !(viz->img = ctui_gfx_kitty_image_new(viz->image_id))) {
    return;
  }

  /* the last frame sent, to paint this one over */
  unsigned char *px = ctui_gfx_kitty_image_begin(viz->img, px_w, px_h, 1);
  viz->unsent = !px;

  if (!px) {
    return; /* the terminal hasn't read the frames before yet */
  }

  /* in the well: the frame painted inside its edge, the edge left clear
   * (the well shows there) */
  int in = ctui_wm_viz_well(self, viz);
  int inner_w = px_w - 2 * in;
  int inner_h = px_h - 2 * in;
  in = inner_w > 0 && inner_h > 0 ? in : 0;
  int send = in ? ctui_wm_viz_frame_image(viz, NULL, inner_w, inner_h)
                : ctui_wm_viz_frame_image(viz, px, px_w, px_h);

  if (!send && viz->sent_pw == px_w && viz->sent_ph == px_h &&
      viz->sent_x == self->x && viz->sent_y == self->y &&
      viz->sent_w == self->w && viz->sent_h == self->h) {
    return;
  }

  if (in) {
    memset(px, 0, (size_t)px_w * (size_t)px_h * 4);
    for (int y = 0; y < inner_h; y++) {
      memcpy(px + ((size_t)(y + in) * (size_t)px_w + (size_t)in) * 4,
             viz->rgba + (size_t)y * (size_t)inner_w * 4, (size_t)inner_w * 4);
    }
  }

  ctui_gfx_kitty_image_commit(viz->img, self->y + 1, self->x + 1, self->w,
                              self->h, 0);
  viz->sent_pw = px_w;
  viz->sent_ph = px_h;
  viz->sent_x = self->x;
  viz->sent_y = self->y;
  viz->sent_w = self->w;
  viz->sent_h = self->h;
}

/* --- text --- */

static void put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                uint32_t ch, const unsigned char rgb[3]) {
  const CTUI_WM_VIZ *viz = self->widget_data;
  ctui_widget_putc_rgb_fg(self, comp, row, col, ch, rgb[0], rgb[1], rgb[2],
                          viz->bg);
}

/* ▁..█ from the bottom, ▏..█ from the left: `count` eighths, 1..8 */
static uint32_t eighths_up(int count) { return 0x2580u + (uint32_t)count; }
static uint32_t eighths_left(int count) { return 0x2590u - (uint32_t)count; }

static void render_bars(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_WM_VIZ *viz = self->widget_data;
  unsigned char col[3];

  for (int c = 0; c < self->w && c < viz->n_bars; c++) {
    int eighths = (int)(frac(viz, viz->level[c]) * (float)(self->h * 8) + 0.5f);
    for (int r = 0; r < self->h; r++) {
      /* r: rows from the bottom */
      int count = eighths - r * 8;
      if (count <= 0) {
        break;
      }

      gradient(viz, ((float)r + 0.5f) / (float)self->h, col);
      put(self, comp, self->h - 1 - r, c, eighths_up(count > 8 ? 8 : count),
          col);
    }
  }
}

static void render_meter(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_WM_VIZ *viz = self->widget_data;
  int eighths = (int)(frac(viz, viz->level[0]) * (float)(self->w * 8) + 0.5f);
  int peak_col =
      viz->peaks && viz->peak[0] > viz->floor_db + SHOWN_DB
          ? (int)(frac(viz, viz->peak[0]) * (float)(self->w - 1) + 0.5f)
          : -1;
  unsigned char col[3];
  unsigned char peak_px[3];

  peak_rgb(viz, peak_px);
  for (int c = 0; c < self->w; c++) {
    int count = eighths - c * 8;
    gradient(viz, ((float)c + 0.5f) / (float)self->w, col);

    for (int r = 0; r < self->h; r++) {
      if (count > 0) {
        put(self, comp, r, c, eighths_left(count > 8 ? 8 : count), col);
      }

      else if (c == peak_col) {
        put(self, comp, r, c, 0x2595u /* ▕ */, peak_px);
      }
    }
  }
}

/* braille: 2x4 dots a cell, the bit of each */
static const unsigned char DOT[4][2] = {
    {0x01, 0x08}, {0x02, 0x10}, {0x04, 0x20}, {0x40, 0x80}};

static void render_wave(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_WM_VIZ *viz = self->widget_data;
  int dw = self->w * 2;
  int dh = self->h * 4;
  unsigned char *bits = calloc((size_t)self->w * (size_t)self->h, 1);
  float mid = (float)(dh - 1) / 2.0f;
  int prev = -1;

  for (int x = 0; x < dw; x++) {
    int y = (int)(mid - trace_at(viz, x, dw) * mid + 0.5f);
    int y0 = prev < 0 ? y : prev < y ? prev + 1 : prev > y ? prev - 1 : y;
    int lo = y0 < y ? y0 : y;
    int hi = y0 < y ? y : y0;

    for (int yy = lo; yy <= hi; yy++) {
      bits[(yy / 4) * self->w + x / 2] |= DOT[yy % 4][x % 2];
    }

    prev = y;
  }

  unsigned char col[3];
  for (int r = 0; r < self->h; r++) {
    /* the colour by how far the row is from the middle */
    float distance = fabsf(((float)r + 0.5f) * 4.0f - (float)dh / 2.0f);
    gradient(viz, distance / ((float)dh / 2.0f), col);

    for (int c = 0; c < self->w; c++) {
      if (bits[r * self->w + c]) {
        put(self, comp, r, c, 0x2800u + bits[r * self->w + c], col);
      }
    }
  }

  free(bits);
}

void ctui_wm_viz_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_VIZ *viz = self->widget_data;
  ctui_wm_viz_well(self, viz);

  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, r, c, ' ', CTUI_COLOR_DEFAULT, viz->bg);
    }
  }

  if (viz->mode == CTUI_WM_VIZ_METER) {
    render_meter(self, comp);
  }

  else if (viz->mode == CTUI_WM_VIZ_WAVE) {
    render_wave(self, comp);
  }

  else {
    render_bars(self, comp);
  }
}

/* --- frames --- */

static long long now_ns(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000000000LL + now.tv_nsec;
}

static int frame(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_VIZ *viz = self->widget_data;
  long long when = now_ns();
  float dt = (float)(when - viz->last_ns) / 1e9f;
  viz->last_ns = when;
  int count = self->w;

  if (self->gfx_render && ctui_wm_zone_kitty()) {
    int cell_w;
    int cell_h;
    cell_px(&cell_w, &cell_h);
    count = ctui_wm_viz_bars_px(viz, self->w * cell_w);
  }

  count = count < 1                      ? 1
          : count > CTUI_WM_VIZ_MAX_BARS ? CTUI_WM_VIZ_MAX_BARS
                                         : count;
  int shown = ctui_wm_viz_step(viz, dt > 0.5f ? 0.5f : dt, count);

  if (!ctui_wm_viz_live(viz, shown) && !viz->unsent) {
    /* flat and silent: the last frame until something loud enough
     * arrives (on_samples() starts them again) */
    ctui_timer_cancel(viz->timer);
    viz->timer = NULL;
    ctui_logf(E_INF, "[CTUI_WM:VIZ] - idle @ tick %d\n", ctui_tick_advance());
  }

  return 1;
}

static void start_frames(CTUI_WIDGET *self) {
  CTUI_WM_VIZ *viz = self->widget_data;
  if (!viz->timer) {
    viz->last_ns = now_ns();
    viz->timer = ctui_timer_register(1000 / viz->fps, self, frame);
  }
}

static void on_samples(void *data, const float *samples, size_t count,
                       int rate) {
  CTUI_WIDGET *self = data;
  CTUI_WM_VIZ *viz = self->widget_data;

  ctui_wm_viz_feed(viz, samples, count, rate);
  if (viz->heard && viz->capturing) {
    start_frames(self);
  }
}

/* frames start with the first block loud enough to show: a sink kept
 * running in silence never starts them */
static void on_capturing(void *data, int on) {
  ((CTUI_WM_VIZ *)((CTUI_WIDGET *)data)->widget_data)->capturing = on;
}

void ctui_wm_viz_setup(CTUI_WIDGET *self) {
  CTUI_WM_VIZ *viz = self->widget_data;
  CTUI_WM_VIZ_PW_CB callbacks = {
      .samples = on_samples, .capturing = on_capturing, .data = self};

  viz->pw = ctui_wm_viz_pw_start(viz->source, &callbacks, self);
}
