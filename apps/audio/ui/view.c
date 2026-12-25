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
  struct winsize size = {0};
  ioctl(STDOUT_FILENO, TIOCGWINSZ, &size);
  ui->cell_w =
      size.ws_col && size.ws_xpixel ? size.ws_xpixel / size.ws_col : 10;
  ui->cell_h =
      size.ws_row && size.ws_ypixel ? size.ws_ypixel / size.ws_row : 20;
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

static const char *base_name(const char *cur) {
  const char *text = strrchr(cur, '/');
  return text ? text + 1 : cur;
}

void ctui_wm_audio_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  AUDIO_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;
  /* ● recording, ◉ armed, ▶ playing, ■ stopped */
  const char *state = ui->recording    ? "\xe2\x97\x8f"
                      : ui->monitoring ? "\xe2\x97\x89"
                      : ui->playing    ? "\xe2\x96\xb6"
                                       : "\xe2\x96\xa0";
  unsigned char fg = ui->recording                   ? style->error_fg
                     : ui->monitoring || ui->playing ? style->mark_fg
                                                     : style->dim_fg;

  /* in a look: the red light (a ring while armed), else play / stop */
  if (ui->recording || ui->monitoring) {
    ctui_wm_appshell_picto(self, comp, 0, 1, 2, CTUI_LOOK_PICTO_DOT,
                           ui->recording, 1, 0, 0xd02020L, state, fg,
                           style->bg);
  }

  else {
    ctui_drawn_chip(self, comp, 0, 1,
                    ui->playing ? CTUI_LOOK_GLYPH_PLAY : CTUI_LOOK_GLYPH_STOP,
                    CTUI_LOOK_CTL_BARE | (ui->playing ? 0 : CTUI_LOOK_CTL_OFF),
                    state, 2, fg, style->bg);
  }

  int x = 3;
  int right = self->w - 1; /* the meter, then the progress, end here */

  if (ui->recording || ui->monitoring) {
    int max_w = ctui_wm_audio_meter_render(ui, self, comp, right);
    right -= max_w ? max_w + 2 : 0;
    char from[200];

    snprintf(from, sizeof from, "%s %s \xc2\xb7 ",
             ui->recording ? "recording" : "armed", ui->rec.label);
    x += ctui_widget_puts_cut(self, comp, 0, x, from, right - x,
                              ui->recording ? style->error_fg : style->mark_fg,
                              style->bg);
  }

  if (!ui->nsrc) {
    ctui_widget_puts_cut(self, comp, 0, x, "no file", right - x, style->dim_fg,
                         style->bg);
    return;
  }

  x += ctui_widget_puts_cut(self, comp, 0, x,
                            ui->file[0] ? base_name(ui->file) : "untitled",
                            right - x, style->title_fg, style->bg);
  if (ui->dirty) {
    x += ctui_widget_puts_cut(self, comp, 0, x, " *", right - x, style->mark_fg,
                              style->bg);
  }

  char len[32];
  char info[256];

  ctui_wm_audio_time(ctui_wm_audio_frames(ui), ui->rate, len, sizeof len);
  snprintf(info, sizeof info, "  %g kHz \xc2\xb7 %s \xc2\xb7 %s \xc2\xb7 %s",
           ui->rate / 1000.0, ui->channels == 1 ? "mono" : "stereo", len,
           ui->file_format);
  x += ctui_widget_puts_cut(self, comp, 0, x, info, right - x, style->dim_fg,
                            style->bg);
  char progress[64] = "";

  if (ui->loading) {
    const CTUI_WM_AUDIO_DECODE *job = ui->jobs[ui->nsrc - 1];
    size_t size = ctui_wm_audio_source_frames(&job->src);

    if (job->total) {
      snprintf(progress, sizeof progress, "reading %d%%",
               (int)(100.0 * (double)size / (double)job->total));
    }

    else {
      snprintf(progress, sizeof progress, "reading");
    }
  }

  else if (ui->saving) {
    size_t done = atomic_load(&ui->export.done);
    snprintf(progress, sizeof progress, "saving %d%%",
             ui->export.total
                 ? (int)(100.0 * (double)done / (double)ui->export.total)
                 : 0);
  }

  int width = ctui_utf8_width(progress);
  if (width && x + 2 + width <= right) {
    ctui_widget_puts(self, comp, 0, right - width, progress, style->mark_fg,
                     style->bg);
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
  const CTUI_STYLE *style = &ui->sh.style;

  if (!ui->nsrc || ui->fpp <= 0) {
    return;
  }

  double cell_s = ui->fpp * ui->cell_w / ui->rate; /* seconds per cell */
  double step = tick_step(cell_s * 12);
  double from_s = ui->from / ui->rate;

  /* the ticks counted, not summed: 0.1 added up drifts */
  for (long long k = llround(ceil(from_s / step - 1e-9));; k++) {
    double frac = (double)k * step;
    if (frac * ui->rate > (double)ctui_wm_audio_frames(ui) + 0.5) {
      break;
    }

    int col = (int)floor((frac * ui->rate - ui->from) / ui->fpp / ui->cell_w);
    if (col >= self->w) {
      break;
    }

    if (col < 0) {
      continue;
    }

    char label[40];
    ctui_wm_audio_time((size_t)llround(frac * ui->rate), ui->rate, label,
                       sizeof label);

    if (step >= 1) {
      *strrchr(label, '.') = '\0'; /* whole seconds */
    }

    else if (step >= 0.1) {
      label[strlen(label) - 2] = '\0'; /* tenths */
    }

    ctui_widget_putc(self, comp, 0, col, 0x258F, style->dim_fg,
                     style->bg); /* ▏ */
    ctui_widget_puts_cut(self, comp, 0, col + 1, label, self->w - col - 1,
                         style->dim_fg, style->bg);
  }
}

void ctui_wm_audio_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  AUDIO_UI *ui = self->widget_data;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *style = &ui->sh.style;
  char pos[160] = "";

  if (ui->nsrc) {
    char from_text[32];
    char to_text[32];
    char cur[32];

    if (ui->sel_b > ui->sel_a) {
      ctui_wm_audio_time(ui->sel_a, ui->rate, from_text, sizeof from_text);
      ctui_wm_audio_time(ui->sel_b, ui->rate, to_text, sizeof to_text);
      ctui_wm_audio_time(ui->sel_b - ui->sel_a, ui->rate, cur, sizeof cur);
      snprintf(pos, sizeof pos, "%s\xe2\x80\x93%s (%s)", from_text, to_text,
               cur);
    }

    else {
      ctui_wm_audio_time(ui->playing ? ui->playhead : ui->cursor, ui->rate,
                         from_text, sizeof from_text);
      snprintf(pos, sizeof pos, "%s", from_text);
    }
  }

  int x = 1;
  if (pos[0]) {
    x += ctui_widget_puts_cut(self, comp, 0, x, pos, self->w - x,
                              style->title_fg, style->bg);
    x += 2;
  }

  char zoom[48] = "";
  if (ui->nsrc && ui->fpp > 0) {
    double ms = ui->fpp * ui->cell_w * 1000.0 / ui->rate;
    if (ms >= 1000) {
      snprintf(zoom, sizeof zoom, "%.3g s/col", ms / 1000);
    }

    else {
      snprintf(zoom, sizeof zoom, "%.3g ms/col", ms);
    }
  }

  int width = zoom[0] ? ctui_utf8_width(zoom) : 0;
  if (ui->msg[0] && x < self->w) {
    x += ctui_widget_puts_cut(self, comp, 0, x, ui->msg, self->w - x,
                              ui->msg_error ? style->error_fg : style->fg,
                              style->bg);
  }

  else if (!ui->msg[0]) {
    /* nothing to say: the keys to start with */
    const char *hint =
        ui->recording ? "r stop \xc2\xb7 ? keys"
        : ui->nsrc && ui->sel_b > ui->sel_a
            ? "space play \xc2\xb7 ctrl+x cut \xc2\xb7 Del delete \xc2\xb7 "
              "g gain \xc2\xb7 ? keys"
        : ui->nsrc ? "space play \xc2\xb7 r record \xc2\xb7 ctrl+s save "
                     "\xc2\xb7 ? keys"
                   : "ctrl+o open \xc2\xb7 r record \xc2\xb7 ? keys";
    int half_w = ctui_utf8_width(hint);

    if (x + half_w <= self->w - (width ? width + 3 : 1)) {
      ctui_widget_puts(self, comp, 0, x, hint, style->dim_fg, style->bg);
      x += half_w;
    }
  }

  if (width) {
    if (x + 2 + width < self->w) {
      ctui_widget_puts(self, comp, 0, self->w - width - 1, zoom, style->dim_fg,
                       style->bg);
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

  size_t sub_len = (size_t)w * CTUI_WM_AUDIO_SPEC_BANDS;
  CTUI_WM_AUDIO_SUM *sum = realloc(ui->view.cols, (size_t)w * sizeof *sum);

  if (sum) {
    ui->view.cols = sum;
  }

  unsigned char *h = sum ? realloc(ui->view.have, (size_t)w) : NULL;
  if (h) {
    ui->view.have = h;
  }

  unsigned char *buf = h ? realloc(ui->view.spec, sub_len) : NULL;
  if (buf) {
    ui->view.spec = buf;
  }

  unsigned char *st = buf ? realloc(ui->view.spec_tmp, sub_len) : NULL;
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
static double frame_at(AUDIO_UI *ui, size_t frame, double fpp) {
  return ((double)frame - ui->from) / fpp;
}
static double frame_px(AUDIO_UI *ui, size_t frame) {
  return frame_at(ui, frame, ui->fpp);
}

static void sel_px(AUDIO_UI *ui, int w, double fpp, int *sel_from,
                   int *sel_to) {
  *sel_from = *sel_to = 0;
  if (ui->sel_b > ui->sel_a) {
    double a = floor(frame_at(ui, ui->sel_a, fpp));
    double b = ceil(frame_at(ui, ui->sel_b, fpp));

    *sel_from = a < 0 ? 0 : a > w ? w : (int)a;
    *sel_to = b < 0 ? 0 : b > w ? w : (int)b;

    if (*sel_to == *sel_from && *sel_from < w) {
      (*sel_to)++; /* a selection narrower than a pixel still shows */
    }
  }
}

/* --- kitty --- */

/* what's on screen: the lane's placement, the thin images' cell and pixel */
typedef AUDIO_MARK MARK;

static int retry_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  AUDIO_UI *ui = self->widget_data;
  (void)event;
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

/* the lanes' pixels, `px_w` x `px_h` at fpp frames per pixel, gap pixels
 * between channels: the kitty image, or (a pixel a column, two a row) the
 * text */
static void paint_lanes(AUDIO_UI *ui, unsigned char *px, int px_w, int px_h,
                        double fpp, int gap) {
  int nch = ui->nsrc ? ui->channels : 1;
  int line_h = (px_h - gap * (nch - 1)) / nch;
  line_h = line_h < 1 ? 1 : line_h;
  int sel_from;
  int sel_to;
  sel_px(ui, px_w, fpp, &sel_from, &sel_to);

  CTUI_WM_AUDIO_VIEWDOC audio_viewdoc = viewdoc(ui);
  size_t stride = (size_t)px_w * 4;
  int y = 0;

  for (int c = 0; c < nch && y < px_h; c++) {
    int h = c == nch - 1 ? px_h - y : line_h;
    h = y + h > px_h ? px_h - y : h;
    unsigned char *out = px + (size_t)y * stride;

    if (!ui->nsrc) {
      memset(ui->view.have, 0, (size_t)px_w);
      ctui_wm_audio_lane_raster(ui->view.cols, ui->view.have, px_w, h, sel_from,
                                sel_to, &g_look, out, stride);
    }

    else if (ui->spectro) {
      ctui_wm_audio_lane_spectrum(&audio_viewdoc, c, ui->from, fpp, px_w,
                                  ui->view.spec, ui->view.have);
      ctui_wm_audio_lane_spec_raster(ui->view.spec, ui->view.have, px_w, h,
                                     sel_from, sel_to, &g_look,
                                     ui->view.spec_tmp, out, stride);
    }

    else {
      ctui_wm_audio_lane_columns(&audio_viewdoc, c, ui->from, fpp, px_w,
                                 ui->view.cols, ui->view.have);
      ctui_wm_audio_lane_raster(ui->view.cols, ui->view.have, px_w, h, sel_from,
                                sel_to, &g_look, out, stride);
    }

    y += h;
    /* the gap: the empty colour */
    for (int lane_y = 0; c < nch - 1 && lane_y < gap && y < px_h;
         lane_y++, y++) {
      unsigned char *row = px + (size_t)y * stride;
      for (int x = 0; x < px_w; x++) {
        memcpy(row + (size_t)x * 4, g_look.empty, 3);
        row[x * 4 + 3] = 255;
      }
    }
  }
}

/* a line one pixel wide at `frame`: an image one cell wide, the line at its
 * pixel in that cell, re-sent only when it moves (a few kB) */
static void mark_place(AUDIO_UI *ui, CTUI_WIDGET *self,
                       CTUI_GFX_KITTY_IMAGE **img, unsigned id, MARK *mark,
                       int on, size_t frame, const uint8_t rgb[3], int z) {
  int px_w = self->w * ui->cell_w;
  int px_h = self->h * ui->cell_h;
  double x = frame_px(ui, frame);

  if (!on || x < 0 || x >= px_w) {
    if (mark->shown) {
      ctui_gfx_kitty_delete(id);
      mark->shown = 0;
    }

    return;
  }

  int px_x = (int)x;
  int col = px_x / ui->cell_w;
  int off = px_x % ui->cell_w;

  if (mark->shown && mark->col == col && mark->off == off &&
      mark->y == self->y && mark->h == self->h) {
    return;
  }

  if (!*img && !(*img = ctui_gfx_kitty_image_new(id))) {
    return;
  }

  unsigned char *px = ctui_gfx_kitty_image_begin(*img, ui->cell_w, px_h, 0);
  if (!px) {
    retry_later(ui);
    return;
  }

  memset(px, 0, (size_t)ui->cell_w * (size_t)px_h * 4);
  for (int y = 0; y < px_h; y++) {
    unsigned char *bytes =
        px + ((size_t)y * (size_t)ui->cell_w + (size_t)off) * 4;
    bytes[0] = rgb[0];
    bytes[1] = rgb[1];
    bytes[2] = rgb[2];
    bytes[3] = 255;
  }

  ctui_gfx_kitty_image_commit(*img, self->y + 1, self->x + 1 + col, 1, self->h,
                              z);
  *mark = (MARK){1, col, off, self->y, self->h};
}

void ctui_wm_audio_lanes_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  AUDIO_UI *ui = self->widget_data;
  (void)comp;

  if (ui->dlg.open || ui->pick_open) {
    /* images draw over text: out of the way */
    ctui_wm_audio_images_hide(ui);
    return;
  }

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  int px_w = self->w * ui->cell_w;
  int px_h = self->h * ui->cell_h;
  int moved = !ui->view.lane_shown || ui->view.lx != self->x ||
              ui->view.ly != self->y || ui->view.lw != self->w ||
              ui->view.lh != self->h;

  if (ui->lanes_dirty || moved) {
    if (!ui->view.img && !(ui->view.img = ctui_gfx_kitty_image_new(IMG_LANE))) {
      return;
    }

    unsigned char *px =
        cols_room(ui, px_w) == 0
            ? ctui_gfx_kitty_image_begin(ui->view.img, px_w, px_h, 0)
            : NULL;
    if (px) {
      paint_lanes(ui, px, px_w, px_h, ui->fpp, LANE_GAP_PX);
      ctui_gfx_kitty_image_commit(ui->view.img, self->y + 1, self->x + 1,
                                  self->w, self->h, 0);
      ui->lanes_dirty = 0;
      ui->view.lane_shown = 1;
      ui->view.lx = self->x;
      ui->view.ly = self->y;
      ui->view.lw = self->w;
      ui->view.lh = self->h;
    }

    else {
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

  int px_w = self->w;
  int px_h = self->h * 2;
  size_t need = (size_t)px_w * (size_t)px_h * 4;

  if (need > ui->view.text_cap) {
    unsigned char *buf = realloc(ui->view.text_px, need);
    if (!buf) {
      return;
    }

    ui->view.text_px = buf;
    ui->view.text_cap = need;
  }

  double fpc = ui->fpp * ui->cell_w; /* a cell's frames */
  paint_lanes(ui, ui->view.text_px, px_w, px_h, fpc, 1);
  int mark = -1;

  if (ui->nsrc && (ui->playing || !(ui->sel_b > ui->sel_a))) {
    double secs =
        floor(frame_at(ui, ui->playing ? ui->playhead : ui->cursor, fpc));
    mark = secs >= 0 && secs < px_w ? (int)secs : -1;
  }

  const uint8_t *mrgb = ui->playing ? g_playhead_rgb : g_cursor_rgb;
  for (int r = 0; r < self->h; r++) {
    const unsigned char *up =
        ui->view.text_px + (size_t)(2 * r) * (size_t)px_w * 4;
    const unsigned char *lo = up + (size_t)px_w * 4;

    for (int x = 0; x < px_w; x++) {
      const unsigned char *upper_px = up + (size_t)x * 4;
      const unsigned char *lower_px = lo + (size_t)x * 4;

      if (x == mark) {
        /* │ over the lower pixel */
        ctui_widget_putc_rgb(self, comp, r, x, 0x2502, mrgb[0], mrgb[1],
                             mrgb[2], lower_px[0], lower_px[1], lower_px[2]);
      }

      else {
        ctui_widget_putc_rgb(self, comp, r, x, 0x2580, upper_px[0], upper_px[1],
                             upper_px[2], lower_px[0], lower_px[1],
                             lower_px[2]);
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
