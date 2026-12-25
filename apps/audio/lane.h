#ifndef CTUI_WM_AUDIO_LANE_H
#define CTUI_WM_AUDIO_LANE_H

#include "doc.h"
#include "summary.h"

#include <stddef.h>
#include <stdint.h>

/* One channel's lane: the document's frames in view turned into pixel
 * columns (min/max, RMS, band energies), then painted: the min/max
 * envelope in the column's colour (the bands: red high, green mid, blue
 * low), the RMS span brighter, over the background, the selection's
 * columns tinted. A piece's gain applies here (min/max/RMS times it, band
 * power times its square), so no edit re-analyses. Zoomed in past one
 * block per column the extent comes from the samples themselves. */

typedef struct {
  const CTUI_WM_AUDIO_PIECES *pieces;
  CTUI_WM_AUDIO_SOURCE *const *src;
  CTUI_WM_AUDIO_SUMS *const *sums; /* per source */
  int channels;                    /* the document's */
} CTUI_WM_AUDIO_VIEWDOC;

/* channel ch's columns for pixels [0, w): column x covers document frames
 * [from + x*fpp, from + (x+1)*fpp). have[x] = 0 where nothing plays (past
 * the end, or not published yet). */
void ctui_wm_audio_lane_columns(const CTUI_WM_AUDIO_VIEWDOC *viewdoc, int ch,
                                double from, double fpp, int w,
                                CTUI_WM_AUDIO_SUM *cols, unsigned char *have);

typedef struct {
  uint8_t bg[3], sel_bg[3], line[3]; /* background, selected, centre line */
  uint8_t empty[3];                  /* where nothing plays */
} CTUI_WM_AUDIO_LOOK;

/* the lane's pixels, w x h at rgba (row stride bytes apart): columns
 * [sel0, sel1) selected (sel1 <= sel0: none). Every pixel is written. */
void ctui_wm_audio_lane_raster(const CTUI_WM_AUDIO_SUM *cols,
                               const unsigned char *have, int w, int h,
                               int sel0, int sel1,
                               const CTUI_WM_AUDIO_LOOK *look,
                               unsigned char *rgba, size_t stride);

/* a column's envelope colour and its RMS colour, from its bands */
void ctui_wm_audio_lane_colour(const CTUI_WM_AUDIO_SUM *audio_sum,
                               uint8_t outer[3], uint8_t inner[3]);

/* --- the spectrogram (s) --- */

/* channel ch's spectrogram columns for pixels [0, w), laid out like
 * ctui_wm_audio_lane_columns(): column x = SPEC_BANDS level bytes at
 * cols + x*SPEC_BANDS (lowest band first), each band the loudest of the
 * blocks the column covers, a piece's gain added in dB; zoomed in, the
 * block a column lies in. have[x] as there. */
void ctui_wm_audio_lane_spectrum(const CTUI_WM_AUDIO_VIEWDOC *viewdoc, int ch,
                                 double from, double fpp, int w,
                                 unsigned char *cols, unsigned char *have);

/* the spectrogram's pixels (w x h, like ctui_wm_audio_lane_raster()): the
 * low bands at the bottom, between bands interpolated, a level's colour
 * from dark (look->bg: SPEC_SHOW_DB and below) through purple, red and
 * orange to near white (0 dBFS); selected columns tinted towards
 * look->sel_bg. scratch: w * SPEC_BANDS bytes. */
#define CTUI_WM_AUDIO_SPEC_SHOW_DB -96.0
void ctui_wm_audio_lane_spec_raster(const unsigned char *cols,
                                    const unsigned char *have, int w, int h,
                                    int sel0, int sel1,
                                    const CTUI_WM_AUDIO_LOOK *look,
                                    unsigned char *scratch, unsigned char *rgba,
                                    size_t stride);

/* level byte v's colour (the unselected one) */
void ctui_wm_audio_lane_spec_colour(const CTUI_WM_AUDIO_LOOK *look,
                                    unsigned char value, uint8_t rgb[3]);

#endif
