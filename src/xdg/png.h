#ifndef CTUI_WM_PNG_H
#define CTUI_WM_PNG_H

#include <stddef.h>

/* A PNG decoder for icons (the period filters, look/filter.h, and the
 * zones' pixel-exact upscale): every colour type and bit depth, tRNS,
 * Adam7, over ctui's inflate (core/deflate.h, moved there from here). The
 * files come from icon themes and apps, so everything is checked: a bad or
 * truncated file is an error, never a read past its end. Chunk CRCs and
 * the zlib checksum are not verified (a damaged icon draws damaged). */

/* the largest side and area decoded; bigger ones are refused */
#define CTUI_WM_PNG_MAX_SIDE 4096
#define CTUI_WM_PNG_MAX_AREA (2048 * 2048)

/* data (len bytes) into a malloc'd w x h RGBA buffer (8 bits a channel,
 * straight alpha) in *rgba; 0, or -1 (nothing allocated) */
int ctui_wm_png_decode(const unsigned char *data, size_t len,
                       unsigned char **rgba, int *w, int *h);

/* the same for a file */
int ctui_wm_png_load(const char *path, unsigned char **rgba, int *w, int *h);

/* only the size from the header: 0, or -1 if it isn't a PNG */
int ctui_wm_png_size(const char *path, int *w, int *h);

#endif
