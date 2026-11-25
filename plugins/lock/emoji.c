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

const char *ctui_wm_emoji_file(const CTUI_WM_EMOJI *e) { return e->file; }

void ctui_wm_emoji_free(CTUI_WM_EMOJI *e) {
  if (!e) {
    return;
  }
  if (e->buf) {
    hb_buffer_destroy(e->buf);
  }
  if (e->hb) {
    hb_font_destroy(e->hb);
  }
  if (e->face) {
    FT_Done_Face(e->face);
  }
  if (e->ft) {
    FT_Done_FreeType(e->ft);
  }
  free(e->file);
  free(e);
}

/* fontconfig's colour emoji font: its file and index, 0; -1 when what it
 * matches isn't a colour font (a system without one hands a plain face) */
static int colour_font(char *file, size_t cap, int *index) {
  if (!FcInit()) {
    return -1;
  }
  FcPattern *p = FcNameParse((const FcChar8 *)"emoji");
  if (!p) {
    return -1;
  }
  FcPatternAddBool(p, FC_COLOR, FcTrue);
  FcConfigSubstitute(NULL, p, FcMatchPattern);
  FcDefaultSubstitute(p);
  FcResult res;
  FcPattern *best = FcFontMatch(NULL, p, &res);
  FcPatternDestroy(p);
  FcChar8 *f = NULL;
  FcBool colour = FcFalse;
  int ok = best && FcPatternGetString(best, FC_FILE, 0, &f) == FcResultMatch &&
           FcPatternGetBool(best, FC_COLOR, 0, &colour) == FcResultMatch &&
           colour && strlen((const char *)f) < cap;
  if (ok) {
    snprintf(file, cap, "%s", (const char *)f);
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
  CTUI_WM_EMOJI *e = calloc(1, sizeof *e);
  if (!e || !(e->file = strdup(file)) || FT_Init_FreeType(&e->ft) != 0 ||
      FT_New_Face(e->ft, file, index, &e->face) != 0 ||
      !FT_HAS_COLOR(e->face)) {
    ctui_logf(E_WRN, "[CTUI_WM:EMOJI] - %s won't open as a colour font\n",
              file);
    ctui_wm_emoji_free(e);
    return NULL;
  }
  e->scalable = FT_IS_SCALABLE(e->face) != 0;
  if (!e->scalable) {
    /* the biggest strike: shrunk to the cell, never enlarged much */
    if (e->face->num_fixed_sizes < 1) {
      ctui_logf(E_WRN,
                "[CTUI_WM:EMOJI] - %s has neither outlines nor strikes\n",
                file);
      ctui_wm_emoji_free(e);
      return NULL;
    }
    int best = 0;
    for (int i = 1; i < e->face->num_fixed_sizes; i++) {
      if (e->face->available_sizes[i].y_ppem >
          e->face->available_sizes[best].y_ppem) {
        best = i;
      }
    }
    if (FT_Select_Size(e->face, best) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:EMOJI] - %s's strike won't select\n", file);
      ctui_wm_emoji_free(e);
      return NULL;
    }
  }
  /* HarfBuzz reads the same file for the ligatures (GSUB): glyph ids are
   * all it gives, freetype draws them */
  hb_blob_t *blob = hb_blob_create_from_file_or_fail(file);
  hb_face_t *hf = blob ? hb_face_create(blob, (unsigned)index) : NULL;
  e->hb = hf ? hb_font_create(hf) : NULL;
  if (hf) {
    hb_face_destroy(hf);
  }
  if (blob) {
    hb_blob_destroy(blob);
  }
  e->buf = hb_buffer_create();
  if (!e->hb || !hb_buffer_allocation_successful(e->buf)) {
    ctui_logf(E_WRN, "[CTUI_WM:EMOJI] - %s won't open for shaping\n", file);
    ctui_wm_emoji_free(e);
    return NULL;
  }
  ctui_logf(E_INF, "[CTUI_WM:EMOJI] - colour emoji from %s (%s)\n", file,
            e->scalable ? "outlines" : "bitmaps");
  return e;
}

/* cps shaped into one glyph: its id, 0 when the font makes more than one
 * of them (ignorables such as VS16 and a lone ZWJ dropped) or lacks it */
static unsigned shape(CTUI_WM_EMOJI *e, const uint32_t *cps, int n) {
  hb_buffer_clear_contents(e->buf);
  hb_buffer_set_flags(e->buf, HB_BUFFER_FLAG_REMOVE_DEFAULT_IGNORABLES);
  hb_buffer_add_utf32(e->buf, cps, n, 0, n);
  hb_buffer_guess_segment_properties(e->buf);
  hb_shape(e->hb, e->buf, NULL, 0);
  unsigned len = 0;
  const hb_glyph_info_t *gi = hb_buffer_get_glyph_infos(e->buf, &len);
  return len == 1 ? gi[0].codepoint : 0u;
}

/* the weights of source pixels [i, i + 1) under destination pixel d of
 * a scale k (destination px a source px): its overlap with [d / k,
 * (d + 1) / k) */
static double overlap(int i, int d, double k) {
  double a = d / k, b = (d + 1) / k;
  double lo = a > i ? a : i, hi = b < i + 1 ? b : i + 1;
  return hi > lo ? hi - lo : 0.0;
}

/* src (premultiplied BGRA, sw x sh, pitch bytes a row) into dst (dw x dh
 * of rgba's w, at x0 y0) by area average */
static void scale_into(const uint8_t *src, int sw, int sh, int pitch,
                       uint32_t *rgba, int w, int x0, int y0, int dw, int dh) {
  double kx = (double)dw / sw, ky = (double)dh / sh;
  for (int dy = 0; dy < dh; dy++) {
    int sy0 = (int)floor(dy / ky), sy1 = (int)ceil((dy + 1) / ky);
    sy1 = sy1 > sh ? sh : sy1;
    for (int dx = 0; dx < dw; dx++) {
      int sx0 = (int)floor(dx / kx), sx1 = (int)ceil((dx + 1) / kx);
      sx1 = sx1 > sw ? sw : sx1;
      double acc[4] = {0}, wsum = 0;
      for (int sy = sy0; sy < sy1; sy++) {
        double wy = overlap(sy, dy, ky);
        const uint8_t *row = src + (ptrdiff_t)sy * pitch;
        for (int sx = sx0; sx < sx1; sx++) {
          double wt = wy * overlap(sx, dx, kx);
          for (int c = 0; c < 4; c++) {
            acc[c] += wt * row[sx * 4 + c];
          }
          wsum += wt;
        }
      }
      if (wsum <= 0) {
        continue;
      }
      unsigned v[4];
      for (int c = 0; c < 4; c++) {
        double q = acc[c] / wsum + 0.5;
        v[c] = q > 255 ? 255u : (unsigned)q;
      }
      /* B G R A -> 0xRRGGBBAA, each colour no more than its alpha */
      unsigned a = v[3];
      unsigned r = v[2] < a ? v[2] : a, g = v[1] < a ? v[1] : a,
               b = v[0] < a ? v[0] : a;
      rgba[(size_t)(y0 + dy) * (size_t)w + (size_t)(x0 + dx)] =
          r << 24 | g << 16 | b << 8 | a;
    }
  }
}

int ctui_wm_emoji_draw(CTUI_WM_EMOJI *e, const uint32_t *cps, int n,
                       uint32_t *rgba, int w, int h, int base) {
  if (w <= 0 || h <= 0) {
    return -1;
  }
  memset(rgba, 0, (size_t)w * (size_t)h * 4u);
  if (!e || n < 1 || n > MAX_CPS) {
    return -1;
  }
  unsigned gid = shape(e, cps, n);
  if (!gid) {
    return -1;
  }
  if (e->scalable && FT_Set_Pixel_Sizes(e->face, 0, (FT_UInt)h) != 0) {
    return -1;
  }
  if (FT_Load_Glyph(e->face, gid, FT_LOAD_COLOR) != 0) {
    return -1;
  }
  FT_GlyphSlot gs = e->face->glyph;
  if (gs->format != FT_GLYPH_FORMAT_BITMAP &&
      FT_Render_Glyph(gs, FT_RENDER_MODE_NORMAL) != 0) {
    return -1;
  }
  const FT_Bitmap *bm = &gs->bitmap;
  /* a plain (grey) glyph in the colour font: the plain fallbacks' */
  if (bm->pixel_mode != FT_PIXEL_MODE_BGRA || !bm->width || !bm->rows ||
      bm->pitch <= 0) {
    return -1;
  }
  int sw = (int)bm->width, sh = (int)bm->rows;
  double k = (double)w / sw < (double)h / sh ? (double)w / sw : (double)h / sh;
  int dw = (int)lround(sw * k), dh = (int)lround(sh * k);
  dw = dw < 1 ? 1 : dw > w ? w : dw;
  dh = dh < 1 ? 1 : dh > h ? h : dh;
  int x0 = (w - dw) / 2;
  int y0 = base - (int)lround(gs->bitmap_top * ((double)dh / sh));
  y0 = y0 < 0 ? 0 : y0 > h - dh ? h - dh : y0;
  scale_into(bm->buffer, sw, sh, bm->pitch, rgba, w, x0, y0, dw, dh);
  return 0;
}
