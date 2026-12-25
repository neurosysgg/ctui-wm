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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (double)now.tv_sec * 1e3 + (double)now.tv_nsec / 1e6;
}

static unsigned int g_seed = 12345;
static float noise(void) {
  g_seed = g_seed * 1103515245u + 12345u;
  return (float)((g_seed >> 8) & 0xffff) / 32768.0f - 1.0f;
}

/* 8 s sections cycling: bass + melody, a noise burst, a chirp, silence */
static void generate(float *samples, size_t count, int rate) {
  double phase1 = 0;
  double phase2 = 0;
  double phase3 = 0;

  for (size_t i = 0; i < count; i++) {
    double frac = (double)i / rate;
    int sec = (int)(frac / 8.0) % 4;
    double env = 0.5 + 0.5 * sin(frac * 0.7);
    float value = 0;

    if (sec == 0) {
      phase1 += 2 * M_PI * 55.0 / rate;
      phase2 += 2 * M_PI * (440.0 + 220.0 * sin(frac * 1.3)) / rate;
      value = (float)(0.5 * sin(phase1) + 0.3 * env * sin(phase2));
    }

    else if (sec == 1) {
      value = 0.4f * (float)env * noise();
    }

    else if (sec == 2) {
      phase3 += 2 * M_PI * (100.0 + 1500.0 * fmod(frac, 8.0)) / rate;
      value = (float)(0.6 * sin(phase3));
    }

    else {
      value = 0.002f * noise();
    }

    samples[i] = value;
  }
}

static float scratch_re[BLOCK], scratch_im[BLOCK];

static void summarize_old(const float *samples, int rate, SUMMARY *out) {
  float lo = samples[0];
  float hi = samples[0];
  double sum_sq = 0;

  for (int i = 0; i < BLOCK; i++) {
    lo = samples[i] < lo ? samples[i] : lo;
    hi = samples[i] > hi ? samples[i] : hi;
    sum_sq += (double)samples[i] * samples[i];
  }

  out->lo = lo;
  out->hi = hi;
  out->rms = (float)sqrt(sum_sq / BLOCK);

  udsp_window_hann(samples, scratch_re, BLOCK);
  memset(scratch_im, 0, sizeof scratch_im);
  udsp_fft_forward(scratch_re, scratch_im, BLOCK);
  int b250 = 250 * BLOCK / rate;
  int b4k = 4000 * BLOCK / rate;
  float energy[3] = {0, 0, 0};

  for (int k = 1; k < BLOCK / 2; k++) {
    float magnitude =
        scratch_re[k] * scratch_re[k] + scratch_im[k] * scratch_im[k];
    energy[k < b250 ? 0 : k < b4k ? 1 : 2] += magnitude;
  }

  memcpy(out->band, energy, sizeof energy);
}

/* the same with c-µdsp's vector kernels and a planned spectrum (the Hann
 * table, a real FFT, power); the bands' sums scale by the plan's
 * normalisation, which the colour (a ratio) doesn't see */
static UDSP_SPECTRUM_PLAN g_plan;
static float g_scratch[UDSP_SPECTRUM_SCRATCH_N(BLOCK)];

static void summarize(const float *samples, int rate, SUMMARY *out) {
  if (g_plan.sample_rate != rate) {
    udsp_spectrum_plan(&g_plan, BLOCK, rate, 1);
  }

  udsp_analyze_minmax(samples, BLOCK, &out->lo, &out->hi);
  out->rms = udsp_analyze_rms(samples, BLOCK);
  const float *power = udsp_spectrum_power(&g_plan, samples, g_scratch);
  size_t b250 = (size_t)(250 * BLOCK / rate);
  size_t b4k = (size_t)(4000 * BLOCK / rate);

  out->band[0] = (float)udsp_analyze_sum(power + 1, b250 - 1);
  out->band[1] = (float)udsp_analyze_sum(power + b250, b4k - b250);
  out->band[2] = (float)udsp_analyze_sum(power + b4k, BLOCK / 2 - b4k);
}

/* blocks -> columns: min of mins, max of maxes, mean RMS and bands */
static void columns(const SUMMARY *summary, size_t byte_count, SUMMARY *col,
                    int w) {
  for (int x = 0; x < w; x++) {
    size_t b0 = byte_count * (size_t)x / (size_t)w;
    size_t b1 = byte_count * (size_t)(x + 1) / (size_t)w;

    if (b1 <= b0) {
      b1 = b0 + 1;
    }

    SUMMARY col_sum = summary[b0];
    for (size_t i = b0 + 1; i < b1 && i < byte_count; i++) {
      col_sum.lo = summary[i].lo < col_sum.lo ? summary[i].lo : col_sum.lo;
      col_sum.hi = summary[i].hi > col_sum.hi ? summary[i].hi : col_sum.hi;
      col_sum.rms += summary[i].rms;

      for (int k = 0; k < 3; k++) {
        col_sum.band[k] += summary[i].band[k];
      }
    }

    col_sum.rms /= (float)(b1 - b0);
    col[x] = col_sum;
  }
}

/* envelope in the column's colour (bands -> red/green/blue), RMS brighter */
static void rasterize_old(const SUMMARY *col, int w, int h,
                          unsigned char *rgba) {
  memset(rgba, 0, (size_t)w * h * 4);
  float mid = (float)(h - 1) / 2.0f;

  for (int x = 0; x < w; x++) {
    const SUMMARY *summary = &col[x];
    float sum = summary->band[0] + summary->band[1] + summary->band[2] + 1e-12f;
    unsigned char rgb[3];

    for (int k = 0; k < 3; k++) {
      rgb[k] = (unsigned char)(80 + 175 * sqrtf(summary->band[2 - k] / sum));
    }

    int y0 = (int)(mid - summary->hi * mid);
    int y1 = (int)(mid - summary->lo * mid);
    int rms_top = (int)(mid - summary->rms * mid);
    int rms_bottom = (int)(mid + summary->rms * mid);

    y0 = y0 < 0 ? 0 : y0;
    y1 = y1 >= h ? h - 1 : y1;

    for (int y = y0; y <= y1; y++) {
      unsigned char *bytes = rgba + ((size_t)y * w + x) * 4;
      int inner = y >= rms_top && y <= rms_bottom;

      for (int k = 0; k < 3; k++) {
        bytes[k] = inner ? (unsigned char)((rgb[k] + 255) / 2) : rgb[k];
      }

      bytes[3] = 255;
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

static int32_t pack(const unsigned char bytes[4]) {
  int32_t value;
  memcpy(&value, bytes, 4);
  return value;
}

static void rasterize(const SUMMARY *col, int w, int h, unsigned char *rgba) {
  static int32_t *spans;
  static int cap;
  int padded_w = (w + PX_LANES - 1) / PX_LANES * PX_LANES;

  if (padded_w > cap) {
    free(spans);
    spans = malloc((size_t)padded_w * 6 * sizeof *spans);
    cap = padded_w;
  }

  int32_t *y0 = spans;
  int32_t *y1 = y0 + padded_w;
  int32_t *rms_top = y1 + padded_w;
  int32_t *rms_bottom = rms_top + padded_w;
  int32_t *outer = rms_bottom + padded_w;
  int32_t *inner = outer + padded_w;
  float mid = (float)(h - 1) / 2.0f;

  for (int x = 0; x < padded_w; x++) {
    if (x >= w) {
      /* an empty span: padding */
      y0[x] = 1;
      y1[x] = 0;
      rms_top[x] = rms_bottom[x] = outer[x] = inner[x] = 0;
      continue;
    }

    const SUMMARY *summary = &col[x];
    float sum = summary->band[0] + summary->band[1] + summary->band[2] + 1e-12f;
    unsigned char out_rgb[4];
    unsigned char in[4];

    for (int k = 0; k < 3; k++) {
      out_rgb[k] =
          (unsigned char)(80 + 175 * sqrtf(summary->band[2 - k] / sum));
      in[k] = (unsigned char)((out_rgb[k] + 255) / 2);
    }

    out_rgb[3] = in[3] = 255;
    int a = (int)(mid - summary->hi * mid);
    int b = (int)(mid - summary->lo * mid);

    y0[x] = a < 0 ? 0 : a;
    y1[x] = b >= h ? h - 1 : b;
    rms_top[x] = (int)(mid - summary->rms * mid);
    rms_bottom[x] = (int)(mid + summary->rms * mid);
    outer[x] = pack(out_rgb);
    inner[x] = pack(in);
  }

  int full = w / PX_LANES * PX_LANES;
  for (int y = 0; y < h; y++) {
    unsigned char *row = rgba + (size_t)y * (size_t)w * 4;
    PXV yy = (PXV){0} + y;

    for (int x = 0; x < full; x += PX_LANES) {
      PXV a;
      PXV b;
      PXV pixels;
      PXV pxv;
      PXV out_rgb;
      PXV in;

      memcpy(&a, y0 + x, sizeof a);
      memcpy(&b, y1 + x, sizeof b);
      memcpy(&pixels, rms_top + x, sizeof pixels);
      memcpy(&pxv, rms_bottom + x, sizeof pxv);
      memcpy(&out_rgb, outer + x, sizeof out_rgb);
      memcpy(&in, inner + x, sizeof in);
      PXV env = (yy >= a) & (yy <= b);
      PXV rms = (yy >= pixels) & (yy <= pxv);
      PXV out = env & ((rms & in) | (~rms & out_rgb));

      memcpy(row + (size_t)x * 4, &out, sizeof out);
    }

    for (int x = full; x < w; x++) {
      int32_t out =
          y >= y0[x] && y <= y1[x]
              ? (y >= rms_top[x] && y <= rms_bottom[x] ? inner[x] : outer[x])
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
    struct termios term_attrs = g_saved;
    term_attrs.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    term_attrs.c_cc[VMIN] = 0;
    term_attrs.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &term_attrs);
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
    struct pollfd poll_fd = {.fd = STDIN_FILENO, .events = POLLIN};
    if (poll(&poll_fd, 1, 50) > 0) {
      ssize_t got = read(STDIN_FILENO, buf + len, sizeof buf - 1 - len);
      if (got > 0) {
        len += (size_t)got;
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

static void report(const char *what, const TIMES *times, int count) {
  TIMES fastest = times[0];
  for (int i = 1; i < count; i++) {
    /* the best run of each stage */
    fastest.analyse =
        times[i].analyse < fastest.analyse ? times[i].analyse : fastest.analyse;
    fastest.cols = times[i].cols < fastest.cols ? times[i].cols : fastest.cols;
    fastest.raster =
        times[i].raster < fastest.raster ? times[i].raster : fastest.raster;
    fastest.transmit = times[i].transmit < fastest.transmit ? times[i].transmit
                                                            : fastest.transmit;
    fastest.present =
        times[i].present < fastest.present ? times[i].present : fastest.present;
  }

  fprintf(stderr,
          "%-5s analyse %8.2f  columns %6.2f  raster %6.2f  transmit %7.2f  "
          "present %7.2f  = %8.2f ms\n",
          what, fastest.analyse, fastest.cols, fastest.raster, fastest.transmit,
          fastest.present,
          fastest.analyse + fastest.cols + fastest.raster + fastest.transmit +
              fastest.present);
}

int main(int argc, char **argv) {
  double minutes = 20;
  int rate = 48000;
  int w = 2100;
  int h = 400;
  int runs = 3;
  int old = 0;
  int opt;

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

  size_t len = (size_t)(minutes * 60 * rate);
  size_t byte_count = len / BLOCK;
  float *samples = malloc(len * sizeof *samples);
  SUMMARY *blocks = malloc(byte_count * sizeof *blocks);
  SUMMARY *col = malloc((size_t)w * sizeof *col);
  unsigned char *rgba = malloc((size_t)w * h * 4);

  if (!samples || !blocks || !col || !rgba) {
    fprintf(stderr, "out of memory\n");
    free(samples);
    free(blocks);
    free(col);
    free(rgba);

    return 1;
  }

  double started = now_ms();
  generate(samples, len, rate);
  fprintf(stderr,
          "take %.1f min @ %d Hz mono: %zu samples (%.0f MB), %zu blocks of "
          "%d; lane %dx%d px; generated in %.0f ms\n",
          minutes, rate, len, len * 4 / 1e6, byte_count, BLOCK, w, h,
          now_ms() - started);

  int kitty = isatty(STDOUT_FILENO) && getenv("KITTY_WINDOW_ID");
  if (kitty) {
    raw_on();
    ctui_gfx_kitty_probe_shm();
    fputs("\x1b[2J", stdout);
    fflush(stdout);
  }

  else {
    fprintf(stderr, "(no kitty on stdout: transmit/present skipped)\n");
  }

  struct winsize size = {0};
  ioctl(STDOUT_FILENO, TIOCGWINSZ, &size);
  int cell_w =
      size.ws_col && size.ws_xpixel ? size.ws_xpixel / size.ws_col : 10;
  int cell_h =
      size.ws_row && size.ws_ypixel ? size.ws_ypixel / size.ws_row : 20;
  int cells_w = (w + cell_w - 1) / cell_w;
  int cells_h = (h + cell_h - 1) / cell_h;

  TIMES all_times[2][16] = {0};
  for (int run = 0; run < runs; run++) {
    for (int mode = 0; mode < 2; mode++) {
      TIMES *times = &all_times[mode][run];
      double a = now_ms();

      if (mode == 0) {
        for (size_t b = 0; b < byte_count; b++) {
          (old ? summarize_old : summarize)(samples + b * BLOCK, rate,
                                            &blocks[b]);
        }
      }

      else {
        size_t per = (size_t)rate * CHUNK_MS / 1000 / BLOCK;
        for (size_t b = byte_count - per; b < byte_count; b++) {
          (old ? summarize_old : summarize)(samples + b * BLOCK, rate,
                                            &blocks[b]);
        }
      }

      double b = now_ms();
      columns(blocks, byte_count, col, w);
      double columns_done = now_ms();
      (old ? rasterize_old : rasterize)(col, w, h, rgba);
      double raster_done = now_ms();
      double encode_done = raster_done;
      double frac = raster_done;

      if (kitty) {
        ctui_gfx_kitty_display(1, 1, cells_w, cells_h, rgba, w, h, 4242, 0);
        ctui_gfx_kitty_flush();
        encode_done = now_ms();

        if (roundtrip() < 0) {
          fprintf(stderr, "kitty did not answer\n");
        }

        frac = now_ms();
      }

      *times = (TIMES){b - a, columns_done - b, raster_done - columns_done,
                       encode_done - raster_done, frac - encode_done};
    }
  }

  if (kitty) {
    ctui_gfx_kitty_delete(4242);
    ctui_gfx_kitty_flush();
    raw_off();
  }

  /* what the deflate stage would cost if it took an image this big */
  size_t zlen = 0;
  double pack_from = now_ms();
  unsigned char *z = ctui_deflate_compress(rgba, (size_t)w * h * 4, &zlen);
  double pack_to = now_ms();

  fprintf(stderr, "raw image %zu kB, deflate: %s (%.2f ms)\n",
          (size_t)w * h * 4 / 1000,
          z ? "compressed" : "declined (over its input cap: sent raw)",
          pack_to - pack_from);
  free(z);

  report("full", all_times[0], runs);
  report("live", all_times[1], runs);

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
  double whole_from = now_ms();
  for (size_t b = 0; b < byte_count; b++) {
    udsp_window_hann(samples + b * BLOCK, scratch_re, BLOCK);
  }

  double win_made = now_ms();
  for (size_t b = 0; b < byte_count; b++) {
    memcpy(scratch_re, samples + b * BLOCK, sizeof scratch_re);
    memset(scratch_im, 0, sizeof scratch_im);
    udsp_fft_forward(scratch_re, scratch_im, BLOCK);
  }

  double tab_made = now_ms();
  fprintf(stderr,
          "old: Hann window %.0f ms, complex FFT %.0f ms (%zu blocks)\n",
          win_made - whole_from, tab_made - win_made, byte_count);
  /* and the table-driven ones summarize() uses now */
  static float hann[BLOCK];
  static float table[UDSP_FFT_TABLE_FLOATS(BLOCK)];
  static float re[BLOCK / 2 + 1];
  static float im[BLOCK / 2 + 1];

  udsp_window_hann_table(hann, BLOCK);
  udsp_fft_table(table, BLOCK);
  double fft_from = now_ms();

  for (size_t b = 0; b < byte_count; b++) {
    udsp_window_apply(samples + b * BLOCK, hann, scratch_re, BLOCK);
  }

  double fft_mid = now_ms();
  for (size_t b = 0; b < byte_count; b++) {
    udsp_fft_real(samples + b * BLOCK, re, im, BLOCK, table);
  }

  double fft_to = now_ms();
  fprintf(stderr, "new: Hann table %.1f ms, real FFT %.1f ms\n",
          fft_mid - fft_from, fft_to - fft_mid);

  free(samples);
  free(blocks);
  free(col);
  free(rgba);

  return 0;
}
