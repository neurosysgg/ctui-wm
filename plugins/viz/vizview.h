#ifndef CTUI_WM_VIZ_VIZVIEW_H
#define CTUI_WM_VIZ_VIZVIEW_H

#include "pwcap.h"

#include "look/drawn.h"

#include "analysis/scope.h"
#include "analysis/spectrum.h"
#include "ctui.h"

/* `"widget": "viz"`: what's playing, as spectrum bars, a waveform or a
 * level meter. Kitty pixels when the zone negotiated kitty graphics (an
 * RGBA image the widget's size, sent only when it changed), else text:
 * eighth blocks for bars and the meter, braille for the waveform. Frames
 * come from a timer that only runs while something loud enough to show
 * plays, and for as long after as the view takes to fall flat: a sink
 * kept running in silence (a loopback) costs nothing. In a look it sits in
 * a sunken well (the groove behind the bars; "well": false: bare), its
 * colours the accent turning warm unless "low" / "high" say otherwise. */

typedef enum {
  CTUI_WM_VIZ_BARS,
  CTUI_WM_VIZ_WAVE,
  CTUI_WM_VIZ_METER,
} CTUI_WM_VIZ_MODE;

#define CTUI_WM_VIZ_MAX_BARS 512

/* the samples one frame looks at: the spectrum's FFT size and the ring's
 * length. 2048 is ~43 ms at 48 kHz: bars that follow the music (c-µdsp's
 * UDSP_FFT_N is 8192, ctui-mus's fine bins, 170 ms here) */
#define CTUI_WM_VIZ_N 2048

typedef struct {
  /* settings */
  CTUI_WM_VIZ_MODE mode;
  int fps;
  float floor_db, top_db;        /* what the height/width spans */
  unsigned char low[3], high[3]; /* the gradient, bottom/left to top/right */
  int bar_px, gap_px;            /* bar and gap width in pixels (kitty) */
  int peaks;                     /* peak hold marks (bars, meter) */
  unsigned char bg;              /* text tiers */
  int well;                      /* in a look: a sunken well round it */
  char source[128];              /* "": the default sink */

  /* audio: the latest CTUI_WM_VIZ_N mono samples, oldest first from pos,
   * in a mirrored ring: 2 x CTUI_WM_VIZ_N floats whose halves are the same
   * memory (one memfd mapped twice; where the page size doesn't allow it,
   * a plain buffer written twice), so ring + pos is always the last
   * CTUI_WM_VIZ_N samples in order, never copied out. NULL until audio comes */
  float *ring;
  int ring_mapped;
  int pos;
  int rate;
  int capturing;
  int heard; /* a block reached the floor since the last frame */

  /* what's shown: dBFS per bar (or [0] for the meter), the trace */
  int n_bars;
  float level[CTUI_WM_VIZ_MAX_BARS], peak[CTUI_WM_VIZ_MAX_BARS],
      age[CTUI_WM_VIZ_MAX_BARS];
  float trace[UDSP_SCOPE_POINTS];

  /* runtime */
  CTUI_WM_VIZ_PW *pw;
  CTUI_TIMER *timer;
  long long last_ns;
  unsigned int image_id;
  CTUI_GFX_KITTY_IMAGE *img;   /* the kitty tier's image, painted in place */
  int unsent;                  /* a frame the terminal was too busy for */
  unsigned char *rgba, *spare; /* the current frame's image; a second one
                                  for the modes that compare pixels */
  size_t rgba_cap;
  /* the bar painter's per-size tables (paint_bars()): each row's colour,
   * each pixel column's bar, and per frame each column's top and peak
   * mark; made again when the size, bars or colours change */
  int *geo;
  int geo_w, geo_h, geo_n, geo_bar, geo_gap;
  unsigned char geo_low[3], geo_high[3];
  /* the bars' tops and peak marks in rgba now (painted: the image holds
   * them), so a frame whose bars land on the same pixels isn't painted */
  int btop[CTUI_WM_VIZ_MAX_BARS], bmark[CTUI_WM_VIZ_MAX_BARS];
  int painted, painted_w, painted_h;
  int sent_x, sent_y, sent_w, sent_h, sent_pw, sent_ph;
  CTUI_DRAWN_UNDER under; /* the well under the cells */

  /* the spectrum's tables for rate x n_bars (made again when either
   * changes) and its scratch, on cache-line boundaries (so is the view:
   * ctui_wm_viz_new()) */
  _Alignas(64) UDSP_SPECTRUM_PLAN plan;
  _Alignas(64) float scratch[UDSP_SPECTRUM_SCRATCH];
} CTUI_WM_VIZ;

/* a view with ctui_wm_viz_init()'s defaults, allocated on a cache line
 * (its tables are aligned to one): free() it. NULL without memory */
CTUI_WM_VIZ *ctui_wm_viz_new(void);

/* the defaults (bars, 30 fps, the full dBFS range, a blue-to-magenta
 * gradient) */
void ctui_wm_viz_init(CTUI_WM_VIZ *viz);

/* `count` new mono samples at rate Hz into the ring; sets heard if any of them
 * reaches the floor (would show) */
void ctui_wm_viz_feed(CTUI_WM_VIZ *viz, const float *samples, size_t count,
                      int rate);

/* after a frame whose step returned shown: whether frames go on (shown,
 * or something heard while capturing); clears heard */
int ctui_wm_viz_live(CTUI_WM_VIZ *viz, int shown);

/* one frame dt seconds after the last, n_bars wide (bars mode): the
 * levels follow the ring's spectrum/level/trace while capturing, else
 * fall to nothing. Returns whether anything is still showing */
int ctui_wm_viz_step(CTUI_WM_VIZ *viz, float dt, int n_bars);

/* how many bars fit px_w pixels / cols columns */
int ctui_wm_viz_bars_px(const CTUI_WM_VIZ *viz, int px_w);

/* paints the current frame into rgba (px_w x px_h, transparent where
 * nothing is); keeps the bar painter's tables in `viz` */
void ctui_wm_viz_paint(CTUI_WM_VIZ *viz, unsigned char *rgba, int px_w,
                       int px_h);

/* the kitty tier's frame into out (px_w x px_h, holding the last frame
 * this returned 1 for: bars only paint what moved), or with out NULL into
 * viz->rgba (reallocated to fit). 1 if it differs from the one before (send
 * it), 0 if not: bars tell from their tops and marks without painting,
 * the other modes paint and compare the pixels (in viz->rgba/v->spare,
 * copied into out when they differ) */
int ctui_wm_viz_frame_image(CTUI_WM_VIZ *viz, unsigned char *out, int px_w,
                            int px_h);

/* in a look (and "well"), the sunken well under self's cells: the px its
 * edge takes from every side (the frame goes inside), or 0 without one */
int ctui_wm_viz_well(CTUI_WIDGET *self, CTUI_WM_VIZ *viz);

/* frees what painting and rendering allocated (the process's end frees it
 * otherwise; for the tests, which make and remake views) */
void ctui_wm_viz_release(CTUI_WM_VIZ *viz);

/* the text tiers, and the kitty one (ctui_widget_set_gfx_renderer()) */
void ctui_wm_viz_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_viz_gfx_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* after ctui_app_init(): starts listening to PipeWire */
void ctui_wm_viz_setup(CTUI_WIDGET *self);

#endif
