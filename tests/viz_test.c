/* The visualizer plugin (plugins/viz/): which PipeWire node it captures
 * (the default sink, a named source, only while running), the default
 * sink out of the metadata's JSON, its settings, the frames (a tone lands
 * in its bar, the view falls flat once nothing plays), the text tiers
 * (eighth blocks, braille) and the kitty pixels. */

/* setenv, mkdtemp (drawn_fixture.h) */
#define _DEFAULT_SOURCE

#include "viz.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static CTUI_WM_PW_NODE node(unsigned id, const char *name, int sink,
                            int running) {
  CTUI_WM_PW_NODE n = {.id = id, .sink = sink, .running = running};
  snprintf(n.name, sizeof n.name, "%s", name);
  return n;
}

static void test_pick(void) {
  CTUI_WM_PW_NODE nodes[] = {
      node(40, "alsa_output.scarlett", 1, 1),
      node(41, "alsa_output.hdmi", 1, 0),
      node(42, "alsa_input.mic", 0, 1),
  };
  CTUI_TEST_ASSERT(ctui_wm_viz_pick(nodes, 3, NULL, "alsa_output.scarlett") ==
                       0,
                   "the default sink, while it runs");
  CTUI_TEST_ASSERT(ctui_wm_viz_pick(nodes, 3, "", "alsa_output.hdmi") == -1,
                   "not while the default sink is idle");
  CTUI_TEST_ASSERT(ctui_wm_viz_pick(nodes, 3, NULL, NULL) == -1,
                   "nothing while the default is unknown");
  CTUI_TEST_ASSERT(ctui_wm_viz_pick(nodes, 3, NULL, "alsa_input.mic") == -1,
                   "a default that names a source isn't a sink to follow");
  CTUI_TEST_ASSERT(
      ctui_wm_viz_pick(nodes, 3, "alsa_input.mic", "alsa_output.scarlett") == 2,
      "\"source\" names a mic, over the default");
  CTUI_TEST_ASSERT(ctui_wm_viz_pick(nodes, 3, "alsa_output.hdmi",
                                    "alsa_output.scarlett") == -1,
                   "a named sink, only while it runs");
  CTUI_TEST_ASSERT(ctui_wm_viz_pick(nodes, 3, "gone", "alsa_output.scarlett") ==
                       -1,
                   "a named node that isn't there: nothing, not the default");
  nodes[1].running = 1;
  CTUI_TEST_ASSERT(ctui_wm_viz_pick(nodes, 3, NULL, "alsa_output.hdmi") == 1,
                   "a switched default is followed");
}

static void test_default_name(void) {
  char name[64];
  CTUI_TEST_ASSERT(
      ctui_wm_pw_default_name("{ \"name\": \"alsa_output.usb-Focusrite\" }",
                              name, sizeof name) == 0 &&
          strcmp(name, "alsa_output.usb-Focusrite") == 0,
      "the node.name out of default.audio.sink's JSON (%s)", name);
  CTUI_TEST_ASSERT(ctui_wm_pw_default_name(NULL, name, sizeof name) == -1 &&
                       ctui_wm_pw_default_name("{}", name, sizeof name) == -1,
                   "a cleared or empty value is no default");
}

static int parse(const char *json, CTUI_WM_VIZ *v, char *err, size_t cap) {
  CTUI_JSON *j = ctui_json_parse(json, err, cap);
  ctui_wm_viz_init(v);
  int rc = j ? ctui_wm_viz_parse(v, j, err, cap) : -1;
  ctui_json_free(j);
  return rc;
}

static void test_settings(void) {
  static CTUI_WM_VIZ v;
  char err[256] = "";
  CTUI_TEST_ASSERT(parse("{\"widget\":\"viz\"}", &v, err, sizeof err) == 0 &&
                       v.mode == CTUI_WM_VIZ_BARS && v.fps == 30 &&
                       v.floor_db == -60.0f && v.peaks && !v.source[0],
                   "defaults: bars, 30 fps, -60 dBFS up, peaks, the default "
                   "sink");
  CTUI_TEST_ASSERT(
      parse("{\"mode\":\"meter\",\"fps\":60,\"range\":[-48,-6],\"low\":"
            "\"#000000\",\"high\":\"#ff8000\",\"bar_width\":2,\"gap\":0,"
            "\"peaks\":false,\"source\":\"alsa_input.mic\"}",
            &v, err, sizeof err) == 0 &&
          v.mode == CTUI_WM_VIZ_METER && v.fps == 60 && v.floor_db == -48.0f &&
          v.top_db == -6.0f && v.high[0] == 0xff && v.high[1] == 0x80 &&
          v.bar_px == 2 && v.gap_px == 0 && !v.peaks &&
          strcmp(v.source, "alsa_input.mic") == 0,
      "every setting read (%s)", err);
  CTUI_TEST_ASSERT(parse("{\"mode\":\"fire\"}", &v, err, sizeof err) == -1 &&
                       strstr(err, "\"mode\""),
                   "an unknown mode is an error: %s", err);
  CTUI_TEST_ASSERT(parse("{\"range\":[-80,0]}", &v, err, sizeof err) == -1 &&
                       parse("{\"range\":[-10,-9]}", &v, err, sizeof err) ==
                           -1 &&
                       parse("{\"range\":-50}", &v, err, sizeof err) == -1,
                   "a range below -60, too narrow or not a pair: %s", err);
  CTUI_TEST_ASSERT(parse("{\"low\":\"blue\"}", &v, err, sizeof err) == -1 &&
                       parse("{\"fps\":0}", &v, err, sizeof err) == -1,
                   "a colour that isn't #rrggbb, 0 fps: %s", err);
}

/* rate/fps samples of a full-scale sine at hz, as PipeWire would hand
 * them over */
static void play(CTUI_WM_VIZ *v, float hz, int rate, int frames) {
  static float buf[48000];
  static double phase;
  int n = rate / 30;
  for (int f = 0; f < frames; f++) {
    for (int i = 0; i < n; i++) {
      buf[i] = (float)sin(phase);
      phase += 2 * 3.14159265358979 * hz / rate;
    }
    ctui_wm_viz_feed(v, buf, (size_t)n, rate);
    ctui_wm_viz_step(v, 1.0f / 30, 28);
  }
}

static void test_frames(void) {
  static CTUI_WM_VIZ v;
  ctui_wm_viz_init(&v);
  CTUI_TEST_ASSERT(ctui_wm_viz_step(&v, 1.0f / 30, 28) == 0,
                   "nothing playing, nothing shown");
  v.capturing = 1;
  play(&v, 1000, 48000, 10);
  int loudest = 0;
  for (int i = 1; i < 28; i++) {
    loudest = v.level[i] > v.level[loudest] ? i : loudest;
  }
  /* c-µdsp's spectrum test pins 1 kHz at 44.1 kHz to bar 15/28 */
  CTUI_TEST_ASSERT(loudest == 15 && v.level[15] > -20.0f,
                   "a 1 kHz tone lights bar 15 of 28 (bar %d, %.1f dB)",
                   loudest, v.level[loudest]);
  CTUI_TEST_ASSERT(v.peak[15] >= v.level[15], "its peak sits on it");

  v.capturing = 0;
  int frames = 0;
  while (ctui_wm_viz_step(&v, 1.0f / 30, 28) && frames < 300) {
    frames++;
  }
  CTUI_TEST_ASSERT(frames > 5 && frames < 150,
                   "stopped: it falls flat in a few seconds, then says so "
                   "(%d frames)",
                   frames);

  ctui_wm_viz_init(&v);
  v.mode = CTUI_WM_VIZ_METER;
  v.capturing = 1;
  play(&v, 440, 48000, 15);
  CTUI_TEST_ASSERT(fabsf(v.level[0] - -3.0f) < 1.0f && fabsf(v.peak[0]) < 0.5f,
                   "meter: a full-scale sine reads -3 dBFS RMS, a 0 dBFS "
                   "peak (%.2f, %.2f)",
                   v.level[0], v.peak[0]);

  ctui_wm_viz_init(&v);
  v.mode = CTUI_WM_VIZ_WAVE;
  v.capturing = 1;
  play(&v, 440, 48000, 30);
  float lo = 0, hi = 0;
  for (int i = 0; i < UDSP_SCOPE_POINTS; i++) {
    lo = v.trace[i] < lo ? v.trace[i] : lo;
    hi = v.trace[i] > hi ? v.trace[i] : hi;
  }
  CTUI_TEST_ASSERT(hi > 0.8f && lo < -0.8f && v.trace[0] > -0.1f &&
                       v.trace[0] < 0.2f,
                   "wave: a triggered trace starting at a rising zero, "
                   "scaled to the height (%.2f..%.2f, first %.2f)",
                   lo, hi, v.trace[0]);
}

/* a sink kept running in silence (a loopback) doesn't keep frames going,
 * its noise floor neither; something loud enough to show does */
static void test_idle(void) {
  static CTUI_WM_VIZ v;
  static float buf[1600];
  ctui_wm_viz_init(&v);
  v.capturing = 1;
  ctui_wm_viz_feed(&v, buf, 1600, 48000);
  int shown = ctui_wm_viz_step(&v, 1.0f / 30, 28);
  CTUI_TEST_ASSERT(!v.heard && !ctui_wm_viz_live(&v, shown),
                   "digital silence while capturing: frames stop");
  for (int i = 0; i < 1600; i++) {
    buf[i] = (i % 2 ? 1 : -1) * 3e-4f; /* about -70 dBFS */
  }
  ctui_wm_viz_feed(&v, buf, 1600, 48000);
  shown = ctui_wm_viz_step(&v, 1.0f / 30, 28);
  CTUI_TEST_ASSERT(!ctui_wm_viz_live(&v, shown),
                   "a noise floor under the range's floor: frames stop");
  play(&v, 1000, 48000, 1);
  CTUI_TEST_ASSERT(v.heard && ctui_wm_viz_live(&v, 1) && !v.heard,
                   "a tone is heard, keeps frames going, and heard clears");
  v.capturing = 0;
  ctui_wm_viz_feed(&v, buf, 1, 48000);
  play(&v, 1000, 48000, 1);
  CTUI_TEST_ASSERT(!ctui_wm_viz_live(&v, 0),
                   "not capturing: only what's still shown counts");
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_SCREEN *render(CTUI_WM_VIZ *v, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, v, ctui_wm_viz_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);
  return screen;
}

static void test_text(void) {
  static CTUI_WM_VIZ v;
  ctui_wm_viz_init(&v);
  v.n_bars = 4;
  v.level[0] = -60.0f;  /* nothing */
  v.level[1] = -30.0f;  /* half: 8 of 16 eighths */
  v.level[2] = -56.25f; /* one of 16 eighths */
  v.level[3] = 0.0f;    /* full */
  CTUI_SCREEN *s = render(&v, 2, 4);
  CTUI_TEST_ASSERT(
      ctui_test_cell(s, 1, 0) == ' ' && ctui_test_cell(s, 1, 1) == 0x2588 &&
          ctui_test_cell(s, 0, 1) == ' ' && ctui_test_cell(s, 1, 2) == 0x2581 &&
          ctui_test_cell(s, 0, 3) == 0x2588,
      "bars: eighth blocks up from the bottom, one per column");
  CTUI_CELL *c = &s->cells[1 * 4 + 1];
  CTUI_TEST_ASSERT(c->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       s->cells[0 * 4 + 3].fg_r > c->fg_r,
                   "in the gradient's colours, low at the bottom");
  ctui_screen_free(s);

  v.mode = CTUI_WM_VIZ_METER;
  v.level[0] = -30.0f; /* 20 of 40 eighths */
  v.peak[0] = -6.0f;
  s = render(&v, 1, 5);
  CTUI_TEST_ASSERT(
      ctui_test_cell(s, 0, 1) == 0x2588 && ctui_test_cell(s, 0, 2) == 0x258C &&
          ctui_test_cell(s, 0, 3) == ' ' && ctui_test_cell(s, 0, 4) == 0x2595,
      "meter: filled from the left, the peak marked");
  ctui_screen_free(s);

  v.mode = CTUI_WM_VIZ_WAVE;
  for (int i = 0; i < UDSP_SCOPE_POINTS; i++) {
    v.trace[i] = 0.0f;
  }
  s = render(&v, 1, 3);
  /* 4 dots high, the middle rounds to the third row: dots 3 and 6 */
  CTUI_TEST_ASSERT(ctui_test_cell(s, 0, 0) == 0x2800 + 0x24 &&
                       ctui_test_cell(s, 0, 2) == 0x2800 + 0x24,
                   "wave: silence is a flat braille line (%x)",
                   ctui_test_cell(s, 0, 0));
  v.trace[0] = 1.0f;
  ctui_screen_free(s);
  s = render(&v, 1, 3);
  CTUI_TEST_ASSERT(ctui_test_cell(s, 0, 0) & 0x01,
                   "a peak at the start reaches the top dot");
  ctui_screen_free(s);
}

static const unsigned char *pixel(const unsigned char *rgba, int w, int x,
                                  int y) {
  return rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
}

static void test_paint(void) {
  static CTUI_WM_VIZ v;
  ctui_wm_viz_init(&v);
  int w = 20, h = 10;
  unsigned char *rgba = malloc((size_t)w * (size_t)h * 4);
  CTUI_TEST_ASSERT(ctui_wm_viz_bars_px(&v, w) == 5 &&
                       ctui_wm_viz_bars_px(&v, 2) == 1,
                   "3 px bars, 1 px gaps: 5 in 20 px, at least one");
  v.n_bars = 5;
  v.level[0] = 0.0f;
  v.level[1] = -30.0f;
  v.peak[1] = -12.0f;
  ctui_wm_viz_paint(&v, rgba, w, h);
  CTUI_TEST_ASSERT(pixel(rgba, w, 0, 0)[3] == 255 &&
                       pixel(rgba, w, 2, 9)[3] == 255 &&
                       pixel(rgba, w, 3, 9)[3] == 0,
                   "bars: a full bar is 3 px wide and full height, the gap "
                   "transparent");
  CTUI_TEST_ASSERT(pixel(rgba, w, 4, 4)[3] == 0 &&
                       pixel(rgba, w, 4, 5)[3] == 255,
                   "a -30 dB bar is half high");
  CTUI_TEST_ASSERT(pixel(rgba, w, 4, 2)[3] == 255 &&
                       pixel(rgba, w, 4, 3)[3] == 0,
                   "its peak a line above it");
  CTUI_TEST_ASSERT(pixel(rgba, w, 0, 9)[0] == v.low[0] &&
                       pixel(rgba, w, 0, 0)[0] == v.high[0],
                   "the gradient runs low to high, bottom to top");

  v.mode = CTUI_WM_VIZ_METER;
  v.level[0] = -30.0f;
  v.peak[0] = 0.0f;
  ctui_wm_viz_paint(&v, rgba, w, h);
  CTUI_TEST_ASSERT(pixel(rgba, w, 9, 5)[3] == 255 &&
                       pixel(rgba, w, 10, 5)[3] == 0 &&
                       pixel(rgba, w, 19, 0)[3] == 255,
                   "meter: half filled from the left, the peak at the end");
  ctui_wm_viz_release(&v);
  free(rgba);
}

/* --- the bar painter against the one it replaced (per pixel, the
 * gradient per bar and row: plugins/viz/vizview.c before session 79),
 * verbatim but for the names --- */
#define SHOWN_DB_REF 0.5f
static float ref_frac(const CTUI_WM_VIZ *v, float db) {
  float f = (db - v->floor_db) / (v->top_db - v->floor_db);
  return f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
}
static void ref_gradient(const CTUI_WM_VIZ *v, float t, unsigned char rgb[3]) {
  t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
  for (int i = 0; i < 3; i++) {
    rgb[i] = (unsigned char)(v->low[i] + (v->high[i] - v->low[i]) * t + 0.5f);
  }
}
static void ref_px(unsigned char *rgba, int w, int x, int y,
                   const unsigned char rgb[3]) {
  unsigned char *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
  p[0] = rgb[0];
  p[1] = rgb[1];
  p[2] = rgb[2];
  p[3] = 255;
}
static void ref_peak_rgb(const CTUI_WM_VIZ *v, unsigned char rgb[3]) {
  for (int i = 0; i < 3; i++) {
    rgb[i] = (unsigned char)((v->high[i] + 255) / 2);
  }
}
static void ref_paint_bars(const CTUI_WM_VIZ *v, unsigned char *rgba, int w,
                           int h) {
  int n = v->n_bars > 0 ? v->n_bars : 1;
  int stride = v->bar_px + v->gap_px;
  int x0 = (w - (n * stride - v->gap_px)) / 2; /* centred */
  unsigned char col[3], pk[3];
  ref_peak_rgb(v, pk);
  for (int b = 0; b < n; b++) {
    int top = h - (int)(ref_frac(v, v->level[b]) * (float)h + 0.5f);
    for (int y = top; y < h; y++) {
      ref_gradient(v, (float)(h - 1 - y) / (float)(h > 1 ? h - 1 : 1), col);
      for (int x = x0 + b * stride; x < x0 + b * stride + v->bar_px; x++) {
        if (x >= 0 && x < w) {
          ref_px(rgba, w, x, y, col);
        }
      }
    }
    int py = h - 1 - (int)(ref_frac(v, v->peak[b]) * (float)(h - 1) + 0.5f);
    if (v->peaks && v->peak[b] > v->floor_db + SHOWN_DB_REF && py < top) {
      for (int x = x0 + b * stride; x < x0 + b * stride + v->bar_px; x++) {
        if (x >= 0 && x < w) {
          ref_px(rgba, w, x, py, pk);
        }
      }
    }
  }
}

static void ref_paint_bars_full(const CTUI_WM_VIZ *v, unsigned char *rgba,
                                int w, int h) {
  memset(rgba, 0, (size_t)w * (size_t)h * 4);
  ref_paint_bars(v, rgba, w, h);
}

static void test_paint_bars_matches_reference(void) {
  static CTUI_WM_VIZ v;
  static const int SIZES[][2] = {{216, 20}, {312, 30}, {1, 1},    {7, 3},
                                 {33, 17},  {5, 40},   {1000, 9}, {97, 64}};
  unsigned int seed = 99;
  int bad = 0, runs = 0;
  for (size_t s = 0; s < sizeof SIZES / sizeof SIZES[0]; s++) {
    int w = SIZES[s][0], h = SIZES[s][1];
    size_t sz = (size_t)w * (size_t)h * 4;
    unsigned char *got = malloc(sz), *want = malloc(sz);
    for (int trial = 0; trial < 60; trial++, runs++) {
      ctui_wm_viz_init(&v);
      seed = seed * 1103515245u + 12345u;
      v.bar_px = 1 + (int)(seed >> 16) % 5;
      v.gap_px = (int)(seed >> 20) % 3;
      v.peaks = trial % 4 != 0;
      int fit = ctui_wm_viz_bars_px(&v, w);
      /* sometimes more bars than fit: they run off both edges */
      v.n_bars = trial % 5 == 0 ? fit + 3 : fit;
      v.n_bars =
          v.n_bars > CTUI_WM_VIZ_MAX_BARS ? CTUI_WM_VIZ_MAX_BARS : v.n_bars;
      for (int b = 0; b < v.n_bars; b++) {
        seed = seed * 1103515245u + 12345u;
        v.level[b] = -70.0f + (float)((seed >> 8) % 7500) / 100.0f;
        v.peak[b] = v.level[b] + (float)((seed >> 3) % 2000) / 100.0f;
      }
      ref_paint_bars_full(&v, want, w, h);
      memset(got, 0xAB, sz); /* every pixel must be written */
      ctui_wm_viz_paint(&v, got, w, h);
      bad += memcmp(got, want, sz) != 0;
      ctui_wm_viz_release(&v);
    }
    free(got);
    free(want);
  }
  CTUI_TEST_ASSERT(
      !bad,
      "bars: the vector painter is pixel-identical to the per-pixel one "
      "(%d of %d frames differ; sizes 1x1..1000x9, bars off the edges)",
      bad, runs);
}

/* the mirrored ring: ring + pos is the last CTUI_WM_VIZ_N samples in order,
 * across any number of wraps -- mapped (a memfd twice) or, forced here,
 * the plain buffer written twice */
static void test_ring_view(void) {
  static CTUI_WM_VIZ v;
  static float s[3000], want[CTUI_WM_VIZ_N];
  for (int plain = 0; plain < 2; plain++) {
    ctui_wm_viz_init(&v);
    if (plain) {
      v.ring = aligned_alloc(64, 2 * CTUI_WM_VIZ_N * sizeof(float));
      memset(v.ring, 0, 2 * CTUI_WM_VIZ_N * sizeof(float));
      v.ring_mapped = 0;
      v.rate = 48000; /* no clearing on the first feed */
    }
    float next = 1.0f;
    int ok = 1;
    static const size_t CHUNKS[] = {1600, 700, 2048, 1, 3000, 999, 1600, 5};
    for (size_t c = 0; c < sizeof CHUNKS / sizeof CHUNKS[0]; c++) {
      for (size_t i = 0; i < CHUNKS[c]; i++) {
        s[i] = next++;
      }
      ctui_wm_viz_feed(&v, s, CHUNKS[c], 48000);
      /* the last CTUI_WM_VIZ_N values fed: next - N .. next - 1 (0 before) */
      for (int i = 0; i < CTUI_WM_VIZ_N; i++) {
        float x = next - CTUI_WM_VIZ_N + (float)i;
        want[i] = x >= 1.0f ? x : 0.0f;
      }
      ok &= !memcmp(v.ring + v.pos, want, sizeof want);
    }
    CTUI_TEST_ASSERT(
        ok && (plain || v.ring_mapped),
        "the %s ring: ring + pos is the last %d samples in order after "
        "every feed, across wraps",
        plain ? "double-written" : "mapped", CTUI_WM_VIZ_N);
    ctui_wm_viz_release(&v);
  }
}

/* the kitty tier's frames: unchanged bars aren't painted; what is painted
 * is ctui_wm_viz_paint()'s image */
static void test_frame_image(void) {
  static CTUI_WM_VIZ v;
  ctui_wm_viz_init(&v);
  int w = 57, h = 13;
  v.n_bars = ctui_wm_viz_bars_px(&v, w);
  for (int b = 0; b < v.n_bars; b++) {
    v.level[b] = v.peak[b] = -60.0f + (float)(b * 7 % 60);
  }
  unsigned char *ref = malloc((size_t)w * h * 4);
  int first = ctui_wm_viz_frame_image(&v, NULL, w, h);
  int again = ctui_wm_viz_frame_image(&v, NULL, w, h);
  v.level[2] += 0.01f; /* not a pixel's worth */
  int tiny = ctui_wm_viz_frame_image(&v, NULL, w, h);
  v.level[2] = 0.0f;
  int moved = ctui_wm_viz_frame_image(&v, NULL, w, h);
  ctui_wm_viz_paint(&v, ref, w, h);
  CTUI_TEST_ASSERT(
      first == 1 && again == 0 && tiny == 0 && moved == 1,
      "bars: a frame is made when a bar moves a pixel, not otherwise "
      "(%d %d %d %d)",
      first, again, tiny, moved);
  CTUI_TEST_ASSERT(!memcmp(v.rgba, ref, (size_t)w * h * 4),
                   "the frame's image is what ctui_wm_viz_paint() paints");
  int resized = ctui_wm_viz_frame_image(&v, NULL, w + 8, h);
  CTUI_TEST_ASSERT(resized == 1, "a new size is a new frame");
  v.mode = CTUI_WM_VIZ_METER;
  v.level[0] = -20.0f;
  int m1 = ctui_wm_viz_frame_image(&v, NULL, w, h),
      m2 = ctui_wm_viz_frame_image(&v, NULL, w, h);
  CTUI_TEST_ASSERT(m1 == 1 && m2 == 0,
                   "meter: compared by pixels, same result");
  ctui_wm_viz_release(&v);
  free(ref);
}

/* the widget's way: frames painted over the last one in the terminal's
 * buffer (out), bars only where they moved -- always the full image */
static void test_frame_image_out(void) {
  static CTUI_WM_VIZ v;
  ctui_wm_viz_init(&v);
  int w = 57, h = 13;
  size_t len = (size_t)w * h * 4;
  v.n_bars = ctui_wm_viz_bars_px(&v, w);
  unsigned char *out = malloc(len), *ref = malloc(len);
  memset(out, 0x5a, len); /* whatever the buffer held */
  int ok = 1, sent = 0;
  unsigned seed = 7;
  for (int f = 0; f < 200; f++) {
    for (int b = 0; b < v.n_bars; b++) {
      seed = seed * 1103515245u + 12345u;
      if (seed >> 28 < 5) {
        v.level[b] = -60.0f + (float)(seed >> 16 & 63);
        v.peak[b] = v.level[b] + (float)(seed >> 8 & 7);
      }
    }
    sent += ctui_wm_viz_frame_image(&v, out, w, h);
    ctui_wm_viz_paint(&v, ref, w, h);
    ok &= !memcmp(out, ref, len);
  }
  CTUI_TEST_ASSERT(ok && sent > 0 && v.rgba == NULL,
                   "bars into the terminal's buffer: every frame the full "
                   "image (%d sent), no buffer of its own",
                   sent);
  v.mode = CTUI_WM_VIZ_WAVE;
  int w1 = ctui_wm_viz_frame_image(&v, out, w, h);
  ctui_wm_viz_paint(&v, ref, w, h);
  CTUI_TEST_ASSERT(w1 == 1 && !memcmp(out, ref, len) &&
                       ctui_wm_viz_frame_image(&v, out, w, h) == 0,
                   "wave into it: compared in its own buffers, copied in "
                   "when it differs");
  ctui_wm_viz_release(&v);
  free(out);
  free(ref);
}

/* in a look: the accent turning warm, a sunken well under the cells */
static void test_look(void) {
  static CTUI_WM_VIZ v;
  char err[256] = "";
  drawn_begin();
  CTUI_TEST_ASSERT(parse("{}", &v, err, sizeof err) == 0 && v.low[0] == 0 &&
                       v.low[2] == 0x80 && v.high[0] == 0xff &&
                       v.high[1] == 0xff && v.high[2] == 0 && v.well,
                   "win95: the accent (navy) up to warm (yellow), a well");
  CTUI_SCREEN *s = render(&v, 1, 6);
  CTUI_TEST_ASSERT(v.under.nput == 1 && v.under.put[0].cols == 6 &&
                       v.under.put[0].rows == 1,
                   "the well under the widget's cells");
  ctui_screen_free(s);
  CTUI_WIDGET w = ctui_widget_make(0, 0, 6, 1, &v, ctui_wm_viz_render, NULL);
  CTUI_TEST_ASSERT(ctui_wm_viz_well(&w, &v) == 2,
                   "the frame goes 2 px in (95's field edge)");
  ctui_wm_viz_release(&v);
  CTUI_TEST_ASSERT(
      parse("{\"low\":\"#102030\",\"well\":false}", &v, err, sizeof err) == 0 &&
          v.low[0] == 0x10 && v.high[0] == 0xff && !v.well &&
          ctui_wm_viz_well(&w, &v) == 0 && v.under.nput == 0,
      "\"low\" over the look's, \"well\": false bare");
  ctui_wm_viz_release(&v);
  drawn_end();
}

int main(void) {
  ctui_log_init(E_ALL);
  test_look();
  test_pick();
  test_default_name();
  test_settings();
  test_frames();
  test_idle();
  test_text();
  test_paint();
  test_paint_bars_matches_reference();
  test_ring_view();
  test_frame_image();
  test_frame_image_out();
  return ctui_test_summary();
}
