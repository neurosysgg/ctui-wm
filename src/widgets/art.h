#ifndef CTUI_WM_ART_H
#define CTUI_WM_ART_H

#include "ctui.h"

#include <stddef.h>

/* "widget": "art" -- static decoration for otherwise empty screen space
 * (ctui-wm draws no wallpaper). Either:
 *  - "image": a picture, fitted into the whole widget with its aspect
 *    ratio kept (kitty scales it). PNGs are loaded as they are; anything
 *    else is converted once with ImageMagick into
 *    $XDG_CACHE_HOME/ctui-wm/art/. Kitty only.
 *  - "file" (or inline "text"): text art, centered as a block. ANSI SGR
 *    colors in it are kept (basic, bright, 256 and truecolor fg/bg, as
 *    written by chafa, lolcat, colorscripts ...); other escapes are
 *    dropped. "fg"/"bg" color whatever the art leaves at the default. */

typedef struct {
  /* image art: the PNG kitty loads, placed as image_id at the size last
   * drawn (0x0: not yet) */
  char *png;
  unsigned int image_id;
  int placed_cols, placed_rows;

  /* text art: a rows x cols grid, CTUI_CELL_CONT right of wide glyphs */
  CTUI_CELL *cells;
  int rows, cols;

  unsigned char fg, bg;
} CTUI_WM_ART;

/* parses text (UTF-8 with ANSI escapes) into art's cell grid, colors left
 * at the default becoming art->fg/bg. Replaces any previous grid. */
void ctui_wm_art_parse(CTUI_WM_ART *art, const char *text);

/* the PNG kitty should load for the image at path (absolute): path
 * itself if it is a PNG, else a cached conversion under cache_dir, made
 * now unless one newer than path exists. 0 with out filled, or -1 with
 * err filled. */
int ctui_wm_art_png(const char *path, const char *cache_dir, char *out,
                    size_t cap, char *err, size_t err_cap);

/* a fresh image id for an art widget (kept clear of the icons' ids) */
unsigned int ctui_wm_art_next_id(void);

void ctui_wm_art_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

#endif
