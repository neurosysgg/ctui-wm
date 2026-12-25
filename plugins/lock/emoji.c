/* strdup() is POSIX: not C11 */
#define _GNU_SOURCE

#include "emoji.h"

#include "ctui.h"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* the sequence's codepoints shaped at most (ctui's CTUI_CLUSTER_MAX and
 * then some) */
#define MAX_CPS 32

struct CTUI_WM_EMOJI {
  char *file;
  FT_Library ft;
  FT_Face face;
  int scalable; /* COLR outlines; else bitmaps at a strike */
  hb_font_t *hb;
  hb_buffer_t *buf;
};

const char *ctui_wm_emoji_file(const CTUI_WM_EMOJI *emoji) {
  return emoji->file;
}

void ctui_wm_emoji_free(CTUI_WM_EMOJI *emoji) {
  if (!emoji) {
    return;
  }

  if (emoji->buf) {
    hb_buffer_destroy(emoji->buf);
  }

  if (emoji->hb) {
    hb_font_destroy(emoji->hb);
  }

  if (emoji->face) {
    FT_Done_Face(emoji->face);
  }

  if (emoji->ft) {
    FT_Done_FreeType(emoji->ft);
  }

  free(emoji->file);
  free(emoji);
}

/* fontconfig's colour emoji font: its file and index, 0; -1 when what it
 * matches isn't a colour font (a system without one hands a plain face) */
static int colour_font(char *file, size_t cap, int *index) {
  if (!FcInit()) {
    return -1;
  }

  FcPattern *pattern = FcNameParse((const FcChar8 *)"emoji");
  if (!pattern) {
    return -1;
  }

  FcPatternAddBool(pattern, FC_COLOR, FcTrue);
  FcConfigSubstitute(NULL, pattern, FcMatchPattern);
  FcDefaultSubstitute(pattern);
  FcResult res;
  FcPattern *best = FcFontMatch(NULL, pattern, &res);
  FcPatternDestroy(pattern);
  FcChar8 *font_path = NULL;
  FcBool colour = FcFalse;
  int ok = best &&
           FcPatternGetString(best, FC_FILE, 0, &font_path) == FcResultMatch &&
           FcPatternGetBool(best, FC_COLOR, 0, &colour) == FcResultMatch &&
           colour && strlen((const char *)font_path) < cap;

  if (ok) {
    snprintf(file, cap, "%s", (const char *)font_path);
    *index = 0;
    FcPatternGetInteger(best, FC_INDEX, 0, index);
  }

  if (best) {
    FcPatternDestroy(best);
  }

  return ok ? 0 : -1;
}

CTUI_WM_EMOJI *ctui_wm_emoji_open(void) {
  char file[4096];
  int index = 0;

  if (colour_font(file, sizeof file, &index) != 0) {
    ctui_log(
        E_INF,
        "[CTUI_WM:EMOJI] - no colour emoji font: emoji from the plain fallbacks\n");
    return NULL;
  }

  CTUI_WM_EMOJI *emoji = calloc(1, sizeof *emoji);
  if (!emoji || !(emoji->file = strdup(file)) ||
      FT_Init_FreeType(&emoji->ft) != 0 ||
      FT_New_Face(emoji->ft, file, index, &emoji->face) != 0 ||
      !FT_HAS_COLOR(emoji->face)) {
    ctui_logf(E_WRN, "[CTUI_WM:EMOJI] - %s won't open as a colour font\n",
              file);
    ctui_wm_emoji_free(emoji);
    return NULL;
  }

  emoji->scalable = FT_IS_SCALABLE(emoji->face) != 0;
  if (!emoji->scalable) {
    /* the biggest strike: shrunk to the cell, never enlarged much */
    if (emoji->face->num_fixed_sizes < 1) {
      ctui_logf(E_WRN,
                "[CTUI_WM:EMOJI] - %s has neither outlines nor strikes\n",
                file);
      ctui_wm_emoji_free(emoji);
      return NULL;
    }

    int best = 0;
    for (int i = 1; i < emoji->face->num_fixed_sizes; i++) {
      if (emoji->face->available_sizes[i].y_ppem >
          emoji->face->available_sizes[best].y_ppem) {
        best = i;
      }
    }

    if (FT_Select_Size(emoji->face, best) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:EMOJI] - %s's strike won't select\n", file);
      ctui_wm_emoji_free(emoji);
      return NULL;
    }
  }

  /* HarfBuzz reads the same file for the ligatures (GSUB): glyph ids are
   * all it gives, freetype draws them */
  hb_blob_t *blob = hb_blob_create_from_file_or_fail(file);
  hb_face_t *hb_face = blob ? hb_face_create(blob, (unsigned)index) : NULL;

  emoji->hb = hb_face ? hb_font_create(hb_face) : NULL;
  if (hb_face) {
    hb_face_destroy(hb_face);
  }

  if (blob) {
    hb_blob_destroy(blob);
  }

  emoji->buf = hb_buffer_create();
  if (!emoji->hb || !hb_buffer_allocation_successful(emoji->buf)) {
    ctui_logf(E_WRN, "[CTUI_WM:EMOJI] - %s won't open for shaping\n", file);
    ctui_wm_emoji_free(emoji);
    return NULL;
  }

  ctui_logf(E_INF, "[CTUI_WM:EMOJI] - colour emoji from %s (%s)\n", file,
            emoji->scalable ? "outlines" : "bitmaps");
  return emoji;
}

/* cps shaped into one glyph: its id, 0 when the font makes more than one
 * of them (ignorables such as VS16 and a lone ZWJ dropped) or lacks it */
static unsigned shape(CTUI_WM_EMOJI *emoji, const uint32_t *cps, int count) {
  hb_buffer_clear_contents(emoji->buf);
  hb_buffer_set_flags(emoji->buf, HB_BUFFER_FLAG_REMOVE_DEFAULT_IGNORABLES);
  hb_buffer_add_utf32(emoji->buf, cps, count, 0, count);
  hb_buffer_guess_segment_properties(emoji->buf);
  hb_shape(emoji->hb, emoji->buf, NULL, 0);
  unsigned len = 0;
  const hb_glyph_info_t *glyph_infos =
      hb_buffer_get_glyph_infos(emoji->buf, &len);

  return len == 1 ? glyph_infos[0].codepoint : 0u;
}

/* the weights of source pixels [i, i + 1) under destination pixel `dst_at` of
 * a `scale` (destination px a source px): its overlap with [dst_at / scale,
 * (dst_at + 1) / scale) */
static double overlap(int i, int dst_at, double scale) {
  double a = dst_at / scale;
  double b = (dst_at + 1) / scale;
  double lo = a > i ? a : i;
  double hi = b < i + 1 ? b : i + 1;

  return hi > lo ? hi - lo : 0.0;
}

/* src (premultiplied BGRA, `shown_w` x `shown_h`, pitch bytes a row) into dst
 * (dw x dh of rgba's w, at x0 y0) by area average */
static void scale_into(const uint8_t *src, int shown_w, int shown_h, int pitch,
                       uint32_t *rgba, int w, int x0, int y0, int dw, int dh) {
  double scale_x = (double)dw / shown_w;
  double scale_y = (double)dh / shown_h;

  for (int dy = 0; dy < dh; dy++) {
    int sy0 = (int)floor(dy / scale_y);
    int sy1 = (int)ceil((dy + 1) / scale_y);

    sy1 = sy1 > shown_h ? shown_h : sy1;
    for (int dx = 0; dx < dw; dx++) {
      int sx0 = (int)floor(dx / scale_x);
      int sx1 = (int)ceil((dx + 1) / scale_x);
      sx1 = sx1 > shown_w ? shown_w : sx1;
      double acc[4] = {0};
      double wsum = 0;

      for (int sy = sy0; sy < sy1; sy++) {
        double wy = overlap(sy, dy, scale_y);
        const uint8_t *row = src + (ptrdiff_t)sy * pitch;

        for (int sx = sx0; sx < sx1; sx++) {
          double weight = wy * overlap(sx, dx, scale_x);
          for (int c = 0; c < 4; c++) {
            acc[c] += weight * row[sx * 4 + c];
          }

          wsum += weight;
        }
      }

      if (wsum <= 0) {
        continue;
      }

      unsigned bgra[4];
      for (int c = 0; c < 4; c++) {
        double channel = acc[c] / wsum + 0.5;
        bgra[c] = channel > 255 ? 255u : (unsigned)channel;
      }

      /* B G R A -> 0xRRGGBBAA, each colour no more than its alpha */
      unsigned a = bgra[3];
      unsigned r = bgra[2] < a ? bgra[2] : a;
      unsigned g = bgra[1] < a ? bgra[1] : a;
      unsigned b = bgra[0] < a ? bgra[0] : a;

      rgba[(size_t)(y0 + dy) * (size_t)w + (size_t)(x0 + dx)] =
          r << 24 | g << 16 | b << 8 | a;
    }
  }
}

int ctui_wm_emoji_draw(CTUI_WM_EMOJI *emoji, const uint32_t *cps, int count,
                       uint32_t *rgba, int w, int h, int base) {
  if (w <= 0 || h <= 0) {
    return -1;
  }

  memset(rgba, 0, (size_t)w * (size_t)h * 4u);
  if (!emoji || count < 1 || count > MAX_CPS) {
    return -1;
  }

  unsigned gid = shape(emoji, cps, count);
  if (!gid) {
    return -1;
  }

  if (emoji->scalable && FT_Set_Pixel_Sizes(emoji->face, 0, (FT_UInt)h) != 0) {
    return -1;
  }

  if (FT_Load_Glyph(emoji->face, gid, FT_LOAD_COLOR) != 0) {
    return -1;
  }

  FT_GlyphSlot glyph_slot = emoji->face->glyph;
  if (glyph_slot->format != FT_GLYPH_FORMAT_BITMAP &&
      FT_Render_Glyph(glyph_slot, FT_RENDER_MODE_NORMAL) != 0) {
    return -1;
  }

  const FT_Bitmap *bitmap = &glyph_slot->bitmap;
  /* a plain (grey) glyph in the colour font: the plain fallbacks' */
  if (bitmap->pixel_mode != FT_PIXEL_MODE_BGRA || !bitmap->width ||
      !bitmap->rows || bitmap->pitch <= 0) {
    return -1;
  }

  int shown_w = (int)bitmap->width;
  int shown_h = (int)bitmap->rows;
  double scale = (double)w / shown_w < (double)h / shown_h
                     ? (double)w / shown_w
                     : (double)h / shown_h;
  int dw = (int)lround(shown_w * scale);
  int dh = (int)lround(shown_h * scale);

  dw = dw < 1 ? 1 : dw > w ? w : dw;
  dh = dh < 1 ? 1 : dh > h ? h : dh;
  int x0 = (w - dw) / 2;
  int y0 = base - (int)lround(glyph_slot->bitmap_top * ((double)dh / shown_h));

  y0 = y0 < 0 ? 0 : y0 > h - dh ? h - dh : y0;
  scale_into(bitmap->buffer, shown_w, shown_h, bitmap->pitch, rgba, w, x0, y0,
             dw, dh);
  return 0;
}
