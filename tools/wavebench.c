/* wavebench: what one ctui-audio waveform redraw costs on a long take.
 *
 * Generates a mono take (default 20 min at 48 kHz: music-ish tones, noise
 * bursts, silence) and times one lane redraw, stage by stage:
 *
 *   full   the whole take from scratch: per 2048-sample block min/max/RMS
 *          plus Hann + FFT (c-µdsp) for three band energies (the colour),
 *          then blocks -> pixel columns, rasterize, kitty transmit, and
 *          present (kitty's answer to a DA1 sent after the image)
 *   live   what a recording redraw costs when the block summaries are kept
 *          as the audio comes in: analysing one 500 ms chunk, then the
 *          same columns -> raster -> transmit -> present from the kept ones
 *
 * Numbers go to stderr (stdout carries the image). Without a kitty on
 * stdout the transmit/present stages are skipped; the rest still runs.
 *
 * The block summaries and the raster are the c-µdsp speed pass's versions
 * (session 79: min/max/RMS, a planned spectrum's power summed per band,
 * the raster a per-pixel vector select row by row); -o runs the ones
 * before it for comparison. Every run checks the two rasters of the full
 * take are pixel-identical.
 *
 *   make tools/wavebench [OPT=-O0] [ARCH=native]
 *   tools/wavebench [-o] [-m MINUTES] [-r RATE] [-W PX] [-H PX] [-n RUNS]
 */
#define _DEFAULT_SOURCE

#include "core/deflate.h"
#include "core/gfx.h"
#include "core/log.h"

#include "analysis/analyze.h"
#include "analysis/spectrum.h"
#include "base/fft.h"

#include <math.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* samples per block summary (UDSP_FFT_N is c-µdsp's 8192 now) */
#define BLOCK 2048
#define CHUNK_MS 500

typedef struct {
  float lo, hi; /* sample min/max */
  float rms;
  float band[3]; /* energy below 250 Hz, 250 Hz-4 kHz, above */
} SUMMARY;

static double now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static unsigned int g_seed = 12345;
static float noise(void) {
  g_seed = g_seed * 1103515245u + 12345u;
  return (float)((g_seed >> 8) & 0xffff) / 32768.0f - 1.0f;
}

/* 8 s sections cycling: bass + melody, a noise burst, a chirp, silence */
static void generate(float *s, size_t n, int rate) {
  double ph1 = 0, ph2 = 0, ph3 = 0;
  for (size_t i = 0; i < n; i++) {
    double t = (double)i / rate;
    int sec = (int)(t / 8.0) % 4;
    double env = 0.5 + 0.5 * sin(t * 0.7);
    float v = 0;
    if (sec == 0) {
      ph1 += 2 * M_PI * 55.0 / rate;
      ph2 += 2 * M_PI * (440.0 + 220.0 * sin(t * 1.3)) / rate;
      v = (float)(0.5 * sin(ph1) + 0.3 * env * sin(ph2));
    } else if (sec == 1) {
      v = 0.4f * (float)env * noise();
    } else if (sec == 2) {
      ph3 += 2 * M_PI * (100.0 + 1500.0 * fmod(t, 8.0)) / rate;
      v = (float)(0.6 * sin(ph3));
    } else {
      v = 0.002f * noise();
    }
    s[i] = v;
  }
}

static float scratch_re[BLOCK], scratch_im[BLOCK];

static void summarize_old(const float *s, int rate, SUMMARY *out) {
  float lo = s[0], hi = s[0];
  double sq = 0;
  for (int i = 0; i < BLOCK; i++) {
    lo = s[i] < lo ? s[i] : lo;
    hi = s[i] > hi ? s[i] : hi;
    sq += (double)s[i] * s[i];
  }
  out->lo = lo;
  out->hi = hi;
  out->rms = (float)sqrt(sq / BLOCK);

  udsp_window_hann(s, scratch_re, BLOCK);
  memset(scratch_im, 0, sizeof scratch_im);
  udsp_fft_forward(scratch_re, scratch_im, BLOCK);
  int b250 = 250 * BLOCK / rate, b4k = 4000 * BLOCK / rate;
  float e[3] = {0, 0, 0};
  for (int k = 1; k < BLOCK / 2; k++) {
    float m = scratch_re[k] * scratch_re[k] + scratch_im[k] * scratch_im[k];
    e[k < b250 ? 0 : k < b4k ? 1 : 2] += m;
  }
  memcpy(out->band, e, sizeof e);
}

/* the same with c-µdsp's vector kernels and a planned spectrum (the Hann
 * table, a real FFT, power); the bands' sums scale by the plan's
 * normalisation, which the colour (a ratio) doesn't see */
static UDSP_SPECTRUM_PLAN g_plan;
static float g_scratch[UDSP_SPECTRUM_SCRATCH_N(BLOCK)];

static void summarize(const float *s, int rate, SUMMARY *out) {
  if (g_plan.sample_rate != rate) {
    udsp_spectrum_plan(&g_plan, BLOCK, rate, 1);
  }
  udsp_analyze_minmax(s, BLOCK, &out->lo, &out->hi);
  out->rms = udsp_analyze_rms(s, BLOCK);
  const float *p = udsp_spectrum_power(&g_plan, s, g_scratch);
  size_t b250 = (size_t)(250 * BLOCK / rate),
         b4k = (size_t)(4000 * BLOCK / rate);
  out->band[0] = (float)udsp_analyze_sum(p + 1, b250 - 1);
  out->band[1] = (float)udsp_analyze_sum(p + b250, b4k - b250);
  out->band[2] = (float)udsp_analyze_sum(p + b4k, BLOCK / 2 - b4k);
}

/* blocks -> columns: min of mins, max of maxes, mean RMS and bands */
static void columns(const SUMMARY *b, size_t nb, SUMMARY *col, int w) {
  for (int x = 0; x < w; x++) {
    size_t b0 = nb * (size_t)x / (size_t)w,
           b1 = nb * (size_t)(x + 1) / (size_t)w;
    if (b1 <= b0) {
      b1 = b0 + 1;
    }
    SUMMARY c = b[b0];
    for (size_t i = b0 + 1; i < b1 && i < nb; i++) {
      c.lo = b[i].lo < c.lo ? b[i].lo : c.lo;
      c.hi = b[i].hi > c.hi ? b[i].hi : c.hi;
      c.rms += b[i].rms;
      for (int k = 0; k < 3; k++) {
        c.band[k] += b[i].band[k];
      }
    }
    c.rms /= (float)(b1 - b0);
    col[x] = c;
  }
}

/* envelope in the column's colour (bands -> red/green/blue), RMS brighter */
static void rasterize_old(const SUMMARY *col, int w, int h,
                          unsigned char *rgba) {
  memset(rgba, 0, (size_t)w * h * 4);
  float mid = (float)(h - 1) / 2.0f;
  for (int x = 0; x < w; x++) {
    const SUMMARY *c = &col[x];
    float sum = c->band[0] + c->band[1] + c->band[2] + 1e-12f;
    unsigned char rgb[3];
    for (int k = 0; k < 3; k++) {
      rgb[k] = (unsigned char)(80 + 175 * sqrtf(c->band[2 - k] / sum));
    }
    int y0 = (int)(mid - c->hi * mid), y1 = (int)(mid - c->lo * mid);
    int r0 = (int)(mid - c->rms * mid), r1 = (int)(mid + c->rms * mid);
    y0 = y0 < 0 ? 0 : y0;
    y1 = y1 >= h ? h - 1 : y1;
    for (int y = y0; y <= y1; y++) {
      unsigned char *p = rgba + ((size_t)y * w + x) * 4;
      int inner = y >= r0 && y <= r1;
      for (int k = 0; k < 3; k++) {
        p[k] = inner ? (unsigned char)((rgb[k] + 255) / 2) : rgb[k];
      }
      p[3] = 255;
    }
  }
}

/* rasterize_old()'s image, row by row: per column the envelope's and the
 * RMS's spans and their two colours worked out once, then each row a
 * select per pixel over whole vectors (GCC vector extensions at the
 * target's width): sequential writes, no clearing pass, no branches */
#if defined(__AVX2__)
#define PX_LANES 8
#else
#define PX_LANES 4
#endif
typedef int32_t PXV __attribute__((vector_size(PX_LANES * 4)));

static int32_t pack(const unsigned char p[4]) {
  int32_t v;
  memcpy(&v, p, 4);
  return v;
}

static void rasterize(const SUMMARY *col, int w, int h, unsigned char *rgba) {
  static int32_t *spans;
  static int cap;
  int wp = (w + PX_LANES - 1) / PX_LANES * PX_LANES;
  if (wp > cap) {
    free(spans);
    spans = malloc((size_t)wp * 6 * sizeof *spans);
    cap = wp;
  }
  int32_t *y0 = spans, *y1 = y0 + wp, *r0 = y1 + wp, *r1 = r0 + wp,
          *outer = r1 + wp, *inner = outer + wp;
  float mid = (float)(h - 1) / 2.0f;
  for (int x = 0; x < wp; x++) {
    if (x >= w) {
      y0[x] = 1, y1[x] = 0; /* an empty span: padding */
      r0[x] = r1[x] = outer[x] = inner[x] = 0;
      continue;
    }
    const SUMMARY *c = &col[x];
    float sum = c->band[0] + c->band[1] + c->band[2] + 1e-12f;
    unsigned char o[4], in[4];
    for (int k = 0; k < 3; k++) {
      o[k] = (unsigned char)(80 + 175 * sqrtf(c->band[2 - k] / sum));
      in[k] = (unsigned char)((o[k] + 255) / 2);
    }
    o[3] = in[3] = 255;
    int a = (int)(mid - c->hi * mid), b = (int)(mid - c->lo * mid);
    y0[x] = a < 0 ? 0 : a;
    y1[x] = b >= h ? h - 1 : b;
    r0[x] = (int)(mid - c->rms * mid);
    r1[x] = (int)(mid + c->rms * mid);
    outer[x] = pack(o);
    inner[x] = pack(in);
  }
  int full = w / PX_LANES * PX_LANES;
  for (int y = 0; y < h; y++) {
    unsigned char *row = rgba + (size_t)y * (size_t)w * 4;
    PXV yy = (PXV){0} + y;
    for (int x = 0; x < full; x += PX_LANES) {
      PXV a, b, c, d, o, in;
      memcpy(&a, y0 + x, sizeof a);
      memcpy(&b, y1 + x, sizeof b);
      memcpy(&c, r0 + x, sizeof c);
      memcpy(&d, r1 + x, sizeof d);
      memcpy(&o, outer + x, sizeof o);
      memcpy(&in, inner + x, sizeof in);
      PXV env = (yy >= a) & (yy <= b), rms = (yy >= c) & (yy <= d);
      PXV out = env & ((rms & in) | (~rms & o));
      memcpy(row + (size_t)x * 4, &out, sizeof out);
    }
    for (int x = full; x < w; x++) {
      int32_t out = y >= y0[x] && y <= y1[x]
                        ? (y >= r0[x] && y <= r1[x] ? inner[x] : outer[x])
                        : 0;
      memcpy(row + (size_t)x * 4, &out, 4);
    }
  }
}

/* --- the terminal --- */

static struct termios g_saved;
static int g_raw;

static void raw_on(void) {
  if (tcgetattr(STDIN_FILENO, &g_saved) == 0) {
    struct termios t = g_saved;
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    g_raw = 1;
  }
}

static void raw_off(void) {
  if (g_raw) {
    tcsetattr(STDIN_FILENO, TCSANOW, &g_saved);
  }
}

/* DA1 after the image: kitty answers once it has parsed (and stored) all
 * that came before. -1 if nothing answered within 5 s. */
static int roundtrip(void) {
  if (write(STDOUT_FILENO, "\x1b[c", 3) != 3) {
    return -1;
  }
  char buf[256];
  size_t len = 0;
  double end = now_ms() + 5000;
  while (now_ms() < end) {
    struct pollfd p = {.fd = STDIN_FILENO, .events = POLLIN};
    if (poll(&p, 1, 50) > 0) {
      ssize_t r = read(STDIN_FILENO, buf + len, sizeof buf - 1 - len);
      if (r > 0) {
        len += (size_t)r;
        if (memchr(buf, 'c', len)) {
          return 0;
        }
      }
    }
  }
  return -1;
}

typedef struct {
  double analyse, cols, raster, transmit, present;
} TIMES;

static void report(const char *what, const TIMES *t, int n) {
  TIMES s = t[0];
  for (int i = 1; i < n; i++) { /* the best run of each stage */
    s.analyse = t[i].analyse < s.analyse ? t[i].analyse : s.analyse;
    s.cols = t[i].cols < s.cols ? t[i].cols : s.cols;
    s.raster = t[i].raster < s.raster ? t[i].raster : s.raster;
    s.transmit = t[i].transmit < s.transmit ? t[i].transmit : s.transmit;
    s.present = t[i].present < s.present ? t[i].present : s.present;
  }
  fprintf(stderr,
          "%-5s analyse %8.2f  columns %6.2f  raster %6.2f  transmit %7.2f  "
          "present %7.2f  = %8.2f ms\n",
          what, s.analyse, s.cols, s.raster, s.transmit, s.present,
          s.analyse + s.cols + s.raster + s.transmit + s.present);
}

int main(int argc, char **argv) {
  double minutes = 20;
  int rate = 48000, w = 2100, h = 400, runs = 3, old = 0, opt;
  while ((opt = getopt(argc, argv, "om:r:W:H:n:")) != -1) {
    switch (opt) {
    case 'o':
      old = 1;
      break;
    case 'm':
      minutes = atof(optarg);
      break;
    case 'r':
      rate = atoi(optarg);
      break;
    case 'W':
      w = atoi(optarg);
      break;
    case 'H':
      h = atoi(optarg);
      break;
    case 'n':
      runs = atoi(optarg);
      break;
    default:
      fprintf(
          stderr,
          "usage: wavebench [-o] [-m MIN] [-r RATE] [-W PX] [-H PX] [-n RUNS]\n");
      return 2;
    }
  }
  runs = runs < 1 ? 1 : runs > 16 ? 16 : runs;
  ctui_log_init(0);

  size_t n = (size_t)(minutes * 60 * rate);
  size_t nb = n / BLOCK;
  float *s = malloc(n * sizeof *s);
  SUMMARY *blocks = malloc(nb * sizeof *blocks);
  SUMMARY *col = malloc((size_t)w * sizeof *col);
  unsigned char *rgba = malloc((size_t)w * h * 4);
  if (!s || !blocks || !col || !rgba) {
    fprintf(stderr, "out of memory\n");
    free(s);
    free(blocks);
    free(col);
    free(rgba);
    return 1;
  }
  double t0 = now_ms();
  generate(s, n, rate);
  fprintf(stderr,
          "take %.1f min @ %d Hz mono: %zu samples (%.0f MB), %zu blocks of "
          "%d; lane %dx%d px; generated in %.0f ms\n",
          minutes, rate, n, n * 4 / 1e6, nb, BLOCK, w, h, now_ms() - t0);

  int kitty = isatty(STDOUT_FILENO) && getenv("KITTY_WINDOW_ID");
  if (kitty) {
    raw_on();
    ctui_gfx_kitty_probe_shm();
    fputs("\x1b[2J", stdout);
    fflush(stdout);
  } else {
    fprintf(stderr, "(no kitty on stdout: transmit/present skipped)\n");
  }
  struct winsize ws = {0};
  ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws);
  int cw = ws.ws_col && ws.ws_xpixel ? ws.ws_xpixel / ws.ws_col : 10;
  int ch = ws.ws_row && ws.ws_ypixel ? ws.ws_ypixel / ws.ws_row : 20;
  int cells_w = (w + cw - 1) / cw, cells_h = (h + ch - 1) / ch;

  TIMES t[2][16] = {0};
  for (int run = 0; run < runs; run++) {
    for (int mode = 0; mode < 2; mode++) {
      TIMES *r = &t[mode][run];
      double a = now_ms();
      if (mode == 0) {
        for (size_t b = 0; b < nb; b++) {
          (old ? summarize_old : summarize)(s + b * BLOCK, rate, &blocks[b]);
        }
      } else {
        size_t per = (size_t)rate * CHUNK_MS / 1000 / BLOCK;
        for (size_t b = nb - per; b < nb; b++) {
          (old ? summarize_old : summarize)(s + b * BLOCK, rate, &blocks[b]);
        }
      }
      double b = now_ms();
      columns(blocks, nb, col, w);
      double c = now_ms();
      (old ? rasterize_old : rasterize)(col, w, h, rgba);
      double d = now_ms();
      double e = d, f = d;
      if (kitty) {
        ctui_gfx_kitty_display(1, 1, cells_w, cells_h, rgba, w, h, 4242, 0);
        ctui_gfx_kitty_flush();
        e = now_ms();
        if (roundtrip() < 0) {
          fprintf(stderr, "kitty did not answer\n");
        }
        f = now_ms();
      }
      *r = (TIMES){b - a, c - b, d - c, e - d, f - e};
    }
  }
  if (kitty) {
    ctui_gfx_kitty_delete(4242);
    ctui_gfx_kitty_flush();
    raw_off();
  }

  /* what the deflate stage would cost if it took an image this big */
  size_t zlen = 0;
  double z0 = now_ms();
  unsigned char *z = ctui_deflate_compress(rgba, (size_t)w * h * 4, &zlen);
  double z1 = now_ms();
  fprintf(stderr, "raw image %zu kB, deflate: %s (%.2f ms)\n",
          (size_t)w * h * 4 / 1000,
          z ? "compressed" : "declined (over its input cap: sent raw)",
          z1 - z0);
  free(z);

  report("full", t[0], runs);
  report("live", t[1], runs);

  /* the two rasters of the same columns must agree to the pixel */
  unsigned char *ref = malloc((size_t)w * h * 4);
  memset(rgba, 0xAB, (size_t)w * h * 4); /* every pixel must be written */
  rasterize(col, w, h, rgba);
  rasterize_old(col, w, h, ref);
  fprintf(stderr, "raster check: %s\n",
          memcmp(rgba, ref, (size_t)w * h * 4)
              ? "DIFFERS from the old one"
              : "pixel-identical to the old one");
  free(ref);

  /* the FFT alone vs the window: udsp_window_hann() calls cos() per sample */
  double w0 = now_ms();
  for (size_t b = 0; b < nb; b++) {
    udsp_window_hann(s + b * BLOCK, scratch_re, BLOCK);
  }
  double w1 = now_ms();
  for (size_t b = 0; b < nb; b++) {
    memcpy(scratch_re, s + b * BLOCK, sizeof scratch_re);
    memset(scratch_im, 0, sizeof scratch_im);
    udsp_fft_forward(scratch_re, scratch_im, BLOCK);
  }
  double w2 = now_ms();
  fprintf(stderr,
          "old: Hann window %.0f ms, complex FFT %.0f ms (%zu blocks)\n",
          w1 - w0, w2 - w1, nb);
  /* and the table-driven ones summarize() uses now */
  static float hann[BLOCK], table[UDSP_FFT_TABLE_FLOATS(BLOCK)];
  static float re[BLOCK / 2 + 1], im[BLOCK / 2 + 1];
  udsp_window_hann_table(hann, BLOCK);
  udsp_fft_table(table, BLOCK);
  double v0 = now_ms();
  for (size_t b = 0; b < nb; b++) {
    udsp_window_apply(s + b * BLOCK, hann, scratch_re, BLOCK);
  }
  double v1 = now_ms();
  for (size_t b = 0; b < nb; b++) {
    udsp_fft_real(s + b * BLOCK, re, im, BLOCK, table);
  }
  double v2 = now_ms();
  fprintf(stderr, "new: Hann table %.1f ms, real FFT %.1f ms\n", v1 - v0,
          v2 - v1);

  free(s);
  free(blocks);
  free(col);
  free(rgba);
  return 0;
}
