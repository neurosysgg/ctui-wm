/* clock_gettime() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "vizview.h"

#include "analyze.h"
#include "ballistics.h"
#include "widgets/runtime.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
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
  for (int i = 0; i < CTUI_WM_VIZ_MAX_BARS; i++) {
    v->level[i] = v->peak[i] = UDSP_DBFS_FLOOR;
  }
  static unsigned int next_id = VIZ_FIRST_ID;
  v->image_id = next_id++;
}

void ctui_wm_viz_feed(CTUI_WM_VIZ *v, const float *s, size_t n, int rate) {
  if (rate != v->rate) {
    memset(v->ring, 0, sizeof v->ring);
    v->rate = rate;
  }
  if (!v->heard &&
      udsp_analyze_dbfs(udsp_analyze_peak(s, n)) > v->floor_db) {
    v->heard = 1;
  }
  if (n > UDSP_FFT_N) {
    s += n - UDSP_FFT_N;
    n = UDSP_FFT_N;
  }
  for (size_t i = 0; i < n; i++) {
    v->ring[v->pos] = s[i];
    v->pos = (v->pos + 1) % UDSP_FFT_N;
  }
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

/* the ring, oldest first, into tail */
static void unroll(CTUI_WM_VIZ *v) {
  int first = UDSP_FFT_N - v->pos;
  memcpy(v->tail, v->ring + v->pos, (size_t)first * sizeof(float));
  memcpy(v->tail + first, v->ring, (size_t)v->pos * sizeof(float));
}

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
    unroll(v);
    udsp_spectrum_bars(v->tail, v->rate, v->scratch_re, v->scratch_im, target,
                       n);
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
    unroll(v);
    int n = v->rate / (v->fps > 0 ? v->fps : 30);
    n = n < 256 ? 256 : n > UDSP_FFT_N ? UDSP_FFT_N : n;
    const float *last = v->tail + UDSP_FFT_N - n;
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
    unroll(v);
    udsp_scope_extract(v->tail, UDSP_FFT_N, target);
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

static void paint_bars(const CTUI_WM_VIZ *v, unsigned char *rgba, int w,
                       int h) {
  int n = v->n_bars > 0 ? v->n_bars : 1;
  int stride = v->bar_px + v->gap_px;
  int x0 = (w - (n * stride - v->gap_px)) / 2; /* centred */
  unsigned char col[3], pk[3];
  peak_rgb(v, pk);
  for (int b = 0; b < n; b++) {
    int top = h - (int)(frac(v, v->level[b]) * (float)h + 0.5f);
    for (int y = top; y < h; y++) {
      gradient(v, (float)(h - 1 - y) / (float)(h > 1 ? h - 1 : 1), col);
      for (int x = x0 + b * stride; x < x0 + b * stride + v->bar_px; x++) {
        if (x >= 0 && x < w) {
          px(rgba, w, x, y, col);
        }
      }
    }
    int py = h - 1 - (int)(frac(v, v->peak[b]) * (float)(h - 1) + 0.5f);
    if (v->peaks && v->peak[b] > v->floor_db + SHOWN_DB && py < top) {
      for (int x = x0 + b * stride; x < x0 + b * stride + v->bar_px; x++) {
        if (x >= 0 && x < w) {
          px(rgba, w, x, py, pk);
        }
      }
    }
  }
}

static void paint_meter(const CTUI_WM_VIZ *v, unsigned char *rgba, int w,
                        int h) {
  int fill = (int)(frac(v, v->level[0]) * (float)w + 0.5f);
  unsigned char col[3], pk[3];
  for (int x = 0; x < fill; x++) {
    gradient(v, (float)x / (float)(w > 1 ? w - 1 : 1), col);
    for (int y = 0; y < h; y++) {
      px(rgba, w, x, y, col);
    }
  }
  if (v->peaks && v->peak[0] > v->floor_db + SHOWN_DB) {
    peak_rgb(v, pk);
    int x = (int)(frac(v, v->peak[0]) * (float)(w - 1) + 0.5f);
    for (int dx = x - 1; dx <= x; dx++) {
      for (int y = 0; dx >= 0 && y < h; y++) {
        px(rgba, w, dx, y, pk);
      }
    }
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

void ctui_wm_viz_paint(const CTUI_WM_VIZ *v, unsigned char *rgba, int px_w,
                       int px_h) {
  memset(rgba, 0, (size_t)px_w * (size_t)px_h * 4);
  if (v->mode == CTUI_WM_VIZ_METER) {
    paint_meter(v, rgba, px_w, px_h);
  } else if (v->mode == CTUI_WM_VIZ_WAVE) {
    paint_wave(v, rgba, px_w, px_h);
  } else {
    paint_bars(v, rgba, px_w, px_h);
  }
}

/* one cell's pixels: TIOCGWINSZ, or a guess where it says nothing */
static void cell_px(int *cw, int *ch) {
  struct winsize ws = {0};
  ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws);
  *cw = ws.ws_col && ws.ws_xpixel ? ws.ws_xpixel / ws.ws_col : 10;
  *ch = ws.ws_row && ws.ws_ypixel ? ws.ws_ypixel / ws.ws_row : 20;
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
  size_t need = (size_t)pw * (size_t)ph * 4;
  if (need > v->rgba_cap) {
    free(v->rgba);
    free(v->sent);
    v->rgba = malloc(need);
    v->sent = malloc(need);
    v->rgba_cap = need;
    v->sent_pw = 0; /* nothing sent at this size */
  }
  ctui_wm_viz_paint(v, v->rgba, pw, ph);
  if (v->sent_pw == pw && v->sent_ph == ph && v->sent_x == self->x &&
      v->sent_y == self->y && v->sent_w == self->w && v->sent_h == self->h &&
      memcmp(v->rgba, v->sent, need) == 0) {
    return;
  }
  ctui_gfx_kitty_display(self->y + 1, self->x + 1, self->w, self->h, v->rgba,
                         pw, ph, v->image_id, 0);
  unsigned char *t = v->sent;
  v->sent = v->rgba;
  v->rgba = t;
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
  const CTUI_WM_VIZ *v = self->widget_data;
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
  if (!ctui_wm_viz_live(v, shown)) {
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
