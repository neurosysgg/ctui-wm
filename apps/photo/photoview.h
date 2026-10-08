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

/* the zoom that shows all of iw x ih in the window (never above 1: Fit on
 * Screen) and the picture centred */
void ctui_wm_photo_view_fit(CTUI_WM_PHOTO_VIEW *v, int iw, int ih);
/* Photoshop's next zoom step in (dir > 0) or out from z */
double ctui_wm_photo_view_step(double z, int dir);
/* zoom to z keeping the picture point under screen (sx, sy) there */
void ctui_wm_photo_view_zoom_at(CTUI_WM_PHOTO_VIEW *v, double z, double sx,
                                double sy);
/* screen <-> picture coordinates (screen: px from the window's corner) */
void ctui_wm_photo_view_to_pic(const CTUI_WM_PHOTO_VIEW *v, double sx,
                               double sy, double *ix, double *iy);
void ctui_wm_photo_view_to_screen(const CTUI_WM_PHOTO_VIEW *v, double ix,
                                  double iy, double *sx, double *sy);
/* keeps the picture from leaving the window (a margin's worth may: its
 * edge reaches the middle at most) */
void ctui_wm_photo_view_clamp(CTUI_WM_PHOTO_VIEW *v, int iw, int ih);

/* the levels for px (w x h) built anew / updated in box r of level 0 */
void ctui_wm_photo_pyramid_build(CTUI_WM_PHOTO_PYRAMID *p,
                                 const unsigned char *px, int w, int h);
void ctui_wm_photo_pyramid_update(CTUI_WM_PHOTO_PYRAMID *p,
                                  const unsigned char *px,
                                  CTUI_WM_PHOTO_RECT r);
void ctui_wm_photo_pyramid_free(CTUI_WM_PHOTO_PYRAMID *p);

/* the view into out (v->vw x v->vh RGBA, stride ostride bytes): the
 * picture where it is (alpha over a checkerboard), the pasteboard (bg)
 * around it */
void ctui_wm_photo_view_render(const CTUI_WM_PHOTO_VIEW *v,
                               const CTUI_WM_PHOTO_PYRAMID *p,
                               unsigned char *out, int ostride,
                               const unsigned char bg[3]);

/* the selection's edge as marching ants over the view: mask (iw x ih)
 * sampled as the view samples the picture, a pixel on the edge black or
 * white by its place in the dashes (phase moves them) */
void ctui_wm_photo_view_ants(const CTUI_WM_PHOTO_VIEW *v,
                             const unsigned char *mask, int iw, int ih,
                             unsigned char *out, int ostride, int phase);

#endif
