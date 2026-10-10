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

static const CTUI_WM_AUDIO_LOOK g_look = {.bg = {20, 21, 28},
                                          .sel_bg = {52, 62, 102},
                                          .line = {58, 60, 72},
                                          .empty = {12, 12, 15}};
static const uint8_t g_cursor_rgb[3] = {235, 235, 235};
static const uint8_t g_playhead_rgb[3] = {255, 196, 64};

void ctui_wm_audio_cell_px(AUDIO_UI *ui) {
  struct winsize ws = {0};
  ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws);
  ui->cell_w = ws.ws_col && ws.ws_xpixel ? ws.ws_xpixel / ws.ws_col : 10;
  ui->cell_h = ws.ws_row && ws.ws_ypixel ? ws.ws_ypixel / ws.ws_row : 20;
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
  AUDIO_UI *ui = self->widget_data;
  self->x = 0;
  self->y = 2;
  self->w = comp->cols;
  self->h = comp->rows - 3 > 1 ? comp->rows - 3 : 1;
  ctui_wm_audio_cell_px(ui);
  int px = self->w * ui->cell_w;
  if (px != ui->lane_px) {
    ui->lane_px = px > 0 ? px : 1;
    if (ui->fitted) {
      ctui_wm_audio_fit(ui);
    }
    ui->lanes_dirty = 1;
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
  AUDIO_UI *ui = self->widget_data;
  const CTUI_STYLE *st = &ui->sh.style;
  /* ● recording, ◉ armed, ▶ playing, ■ stopped */
  const char *state = ui->recording    ? "\xe2\x97\x8f"
                      : ui->monitoring ? "\xe2\x97\x89"
                      : ui->playing    ? "\xe2\x96\xb6"
                                       : "\xe2\x96\xa0";
  unsigned char fg = ui->recording                   ? st->error_fg
                     : ui->monitoring || ui->playing ? st->mark_fg
                                                     : st->dim_fg;
  /* in a look: the red light (a ring while armed), else play / stop */
  if (ui->recording || ui->monitoring) {
    ctui_wm_appshell_picto(self, comp, 0, 1, 2, CTUI_LOOK_PICTO_DOT,
                           ui->recording, 1, 0, 0xd02020L, state, fg, st->bg);
  } else {
    ctui_drawn_chip(self, comp, 0, 1,
                    ui->playing ? CTUI_LOOK_GLYPH_PLAY : CTUI_LOOK_GLYPH_STOP,
                    CTUI_LOOK_CTL_BARE | (ui->playing ? 0 : CTUI_LOOK_CTL_OFF),
                    state, 2, fg, st->bg);
  }
  int x = 3;
  int right = self->w - 1; /* the meter, then the progress, end here */
  if (ui->recording || ui->monitoring) {
    int mw = ctui_wm_audio_meter_render(ui, self, comp, right);
    right -= mw ? mw + 2 : 0;
    char from[200];
    snprintf(from, sizeof from, "%s %s \xc2\xb7 ",
             ui->recording ? "recording" : "armed", ui->rec.label);
    x += ctui_widget_puts_cut(self, comp, 0, x, from, right - x,
                              ui->recording ? st->error_fg : st->mark_fg,
                              st->bg);
  }
  if (!ui->nsrc) {
    ctui_widget_puts_cut(self, comp, 0, x, "no file", right - x, st->dim_fg,
                         st->bg);
    return;
  }
  x += ctui_widget_puts_cut(self, comp, 0, x,
                            ui->file[0] ? base_name(ui->file) : "untitled",
                            right - x, st->title_fg, st->bg);
  if (ui->dirty) {
    x += ctui_widget_puts_cut(self, comp, 0, x, " *", right - x, st->mark_fg,
                              st->bg);
  }
  char len[32], info[256];
  ctui_wm_audio_time(ctui_wm_audio_frames(ui), ui->rate, len, sizeof len);
  snprintf(info, sizeof info, "  %g kHz \xc2\xb7 %s \xc2\xb7 %s \xc2\xb7 %s",
           ui->rate / 1000.0, ui->channels == 1 ? "mono" : "stereo", len,
           ui->file_format);
  x += ctui_widget_puts_cut(self, comp, 0, x, info, right - x, st->dim_fg,
                            st->bg);
  char progress[64] = "";
  if (ui->loading) {
    const CTUI_WM_AUDIO_DECODE *d = ui->jobs[ui->nsrc - 1];
    size_t n = ctui_wm_audio_source_frames(&d->src);
    if (d->total) {
      snprintf(progress, sizeof progress, "reading %d%%",
               (int)(100.0 * (double)n / (double)d->total));
    } else {
      snprintf(progress, sizeof progress, "reading");
    }
  } else if (ui->saving) {
    size_t done = atomic_load(&ui->export.done);
    snprintf(progress, sizeof progress, "saving %d%%",
             ui->export.total
                 ? (int)(100.0 * (double)done / (double)ui->export.total)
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
  AUDIO_UI *ui = self->widget_data;
  const CTUI_STYLE *st = &ui->sh.style;
  if (!ui->nsrc || ui->fpp <= 0) {
    return;
  }
  double cell_s = ui->fpp * ui->cell_w / ui->rate; /* seconds per cell */
  double step = tick_step(cell_s * 12);
  double from_s = ui->from / ui->rate;
  /* the ticks counted, not summed: 0.1 added up drifts */
  for (long long k = llround(ceil(from_s / step - 1e-9));; k++) {
    double t = (double)k * step;
    if (t * ui->rate > (double)ctui_wm_audio_frames(ui) + 0.5) {
      break;
    }
    int col = (int)floor((t * ui->rate - ui->from) / ui->fpp / ui->cell_w);
    if (col >= self->w) {
      break;
    }
    if (col < 0) {
      continue;
    }
    char label[40];
    ctui_wm_audio_time((size_t)llround(t * ui->rate), ui->rate, label,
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
  AUDIO_UI *ui = self->widget_data;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *st = &ui->sh.style;
  char pos[160] = "";
  if (ui->nsrc) {
    char a[32], b[32], c[32];
    if (ui->sel_b > ui->sel_a) {
      ctui_wm_audio_time(ui->sel_a, ui->rate, a, sizeof a);
      ctui_wm_audio_time(ui->sel_b, ui->rate, b, sizeof b);
      ctui_wm_audio_time(ui->sel_b - ui->sel_a, ui->rate, c, sizeof c);
      snprintf(pos, sizeof pos, "%s\xe2\x80\x93%s (%s)", a, b, c);
    } else {
      ctui_wm_audio_time(ui->playing ? ui->playhead : ui->cursor, ui->rate, a,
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
  if (ui->nsrc && ui->fpp > 0) {
    double ms = ui->fpp * ui->cell_w * 1000.0 / ui->rate;
    if (ms >= 1000) {
      snprintf(zoom, sizeof zoom, "%.3g s/col", ms / 1000);
    } else {
      snprintf(zoom, sizeof zoom, "%.3g ms/col", ms);
    }
  }
  int zw = zoom[0] ? ctui_utf8_width(zoom) : 0;
  if (ui->msg[0] && x < self->w) {
    x += ctui_widget_puts_cut(self, comp, 0, x, ui->msg, self->w - x,
                              ui->msg_error ? st->error_fg : st->fg, st->bg);
  } else if (!ui->msg[0]) { /* nothing to say: the keys to start with */
    const char *hint =
        ui->recording ? "r stop \xc2\xb7 ? keys"
        : ui->nsrc && ui->sel_b > ui->sel_a
            ? "space play \xc2\xb7 ctrl+x cut \xc2\xb7 Del delete \xc2\xb7 "
              "g gain \xc2\xb7 ? keys"
        : ui->nsrc ? "space play \xc2\xb7 r record \xc2\xb7 ctrl+s save "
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
  AUDIO_UI *ui = AUDIO_UI_OF(self, dlg_w);
  if (ui->dlg.open) {
    ctui_dialog_render(self, comp);
  }
}

/* --- the lanes' columns --- */

/* the spectrogram's columns, and its raster's scratch */

static int cols_room(AUDIO_UI *ui, int w) {
  if (w <= ui->view.cols_cap) {
    return 0;
  }
  size_t sb = (size_t)w * CTUI_WM_AUDIO_SPEC_BANDS;
  CTUI_WM_AUDIO_SUM *c = realloc(ui->view.cols, (size_t)w * sizeof *c);
  if (c) {
    ui->view.cols = c;
  }
  unsigned char *h = c ? realloc(ui->view.have, (size_t)w) : NULL;
  if (h) {
    ui->view.have = h;
  }
  unsigned char *sp = h ? realloc(ui->view.spec, sb) : NULL;
  if (sp) {
    ui->view.spec = sp;
  }
  unsigned char *st = sp ? realloc(ui->view.spec_tmp, sb) : NULL;
  if (!st) {
    return -1;
  }
  ui->view.spec_tmp = st;
  ui->view.cols_cap = w;
  return 0;
}

static CTUI_WM_AUDIO_VIEWDOC viewdoc(AUDIO_UI *ui) {
  return (CTUI_WM_AUDIO_VIEWDOC){&ui->doc, ui->src, ui->sums, ui->channels};
}

/* a document frame's pixel in the lanes (may be off either end), at fpp
 * frames per pixel */
static double frame_at(AUDIO_UI *ui, size_t f, double fpp) {
  return ((double)f - ui->from) / fpp;
}
static double frame_px(AUDIO_UI *ui, size_t f) {
  return frame_at(ui, f, ui->fpp);
}

static void sel_px(AUDIO_UI *ui, int w, double fpp, int *s0, int *s1) {
  *s0 = *s1 = 0;
  if (ui->sel_b > ui->sel_a) {
    double a = floor(frame_at(ui, ui->sel_a, fpp)),
           b = ceil(frame_at(ui, ui->sel_b, fpp));
    *s0 = a < 0 ? 0 : a > w ? w : (int)a;
    *s1 = b < 0 ? 0 : b > w ? w : (int)b;
    if (*s1 == *s0 && *s0 < w) {
      (*s1)++; /* a selection narrower than a pixel still shows */
    }
  }
}

/* --- kitty --- */

/* what's on screen: the lane's placement, the thin images' cell and pixel */
typedef AUDIO_MARK MARK;

static int retry_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  AUDIO_UI *ui = self->widget_data;
  (void)ev;
  ctui_timer_cancel(ui->view.retry);
  ui->view.retry = NULL;
  return 1; /* a frame: gfx tries again */
}

static void retry_later(AUDIO_UI *ui) {
  if (!ui->view.retry) {
    ui->view.retry = ctui_timer_register(30, &ui->lanes_w, retry_tick);
  }
}

void ctui_wm_audio_images_hide(AUDIO_UI *ui) {
  if (!ui->kitty) {
    return;
  }
  if (ui->view.lane_shown) {
    ctui_gfx_kitty_delete(IMG_LANE);
    ui->view.lane_shown = 0;
  }
  if (ui->view.cur_mark.shown) {
    ctui_gfx_kitty_delete(IMG_CURSOR);
    ui->view.cur_mark.shown = 0;
  }
  if (ui->view.ph_mark.shown) {
    ctui_gfx_kitty_delete(IMG_PLAYHEAD);
    ui->view.ph_mark.shown = 0;
  }
  ctui_gfx_kitty_flush();
}

void ctui_wm_audio_images_free(AUDIO_UI *ui) {
  ctui_gfx_kitty_image_free(ui->view.img);
  ctui_gfx_kitty_image_free(ui->view.cur_img);
  ctui_gfx_kitty_image_free(ui->view.ph_img);
  ui->view.img = ui->view.cur_img = ui->view.ph_img = NULL;
  free(ui->view.cols);
  free(ui->view.have);
  free(ui->view.spec);
  free(ui->view.spec_tmp);
  ui->view.cols = NULL;
  ui->view.have = NULL;
  ui->view.spec = ui->view.spec_tmp = NULL;
  ui->view.cols_cap = 0;
}

/* the lanes' pixels, pw x ph at fpp frames per pixel, gap pixels between
 * channels: the kitty image, or (a pixel a column, two a row) the text */
static void paint_lanes(AUDIO_UI *ui, unsigned char *px, int pw, int ph,
                        double fpp, int gap) {
  int nch = ui->nsrc ? ui->channels : 1;
  int lh = (ph - gap * (nch - 1)) / nch;
  lh = lh < 1 ? 1 : lh;
  int s0, s1;
  sel_px(ui, pw, fpp, &s0, &s1);
  CTUI_WM_AUDIO_VIEWDOC d = viewdoc(ui);
  size_t stride = (size_t)pw * 4;
  int y = 0;
  for (int c = 0; c < nch && y < ph; c++) {
    int h = c == nch - 1 ? ph - y : lh;
    h = y + h > ph ? ph - y : h;
    unsigned char *out = px + (size_t)y * stride;
    if (!ui->nsrc) {
      memset(ui->view.have, 0, (size_t)pw);
      ctui_wm_audio_lane_raster(ui->view.cols, ui->view.have, pw, h, s0, s1,
                                &g_look, out, stride);
    } else if (ui->spectro) {
      ctui_wm_audio_lane_spectrum(&d, c, ui->from, fpp, pw, ui->view.spec,
                                  ui->view.have);
      ctui_wm_audio_lane_spec_raster(ui->view.spec, ui->view.have, pw, h, s0,
                                     s1, &g_look, ui->view.spec_tmp, out,
                                     stride);
    } else {
      ctui_wm_audio_lane_columns(&d, c, ui->from, fpp, pw, ui->view.cols,
                                 ui->view.have);
      ctui_wm_audio_lane_raster(ui->view.cols, ui->view.have, pw, h, s0, s1,
                                &g_look, out, stride);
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
static void mark_place(AUDIO_UI *ui, CTUI_WIDGET *self,
                       CTUI_GFX_KITTY_IMAGE **img, unsigned id, MARK *m, int on,
                       size_t f, const uint8_t rgb[3], int z) {
  int pw = self->w * ui->cell_w, ph = self->h * ui->cell_h;
  double x = frame_px(ui, f);
  if (!on || x < 0 || x >= pw) {
    if (m->shown) {
      ctui_gfx_kitty_delete(id);
      m->shown = 0;
    }
    return;
  }
  int xp = (int)x, col = xp / ui->cell_w, off = xp % ui->cell_w;
  if (m->shown && m->col == col && m->off == off && m->y == self->y &&
      m->h == self->h) {
    return;
  }
  if (!*img && !(*img = ctui_gfx_kitty_image_new(id))) {
    return;
  }
  unsigned char *px = ctui_gfx_kitty_image_begin(*img, ui->cell_w, ph, 0);
  if (!px) {
    retry_later(ui);
    return;
  }
  memset(px, 0, (size_t)ui->cell_w * (size_t)ph * 4);
  for (int y = 0; y < ph; y++) {
    unsigned char *p = px + ((size_t)y * (size_t)ui->cell_w + (size_t)off) * 4;
    p[0] = rgb[0], p[1] = rgb[1], p[2] = rgb[2], p[3] = 255;
  }
  ctui_gfx_kitty_image_commit(*img, self->y + 1, self->x + 1 + col, 1, self->h,
                              z);
  *m = (MARK){1, col, off, self->y, self->h};
}

void ctui_wm_audio_lanes_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  AUDIO_UI *ui = self->widget_data;
  (void)comp;
  if (ui->dlg.open ||
      ui->pick_open) { /* images draw over text: out of the way */
    ctui_wm_audio_images_hide(ui);
    return;
  }
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  int pw = self->w * ui->cell_w, ph = self->h * ui->cell_h;
  int moved = !ui->view.lane_shown || ui->view.lx != self->x ||
              ui->view.ly != self->y || ui->view.lw != self->w ||
              ui->view.lh != self->h;
  if (ui->lanes_dirty || moved) {
    if (!ui->view.img && !(ui->view.img = ctui_gfx_kitty_image_new(IMG_LANE))) {
      return;
    }
    unsigned char *px =
        cols_room(ui, pw) == 0
            ? ctui_gfx_kitty_image_begin(ui->view.img, pw, ph, 0)
            : NULL;
    if (px) {
      paint_lanes(ui, px, pw, ph, ui->fpp, LANE_GAP_PX);
      ctui_gfx_kitty_image_commit(ui->view.img, self->y + 1, self->x + 1,
                                  self->w, self->h, 0);
      ui->lanes_dirty = 0;
      ui->view.lane_shown = 1;
      ui->view.lx = self->x, ui->view.ly = self->y, ui->view.lw = self->w,
      ui->view.lh = self->h;
    } else {
      retry_later(ui);
    }
  }
  if (!ui->view.lane_shown) {
    return;
  }
  mark_place(ui, self, &ui->view.cur_img, IMG_CURSOR, &ui->view.cur_mark,
             ui->nsrc && !(ui->sel_b > ui->sel_a), ui->cursor, g_cursor_rgb, 1);
  mark_place(ui, self, &ui->view.ph_img, IMG_PLAYHEAD, &ui->view.ph_mark,
             ui->playing, ui->playhead, g_playhead_rgb, 2);
}

/* --- text (no kitty graphics) --- */

/* the same raster as the image, a column per cell and two rows per cell:
 * each cell an upper half block, the upper pixel its foreground, the
 * lower its background (truecolor) */

void ctui_wm_audio_lanes_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  AUDIO_UI *ui = self->widget_data;
  if (ui->kitty || self->w <= 0 || self->h <= 0 ||
      cols_room(ui, self->w) != 0) {
    return;
  }
  int pw = self->w, ph = self->h * 2;
  size_t need = (size_t)pw * (size_t)ph * 4;
  if (need > ui->view.text_cap) {
    unsigned char *p = realloc(ui->view.text_px, need);
    if (!p) {
      return;
    }
    ui->view.text_px = p;
    ui->view.text_cap = need;
  }
  double fpc = ui->fpp * ui->cell_w; /* a cell's frames */
  paint_lanes(ui, ui->view.text_px, pw, ph, fpc, 1);
  int mark = -1;
  if (ui->nsrc && (ui->playing || !(ui->sel_b > ui->sel_a))) {
    double m =
        floor(frame_at(ui, ui->playing ? ui->playhead : ui->cursor, fpc));
    mark = m >= 0 && m < pw ? (int)m : -1;
  }
  const uint8_t *mrgb = ui->playing ? g_playhead_rgb : g_cursor_rgb;
  for (int r = 0; r < self->h; r++) {
    const unsigned char *up =
                            ui->view.text_px + (size_t)(2 * r) * (size_t)pw * 4,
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

void ctui_wm_audio_text_free(AUDIO_UI *ui) {
  free(ui->view.text_px);
  ui->view.text_px = NULL;
  ui->view.text_cap = 0;
}

/* --- following --- */

void ctui_wm_audio_follow(AUDIO_UI *ui, size_t frame) {
  double x = frame_px(ui, frame);
  if (x >= 0 && x < ui->lane_px) {
    return;
  }
  /* a page on, the frame a tenth in */
  double from = (double)frame - ui->lane_px * ui->fpp * 0.1;
  ui->from = from < 0 ? 0 : from;
  ui->fitted = 0;
  ui->lanes_dirty = 1;
}
