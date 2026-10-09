/* ctui-audio drawing: the header, the time ruler, the lanes (the waveform
 * or the spectrogram: in kitty an image, the cursor and playhead thin
 * images of their own, so moving them never re-sends the lane; in any
 * other terminal the same pixels two to a cell, as half blocks), the
 * status line */
#define _GNU_SOURCE

#include "audio_internal.h"

#include "core/gfx.h"
#include "look/drawn.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* the images' ids: the lane under the cursor under the playhead */
#define IMG_LANE 0xA0D100u
#define IMG_CURSOR 0xA0D101u
#define IMG_PLAYHEAD 0xA0D102u

#define LANE_GAP_PX 3 /* between a stereo take's two lanes */

int g_spectro;

static const CTUI_WM_AUDIO_LOOK g_look = {.bg = {20, 21, 28},
                                          .sel_bg = {52, 62, 102},
                                          .line = {58, 60, 72},
                                          .empty = {12, 12, 15}};
static const uint8_t g_cursor_rgb[3] = {235, 235, 235};
static const uint8_t g_playhead_rgb[3] = {255, 196, 64};

void ctui_wm_audio_cell_px(void) {
  struct winsize ws = {0};
  ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws);
  g_cell_w = ws.ws_col && ws.ws_xpixel ? ws.ws_xpixel / ws.ws_col : 10;
  g_cell_h = ws.ws_row && ws.ws_ypixel ? ws.ws_ypixel / ws.ws_row : 20;
}

/* --- layout --- */

void ctui_wm_audio_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_audio_ruler_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 1;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_audio_lanes_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 2;
  self->w = comp->cols;
  self->h = comp->rows - 3 > 1 ? comp->rows - 3 : 1;
  ctui_wm_audio_cell_px();
  int px = self->w * g_cell_w;
  if (px != g_lane_px) {
    g_lane_px = px > 0 ? px : 1;
    if (g_fitted) {
      ctui_wm_audio_fit();
    }
    g_lanes_dirty = 1;
  }
}

void ctui_wm_audio_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_audio_full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

/* --- header, ruler, status --- */

static const char *base_name(const char *p) {
  const char *s = strrchr(p, '/');
  return s ? s + 1 : p;
}

void ctui_wm_audio_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  /* ● recording, ◉ armed, ▶ playing, ■ stopped */
  const char *state = g_recording    ? "\xe2\x97\x8f"
                      : g_monitoring ? "\xe2\x97\x89"
                      : g_playing    ? "\xe2\x96\xb6"
                                     : "\xe2\x96\xa0";
  unsigned char fg = g_recording                 ? st->error_fg
                     : g_monitoring || g_playing ? st->mark_fg
                                                 : st->dim_fg;
  /* in a look: the red light (a ring while armed), else play / stop */
  if (g_recording || g_monitoring) {
    ctui_wm_appshell_picto(self, comp, 0, 1, 2, CTUI_LOOK_PICTO_DOT,
                           g_recording, 1, 0, 0xd02020L, state, fg, st->bg);
  } else {
    ctui_drawn_chip(self, comp, 0, 1,
                    g_playing ? CTUI_LOOK_GLYPH_PLAY : CTUI_LOOK_GLYPH_STOP,
                    CTUI_LOOK_CTL_BARE | (g_playing ? 0 : CTUI_LOOK_CTL_OFF),
                    state, 2, fg, st->bg);
  }
  int x = 3;
  int right = self->w - 1; /* the meter, then the progress, end here */
  if (g_recording || g_monitoring) {
    int mw = ctui_wm_audio_meter_render(self, comp, right);
    right -= mw ? mw + 2 : 0;
    char from[200];
    snprintf(from, sizeof from, "%s %s \xc2\xb7 ",
             g_recording ? "recording" : "armed", g_rec_label);
    x += ctui_widget_puts_cut(self, comp, 0, x, from, right - x,
                              g_recording ? st->error_fg : st->mark_fg, st->bg);
  }
  if (!g_nsrc) {
    ctui_widget_puts_cut(self, comp, 0, x, "no file", right - x, st->dim_fg,
                         st->bg);
    return;
  }
  x += ctui_widget_puts_cut(self, comp, 0, x,
                            g_file[0] ? base_name(g_file) : "untitled",
                            right - x, st->title_fg, st->bg);
  if (g_dirty) {
    x += ctui_widget_puts_cut(self, comp, 0, x, " *", right - x, st->mark_fg,
                              st->bg);
  }
  char len[32], info[256];
  ctui_wm_audio_time(ctui_wm_audio_frames(), g_rate, len, sizeof len);
  snprintf(info, sizeof info, "  %g kHz \xc2\xb7 %s \xc2\xb7 %s \xc2\xb7 %s",
           g_rate / 1000.0, g_channels == 1 ? "mono" : "stereo", len,
           g_file_format);
  x += ctui_widget_puts_cut(self, comp, 0, x, info, right - x, st->dim_fg,
                            st->bg);
  char progress[64] = "";
  if (g_loading) {
    const CTUI_WM_AUDIO_DECODE *d = g_jobs[g_nsrc - 1];
    size_t n = ctui_wm_audio_source_frames(&d->src);
    if (d->total) {
      snprintf(progress, sizeof progress, "reading %d%%",
               (int)(100.0 * (double)n / (double)d->total));
    } else {
      snprintf(progress, sizeof progress, "reading");
    }
  } else if (g_saving) {
    size_t done = atomic_load(&g_export.done);
    snprintf(progress, sizeof progress, "saving %d%%",
             g_export.total
                 ? (int)(100.0 * (double)done / (double)g_export.total)
                 : 0);
  }
  int rw = ctui_utf8_width(progress);
  if (rw && x + 2 + rw <= right) {
    ctui_widget_puts(self, comp, 0, right - rw, progress, st->mark_fg, st->bg);
  }
}

/* seconds between labelled ticks: at least min_s apart */
static double tick_step(double min_s) {
  static const double steps[] = {
      0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1,    2,
      5,     10,    15,    30,   60,   120,  300, 600, 900, 1800, 3600};
  for (size_t i = 0; i < sizeof steps / sizeof *steps; i++) {
    if (steps[i] >= min_s) {
      return steps[i];
    }
  }
  return 7200;
}

void ctui_wm_audio_ruler_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_nsrc || g_fpp <= 0) {
    return;
  }
  double cell_s = g_fpp * g_cell_w / g_rate; /* seconds per cell */
  double step = tick_step(cell_s * 12);
  double from_s = g_from / g_rate;
  double t = ceil(from_s / step - 1e-9) * step;
  for (; t * g_rate <= (double)ctui_wm_audio_frames() + 0.5; t += step) {
    int col = (int)floor((t * g_rate - g_from) / g_fpp / g_cell_w);
    if (col >= self->w) {
      break;
    }
    if (col < 0) {
      continue;
    }
    char label[40];
    ctui_wm_audio_time((size_t)llround(t * g_rate), g_rate, label,
                       sizeof label);
    if (step >= 1) {
      *strrchr(label, '.') = '\0'; /* whole seconds */
    } else if (step >= 0.1) {
      label[strlen(label) - 2] = '\0'; /* tenths */
    }
    ctui_widget_putc(self, comp, 0, col, 0x258F, st->dim_fg, st->bg); /* ▏ */
    ctui_widget_puts_cut(self, comp, 0, col + 1, label, self->w - col - 1,
                         st->dim_fg, st->bg);
  }
}

void ctui_wm_audio_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *st = &g_sh.style;
  char pos[160] = "";
  if (g_nsrc) {
    char a[32], b[32], c[32];
    if (g_sel_b > g_sel_a) {
      ctui_wm_audio_time(g_sel_a, g_rate, a, sizeof a);
      ctui_wm_audio_time(g_sel_b, g_rate, b, sizeof b);
      ctui_wm_audio_time(g_sel_b - g_sel_a, g_rate, c, sizeof c);
      snprintf(pos, sizeof pos, "%s\xe2\x80\x93%s (%s)", a, b, c);
    } else {
      ctui_wm_audio_time(g_playing ? g_playhead : g_cursor, g_rate, a,
                         sizeof a);
      snprintf(pos, sizeof pos, "%s", a);
    }
  }
  int x = 1;
  if (pos[0]) {
    x += ctui_widget_puts_cut(self, comp, 0, x, pos, self->w - x, st->title_fg,
                              st->bg);
    x += 2;
  }
  char zoom[48] = "";
  if (g_nsrc && g_fpp > 0) {
    double ms = g_fpp * g_cell_w * 1000.0 / g_rate;
    if (ms >= 1000) {
      snprintf(zoom, sizeof zoom, "%.3g s/col", ms / 1000);
    } else {
      snprintf(zoom, sizeof zoom, "%.3g ms/col", ms);
    }
  }
  int zw = zoom[0] ? ctui_utf8_width(zoom) : 0;
  if (g_msg[0] && x < self->w) {
    x += ctui_widget_puts_cut(self, comp, 0, x, g_msg, self->w - x,
                              g_msg_error ? st->error_fg : st->fg, st->bg);
  } else if (!g_msg[0]) { /* nothing to say: the keys to start with */
    const char *hint =
        g_recording ? "r stop \xc2\xb7 ? keys"
        : g_nsrc && g_sel_b > g_sel_a
            ? "space play \xc2\xb7 ctrl+x cut \xc2\xb7 Del delete \xc2\xb7 "
              "g gain \xc2\xb7 ? keys"
        : g_nsrc ? "space play \xc2\xb7 r record \xc2\xb7 ctrl+s save "
                   "\xc2\xb7 ? keys"
                 : "ctrl+o open \xc2\xb7 r record \xc2\xb7 ? keys";
    int hw = ctui_utf8_width(hint);
    if (x + hw <= self->w - (zw ? zw + 3 : 1)) {
      ctui_widget_puts(self, comp, 0, x, hint, st->dim_fg, st->bg);
      x += hw;
    }
  }
  if (zw) {
    if (x + 2 + zw < self->w) {
      ctui_widget_puts(self, comp, 0, self->w - zw - 1, zoom, st->dim_fg,
                       st->bg);
    }
  }
}

void ctui_wm_audio_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
    ctui_dialog_render(self, comp);
  }
}

/* --- the lanes' columns --- */

static CTUI_WM_AUDIO_SUM *g_cols;
static unsigned char *g_have;
/* the spectrogram's columns, and its raster's scratch */
static unsigned char *g_spec, *g_spec_tmp;
static int g_cols_cap;

static int cols_room(int w) {
  if (w <= g_cols_cap) {
    return 0;
  }
  size_t sb = (size_t)w * CTUI_WM_AUDIO_SPEC_BANDS;
  CTUI_WM_AUDIO_SUM *c = realloc(g_cols, (size_t)w * sizeof *c);
  if (c) {
    g_cols = c;
  }
  unsigned char *h = c ? realloc(g_have, (size_t)w) : NULL;
  if (h) {
    g_have = h;
  }
  unsigned char *sp = h ? realloc(g_spec, sb) : NULL;
  if (sp) {
    g_spec = sp;
  }
  unsigned char *st = sp ? realloc(g_spec_tmp, sb) : NULL;
  if (!st) {
    return -1;
  }
  g_spec_tmp = st;
  g_cols_cap = w;
  return 0;
}

static CTUI_WM_AUDIO_VIEWDOC viewdoc(void) {
  return (CTUI_WM_AUDIO_VIEWDOC){&g_doc, g_src, g_sums, g_channels};
}

/* a document frame's pixel in the lanes (may be off either end), at fpp
 * frames per pixel */
static double frame_at(size_t f, double fpp) {
  return ((double)f - g_from) / fpp;
}
static double frame_px(size_t f) { return frame_at(f, g_fpp); }

static void sel_px(int w, double fpp, int *s0, int *s1) {
  *s0 = *s1 = 0;
  if (g_sel_b > g_sel_a) {
    double a = floor(frame_at(g_sel_a, fpp)), b = ceil(frame_at(g_sel_b, fpp));
    *s0 = a < 0 ? 0 : a > w ? w : (int)a;
    *s1 = b < 0 ? 0 : b > w ? w : (int)b;
    if (*s1 == *s0 && *s0 < w) {
      (*s1)++; /* a selection narrower than a pixel still shows */
    }
  }
}

/* --- kitty --- */

static CTUI_GFX_KITTY_IMAGE *g_img, *g_cur_img, *g_ph_img;
static CTUI_TIMER *g_retry;
/* what's on screen: the lane's placement, the thin images' cell and pixel */
static int g_lane_shown, g_lx, g_ly, g_lw, g_lh;
typedef struct {
  int shown, col, off, y, h;
} MARK;
static MARK g_cur_mark, g_ph_mark;

static int retry_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_retry);
  g_retry = NULL;
  return 1; /* a frame: gfx tries again */
}

static void retry_later(void) {
  if (!g_retry) {
    g_retry = ctui_timer_register(30, &g_lanes_w, retry_tick);
  }
}

void ctui_wm_audio_images_hide(void) {
  if (!g_kitty) {
    return;
  }
  if (g_lane_shown) {
    ctui_gfx_kitty_delete(IMG_LANE);
    g_lane_shown = 0;
  }
  if (g_cur_mark.shown) {
    ctui_gfx_kitty_delete(IMG_CURSOR);
    g_cur_mark.shown = 0;
  }
  if (g_ph_mark.shown) {
    ctui_gfx_kitty_delete(IMG_PLAYHEAD);
    g_ph_mark.shown = 0;
  }
  ctui_gfx_kitty_flush();
}

void ctui_wm_audio_images_free(void) {
  ctui_gfx_kitty_image_free(g_img);
  ctui_gfx_kitty_image_free(g_cur_img);
  ctui_gfx_kitty_image_free(g_ph_img);
  g_img = g_cur_img = g_ph_img = NULL;
  free(g_cols);
  free(g_have);
  free(g_spec);
  free(g_spec_tmp);
  g_cols = NULL;
  g_have = NULL;
  g_spec = g_spec_tmp = NULL;
  g_cols_cap = 0;
}

/* the lanes' pixels, pw x ph at fpp frames per pixel, gap pixels between
 * channels: the kitty image, or (a pixel a column, two a row) the text */
static void paint_lanes(unsigned char *px, int pw, int ph, double fpp,
                        int gap) {
  int nch = g_nsrc ? g_channels : 1;
  int lh = (ph - gap * (nch - 1)) / nch;
  lh = lh < 1 ? 1 : lh;
  int s0, s1;
  sel_px(pw, fpp, &s0, &s1);
  CTUI_WM_AUDIO_VIEWDOC d = viewdoc();
  size_t stride = (size_t)pw * 4;
  int y = 0;
  for (int c = 0; c < nch && y < ph; c++) {
    int h = c == nch - 1 ? ph - y : lh;
    h = y + h > ph ? ph - y : h;
    unsigned char *out = px + (size_t)y * stride;
    if (!g_nsrc) {
      memset(g_have, 0, (size_t)pw);
      ctui_wm_audio_lane_raster(g_cols, g_have, pw, h, s0, s1, &g_look, out,
                                stride);
    } else if (g_spectro) {
      ctui_wm_audio_lane_spectrum(&d, c, g_from, fpp, pw, g_spec, g_have);
      ctui_wm_audio_lane_spec_raster(g_spec, g_have, pw, h, s0, s1, &g_look,
                                     g_spec_tmp, out, stride);
    } else {
      ctui_wm_audio_lane_columns(&d, c, g_from, fpp, pw, g_cols, g_have);
      ctui_wm_audio_lane_raster(g_cols, g_have, pw, h, s0, s1, &g_look, out,
                                stride);
    }
    y += h;
    /* the gap: the empty colour */
    for (int gy = 0; c < nch - 1 && gy < gap && y < ph; gy++, y++) {
      unsigned char *row = px + (size_t)y * stride;
      for (int x = 0; x < pw; x++) {
        memcpy(row + (size_t)x * 4, g_look.empty, 3);
        row[x * 4 + 3] = 255;
      }
    }
  }
}

/* a line one pixel wide at frame f: an image one cell wide, the line at its
 * pixel in that cell, re-sent only when it moves (a few kB) */
static void mark_place(CTUI_WIDGET *self, CTUI_GFX_KITTY_IMAGE **img,
                       unsigned id, MARK *m, int on, size_t f,
                       const uint8_t rgb[3], int z) {
  int pw = self->w * g_cell_w, ph = self->h * g_cell_h;
  double x = frame_px(f);
  if (!on || x < 0 || x >= pw) {
    if (m->shown) {
      ctui_gfx_kitty_delete(id);
      m->shown = 0;
    }
    return;
  }
  int xp = (int)x, col = xp / g_cell_w, off = xp % g_cell_w;
  if (m->shown && m->col == col && m->off == off && m->y == self->y &&
      m->h == self->h) {
    return;
  }
  if (!*img && !(*img = ctui_gfx_kitty_image_new(id))) {
    return;
  }
  unsigned char *px = ctui_gfx_kitty_image_begin(*img, g_cell_w, ph, 0);
  if (!px) {
    retry_later();
    return;
  }
  memset(px, 0, (size_t)g_cell_w * (size_t)ph * 4);
  for (int y = 0; y < ph; y++) {
    unsigned char *p = px + ((size_t)y * (size_t)g_cell_w + (size_t)off) * 4;
    p[0] = rgb[0], p[1] = rgb[1], p[2] = rgb[2], p[3] = 255;
  }
  ctui_gfx_kitty_image_commit(*img, self->y + 1, self->x + 1 + col, 1, self->h,
                              z);
  *m = (MARK){1, col, off, self->y, self->h};
}

void ctui_wm_audio_lanes_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  if (g_dlg.open || g_pick_open) { /* images draw over text: out of the way */
    ctui_wm_audio_images_hide();
    return;
  }
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  int pw = self->w * g_cell_w, ph = self->h * g_cell_h;
  int moved = !g_lane_shown || g_lx != self->x || g_ly != self->y ||
              g_lw != self->w || g_lh != self->h;
  if (g_lanes_dirty || moved) {
    if (!g_img && !(g_img = ctui_gfx_kitty_image_new(IMG_LANE))) {
      return;
    }
    unsigned char *px = cols_room(pw) == 0
                            ? ctui_gfx_kitty_image_begin(g_img, pw, ph, 0)
                            : NULL;
    if (px) {
      paint_lanes(px, pw, ph, g_fpp, LANE_GAP_PX);
      ctui_gfx_kitty_image_commit(g_img, self->y + 1, self->x + 1, self->w,
                                  self->h, 0);
      g_lanes_dirty = 0;
      g_lane_shown = 1;
      g_lx = self->x, g_ly = self->y, g_lw = self->w, g_lh = self->h;
    } else {
      retry_later();
    }
  }
  if (!g_lane_shown) {
    return;
  }
  mark_place(self, &g_cur_img, IMG_CURSOR, &g_cur_mark,
             g_nsrc && !(g_sel_b > g_sel_a), g_cursor, g_cursor_rgb, 1);
  mark_place(self, &g_ph_img, IMG_PLAYHEAD, &g_ph_mark, g_playing, g_playhead,
             g_playhead_rgb, 2);
}

/* --- text (no kitty graphics) --- */

/* the same raster as the image, a column per cell and two rows per cell:
 * each cell an upper half block, the upper pixel its foreground, the
 * lower its background (truecolor) */
static unsigned char *g_text_px;
static size_t g_text_cap;

void ctui_wm_audio_lanes_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_kitty || self->w <= 0 || self->h <= 0 || cols_room(self->w) != 0) {
    return;
  }
  int pw = self->w, ph = self->h * 2;
  size_t need = (size_t)pw * (size_t)ph * 4;
  if (need > g_text_cap) {
    unsigned char *p = realloc(g_text_px, need);
    if (!p) {
      return;
    }
    g_text_px = p;
    g_text_cap = need;
  }
  double fpc = g_fpp * g_cell_w; /* a cell's frames */
  paint_lanes(g_text_px, pw, ph, fpc, 1);
  int mark = -1;
  if (g_nsrc && (g_playing || !(g_sel_b > g_sel_a))) {
    double m = floor(frame_at(g_playing ? g_playhead : g_cursor, fpc));
    mark = m >= 0 && m < pw ? (int)m : -1;
  }
  const uint8_t *mrgb = g_playing ? g_playhead_rgb : g_cursor_rgb;
  for (int r = 0; r < self->h; r++) {
    const unsigned char *up = g_text_px + (size_t)(2 * r) * (size_t)pw * 4,
                        *lo = up + (size_t)pw * 4;
    for (int x = 0; x < pw; x++) {
      const unsigned char *a = up + (size_t)x * 4, *b = lo + (size_t)x * 4;
      if (x == mark) { /* │ over the lower pixel */
        ctui_widget_putc_rgb(self, comp, r, x, 0x2502, mrgb[0], mrgb[1],
                             mrgb[2], b[0], b[1], b[2]);
      } else {
        ctui_widget_putc_rgb(self, comp, r, x, 0x2580, a[0], a[1], a[2], b[0],
                             b[1], b[2]);
      }
    }
  }
}

void ctui_wm_audio_text_free(void) {
  free(g_text_px);
  g_text_px = NULL;
  g_text_cap = 0;
}

/* --- following --- */

void ctui_wm_audio_follow(size_t frame) {
  double x = frame_px(frame);
  if (x >= 0 && x < g_lane_px) {
    return;
  }
  /* a page on, the frame a tenth in */
  double from = (double)frame - g_lane_px * g_fpp * 0.1;
  g_from = from < 0 ? 0 : from;
  g_fitted = 0;
  g_lanes_dirty = 1;
}
