#ifndef CTUI_WM_PHOTO_SEL_H
#define CTUI_WM_PHOTO_SEL_H

/* Selections as masks (w x h bytes of coverage, 0 out, 255 in): the
 * marquee's shapes and how a new one meets the old, as Photoshop's
 * modifier keys pick (shift adds, alt subtracts, both intersect). */

typedef enum {
  CTUI_WM_PHOTO_SEL_NEW,
  CTUI_WM_PHOTO_SEL_ADD,
  CTUI_WM_PHOTO_SEL_SUB,
  CTUI_WM_PHOTO_SEL_AND,
} CTUI_WM_PHOTO_SEL_MODE;

/* the rectangle x, y, w, h (clipped) into out, cleared first */
void ctui_wm_photo_sel_rect(unsigned char *out, int image_w, int image_h, int x,
                            int y, int w, int h);
/* the ellipse in that box, its edge anti-aliased (4x4 samples) */
void ctui_wm_photo_sel_ellipse(unsigned char *out, int image_w, int image_h,
                               int x, int y, int w, int h);
/* new met with old (NULL: nothing selected) as mode says, into a fresh
 * mask: NULL when nothing is left selected (or out of memory) */
unsigned char *ctui_wm_photo_sel_combine(const unsigned char *old,
                                         const unsigned char *add, int image_w,
                                         int image_h,
                                         CTUI_WM_PHOTO_SEL_MODE mode);
/* Select > Inverse into a fresh mask (NULL: everything was selected) */
unsigned char *ctui_wm_photo_sel_invert(const unsigned char *mask, int image_w,
                                        int image_h);
/* whether any pixel is selected */
int ctui_wm_photo_sel_any(const unsigned char *mask, int image_w, int image_h);
/* the shift / alt modifiers as a mode */
CTUI_WM_PHOTO_SEL_MODE ctui_wm_photo_sel_mode(int shift, int alt);

#endif
