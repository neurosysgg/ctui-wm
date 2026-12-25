#ifndef CTUI_WM_RASTER_H
#define CTUI_WM_RASTER_H

#include "ctui.h"

#include <stdint.h>

/* Draws a CTUI_SCREEN's cells into pixels, for the surfaces ctui-wm draws
 * itself (the lock screen): the same frame a terminal would get from
 * ctui_screen_flush(), rasterized with freetype in a monospace font
 * (fontconfig picks the file; missing glyphs come from its fallbacks).
 * Block elements (U+2580-U+259F) are drawn as exact rectangles, so big
 * digits made of them have no seams. Colour emoji are not drawn. */

/* the terminal colours cells refer to, 0xRRGGBB */
typedef struct {
  uint32_t fg, bg;
  uint32_t color[256];
} CTUI_WM_PALETTE;

/* kitty's default colours and the xterm 256-colour cube */
void ctui_wm_palette_default(CTUI_WM_PALETTE *palette);
/* reads "name #rrggbb" lines (kitty's `get-colors`: colorN, foreground,
 * background) over what `palette` holds; the number of colours read */
int ctui_wm_palette_parse(CTUI_WM_PALETTE *palette, const char *text);
/* asks the shared widget kitty ($XDG_RUNTIME_DIR/ctui-wm/host-*.sock) for its
 * colours, so drawn surfaces match the panels: 0, or -1 (`palette` keeps what
 * it had) */
int ctui_wm_palette_from_kitty(CTUI_WM_PALETTE *palette);

/* a cell's colours through pal */
uint32_t ctui_wm_palette_fg(const CTUI_WM_PALETTE *palette,
                            const CTUI_CELL *cell);
uint32_t ctui_wm_palette_bg(const CTUI_WM_PALETTE *palette,
                            const CTUI_CELL *cell);

/* kitty.conf's font_family and font_size (pt), if it sets them: family is
 * left alone and *size too when not */
void ctui_wm_raster_kitty_font(char *family, size_t cap, double *size);

/* family's own face in bold and / or italic as one font file, through
 * fontconfig: its path into path (cap bytes), 0. -1 when the family has
 * no such face of its own (fontconfig would hand another family's, or
 * embolden / slant the regular one), it's a variable font or one face of
 * a collection: for ctui's TrueType reader (ctui_vk_set_face()) */
int ctui_wm_raster_face_file(const char *family, int bold, int italic,
                             char *path, size_t cap);

typedef struct CTUI_WM_RASTER CTUI_WM_RASTER;

/* family through fontconfig ("monospace" if NULL), px the font's pixel
 * size (points x 96/72 x the output scale). NULL (logged) if no font. */
CTUI_WM_RASTER *ctui_wm_raster_open(const char *family, double px);
void ctui_wm_raster_free(CTUI_WM_RASTER *raster);
/* one cell's size in pixels */
void ctui_wm_raster_cell(const CTUI_WM_RASTER *raster, int *w, int *h);
/* cp's glyph (the font's, else the first fallback that has it) into cov
 * (w x h bytes of coverage, rows of w, cleared first): its advance
 * centred across w, the baseline at row base, what falls outside
 * clipped. For ctui-host's glyph provider (ctui's CTUI_VK_GLYPH_FN). 0,
 * or -1 when no font has it */
int ctui_wm_raster_coverage(CTUI_WM_RASTER *raster, uint32_t codepoint,
                            unsigned char *cov, int w, int h, int base);

/* draws screen->cells into pixels (XRGB8888, stride in pixels) with the
 * grid's top left at (ox, oy); only cells that differ from shown (the frame
 * the pixels already hold, rows*cols like `screen`; NULL = all of them), and
 * shown is brought up to date. Cells outside the pixels are clipped. */
void ctui_wm_raster_draw(CTUI_WM_RASTER *raster, const CTUI_SCREEN *screen,
                         CTUI_CELL *shown, const CTUI_WM_PALETTE *palette,
                         uint32_t *pixels, int stride, int width, int height,
                         int ox, int oy);

/* fills a rectangle of pixels with rgb, clipped */
void ctui_wm_raster_fill(uint32_t *pixels, int stride, int width, int height,
                         int x, int y, int w, int h, uint32_t rgb);

#endif
