#ifndef CTUI_WM_PHOTO_VIEW_H
#define CTUI_WM_PHOTO_VIEW_H

#include "photodoc.h"

/* How the picture shows in its window: a zoom (screen px per picture px,
 * Photoshop's steps from 1/32 to 32x) and the picture point at the
 * window's middle, a window vw x vh screen px. Zoomed out it's drawn from
 * a pyramid of halved copies (each 2x2 averaged), so a 36 MP photo shows
 * smooth at 12% without averaging millions of pixels a frame; an edit
 * updates only its box in each level. */

typedef struct {
  double zoom;
  double cx, cy; /* the picture point at the window's middle */
  int vw, vh;
} CTUI_WM_PHOTO_VIEW;

#define CTUI_WM_PHOTO_LEVELS 8

typedef struct {
  unsigned char *px[CTUI_WM_PHOTO_LEVELS]; /* level k: halved k times
                                            * (level 0 is the picture's
                                            * own, not owned) */
  int w[CTUI_WM_PHOTO_LEVELS], h[CTUI_WM_PHOTO_LEVELS];
  int n;
} CTUI_WM_PHOTO_PYRAMID;

/* the zoom that shows all of `image_w` x `image_h` in the window (never
 * above 1: Fit on Screen) and the picture centred */
void ctui_wm_photo_view_fit(CTUI_WM_PHOTO_VIEW *view, int image_w, int image_h);
/* Photoshop's next zoom step in (dir > 0) or out from z */
double ctui_wm_photo_view_step(double z, int dir);
/* zoom to z keeping the picture point under screen (sx, sy) there */
void ctui_wm_photo_view_zoom_at(CTUI_WM_PHOTO_VIEW *view, double z, double sx,
                                double sy);
/* screen <-> picture coordinates (screen: px from the window's corner) */
void ctui_wm_photo_view_to_pic(const CTUI_WM_PHOTO_VIEW *view, double sx,
                               double sy, double *image_x, double *image_y);
void ctui_wm_photo_view_to_screen(const CTUI_WM_PHOTO_VIEW *view,
                                  double image_x, double image_y, double *sx,
                                  double *sy);
/* keeps the picture from leaving the window (a margin's worth may: its
 * edge reaches the middle at most) */
void ctui_wm_photo_view_clamp(CTUI_WM_PHOTO_VIEW *view, int image_w,
                              int image_h);

/* the levels for px (w x h) built anew / updated in box r of level 0 */
void ctui_wm_photo_pyramid_build(CTUI_WM_PHOTO_PYRAMID *pyramid,
                                 const unsigned char *px, int w, int h);
void ctui_wm_photo_pyramid_update(CTUI_WM_PHOTO_PYRAMID *pyramid,
                                  const unsigned char *px,
                                  CTUI_WM_PHOTO_RECT rect);
void ctui_wm_photo_pyramid_free(CTUI_WM_PHOTO_PYRAMID *pyramid);

/* the view into out (view->vw x view->vh RGBA, stride ostride bytes): the
 * picture where it is (alpha over a checkerboard), the pasteboard (bg)
 * around it */
void ctui_wm_photo_view_render(const CTUI_WM_PHOTO_VIEW *view,
                               const CTUI_WM_PHOTO_PYRAMID *pyramid,
                               unsigned char *out, int ostride,
                               const unsigned char bg[3]);

/* the selection's edge as marching ants over the view: mask (`image_w` x
 * `image_h`) sampled as the view samples the picture, a pixel on the edge
 * black or white by its place in the dashes (phase moves them) */
void ctui_wm_photo_view_ants(const CTUI_WM_PHOTO_VIEW *view,
                             const unsigned char *mask, int image_w,
                             int image_h, unsigned char *out, int ostride,
                             int phase);

#endif
