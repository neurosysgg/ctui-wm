#ifndef CTUI_WM_EMOJI_H
#define CTUI_WM_EMOJI_H

#include <stdint.h>

/* Colour emoji for ctui-host's glyph provider (ctui's CTUI_VK_GLYPH_FN):
 * fontconfig's colour font ("emoji", color=true: Noto Color Emoji here),
 * HarfBuzz shaping a sequence -- a ZWJ family, a flag, a skin tone, a
 * keycap, a VS16 -- into the one glyph the font's ligatures make of it,
 * freetype drawing that glyph in colour (FT_LOAD_COLOR: a CBDT / sbix
 * bitmap at the font's strike, or COLRv0's layers), scaled into the
 * cells by area average. Only ctui-host links it (HarfBuzz stays out of
 * the lock plugin and the WM). */

typedef struct CTUI_WM_EMOJI CTUI_WM_EMOJI;

/* the colour font fontconfig names; NULL (logged) when there's none */
CTUI_WM_EMOJI *ctui_wm_emoji_open(void);
/* the font's file, for the log */
const char *ctui_wm_emoji_file(const CTUI_WM_EMOJI *emoji);
void ctui_wm_emoji_free(CTUI_WM_EMOJI *emoji);

/* cps (`count` codepoints: one, or a cluster) as one colour glyph into rgba
 * (w x h words, rows of w, 0xRRGGBBAA premultiplied, cleared first):
 * fit into w x h with its aspect kept, centred across, its baseline at
 * row base (moved up or down as far as it must to stay inside). 0, or -1
 * when the font has no one glyph for it (a sequence it doesn't join, a
 * codepoint it lacks) or no colour one */
int ctui_wm_emoji_draw(CTUI_WM_EMOJI *emoji, const uint32_t *cps, int count,
                       uint32_t *rgba, int w, int h, int base);

#endif
