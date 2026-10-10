/* ctui-audio (apps/audio/): the spool and its sidecar round trip, the block
 * summaries (known tones in known bands, the short last block), the piece
 * list's render against the same stretches cut from plain arrays (gain
 * ramps, mono <-> stereo), inserting into it, editing it (random cuts,
 * pastes, gains and fades against the same edits on plain arrays; the
 * peak; undo/redo and its cap), a lane's columns from
 * crafted takes (summaries, the samples when zoomed in, a piece's gain),
 * the spectrogram's bands, columns and raster,
 * the vector raster against a plain one, WAV/FLAC written by the export
 * and read back by the decode, the recording ring under a fake producer
 * (what's ready, dropouts, the meter; a producer thread against the UI's
 * preparing), and a take left behind recovered, in a tmpdir. */
#define _GNU_SOURCE

#include "audio/decode.h"
#include "audio/doc.h"
#include "audio/export.h"
#include "audio/lane.h"
#include "audio/spool.h"
#include "audio/summary.h"
#include "audio/take.h"

#include "ctui.h"
#include "ctui_test.h"

#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[256];

static int files_in(const char *dir) {
  DIR *d = opendir(dir);
  int n = 0;
  struct dirent *e;
  while (d && (e = readdir(d))) {
    n += e->d_name[0] != '.';
  }
  if (d) {
    closedir(d);
  }
  return n;
}

static unsigned g_seed = 1;
static unsigned rnd(void) {
  g_seed = g_seed * 1103515245u + 12345u;
  return g_seed >> 8;
}

/* a source of n frames filled by f(frame, channel) */
static void source_fill(CTUI_WM_AUDIO_SOURCE *s, int rate, int ch, size_t n,
                        float (*f)(size_t, int)) {
  int rc = ctui_wm_audio_source_create(s, g_dir, rate, ch, "", 0);
  rc = rc == 0 ? ctui_wm_audio_source_reserve(s, n) : rc;
  CTUI_TEST_ASSERT(rc == 0, "source of %zu frames made", n);
  if (rc != 0) {
    exit(1);
  }
  for (size_t i = 0; i < n; i++) {
    for (int c = 0; c < ch; c++) {
      ctui_wm_audio_source_at(s, i)[c] = f(i, c);
    }
  }
  ctui_wm_audio_source_publish(s, n);
}

static float ramp_fn(size_t i, int c) {
  return (float)((double)(i % 1000) / 1000.0) * (c ? -1.0f : 1.0f);
}

/* --- the spool --- */

static void test_spool(void) {
  CTUI_WM_AUDIO_SOURCE s;
  int rc = ctui_wm_audio_source_create(&s, g_dir, 44100, 2, "/x/song.flac", 0);
  CTUI_TEST_ASSERT(rc == 0 && s.map, "spool: a source is made");
  CTUI_TEST_ASSERT(ctui_wm_audio_source_reserve(&s, 5000) == 0,
                   "spool: room for 5000 frames");
  for (size_t i = 0; i < 5000; i++) {
    ctui_wm_audio_source_at(&s, i)[0] = ramp_fn(i, 0);
    ctui_wm_audio_source_at(&s, i)[1] = ramp_fn(i, 1);
  }
  ctui_wm_audio_source_publish(&s, 5000);
  CTUI_TEST_ASSERT(ctui_wm_audio_source_finish(&s) == 0,
                   "spool: finished (cut to its frames)");
  struct stat st;
  CTUI_TEST_ASSERT(stat(s.path, &st) == 0 && st.st_size == 5000 * 8,
                   "spool: the file holds exactly its frames (%lld bytes)",
                   (long long)st.st_size);
  char side[CTUI_WM_AUDIO_PATH];
  snprintf(side, sizeof side, "%s", s.side);
  ctui_wm_audio_source_close(&s, 0);

  CTUI_WM_AUDIO_SOURCE r;
  rc = ctui_wm_audio_source_open(&r, side);
  CTUI_TEST_ASSERT(rc == 0 && r.rate == 44100 && r.channels == 2 &&
                       ctui_wm_audio_source_frames(&r) == 5000 &&
                       !strcmp(r.origin, "/x/song.flac"),
                   "spool: reopened from its sidecar (rate, channels, "
                   "frames, origin)");
  int same = rc == 0;
  for (size_t i = 0; same && i < 5000; i++) {
    same = ctui_wm_audio_source_at(&r, i)[0] == ramp_fn(i, 0) &&
           ctui_wm_audio_source_at(&r, i)[1] == ramp_fn(i, 1);
  }
  CTUI_TEST_ASSERT(same, "spool: the frames read back the same");
  ctui_wm_audio_source_close(&r, 1);
  CTUI_TEST_ASSERT(files_in(g_dir) == 0, "spool: removed with its sidecar");

  /* a crash mid-take: the sidecar lags the file; its frames count */
  rc = ctui_wm_audio_source_create(&s, g_dir, 48000, 1, NULL, 0);
  CTUI_TEST_ASSERT(rc == 0, "spool: a take to crash");
  ctui_wm_audio_source_reserve(&s, 100000);
  ctui_wm_audio_source_publish(&s, 3000);
  ctui_wm_audio_source_sync(&s);
  ctui_wm_audio_source_publish(&s, 9000);
  snprintf(side, sizeof side, "%s", s.side);
  ctui_wm_audio_source_close(&s, 0);
  rc = ctui_wm_audio_source_open(&r, side);
  CTUI_TEST_ASSERT(rc == 0 && ctui_wm_audio_source_frames(&r) == 3000,
                   "spool: a crashed take comes back with its synced frames");
  ctui_wm_audio_source_close(&r, 1);

  CTUI_TEST_ASSERT(ctui_wm_audio_source_create(&s, g_dir, 48000, 3, NULL, 0) !=
                           0 &&
                       files_in(g_dir) == 0,
                   "spool: 3 channels refused, nothing left behind");
  FILE *f = fopen("/tmp/ctui-audio-bad.json", "w");
  if (f) {
    fputs("{\"rate\": 0}", f);
    fclose(f);
  }
  CTUI_TEST_ASSERT(ctui_wm_audio_source_open(&r, "/tmp/ctui-audio-bad.json") !=
                       0,
                   "spool: a bad sidecar is refused");
  unlink("/tmp/ctui-audio-bad.json");
}

/* a source's two files renamed as if pid had made them */
static void as_pid(CTUI_WM_AUDIO_SOURCE *s, long pid, const char *tag) {
  char f32[600], side[600];
  snprintf(f32, sizeof f32, "%s/take-1-%ld-%s.f32", g_dir, pid, tag);
  snprintf(side, sizeof side, "%s/take-1-%ld-%s.json", g_dir, pid, tag);
  rename(s->path, f32);
  rename(s->side, side);
}

static void test_sweep(void) {
  CTUI_WM_AUDIO_SOURCE s;
  long dead = 2147483000; /* past any pid_max */
  /* a dead instance's file copy, its recording, an empty recording; ours */
  ctui_wm_audio_source_create(&s, g_dir, 48000, 1, "/music/a.flac", 0);
  ctui_wm_audio_source_reserve(&s, 10);
  ctui_wm_audio_source_publish(&s, 10);
  ctui_wm_audio_source_sync(&s);
  ctui_wm_audio_source_close(&s, 0);
  as_pid(&s, dead, "copy");
  ctui_wm_audio_source_create(&s, g_dir, 48000, 1, NULL, 0);
  ctui_wm_audio_source_reserve(&s, 10);
  ctui_wm_audio_source_publish(&s, 10);
  ctui_wm_audio_source_sync(&s);
  ctui_wm_audio_source_close(&s, 0);
  as_pid(&s, dead, "rec");
  ctui_wm_audio_source_create(&s, g_dir, 48000, 1, NULL, 0);
  ctui_wm_audio_source_close(&s, 0);
  as_pid(&s, dead, "empty");
  ctui_wm_audio_source_create(&s, g_dir, 48000, 1, "/music/b.flac", 0);
  ctui_wm_audio_source_close(&s, 0); /* ours: this process runs */
  char kept[4][CTUI_WM_AUDIO_PATH];
  int n = ctui_wm_audio_spool_sweep(g_dir, kept, 4);
  char want[600];
  snprintf(want, sizeof want, "%s/take-1-%ld-rec.json", g_dir, dead);
  CTUI_TEST_ASSERT(n == 1 && !strcmp(kept[0], want),
                   "sweep: a dead instance's recording is kept (%d)", n);
  CTUI_TEST_ASSERT(files_in(g_dir) == 4,
                   "sweep: its file copy and empty take removed, a running "
                   "instance's left alone (%d files)",
                   files_in(g_dir));
  ctui_wm_audio_source_close(&s, 1);
  CTUI_WM_AUDIO_SOURCE r;
  CTUI_TEST_ASSERT(ctui_wm_audio_source_open(&r, want) == 0 &&
                       ctui_wm_audio_source_frames(&r) == 10,
                   "sweep: the kept one opens");
  ctui_wm_audio_source_close(&r, 1);
  CTUI_TEST_ASSERT(files_in(g_dir) == 0, "sweep: all cleaned up");
}

/* --- summaries --- */

static double g_freq[3] = {
    100, 1000, 12000}; /* 12k: 4 samples a cycle, its peaks sampled */
static int g_tone;
static float tone_fn(size_t i, int c) {
  (void)c;
  return (float)(0.5 * sin(2 * M_PI * g_freq[g_tone] * (double)i / 48000.0));
}

/* band k (at 48 kHz) shows f Hz: its centre within a band or an FFT bin
 * (23 Hz) of f */
static int near_band(int k, double f) {
  double lo, hi;
  ctui_wm_audio_spec_band_hz(48000, k, &lo, &hi);
  double tol = hi - lo > 48000.0 / CTUI_WM_AUDIO_BLOCK
                   ? hi - lo
                   : 48000.0 / CTUI_WM_AUDIO_BLOCK;
  return fabs((lo + hi) / 2 - f) <= tol;
}

/* the spectrogram band f Hz falls in, at 48 kHz */
static int band_of(double f) {
  for (int k = 0; k < CTUI_WM_AUDIO_SPEC_BANDS; k++) {
    double lo, hi;
    ctui_wm_audio_spec_band_hz(48000, k, &lo, &hi);
    if (f >= lo && f < hi) {
      return k;
    }
  }
  return -1;
}

static void test_summary(void) {
  CTUI_WM_AUDIO_ANALYSER *an = ctui_wm_audio_analyser_new(48000);
  static const char *names[3] = {"low", "mid", "high"};
  for (g_tone = 0; g_tone < 3; g_tone++) {
    float x[CTUI_WM_AUDIO_BLOCK];
    for (int i = 0; i < CTUI_WM_AUDIO_BLOCK; i++) {
      x[i] = tone_fn((size_t)i, 0);
    }
    CTUI_WM_AUDIO_SUM s;
    unsigned char spec[CTUI_WM_AUDIO_SPEC_BANDS];
    ctui_wm_audio_summarize(an, x, CTUI_WM_AUDIO_BLOCK, 1, &s, spec);
    /* the spectrogram: the loudest band is the tone's (down low, where a
     * band is narrower than a bin, within a bin of it), at -6 dBFS (a 0.5
     * sine) give or take the window's scalloping; three octaves off, 40
     * dB down */
    int kmax = 0;
    for (int k = 1; k < CTUI_WM_AUDIO_SPEC_BANDS; k++) {
      kmax = spec[k] > spec[kmax] ? k : kmax;
    }
    int kt = band_of(g_freq[g_tone]);
    int kf = band_of(g_tone == 2 ? g_freq[g_tone] / 8 : g_freq[g_tone] * 8);
    double db =
        spec[kmax] / CTUI_WM_AUDIO_SPEC_PER_DB + CTUI_WM_AUDIO_SPEC_FLOOR_DB;
    double far =
        spec[kf] / CTUI_WM_AUDIO_SPEC_PER_DB + CTUI_WM_AUDIO_SPEC_FLOOR_DB;
    CTUI_TEST_ASSERT(near_band(kmax, g_freq[g_tone]) && db > -10 && db < -4 &&
                         far < db - 40,
                     "summary: a %.0f Hz tone's spectrogram peaks in its "
                     "band (%d, want %d) at %.1f dB, %.1f dB 3 octaves off",
                     g_freq[g_tone], kmax, kt, db, far);
    int top = s.band[0] > s.band[1] ? (s.band[0] > s.band[2] ? 0 : 2)
                                    : (s.band[1] > s.band[2] ? 1 : 2);
    float total = s.band[0] + s.band[1] + s.band[2];
    CTUI_TEST_ASSERT(top == g_tone && s.band[top] > 0.9f * total,
                     "summary: a %.0f Hz tone is %s (bands %g %g %g)",
                     g_freq[g_tone], names[g_tone], s.band[0], s.band[1],
                     s.band[2]);
    CTUI_TEST_ASSERT(fabsf(s.hi - 0.5f) < 0.01f && fabsf(s.lo + 0.5f) < 0.01f &&
                         fabsf(s.rms - 0.5f / sqrtf(2)) < 0.01f,
                     "summary: %s tone's extent and RMS (%g..%g, %g)",
                     names[g_tone], s.lo, s.hi, s.rms);
  }
  ctui_wm_audio_analyser_free(an);

  /* fed as it's published: whole blocks only, then the short one */
  CTUI_WM_AUDIO_SOURCE src;
  size_t n = CTUI_WM_AUDIO_BLOCK * 5 / 2;
  source_fill(&src, 48000, 2, n, ramp_fn);
  CTUI_WM_AUDIO_SUMS m;
  ctui_wm_audio_sums_init(&m, 48000, 2);
  ctui_wm_audio_source_publish(&src, CTUI_WM_AUDIO_BLOCK + 10);
  ctui_wm_audio_sums_feed(&m, &src);
  CTUI_TEST_ASSERT(ctui_wm_audio_sums_count(&m) == 1,
                   "summary: 1.x blocks published = 1 summarized");
  ctui_wm_audio_source_publish(&src, n);
  ctui_wm_audio_sums_feed(&m, &src);
  CTUI_TEST_ASSERT(ctui_wm_audio_sums_count(&m) == 2,
                   "summary: 2.5 blocks = 2 until finished");
  ctui_wm_audio_sums_finish(&m, &src);
  ctui_wm_audio_sums_finish(&m, &src); /* twice: no second short block */
  CTUI_TEST_ASSERT(ctui_wm_audio_sums_count(&m) == 3 && m.partial,
                   "summary: finished: 3 (the last one short)");
  const CTUI_WM_AUDIO_SUM *b0 = ctui_wm_audio_sums_at(&m, 0);
  CTUI_TEST_ASSERT(b0[0].hi > 0.99f && b0[0].lo == 0 && b0[1].lo < -0.99f &&
                       b0[1].hi == 0,
                   "summary: each channel its own (left %g..%g, right "
                   "%g..%g)",
                   b0[0].lo, b0[0].hi, b0[1].lo, b0[1].hi);
  ctui_wm_audio_sums_free(&m);
  ctui_wm_audio_source_close(&src, 1);
}

/* --- the piece list --- */

static float idx_fn(size_t i, int c) {
  return (float)i * 1e-5f + (c ? 0.5f : 0.0f);
}

static void test_render(void) {
  CTUI_WM_AUDIO_PIECE lin = {
      .len = 11, .gain = 1, .nramp = 1, .ramp = {{.a = 0, .b = 1, .len = 11}}};
  CTUI_WM_AUDIO_PIECE eq = lin;
  eq.ramp[0].curve = CTUI_WM_AUDIO_EQUAL_POWER;
  CTUI_WM_AUDIO_PIECE down = eq;
  down.ramp[0].a = 1, down.ramp[0].b = 0;
  CTUI_TEST_ASSERT(ctui_wm_audio_piece_gain(&lin, 0) == 0 &&
                       ctui_wm_audio_piece_gain(&lin, 10) == 1 &&
                       fabsf(ctui_wm_audio_piece_gain(&lin, 5) - 0.5f) < 1e-6f,
                   "render: a linear ramp's ends and middle");
  CTUI_TEST_ASSERT(
      fabsf(ctui_wm_audio_piece_gain(&eq, 5) - 0.70710678f) < 1e-5f &&
          fabsf(ctui_wm_audio_piece_gain(&down, 5) - 0.70710678f) < 1e-5f &&
          fabsf(ctui_wm_audio_piece_gain(&down, 10)) < 1e-6f,
      "render: equal-power fades cross at -3 dB");

  CTUI_WM_AUDIO_SOURCE a, b;
  source_fill(&a, 48000, 2, 20000, idx_fn);
  source_fill(&b, 48000, 1, 20000, idx_fn);
  CTUI_WM_AUDIO_SOURCE *src[2] = {&a, &b};

  /* random lists, rendered in random windows, against the same frames
   * worked out one by one */
  int bad = 0;
  for (int round = 0; round < 200 && !bad; round++) {
    CTUI_WM_AUDIO_PIECES l = {0};
    int np = 1 + (int)(rnd() % 6);
    for (int i = 0; i < np; i++) {
      CTUI_WM_AUDIO_PIECE p = {.source = (int)(rnd() % 2),
                               .start = rnd() % 15000,
                               .len = 1 + rnd() % 3000,
                               .gain = (float)(rnd() % 100) / 50.0f,
                               .nramp = (int)(rnd() % 3)};
      for (int k = 0; k < p.nramp; k++) {
        p.ramp[k] = (CTUI_WM_AUDIO_RAMP){.a = (float)(rnd() % 100) / 50.0f,
                                         .b = (float)(rnd() % 100) / 50.0f,
                                         .curve = (int)(rnd() % 2),
                                         .len = p.len + rnd() % 500};
        p.ramp[k].at = rnd() % (p.ramp[k].len - p.len + 1);
      }
      ctui_wm_audio_pieces_add(&l, &p);
    }
    int ch = 1 + (int)(rnd() % 2);
    size_t total = ctui_wm_audio_pieces_frames(&l);
    size_t from = rnd() % (total + 100), n = 1 + rnd() % 4000;
    float *out = malloc(n * 2 * sizeof *out);
    size_t inside = ctui_wm_audio_render(&l, src, ch, from, out, n);
    size_t want_inside =
        from < total ? (total - from < n ? total - from : n) : 0;
    bad = inside != want_inside;
    for (size_t k = 0; k < n && !bad; k++) {
      size_t off;
      int pi = ctui_wm_audio_pieces_find(&l, from + k, &off);
      float want[2] = {0, 0};
      if (pi >= 0) {
        const CTUI_WM_AUDIO_PIECE *p = &l.p[pi];
        const CTUI_WM_AUDIO_SOURCE *s = src[p->source];
        float g = ctui_wm_audio_piece_gain(p, off);
        float l0 = idx_fn(p->start + off, 0),
              r0 = s->channels == 2 ? idx_fn(p->start + off, 1) : l0;
        if (ch == 1) {
          want[0] = g * (s->channels == 2 ? (l0 + r0) * 0.5f : l0);
        } else {
          want[0] = g * l0, want[1] = g * r0;
        }
      }
      for (int c = 0; c < ch; c++) {
        if (fabsf(out[k * (size_t)ch + (size_t)c] - want[c]) > 1e-6f) {
          bad = 1;
          fprintf(stderr, "round %d frame %zu ch %d: %g, want %g\n", round,
                  from + k, c, out[k * (size_t)ch + (size_t)c], want[c]);
        }
      }
    }
    free(out);
    ctui_wm_audio_pieces_free(&l);
  }
  CTUI_TEST_ASSERT(!bad, "render: 200 random lists equal the frames cut out "
                         "one by one (ramps, mono <-> stereo, past the end)");

  /* a piece past what its source has published plays silence */
  CTUI_WM_AUDIO_PIECES l = {0};
  CTUI_WM_AUDIO_PIECE p = {.source = 0, .start = 19990, .len = 20, .gain = 1};
  ctui_wm_audio_pieces_add(&l, &p);
  float out[40];
  ctui_wm_audio_render(&l, src, 2, 0, out, 20);
  CTUI_TEST_ASSERT(out[18] == idx_fn(19999, 0) && out[20] == 0 && out[39] == 0,
                   "render: past the source's frames is silence");
  CTUI_WM_AUDIO_PIECES c = {0};
  ctui_wm_audio_pieces_copy(&c, &l);
  CTUI_TEST_ASSERT(c.n == 1 && c.p != l.p && c.p[0].start == 19990,
                   "render: a copy is a snapshot of its own");
  ctui_wm_audio_pieces_free(&c);
  ctui_wm_audio_pieces_free(&l);
  ctui_wm_audio_source_close(&a, 1);
  ctui_wm_audio_source_close(&b, 1);
}

/* --- lanes --- */

/* silent first half, a full-scale 1 kHz square in the second */
static float half_fn(size_t i, int c) {
  (void)c;
  if (i < 48000) {
    return 0;
  }
  return (i / 24) % 2 ? 1.0f : -1.0f;
}

static void test_lane(void) {
  CTUI_WM_AUDIO_SOURCE s;
  source_fill(&s, 48000, 1, 96000, half_fn);
  CTUI_WM_AUDIO_SUMS m;
  ctui_wm_audio_sums_init(&m, 48000, 1);
  ctui_wm_audio_sums_finish(&m, &s);
  CTUI_WM_AUDIO_PIECES l = {0};
  CTUI_WM_AUDIO_PIECE p = {.len = 96000, .gain = 1};
  ctui_wm_audio_pieces_add(&l, &p);
  CTUI_WM_AUDIO_SOURCE *src[1] = {&s};
  CTUI_WM_AUDIO_SUMS *sums[1] = {&m};
  CTUI_WM_AUDIO_VIEWDOC d = {&l, src, sums, 1};

  CTUI_WM_AUDIO_SUM cols[120];
  unsigned char have[120];
  /* 100 columns over the take, 20 past its end */
  ctui_wm_audio_lane_columns(&d, 0, 0, 960, 120, cols, have);
  CTUI_TEST_ASSERT(have[0] && have[99] && !have[100] && !have[119],
                   "lane: columns over the take, none past it");
  CTUI_TEST_ASSERT(cols[10].hi == 0 && cols[10].lo == 0 && cols[80].hi == 1 &&
                       cols[80].lo == -1 && fabsf(cols[80].rms - 1) < 1e-3f,
                   "lane: silence flat, the square full scale (col 80: "
                   "%g..%g rms %g)",
                   cols[80].lo, cols[80].hi, cols[80].rms);
  /* the square's colour: odd harmonics of 1 kHz, mostly mid */
  CTUI_TEST_ASSERT(cols[80].band[1] > cols[80].band[0] &&
                       cols[80].band[1] > cols[80].band[2],
                   "lane: a 1 kHz square is mid-coloured");

  /* zoomed in (half a frame per column): straight from the samples */
  ctui_wm_audio_lane_columns(&d, 0, 48000, 0.5, 96, cols, have);
  CTUI_TEST_ASSERT(have[0] && cols[0].hi == -1 && cols[0].lo == -1 &&
                       cols[48].hi == 1 && cols[48].lo == 1,
                   "lane: zoomed in, a column is its sample");

  /* at half gain: extent halved, power quartered */
  CTUI_WM_AUDIO_SUM full;
  ctui_wm_audio_lane_columns(&d, 0, 60000, 4800, 1, &full, have);
  l.p[0].gain = 0.5f;
  CTUI_WM_AUDIO_SUM half;
  ctui_wm_audio_lane_columns(&d, 0, 60000, 4800, 1, &half, have);
  CTUI_TEST_ASSERT(half.hi == 0.5f && half.lo == -0.5f &&
                       fabsf(half.band[1] - full.band[1] / 4) <
                           1e-4f * full.band[1],
                   "lane: a piece's gain scales the column (%g, band %g vs "
                   "%g)",
                   half.hi, half.band[1], full.band[1]);

  /* two pieces: the second half first, then the first */
  l.p[0] = (CTUI_WM_AUDIO_PIECE){.start = 48000, .len = 48000, .gain = 1};
  p = (CTUI_WM_AUDIO_PIECE){.start = 0, .len = 48000, .gain = 1};
  ctui_wm_audio_pieces_add(&l, &p);
  ctui_wm_audio_lane_columns(&d, 0, 0, 960, 100, cols, have);
  CTUI_TEST_ASSERT(cols[10].hi == 1 && cols[80].hi == 0 && have[99],
                   "lane: pieces in their list's order");
  ctui_wm_audio_pieces_free(&l);
  ctui_wm_audio_sums_free(&m);
  ctui_wm_audio_source_close(&s, 1);
}

/* 1 kHz for a second, then 100 Hz, at 0.5 */
static float two_tones_fn(size_t i, int c) {
  (void)c;
  double f = i < 48000 ? 1000 : 100;
  return (float)(0.5 * sin(2 * M_PI * f * (double)i / 48000.0));
}

static int loudest(const unsigned char *q) {
  int k = 0;
  for (int j = 1; j < CTUI_WM_AUDIO_SPEC_BANDS; j++) {
    k = q[j] > q[k] ? j : k;
  }
  return k;
}

static void test_spectrum(void) {
  enum { NB = CTUI_WM_AUDIO_SPEC_BANDS, W = 120 };
  CTUI_WM_AUDIO_SOURCE s;
  source_fill(&s, 48000, 1, 96000, two_tones_fn);
  CTUI_WM_AUDIO_SUMS m;
  ctui_wm_audio_sums_init(&m, 48000, 1);
  ctui_wm_audio_sums_finish(&m, &s);
  CTUI_WM_AUDIO_PIECES l = {0};
  CTUI_WM_AUDIO_PIECE p = {.len = 96000, .gain = 1};
  ctui_wm_audio_pieces_add(&l, &p);
  CTUI_WM_AUDIO_SOURCE *src[1] = {&s};
  CTUI_WM_AUDIO_SUMS *sums[1] = {&m};
  CTUI_WM_AUDIO_VIEWDOC d = {&l, src, sums, 1};

  static unsigned char cols[W * NB];
  unsigned char have[W], have_w[W];
  CTUI_WM_AUDIO_SUM wcols[W];
  ctui_wm_audio_lane_spectrum(&d, 0, -9600, 960, W, cols, have);
  ctui_wm_audio_lane_columns(&d, 0, -9600, 960, W, wcols, have_w);
  CTUI_TEST_ASSERT(memcmp(have, have_w, W) == 0 && !have[0] && have[10] &&
                       have[109] && !have[110],
                   "spectrum: the same columns as the waveform's (none "
                   "before the start or past the end)");
  int k1k = loudest(cols + 30 * NB), k100 = loudest(cols + 90 * NB);
  CTUI_TEST_ASSERT(near_band(k1k, 1000) && near_band(k100, 100),
                   "spectrum: 1 kHz, then 100 Hz (bands %d, %d)", k1k, k100);
  unsigned char full = cols[30 * NB + k1k];

  /* zoomed in: the block a column lies in */
  ctui_wm_audio_lane_spectrum(&d, 0, 20000, 0.5, 4, cols, have);
  CTUI_TEST_ASSERT(
      have[0] &&
          memcmp(cols, ctui_wm_audio_sums_spec(&m, 20000 / CTUI_WM_AUDIO_BLOCK),
                 NB) == 0,
      "spectrum: zoomed in, a column is its block's");

  /* half gain: 6 dB down; silence: nothing, but still there */
  l.p[0].gain = 0.5f;
  ctui_wm_audio_lane_spectrum(&d, 0, -9600, 960, W, cols, have);
  double drop = (full - cols[30 * NB + k1k]) / CTUI_WM_AUDIO_SPEC_PER_DB;
  CTUI_TEST_ASSERT(fabs(drop - 6.02) < 0.5,
                   "spectrum: half gain = %.2f dB down", drop);
  l.p[0].gain = 0;
  ctui_wm_audio_lane_spectrum(&d, 0, -9600, 960, W, cols, have);
  int all0 = 1;
  for (int i = 10 * NB; i < 110 * NB; i++) {
    all0 &= cols[i] == 0;
  }
  CTUI_TEST_ASSERT(all0 && have[50], "spectrum: silence shows nothing");

  /* two pieces, the second second first */
  l.p[0] = (CTUI_WM_AUDIO_PIECE){.start = 48000, .len = 48000, .gain = 1};
  p = (CTUI_WM_AUDIO_PIECE){.start = 0, .len = 48000, .gain = 1};
  ctui_wm_audio_pieces_add(&l, &p);
  ctui_wm_audio_lane_spectrum(&d, 0, 0, 960, 100, cols, have);
  CTUI_TEST_ASSERT(near_band(loudest(cols + 20 * NB), 100) &&
                       near_band(loudest(cols + 80 * NB), 1000),
                   "spectrum: pieces in their list's order");
  ctui_wm_audio_pieces_free(&l);
  ctui_wm_audio_sums_free(&m);
  ctui_wm_audio_source_close(&s, 1);

  /* the raster: loud all over, nothing, nothing selected, not there,
   * only the lowest band (two rows a band: the bottom row is band 0's
   * alone) */
  CTUI_WM_AUDIO_LOOK lk = {{10, 10, 20}, {40, 40, 80}, {60, 60, 60}, {1, 2, 3}};
  enum { RW = 5, RH = 2 * NB };
  static unsigned char rc[RW * NB], tmp[RW * NB], px[RW * RH * 4];
  memset(rc, 0, sizeof rc);
  memset(rc, 255, NB);
  rc[4 * NB] = 255;
  unsigned char rhave[RW] = {1, 1, 1, 0, 1};
  ctui_wm_audio_lane_spec_raster(rc, rhave, RW, RH, 2, 3, &lk, tmp, px, RW * 4);
#define PX(x, y) (px + ((size_t)(y) * RW + (x)) * 4)
  uint8_t top[3];
  ctui_wm_audio_lane_spec_colour(&lk, 255, top);
  CTUI_TEST_ASSERT(memcmp(PX(0, 0), top, 3) == 0 &&
                       memcmp(PX(0, RH - 1), top, 3) == 0 && top[0] > 240 &&
                       top[1] > 240,
                   "spec raster: full scale is near white, top to bottom");
  CTUI_TEST_ASSERT(memcmp(PX(1, 0), lk.bg, 3) == 0 &&
                       memcmp(PX(1, RH - 1), lk.bg, 3) == 0 &&
                       memcmp(PX(2, RH / 2), lk.sel_bg, 3) == 0 &&
                       memcmp(PX(3, 7), lk.empty, 3) == 0 && PX(3, 7)[3] == 255,
                   "spec raster: the floor is the background (selected: "
                   "the selection's), no audio the empty colour");
  CTUI_TEST_ASSERT(memcmp(PX(4, RH - 1), top, 3) == 0 &&
                       memcmp(PX(4, 0), lk.bg, 3) == 0,
                   "spec raster: the lowest band at the bottom");
#undef PX
}

/* the raster, one pixel at a time */
static void raster_plain(const CTUI_WM_AUDIO_SUM *cols,
                         const unsigned char *have, int w, int h, int sel0,
                         int sel1, const CTUI_WM_AUDIO_LOOK *lk,
                         unsigned char *px) {
  float mid = (float)(h - 1) / 2.0f;
  for (int x = 0; x < w; x++) {
    const uint8_t *bg = !have[x]                ? lk->empty
                        : x >= sel0 && x < sel1 ? lk->sel_bg
                                                : lk->bg;
    uint8_t o[3], in[3];
    int y0 = 1, y1 = 0, r0 = 1, r1 = 0;
    if (have[x]) {
      const CTUI_WM_AUDIO_SUM *c = &cols[x];
      ctui_wm_audio_lane_colour(c, o, in);
      float hi = fminf(fmaxf(c->hi, -1), 1), lo = fminf(fmaxf(c->lo, -1), 1);
      float rms = fminf(c->rms, 1);
      y0 = (int)lrintf(mid - hi * mid);
      y1 = (int)lrintf(mid - lo * mid);
      y0 = y0 < 0 ? 0 : y0;
      y1 = y1 >= h ? h - 1 : y1;
      r0 = (int)lrintf(mid - rms * mid);
      r1 = (int)lrintf(mid + rms * mid);
      r0 = r0 < y0 ? y0 : r0;
      r1 = r1 > y1 ? y1 : r1;
    }
    for (int y = 0; y < h; y++) {
      unsigned char *p = px + ((size_t)y * (size_t)w + (size_t)x) * 4;
      const uint8_t *c = y >= y0 && y <= y1 ? (y >= r0 && y <= r1 ? in : o)
                         : y == (h - 1) / 2 && have[x] ? lk->line
                                                       : bg;
      p[0] = c[0], p[1] = c[1], p[2] = c[2], p[3] = 255;
    }
  }
}

static void test_raster(void) {
  CTUI_WM_AUDIO_LOOK lk = {{10, 10, 20}, {40, 40, 80}, {60, 60, 60}, {0, 0, 0}};
  int bad = 0;
  for (int round = 0; round < 60 && !bad; round++) {
    int w = 1 + (int)(rnd() % 300), h = 1 + (int)(rnd() % 90);
    CTUI_WM_AUDIO_SUM *cols = malloc((size_t)w * sizeof *cols);
    unsigned char *have = malloc((size_t)w);
    for (int x = 0; x < w; x++) {
      float a = (float)(rnd() % 300) / 100.0f - 1.5f,
            b = (float)(rnd() % 300) / 100.0f - 1.5f;
      cols[x] =
          (CTUI_WM_AUDIO_SUM){.lo = a < b ? a : b,
                              .hi = a < b ? b : a,
                              .rms = (float)(rnd() % 120) / 100.0f,
                              .band = {(float)(rnd() % 50), (float)(rnd() % 50),
                                       (float)(rnd() % 50)}};
      have[x] = rnd() % 8 != 0;
    }
    int sel0 = (int)(rnd() % (unsigned)w), sel1 = (int)(rnd() % (unsigned)w);
    size_t sz = (size_t)w * (size_t)h * 4;
    unsigned char *got = malloc(sz), *want = malloc(sz);
    memset(got, 0xAB, sz);
    ctui_wm_audio_lane_raster(cols, have, w, h, sel0, sel1, &lk, got,
                              (size_t)w * 4);
    raster_plain(cols, have, w, h, sel0, sel1, &lk, want);
    bad = memcmp(got, want, sz) != 0;
    if (bad) {
      fprintf(stderr, "raster %dx%d differs\n", w, h);
    }
    free(cols);
    free(have);
    free(got);
    free(want);
  }
  CTUI_TEST_ASSERT(!bad, "raster: the vector select equals the plain one on "
                         "60 random lanes (every pixel written)");
}

/* --- files --- */

static float sine_fn(size_t i, int c) {
  return (float)(0.8 * sin(2 * M_PI * (440.0 + 220 * c) * (double)i / 44100));
}

static float over_fn(size_t i, int c) {
  (void)c;
  return i % 2 ? 1.5f : -1.5f;
}

static void round_trip(int format, int ch, float tol) {
  CTUI_WM_AUDIO_SOURCE s;
  source_fill(&s, 44100, ch, 30000, sine_fn);
  CTUI_WM_AUDIO_SOURCE *src[1] = {&s};
  CTUI_WM_AUDIO_PIECES l = {0};
  CTUI_WM_AUDIO_PIECE p = {.len = 30000, .gain = 1};
  ctui_wm_audio_pieces_add(&l, &p);
  char path[512];
  snprintf(path, sizeof path, "%s/out%d.%s", g_dir, format,
           format >= CTUI_WM_AUDIO_FLAC_24 ? "flac" : "wav");
  CTUI_WM_AUDIO_EXPORT e;
  int rc = ctui_wm_audio_export_run(&e, &l, src, 44100, ch, format, path);
  char part[600];
  snprintf(part, sizeof part, "%s.part", path);
  CTUI_TEST_ASSERT(rc == 0 && access(path, F_OK) == 0 &&
                       access(part, F_OK) != 0 && atomic_load(&e.done) == 30000,
                   "files: %s, %d ch written (%s)",
                   ctui_wm_audio_format_names[format], ch, e.err);

  CTUI_WM_AUDIO_DECODE d;
  char err[256] = "";
  rc = ctui_wm_audio_decode_run(&d, path, g_dir, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && ctui_wm_audio_source_frames(&d.src) == 30000 &&
                       d.src.channels == ch && d.src.rate == 44100 &&
                       ctui_wm_audio_sums_count(&d.sums) ==
                           (30000 + CTUI_WM_AUDIO_BLOCK - 1) /
                               CTUI_WM_AUDIO_BLOCK,
                   "files: %s read back: frames, channels, rate, summaries "
                   "(%s)",
                   ctui_wm_audio_format_names[format], err);
  float worst = 0;
  for (size_t i = 0; rc == 0 && i < 30000; i++) {
    for (int c = 0; c < ch; c++) {
      float dv = fabsf(ctui_wm_audio_source_at(&d.src, i)[c] - sine_fn(i, c));
      worst = dv > worst ? dv : worst;
    }
  }
  CTUI_TEST_ASSERT(rc == 0 && worst <= tol,
                   "files: %s samples within %g (worst %g)",
                   ctui_wm_audio_format_names[format], tol, worst);
  if (rc == 0) {
    ctui_wm_audio_sums_free(&d.sums);
    ctui_wm_audio_source_close(&d.src, 1);
  }
  unlink(path);
  ctui_wm_audio_pieces_free(&l);
  ctui_wm_audio_source_close(&s, 1);
}

static void test_files(void) {
  round_trip(CTUI_WM_AUDIO_WAV_F32, 2, 0);
  round_trip(CTUI_WM_AUDIO_WAV_24, 1, 1.0f / (1 << 22));
  round_trip(CTUI_WM_AUDIO_WAV_16, 2, 1.0f / (1 << 14));
  round_trip(CTUI_WM_AUDIO_FLAC_24, 2, 1.0f / (1 << 22));
  round_trip(CTUI_WM_AUDIO_FLAC_16, 1, 1.0f / (1 << 14));
  CTUI_TEST_ASSERT(files_in(g_dir) == 0, "files: nothing left behind");

  /* overs clip in an integer format instead of wrapping */
  CTUI_WM_AUDIO_SOURCE s;
  source_fill(&s, 48000, 1, 100, over_fn);
  CTUI_WM_AUDIO_SOURCE *src[1] = {&s};
  CTUI_WM_AUDIO_PIECES l = {0};
  CTUI_WM_AUDIO_PIECE p = {.len = 100, .gain = 1};
  ctui_wm_audio_pieces_add(&l, &p);
  char path[512];
  snprintf(path, sizeof path, "%s/over.wav", g_dir);
  CTUI_WM_AUDIO_EXPORT e;
  ctui_wm_audio_export_run(&e, &l, src, 48000, 1, CTUI_WM_AUDIO_WAV_16, path);
  CTUI_WM_AUDIO_DECODE d;
  char err[256];
  int rc = ctui_wm_audio_decode_run(&d, path, g_dir, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && ctui_wm_audio_source_at(&d.src, 1)[0] > 0.99f &&
                       ctui_wm_audio_source_at(&d.src, 0)[0] < -0.99f,
                   "files: overs clipped to full scale in 16-bit");
  if (rc == 0) {
    ctui_wm_audio_sums_free(&d.sums);
    ctui_wm_audio_source_close(&d.src, 1);
  }
  unlink(path);
  ctui_wm_audio_pieces_free(&l);
  ctui_wm_audio_source_close(&s, 1);

  /* four channels: the first two kept */
  snprintf(path, sizeof path, "%s/quad.wav", g_dir);
  SF_INFO info = {.samplerate = 48000,
                  .channels = 4,
                  .format = SF_FORMAT_WAV | SF_FORMAT_FLOAT};
  SNDFILE *sf = sf_open(path, SFM_WRITE, &info);
  float quad[400];
  for (int i = 0; i < 100; i++) {
    for (int c = 0; c < 4; c++) {
      quad[i * 4 + c] = (float)c * 0.1f + (float)i * 1e-3f;
    }
  }
  sf_writef_float(sf, quad, 100);
  sf_close(sf);
  rc = ctui_wm_audio_decode_run(&d, path, g_dir, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && d.src.channels == 2 && d.file_channels == 4 &&
                       ctui_wm_audio_source_at(&d.src, 50)[0] == 0.05f &&
                       fabsf(ctui_wm_audio_source_at(&d.src, 50)[1] - 0.15f) <
                           1e-6f,
                   "files: of 4 channels the first two are kept");
  if (rc == 0) {
    ctui_wm_audio_sums_free(&d.sums);
    ctui_wm_audio_source_close(&d.src, 1);
  }
  unlink(path);

  /* not audio: an error at once, nothing spooled */
  snprintf(path, sizeof path, "%s/notes.txt", g_dir);
  FILE *f = fopen(path, "w");
  if (f) {
    fputs("not a sound\n", f);
    fclose(f);
  }
  err[0] = '\0';
  rc = ctui_wm_audio_decode_run(&d, path, g_dir, err, sizeof err);
  unlink(path);
  CTUI_TEST_ASSERT(rc != 0 && err[0] && files_in(g_dir) == 0,
                   "files: a text file is refused (\"%s\"), nothing spooled",
                   err);
  CTUI_TEST_ASSERT(
      ctui_wm_audio_format_for("/a/b.FLAC") == CTUI_WM_AUDIO_FLAC_24 &&
          ctui_wm_audio_format_for("/a.flac/b") == CTUI_WM_AUDIO_WAV_24 &&
          ctui_wm_audio_format_for("x.wav") == CTUI_WM_AUDIO_WAV_24,
      "files: the format from the extension");
}

/* the worker thread: the source readable while it decodes, done at the
 * end */
static void test_worker(void) {
  CTUI_WM_AUDIO_SOURCE s;
  source_fill(&s, 44100, 2, 400000, sine_fn);
  CTUI_WM_AUDIO_SOURCE *src[1] = {&s};
  CTUI_WM_AUDIO_PIECES l = {0};
  CTUI_WM_AUDIO_PIECE p = {.len = 400000, .gain = 1};
  ctui_wm_audio_pieces_add(&l, &p);
  char path[512];
  snprintf(path, sizeof path, "%s/long.flac", g_dir);
  CTUI_WM_AUDIO_EXPORT e;
  int rc = ctui_wm_audio_export_start(&e, &l, src, 44100, 2,
                                      CTUI_WM_AUDIO_FLAC_16, path);
  ctui_wm_audio_export_join(&e, 0);
  CTUI_TEST_ASSERT(rc == 0 && atomic_load(&e.state) == CTUI_WM_AUDIO_JOB_DONE,
                   "worker: exported on a thread");
  CTUI_WM_AUDIO_DECODE d;
  char err[256];
  rc = ctui_wm_audio_decode_start(&d, path, g_dir, err, sizeof err);
  size_t seen = 0;
  while (rc == 0 &&
         ctui_wm_audio_decode_state(&d) == CTUI_WM_AUDIO_JOB_RUNNING) {
    size_t n = ctui_wm_audio_source_frames(&d.src);
    seen = n > seen ? n : seen;
    usleep(100);
  }
  ctui_wm_audio_decode_join(&d, 0);
  CTUI_TEST_ASSERT(
      rc == 0 && ctui_wm_audio_decode_state(&d) == CTUI_WM_AUDIO_JOB_DONE &&
          ctui_wm_audio_source_frames(&d.src) == 400000 && d.total == 400000 &&
          !strncmp(d.format, "FLAC", 4),
      "worker: decoded on a thread (%s, seen %zu frames along "
      "the way)",
      d.format, seen);
  if (rc == 0) {
    ctui_wm_audio_sums_free(&d.sums);
    ctui_wm_audio_source_close(&d.src, 1);
  }
  /* cancelled: stops, and its source can still be removed */
  rc = ctui_wm_audio_decode_start(&d, path, g_dir, err, sizeof err);
  ctui_wm_audio_decode_join(&d, 1);
  int st = ctui_wm_audio_decode_state(&d);
  CTUI_TEST_ASSERT(rc == 0 && (st == CTUI_WM_AUDIO_JOB_CANCELLED ||
                               st == CTUI_WM_AUDIO_JOB_DONE),
                   "worker: a cancelled decode stops");
  if (rc == 0) {
    ctui_wm_audio_sums_free(&d.sums);
    ctui_wm_audio_source_close(&d.src, 1);
  }
  unlink(path);
  ctui_wm_audio_pieces_free(&l);
  ctui_wm_audio_source_close(&s, 1);
  CTUI_TEST_ASSERT(files_in(g_dir) == 0, "worker: nothing left behind");
}

/* --- inserting (a recording goes in at the cursor) --- */

static void test_insert(void) {
  CTUI_WM_AUDIO_PIECES l = {0};
  CTUI_WM_AUDIO_PIECE a = {.source = 0, .start = 0, .len = 100, .gain = 1};
  CTUI_WM_AUDIO_PIECE r = {.source = 1, .len = 0, .gain = 1};
  int i = ctui_wm_audio_pieces_insert(&l, 0, &r);
  CTUI_TEST_ASSERT(i == 0 && l.n == 1, "insert: into nothing, appended");
  ctui_wm_audio_pieces_free(&l);
  ctui_wm_audio_pieces_add(&l, &a);
  i = ctui_wm_audio_pieces_insert(&l, 40, &r);
  CTUI_TEST_ASSERT(i == 1 && l.n == 3 && l.p[0].len == 40 &&
                       l.p[0].start == 0 && l.p[1].source == 1 &&
                       l.p[2].start == 40 && l.p[2].len == 60,
                   "insert: in the middle, the piece split around it");
  i = ctui_wm_audio_pieces_insert(&l, 0, &r);
  CTUI_TEST_ASSERT(i == 0 && l.n == 4 && l.p[1].len == 40,
                   "insert: at the start, nothing split");
  i = ctui_wm_audio_pieces_insert(&l, 40, &r);
  /* 40 is past the earlier (empty) insert there: after it */
  CTUI_TEST_ASSERT(i == 3 && l.n == 5 && l.p[1].len == 40 && l.p[4].len == 60,
                   "insert: on a boundary, nothing split (%d)", i);
  i = ctui_wm_audio_pieces_insert(&l, 100, &r);
  CTUI_TEST_ASSERT(i == 5 && l.n == 6 && ctui_wm_audio_pieces_frames(&l) == 100,
                   "insert: at the end, appended");
  ctui_wm_audio_pieces_free(&l);
  /* a ramp split: the halves carry on from where it was */
  CTUI_WM_AUDIO_PIECE f = {
      .len = 11, .gain = 1, .nramp = 1, .ramp = {{.a = 0, .b = 1, .len = 11}}};
  ctui_wm_audio_pieces_add(&l, &f);
  ctui_wm_audio_pieces_insert(&l, 5, &r);
  float g4 = ctui_wm_audio_piece_gain(&l.p[0], 4);
  float g5 = ctui_wm_audio_piece_gain(&l.p[2], 0);
  float g10 = ctui_wm_audio_piece_gain(&l.p[2], 5);
  CTUI_TEST_ASSERT(fabsf(g4 - 0.4f) < 1e-6f && fabsf(g5 - 0.5f) < 1e-6f &&
                       fabsf(g10 - 1.0f) < 1e-6f,
                   "insert: a linear fade split exactly (%g %g %g)", g4, g5,
                   g10);
  ctui_wm_audio_pieces_free(&l);
  f.ramp[0].curve = CTUI_WM_AUDIO_EQUAL_POWER;
  ctui_wm_audio_pieces_add(&l, &f);
  ctui_wm_audio_pieces_insert(&l, 3, &r);
  int same = 1;
  for (size_t k = 0; k < 11; k++) {
    size_t off;
    int pi = ctui_wm_audio_pieces_find(&l, k, &off);
    same &= ctui_wm_audio_piece_gain(&l.p[pi], off) ==
            ctui_wm_audio_piece_gain(&f, k);
  }
  CTUI_TEST_ASSERT(same, "insert: an equal-power fade split exactly too");
  ctui_wm_audio_pieces_free(&l);
}

/* --- editing: the list against the same edits on plain arrays --- */

/* a reference document: interleaved stereo frames */
typedef struct {
  float *x;
  size_t n;
} REF;

static void ref_delete(REF *r, size_t a, size_t b) {
  memmove(r->x + 2 * a, r->x + 2 * b, (r->n - b) * 2 * sizeof *r->x);
  r->n -= b - a;
}

static void ref_insert(REF *r, size_t at, const REF *ins) {
  r->x = realloc(r->x, (r->n + ins->n) * 2 * sizeof *r->x);
  memmove(r->x + 2 * (at + ins->n), r->x + 2 * at,
          (r->n - at) * 2 * sizeof *r->x);
  memcpy(r->x + 2 * at, ins->x, ins->n * 2 * sizeof *r->x);
  r->n += ins->n;
}

/* the ramp worked out on its own (not ctui_wm_audio_ramp_gain) */
static double ref_ramp(double ga, double gb, int curve, size_t i, size_t len) {
  if (len < 2 || ga == gb) {
    return ga;
  }
  double t = (double)i / (double)(len - 1);
  if (curve == CTUI_WM_AUDIO_EQUAL_POWER) {
    return gb > ga ? ga + (gb - ga) * sin(t * M_PI / 2)
                   : gb + (ga - gb) * cos(t * M_PI / 2);
  }
  return ga + (gb - ga) * t;
}

static float wave_fn(size_t i, int c) {
  return (float)(0.8 * sin((double)i * (c ? 0.031 : 0.017)));
}

static int ref_matches(const CTUI_WM_AUDIO_PIECES *l,
                       CTUI_WM_AUDIO_SOURCE *const *src, const REF *r,
                       const char *what, int round) {
  size_t n = ctui_wm_audio_pieces_frames(l);
  if (n != r->n) {
    fprintf(stderr, "%s round %d: %zu frames, want %zu\n", what, round, n,
            r->n);
    return 0;
  }
  float *out = malloc((n + 1) * 2 * sizeof *out);
  ctui_wm_audio_render(l, src, 2, 0, out, n);
  int ok = 1;
  for (size_t k = 0; k < 2 * n && ok; k++) {
    if (fabsf(out[k] - r->x[k]) > 2e-5f) {
      fprintf(stderr, "%s round %d: sample %zu = %g, want %g\n", what, round, k,
              out[k], r->x[k]);
      ok = 0;
    }
  }
  free(out);
  return ok;
}

static void test_edit(void) {
  CTUI_WM_AUDIO_SOURCE a, b;
  source_fill(&a, 48000, 2, 30000, wave_fn);
  source_fill(&b, 48000, 2, 30000, idx_fn);
  CTUI_WM_AUDIO_SOURCE *src[2] = {&a, &b};
  static CTUI_WM_AUDIO_SUMS ma, mb; /* big: the chunk table */
  ctui_wm_audio_sums_init(&ma, 48000, 2);
  ctui_wm_audio_sums_init(&mb, 48000, 2);
  ctui_wm_audio_sums_feed(&ma, &a);
  ctui_wm_audio_sums_finish(&ma, &a);
  ctui_wm_audio_sums_feed(&mb, &b);
  ctui_wm_audio_sums_finish(&mb, &b);

  /* the basics, by hand */
  CTUI_WM_AUDIO_PIECES l = {0}, clip = {0};
  CTUI_WM_AUDIO_PIECE p = {.source = 1, .len = 1000, .gain = 1};
  ctui_wm_audio_pieces_add(&l, &p);
  int i = ctui_wm_audio_pieces_split(&l, 300);
  CTUI_TEST_ASSERT(i == 1 && l.n == 2 && l.p[1].start == 300 &&
                       ctui_wm_audio_pieces_split(&l, 300) == 1 &&
                       ctui_wm_audio_pieces_split(&l, 1000) == 2 && l.n == 2,
                   "edit: split once, then on the boundary nothing");
  ctui_wm_audio_pieces_merge(&l);
  CTUI_TEST_ASSERT(l.n == 1 && l.p[0].len == 1000,
                   "edit: merge joins what carries on");
  ctui_wm_audio_pieces_slice(&l, 100, 250, &clip);
  ctui_wm_audio_pieces_delete(&l, 100, 250);
  CTUI_TEST_ASSERT(clip.n == 1 && clip.p[0].start == 100 &&
                       clip.p[0].len == 150 && l.n == 2 &&
                       ctui_wm_audio_pieces_frames(&l) == 850,
                   "edit: cut = slice + delete");
  ctui_wm_audio_pieces_paste(&l, 100, &clip);
  CTUI_TEST_ASSERT(l.n == 1 && l.p[0].len == 1000,
                   "edit: pasted back where it was, one piece again");
  ctui_wm_audio_pieces_gain(&l, 0, 1000, 0.5f);
  ctui_wm_audio_pieces_gain(&l, 0, 1000, 2.0f);
  CTUI_TEST_ASSERT(l.n == 1 && l.p[0].gain == 1.0f,
                   "edit: gain over the whole of it: no split");
  int full = 0;
  for (int k = 0; k < CTUI_WM_AUDIO_RAMPS; k++) {
    full |= ctui_wm_audio_pieces_fade(&l, 200, 400, 1, 0.5f, 0) != 0;
  }
  CTUI_WM_AUDIO_PIECES before = {0};
  ctui_wm_audio_pieces_copy(&before, &l);
  int rc = ctui_wm_audio_pieces_fade(&l, 300, 500, 1, 0, 0);
  int same =
      l.n == before.n && !memcmp(l.p, before.p, (size_t)l.n * sizeof *l.p);
  CTUI_TEST_ASSERT(!full && rc == -2 && same,
                   "edit: a fifth fade over the same frames refused, "
                   "nothing changed (%d)",
                   rc);
  ctui_wm_audio_pieces_free(&before);
  ctui_wm_audio_pieces_free(&l);
  ctui_wm_audio_pieces_free(&clip);

  /* random edits, 300 rounds of 12 each, on the list and on arrays */
  int bad = 0, steps = 0;
  CTUI_WM_AUDIO_HISTORY h = {.cap = 16};
  for (int round = 0; round < 300 && !bad; round++) {
    CTUI_WM_AUDIO_PIECES d = {0};
    REF r = {0}, cr = {0};
    int np = 1 + (int)(rnd() % 3);
    for (int k = 0; k < np; k++) {
      CTUI_WM_AUDIO_PIECE q = {.source = (int)(rnd() % 2),
                               .start = rnd() % 20000,
                               .len = 1 + rnd() % 5000,
                               .gain = 1};
      ctui_wm_audio_pieces_add(&d, &q);
    }
    r.n = ctui_wm_audio_pieces_frames(&d);
    r.x = malloc(r.n * 2 * sizeof *r.x);
    ctui_wm_audio_render(&d, src, 2, 0, r.x, r.n);
    REF r0 = {malloc(r.n * 2 * sizeof *r.x), r.n};
    memcpy(r0.x, r.x, r.n * 2 * sizeof *r.x);
    int pushed = 0;
    for (int step = 0; step < 12 && !bad; step++, steps++) {
      size_t n = r.n;
      size_t x0 = n ? rnd() % (n + 1) : 0, x1 = n ? rnd() % (n + 1) : 0;
      size_t lo = x0 < x1 ? x0 : x1, hi = x0 < x1 ? x1 : x0;
      int op = (int)(rnd() % 6);
      if (op == 1 && !clip.n) {
        op = 0;
      }
      ctui_wm_audio_history_push(&h, &d, lo, hi);
      pushed++;
      const char *what;
      switch (op) {
      case 0: /* cut */
        what = "cut";
        ctui_wm_audio_pieces_slice(&d, lo, hi, &clip);
        ctui_wm_audio_pieces_delete(&d, lo, hi);
        free(cr.x);
        cr.n = hi - lo;
        cr.x = malloc((cr.n + 1) * 2 * sizeof *cr.x);
        memcpy(cr.x, r.x + 2 * lo, cr.n * 2 * sizeof *cr.x);
        ref_delete(&r, lo, hi);
        break;
      case 1: /* paste */
        what = "paste";
        ctui_wm_audio_pieces_paste(&d, lo, &clip);
        ref_insert(&r, lo, &cr);
        break;
      case 2: /* copy + paste elsewhere */
        what = "copy";
        ctui_wm_audio_pieces_slice(&d, lo, hi, &clip);
        free(cr.x);
        cr.n = hi - lo;
        cr.x = malloc((cr.n + 1) * 2 * sizeof *cr.x);
        memcpy(cr.x, r.x + 2 * lo, cr.n * 2 * sizeof *cr.x);
        break;
      case 3: { /* gain / silence */
        what = "gain";
        float g = rnd() % 4 ? (float)(rnd() % 300) / 100.0f : 0.0f;
        ctui_wm_audio_pieces_gain(&d, lo, hi, g);
        for (size_t k = 2 * lo; k < 2 * hi; k++) {
          r.x[k] *= g;
        }
        break;
      }
      default: { /* fades, either curve */
        what = "fade";
        float ga = (float)(rnd() % 100) / 50.0f;
        float gb = (float)(rnd() % 100) / 50.0f;
        int curve = (int)(rnd() % 2);
        if (ctui_wm_audio_pieces_fade(&d, lo, hi, ga, gb, curve) == 0) {
          for (size_t k = lo; k < hi; k++) {
            float g = (float)ref_ramp(ga, gb, curve, k - lo, hi - lo);
            r.x[2 * k] *= g;
            r.x[2 * k + 1] *= g;
          }
        }
        break;
      }
      }
      bad = !ref_matches(&d, src, &r, what, round);
      if (!bad && hi > lo && op >= 2) {
        /* after an edit that moved nothing, the peak: from the summaries, from
         * the samples, from the reference */
        float want = 0;
        for (size_t k = 2 * lo; k < 2 * hi; k++) {
          want = fabsf(r.x[k]) > want ? fabsf(r.x[k]) : want;
        }
        CTUI_WM_AUDIO_SUMS *sm[2] = {&ma, &mb};
        float p1 = ctui_wm_audio_pieces_peak(&d, src, sm, lo, hi);
        float p2 = ctui_wm_audio_pieces_peak(&d, src, NULL, lo, hi);
        if (fabsf(p1 - want) > 2e-5f || fabsf(p2 - want) > 2e-5f) {
          fprintf(stderr, "peak round %d [%zu, %zu): %g / %g, want %g\n", round,
                  lo, hi, p1, p2, want);
          bad = 1;
        }
      }
    }
    /* undo back as far as the history reaches, then redo it all */
    CTUI_WM_AUDIO_PIECES last = {0};
    ctui_wm_audio_pieces_copy(&last, &d);
    size_t sa = 0, sb = 0;
    int undone = 0;
    while (ctui_wm_audio_history_undo(&h, &d, &sa, &sb) == 1) {
      undone++;
    }
    int want_undone = pushed < h.cap ? pushed : h.cap;
    if (!bad && !ref_matches(&d, src, &r0, "undo", round)) {
      bad = 1;
    }
    if (!bad && undone != want_undone) {
      fprintf(stderr, "undo round %d: %d undone, want %d\n", round, undone,
              want_undone);
      bad = 1;
    }
    while (ctui_wm_audio_history_redo(&h, &d, &sa, &sb) == 1) {
    }
    if (!bad &&
        (d.n != last.n || memcmp(d.p, last.p, (size_t)d.n * sizeof *d.p))) {
      fprintf(stderr, "redo round %d: not the last state\n", round);
      bad = 1;
    }
    ctui_wm_audio_history_free(&h);
    ctui_wm_audio_pieces_free(&last);
    ctui_wm_audio_pieces_free(&d);
    free(r.x);
    free(r0.x);
    free(cr.x);
    ctui_wm_audio_pieces_free(&clip);
  }
  CTUI_TEST_ASSERT(
      !bad,
      "edit: %d random cuts/pastes/copies/gains/fades equal the "
      "same edits on plain arrays; their peaks; undo all, redo all",
      steps);

  /* the history's cap: the oldest go, and the selection comes back */
  h.cap = 8;
  CTUI_WM_AUDIO_PIECES e = {0};
  ctui_wm_audio_pieces_add(&e, &p);
  for (int k = 0; k < 5; k++) {
    ctui_wm_audio_history_push(&h, &e, (size_t)k, (size_t)k + 10);
    ctui_wm_audio_pieces_delete(&e, 0, 10);
  }
  size_t sa = 99, sb = 99;
  int u = 0;
  while (ctui_wm_audio_history_undo(&h, &e, &sa, &sb) == 1) {
    u++;
  }
  CTUI_TEST_ASSERT(h.cap == 8 && u == 5 && sa == 0 && sb == 10 &&
                       ctui_wm_audio_pieces_frames(&e) == 1000,
                   "edit: undone to the start, the selection with it");
  ctui_wm_audio_history_push(&h, &e, 0, 0);
  CTUI_TEST_ASSERT(h.nredo == 0 && h.nundo == 1,
                   "edit: a new edit drops what could be redone");
  ctui_wm_audio_history_drop(&h);
  CTUI_TEST_ASSERT(h.nundo == 0, "edit: a push taken back");
  for (int k = 0; k < 20; k++) {
    ctui_wm_audio_history_push(&h, &e, (size_t)k, 0);
  }
  ctui_wm_audio_history_undo(&h, &e, &sa, &sb);
  CTUI_TEST_ASSERT(h.nundo == 7 && sa == 19 && h.undo[0].a == 12,
                   "edit: past the cap the oldest snapshots go");
  ctui_wm_audio_history_free(&h);
  ctui_wm_audio_pieces_free(&e);
  ctui_wm_audio_sums_free(&ma);
  ctui_wm_audio_sums_free(&mb);
  ctui_wm_audio_source_close(&a, 1);
  ctui_wm_audio_source_close(&b, 1);
}

/* --- the recording ring --- */

static void test_take(void) {
  CTUI_WM_AUDIO_SOURCE s;
  int rc = ctui_wm_audio_source_create(&s, g_dir, 48000, 2, NULL, 0);
  CTUI_WM_AUDIO_TAKE t;
  ctui_wm_audio_take_init(&t, &s, 2);
  CTUI_TEST_ASSERT(rc == 0 && atomic_load(&t.ready) == 0,
                   "take: nothing ready before prepare");
  float buf[2 * 1000];
  for (int i = 0; i < 1000; i++) {
    buf[2 * i] = (float)i / 1000.0f;
    buf[2 * i + 1] = -0.25f;
  }
  size_t kept = ctui_wm_audio_take_write(&t, buf, 1000);
  CTUI_TEST_ASSERT(kept == 0 && atomic_load(&t.dropped) == 1000 &&
                       atomic_load(&t.drops) == 1,
                   "take: past what's ready, dropped and counted");
  CTUI_TEST_ASSERT(ctui_wm_audio_take_prepare(&t, 4800) == 0 &&
                       atomic_load(&t.ready) == 4800 && s.file_frames >= 4800,
                   "take: prepared a stretch ahead (%zu)",
                   atomic_load(&t.ready));
  for (int k = 0; k < 4; k++) {
    kept = ctui_wm_audio_take_write(&t, buf, 1000);
  }
  CTUI_TEST_ASSERT(kept == 1000 && ctui_wm_audio_source_frames(&s) == 4000 &&
                       ctui_wm_audio_source_at(&s, 3500)[0] == 0.5f &&
                       ctui_wm_audio_source_at(&s, 3500)[1] == -0.25f,
                   "take: written into the spool and published");
  size_t ready = atomic_load(&t.ready);
  CTUI_TEST_ASSERT(ctui_wm_audio_take_prepare(&t, 4800) == 0 &&
                       atomic_load(&t.ready) == 4000 + 4800,
                   "take: prepared again once less than half is left "
                   "(%zu -> %zu)",
                   ready, atomic_load(&t.ready));
  CTUI_TEST_ASSERT(ctui_wm_audio_take_prepare(&t, 4800) == 0 &&
                       atomic_load(&t.ready) == 8800,
                   "take: not again while more than half is left");
  kept = ctui_wm_audio_take_write(&t, buf, 1000);
  kept += ctui_wm_audio_take_write(&t, buf, 1000);
  kept += ctui_wm_audio_take_write(&t, buf, 1000);
  kept += ctui_wm_audio_take_write(&t, buf, 1000);
  kept += ctui_wm_audio_take_write(&t, buf, 1000);
  CTUI_TEST_ASSERT(kept == 4800 && atomic_load(&t.dropped) == 1200 &&
                       atomic_load(&t.drops) == 2,
                   "take: a buffer only partly ready: the rest dropped");
  float pk[2], rms[2];
  ctui_wm_audio_take_meter(&t, pk, rms);
  CTUI_TEST_ASSERT(fabsf(pk[0] - 0.999f) < 1e-6f && pk[1] == 0.25f &&
                       fabsf(rms[1] - 0.25f) < 1e-6f &&
                       fabsf(rms[0] - 0.577f) < 0.01f,
                   "take: the meter's peaks and RMS (%g %g, %g %g)", pk[0],
                   pk[1], rms[0], rms[1]);
  ctui_wm_audio_take_meter(&t, pk, rms);
  CTUI_TEST_ASSERT(pk[0] == 0 && pk[1] == 0, "take: the peak is taken once");
  ctui_wm_audio_source_close(&s, 1);

  /* monitoring: the meter only, mono shown on both sides */
  ctui_wm_audio_take_init(&t, NULL, 1);
  float mono[4] = {0.1f, -0.8f, 0.3f, 0};
  kept = ctui_wm_audio_take_write(&t, mono, 4);
  ctui_wm_audio_take_meter(&t, pk, rms);
  CTUI_TEST_ASSERT(kept == 0 && pk[0] == 0.8f && pk[1] == 0.8f &&
                       atomic_load(&t.dropped) == 0,
                   "take: monitoring meters, keeps nothing, drops nothing");
  CTUI_TEST_ASSERT(files_in(g_dir) == 0, "take: nothing left behind");
}

/* a producer thread writing 256-frame buffers as fast as it can while this
 * thread prepares: every frame kept is in order, kept + dropped = sent */
typedef struct {
  CTUI_WM_AUDIO_TAKE *t;
  atomic_size_t sent;
  atomic_int stop;
} PRODUCER;

static void *produce(void *arg) {
  PRODUCER *p = arg;
  float buf[256];
  while (!atomic_load(&p->stop) && p->sent < 2000000) {
    for (int i = 0; i < 256; i++) {
      buf[i] = (float)((p->sent + (size_t)i) % 1000003);
    }
    size_t kept = ctui_wm_audio_take_write(p->t, buf, 256);
    p->sent += 256;
    if (kept < 256) {
      usleep(50); /* ahead of the preparing: let it catch up */
    }
  }
  return NULL;
}

static void test_take_thread(void) {
  CTUI_WM_AUDIO_SOURCE s;
  ctui_wm_audio_source_create(&s, g_dir, 48000, 1, NULL, 0);
  CTUI_WM_AUDIO_TAKE t;
  ctui_wm_audio_take_init(&t, &s, 1);
  ctui_wm_audio_take_prepare(&t, 48000);
  PRODUCER p = {.t = &t};
  pthread_t th;
  pthread_create(&th, NULL, produce, &p);
  for (int i = 0; i < 20000 && p.sent < 2000000; i++) {
    ctui_wm_audio_take_prepare(&t, 48000);
    usleep(20);
  }
  atomic_store(&p.stop, 1);
  pthread_join(th, NULL);
  size_t n = ctui_wm_audio_source_frames(&s);
  size_t dropped = atomic_load(&t.dropped);
  /* dropped buffers are whole-or-tail: kept samples still count up, with
   * jumps only where a buffer was cut */
  size_t jumps = 0;
  for (size_t i = 1; i < n; i++) {
    float a = ctui_wm_audio_source_at(&s, i - 1)[0],
          b = ctui_wm_audio_source_at(&s, i)[0];
    jumps += b != a + 1 && b != 0;
  }
  CTUI_TEST_ASSERT(n + dropped == p.sent && jumps <= atomic_load(&t.drops),
                   "take: a producer thread against the preparing: %zu kept, "
                   "%zu dropped of %zu, %zu jumps",
                   n, dropped, p.sent, jumps);
  ctui_wm_audio_source_close(&s, 1);
}

/* --- a take left behind --- */

static void test_recover(void) {
  CTUI_WM_AUDIO_SOURCE s;
  source_fill(&s, 48000, 2, 30000, ramp_fn);
  ctui_wm_audio_source_sync(&s);
  ctui_wm_audio_source_close(&s, 0);
  as_pid(&s, 2147483000, "crashed");
  char kept[4][CTUI_WM_AUDIO_PATH];
  int n = ctui_wm_audio_spool_sweep(g_dir, kept, 4);
  CTUI_WM_AUDIO_DECODE d;
  char err[256] = "";
  int rc =
      n == 1 ? ctui_wm_audio_decode_recover(&d, kept[0], err, sizeof err) : -1;
  ctui_wm_audio_decode_join(&d, 0);
  CTUI_TEST_ASSERT(
      rc == 0 && ctui_wm_audio_decode_state(&d) == CTUI_WM_AUDIO_JOB_DONE &&
          ctui_wm_audio_source_frames(&d.src) == 30000 &&
          ctui_wm_audio_sums_count(&d.sums) ==
              (30000 + CTUI_WM_AUDIO_BLOCK - 1) / CTUI_WM_AUDIO_BLOCK &&
          ctui_wm_audio_source_at(&d.src, 500)[0] == 0.5f,
      "recover: the take's frames and summaries back (%s)", err);
  char mine[32];
  snprintf(mine, sizeof mine, "-%d-", (int)getpid());
  CTUI_TEST_ASSERT(rc == 0 && strstr(d.src.side, mine) &&
                       access(kept[0], F_OK) != 0,
                   "recover: its files renamed under this instance");
  n = ctui_wm_audio_spool_sweep(g_dir, kept, 4);
  CTUI_TEST_ASSERT(n == 0, "recover: another sweep leaves it alone now");
  if (rc == 0) {
    ctui_wm_audio_sums_free(&d.sums);
    ctui_wm_audio_source_close(&d.src, 1);
  }
  CTUI_TEST_ASSERT(files_in(g_dir) == 0, "recover: nothing left behind");
}

int main(void) {
  ctui_log_init(E_ALL);
  snprintf(g_dir, sizeof g_dir, "/tmp/ctui-audio-test.XXXXXX");
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }
  test_spool();
  test_sweep();
  test_summary();
  test_render();
  test_lane();
  test_raster();
  test_spectrum();
  test_files();
  test_worker();
  test_insert();
  test_edit();
  test_take();
  test_take_thread();
  test_recover();
  rmdir(g_dir);
  return ctui_test_summary();
}
