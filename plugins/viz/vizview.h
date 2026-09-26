#ifndef CTUI_WM_VIZ_VIZVIEW_H
#define CTUI_WM_VIZ_VIZVIEW_H

#include "pwcap.h"

#include "ctui.h"
#include "scope.h"
#include "spectrum.h"

/* `"widget": "viz"`: what's playing, as spectrum bars, a waveform or a
 * level meter. Kitty pixels when the zone negotiated kitty graphics (an
 * RGBA image the widget's size, sent only when it changed), else text:
 * eighth blocks for bars and the meter, braille for the waveform. Frames
 * come from a timer that only runs while something loud enough to show
 * plays, and for as long after as the view takes to fall flat: a sink
 * kept running in silence (a loopback) costs nothing. */

typedef enum {
  CTUI_WM_VIZ_BARS,
  CTUI_WM_VIZ_WAVE,
  CTUI_WM_VIZ_METER,
} CTUI_WM_VIZ_MODE;

#define CTUI_WM_VIZ_MAX_BARS 512

typedef struct {
  /* settings */
  CTUI_WM_VIZ_MODE mode;
  int fps;
  float floor_db, top_db;          /* what the height/width spans */
  unsigned char low[3], high[3];   /* the gradient, bottom/left to top/right */
  int bar_px, gap_px;              /* bar and gap width in pixels (kitty) */
  int peaks;                       /* peak hold marks (bars, meter) */
  unsigned char bg;                /* text tiers */
  char source[128];                /* "": the default sink */

  /* audio: the latest UDSP_FFT_N mono samples, oldest first from pos */
  float ring[UDSP_FFT_N];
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
  unsigned char *rgba, *sent; /* this frame's image, the last one sent */
  size_t rgba_cap;
  int sent_x, sent_y, sent_w, sent_h, sent_pw, sent_ph;

  float scratch_re[UDSP_FFT_N], scratch_im[UDSP_FFT_N], tail[UDSP_FFT_N];
} CTUI_WM_VIZ;

/* the defaults (bars, 30 fps, the full dBFS range, a blue-to-magenta
 * gradient) */
void ctui_wm_viz_init(CTUI_WM_VIZ *v);

/* n new mono samples at rate Hz into the ring; sets heard if any of them
 * reaches the floor (would show) */
void ctui_wm_viz_feed(CTUI_WM_VIZ *v, const float *s, size_t n, int rate);

/* after a frame whose step returned shown: whether frames go on (shown,
 * or something heard while capturing); clears heard */
int ctui_wm_viz_live(CTUI_WM_VIZ *v, int shown);

/* one frame dt seconds after the last, n_bars wide (bars mode): the
 * levels follow the ring's spectrum/level/trace while capturing, else
 * fall to nothing. Returns whether anything is still showing */
int ctui_wm_viz_step(CTUI_WM_VIZ *v, float dt, int n_bars);

/* how many bars fit px_w pixels / cols columns */
int ctui_wm_viz_bars_px(const CTUI_WM_VIZ *v, int px_w);

/* paints the current frame into rgba (px_w x px_h, transparent where
 * nothing is) */
void ctui_wm_viz_paint(const CTUI_WM_VIZ *v, unsigned char *rgba, int px_w,
                       int px_h);

/* the text tiers, and the kitty one (ctui_widget_set_gfx_renderer()) */
void ctui_wm_viz_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_viz_gfx_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* after ctui_app_init(): starts listening to PipeWire */
void ctui_wm_viz_setup(CTUI_WIDGET *self);

#endif
