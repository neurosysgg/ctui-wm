#ifndef CTUI_WM_SVGDEC_H
#define CTUI_WM_SVGDEC_H

#include <stddef.h>

/* A web page's SVG pictures drawn (ctui-web, after n5): librsvg into
 * pixels, kept apart from plugins/img because librsvg brings cairo, glib
 * and pango (~12 MB a process): loaded only once a page has an SVG.
 * Whatever comes is outside input; it is read from memory alone, so what
 * it refers to (another file, a URL) isn't fetched. */

/* the biggest an SVG is drawn, a side (its own size bigger: shrunk) */
#define CTUI_WM_SVGDEC_MAX_SIDE 4096

/* data (len bytes) drawn into a malloc'd *w x *h RGBA buffer (straight
 * alpha) in *rgba, at least 256 px a side for a small one (up to 4x:
 * crisper when its box is bigger than it says), no bigger than max x max
 * (0: no bound), its aspect kept; *new_w x *new_h its own size in CSS px --
 * width / height, else its viewBox's, else 300 x 150 (either may be
 * NULL). 0, or -1 with why in err (nothing allocated) */
int ctui_wm_svgdec_decode(const void *data, size_t len, int max,
                          unsigned char **rgba, int *w, int *h, int *new_w,
                          int *new_h, char *err, size_t err_cap);

/* glib's messages (librsvg's) dropped: on a TUI's stderr they would land
 * on its screen. Once a process, before the first decode */
void ctui_wm_svgdec_quiet(void);

#endif
