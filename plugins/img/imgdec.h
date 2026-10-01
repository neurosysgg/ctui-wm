#ifndef CTUI_WM_IMGDEC_H
#define CTUI_WM_IMGDEC_H

#include <stddef.h>

/* A web page's images decoded (n5, ctui-web): PNG (libpng), JPEG
 * (libjpeg-turbo, scaled down while decoding when it can), GIF (giflib:
 * its first frame on its screen) and WebP (libwebp: a still one), told
 * apart by their first bytes, not the server's type. Whatever comes is
 * outside input: a bad or truncated one is an error, a huge one refused
 * before its pixels are allocated. */

/* the most pixels an image may have to be decoded (before scaling) */
#define CTUI_WM_IMGDEC_MAX_AREA (40 * 1000 * 1000)
#define CTUI_WM_IMGDEC_MAX_SIDE 16384

/* what data starts as: 'p' PNG, 'j' JPEG, 'g' GIF, 'w' WebP, 0 none of
 * them (an SVG, AVIF, HTML) */
int ctui_wm_imgdec_kind(const void *data, size_t len);

/* data (len bytes) into a malloc'd *w x *h RGBA buffer (straight alpha)
 * in *rgba, scaled down by the area each pixel covers to fit max x max
 * (0: as it is) when bigger, its aspect kept; *nw x *nh its own size
 * (either may be NULL). 0, or -1 with why in err (nothing allocated) */
int ctui_wm_imgdec_decode(const void *data, size_t len, int max,
                          unsigned char **rgba, int *w, int *h, int *nw,
                          int *nh, char *err, size_t err_cap);

/* src (sw x sh RGBA) scaled down into dst (dw x dh, no bigger), by the
 * area each source pixel covers, over premultiplied colour */
void ctui_wm_imgdec_shrink(const unsigned char *src, int sw, int sh,
                           unsigned char *dst, int dw, int dh);

#endif
