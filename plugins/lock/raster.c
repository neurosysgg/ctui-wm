/* glob() is POSIX, strndup() too: not C11 */
#define _GNU_SOURCE

#include "raster.h"

#include "base/config.h"
#include "base/kittyctl.h"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include <glob.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the palette --- */

static const uint32_t KITTY_16[16] = {0x000000, 0xcc0403, 0x19cb00, 0xcecb00,
                                      0x0d73cc, 0xcb1ed1, 0x0dcdcd, 0xdddddd,
                                      0x767676, 0xf2201f, 0x23fd00, 0xfffd00,
                                      0x1a8fff, 0xfd28ff, 0x14ffff, 0xffffff};

void ctui_wm_palette_default(CTUI_WM_PALETTE *palette) {
  static const int STEPS[6] = {0, 95, 135, 175, 215, 255};
  palette->fg = 0xdddddd;
  palette->bg = 0x000000;
  memcpy(palette->color, KITTY_16, sizeof KITTY_16);

  for (int i = 0; i < 216; i++) {
    palette->color[16 + i] = (uint32_t)STEPS[i / 36] << 16 |
                             (uint32_t)STEPS[i / 6 % 6] << 8 |
                             (uint32_t)STEPS[i % 6];
  }

  for (int i = 0; i < 24; i++) {
    uint32_t value = (uint32_t)(8 + 10 * i);
    palette->color[232 + i] = value << 16 | value << 8 | value;
  }
}

int ctui_wm_palette_parse(CTUI_WM_PALETTE *palette, const char *text) {
  int count = 0;
  for (const char *line = text; line && *line;) {
    const char *end = strchr(line, '\n');
    size_t len = end ? (size_t)(end - line) : strlen(line);
    char name[32];
    unsigned rgb;
    char buf[96];

    snprintf(buf, sizeof buf, "%.*s", (int)(len < 95 ? len : 95), line);
    if (sscanf(buf, "%31s #%6x", name, &rgb) == 2) {
      int idx;
      if (strcmp(name, "foreground") == 0) {
        palette->fg = rgb;
        count++;
      }

      else if (strcmp(name, "background") == 0) {
        palette->bg = rgb;
        count++;
      }

      else if (sscanf(name, "color%d", &idx) == 1 && idx >= 0 && idx < 256) {
        palette->color[idx] = rgb;
        count++;
      }
    }

    line = end ? end + 1 : NULL;
  }

  return count;
}

int ctui_wm_palette_from_kitty(CTUI_WM_PALETTE *palette) {
  char pattern[4096 + 32];
  snprintf(pattern, sizeof pattern, "%s/host-*.sock", ctui_wm_runtime_dir());
  glob_t globbed;

  if (glob(pattern, 0, NULL, &globbed) != 0) {
    return -1;
  }

  int rc = -1;
  for (size_t i = 0; i < globbed.gl_pathc && rc != 0; i++) {
    CTUI_WM_KITTY kitty = {0};
    if (strlen(globbed.gl_pathv[i]) >= sizeof kitty.path) {
      continue;
    }

    snprintf(kitty.path, sizeof kitty.path, "%s", globbed.gl_pathv[i]);
    CTUI_JSON *data = NULL;

    if (ctui_wm_kitty_call(&kitty, "get-colors", NULL, &data) == 0 && data &&
        data->type == CTUI_JSON_STRING &&
        ctui_wm_palette_parse(palette, data->string) > 0) {
      ctui_logf(E_INF, "[CTUI_WM:RASTER] - colours from %s @ tick %d\n",
                kitty.path, ctui_tick_advance());
      rc = 0;
    }

    ctui_json_free(data);
  }

  globfree(&globbed);
  return rc;
}

static uint32_t basic(const CTUI_WM_PALETTE *palette, unsigned char idx,
                      uint32_t dflt) {
  return idx == CTUI_COLOR_DEFAULT ? dflt : palette->color[(idx - 1) & 0xff];
}

uint32_t ctui_wm_palette_fg(const CTUI_WM_PALETTE *palette,
                            const CTUI_CELL *cell) {
  switch (cell->color_mode) {
  case CTUI_COLOR_MODE_256:
    return palette->color[cell->fg];
  case CTUI_COLOR_MODE_RGB:
  case CTUI_COLOR_MODE_RGB_FG:
    return (uint32_t)cell->fg_r << 16 | (uint32_t)cell->fg_g << 8 | cell->fg_b;
  default:
    return basic(palette, cell->fg, palette->fg);
  }
}

uint32_t ctui_wm_palette_bg(const CTUI_WM_PALETTE *palette,
                            const CTUI_CELL *cell) {
  switch (cell->color_mode) {
  case CTUI_COLOR_MODE_256:
    return palette->color[cell->bg];
  case CTUI_COLOR_MODE_RGB:
    return (uint32_t)cell->bg_r << 16 | (uint32_t)cell->bg_g << 8 | cell->bg_b;
  default:
    return basic(palette, cell->bg, palette->bg);
  }
}

/* --- kitty's font --- */

void ctui_wm_raster_kitty_font(char *family, size_t cap, double *size) {
  char path[4096];
  const char *dir = getenv("KITTY_CONFIG_DIRECTORY");
  const char *xdg = getenv("XDG_CONFIG_HOME");
  const char *home = getenv("HOME");

  if (dir) {
    snprintf(path, sizeof path, "%s/kitty.conf", dir);
  }

  else if (xdg) {
    snprintf(path, sizeof path, "%s/kitty/kitty.conf", xdg);
  }

  else if (home) {
    snprintf(path, sizeof path, "%s/.config/kitty/kitty.conf", home);
  }

  else {
    return;
  }

  FILE *file = fopen(path, "r");
  if (!file) {
    return;
  }

  char line[512];
  while (fgets(line, sizeof line, file)) {
    char *value = line + strspn(line, " \t");
    value[strcspn(value, "\r\n")] = '\0';

    if (strncmp(value, "font_size", 9) == 0 &&
        (value[9] == ' ' || value[9] == '\t')) {
      double scale = atof(value + 9);
      if (scale > 0) {
        *size = scale;
      }

      continue;
    }

    if (strncmp(value, "font_family", 11) != 0 ||
        (value[11] != ' ' && value[11] != '\t')) {
      continue;
    }

    value += 11 + strspn(value + 11, " \t");
    /* `family="Name" style=...` (kitty 0.36+) or the bare name */
    if (strncmp(value, "family=", 7) == 0) {
      value += 7;
      char quote = *value == '"' || *value == '\'' ? *value++ : ' ';

      value[strcspn(value, quote == ' ' ? " \t" : (char[]){quote, 0})] = '\0';
    }

    if (*value && strcmp(value, "auto") != 0) {
      snprintf(family, cap, "%s", value);
    }
  }

  fclose(file);
}

/* --- glyphs --- */

#define MAX_FACES 16
#define BUCKETS 512

typedef struct GLYPH {
  uint32_t cp;
  int w, h, left, top, advance;
  int found;            /* a font has it */
  unsigned char *alpha; /* w*h coverage, NULL = nothing to draw */
  struct GLYPH *next;
} GLYPH;

typedef struct {
  char *file;
  int index;
  FT_Face face;
} FACE;

struct CTUI_WM_RASTER {
  FT_Library ft;
  FcPattern *pattern;  /* the family asked for, for fallbacks */
  FcFontSet *fallback; /* its sorted fallbacks, once one is needed */
  FACE faces[MAX_FACES];
  int face_count;
  int px;
  int cell_w, cell_h, baseline;
  GLYPH *glyphs[BUCKETS];
};

static FT_Face open_face(CTUI_WM_RASTER *raster, const char *file, int index) {
  for (int i = 0; i < raster->face_count; i++) {
    if (raster->faces[i].index == index &&
        strcmp(raster->faces[i].file, file) == 0) {
      return raster->faces[i].face;
    }
  }

  if (raster->face_count == MAX_FACES) {
    return NULL;
  }

  FT_Face face;
  if (FT_New_Face(raster->ft, file, index, &face) != 0) {
    return NULL;
  }

  /* bitmap-only colour fonts (Noto Color Emoji) would need scaling */
  if (!FT_IS_SCALABLE(face) ||
      FT_Set_Pixel_Sizes(face, 0, (FT_UInt)raster->px)) {
    FT_Done_Face(face);
    return NULL;
  }

  raster->faces[raster->face_count++] = (FACE){strdup(file), index, face};
  return face;
}

static FT_Face match_face(CTUI_WM_RASTER *raster, FcPattern *pattern) {
  FcChar8 *file;
  int index = 0;

  if (FcPatternGetString(pattern, FC_FILE, 0, &file) != FcResultMatch) {
    return NULL;
  }

  FcPatternGetInteger(pattern, FC_INDEX, 0, &index);
  return open_face(raster, (const char *)file, index);
}

/* the face that has `codepoint`: the font asked for, else the first fallback */
static FT_Face face_for(CTUI_WM_RASTER *raster, uint32_t codepoint,
                        FT_UInt *glyph_index) {
  if ((*glyph_index = FT_Get_Char_Index(raster->faces[0].face, codepoint))) {
    return raster->faces[0].face;
  }

  if (!raster->fallback) {
    FcResult res;
    raster->fallback = FcFontSort(NULL, raster->pattern, FcTrue, NULL, &res);

    if (!raster->fallback) {
      return NULL;
    }
  }

  for (int i = 0; i < raster->fallback->nfont; i++) {
    FcCharSet *charset;
    if (FcPatternGetCharSet(raster->fallback->fonts[i], FC_CHARSET, 0,
                            &charset) != FcResultMatch ||
        !FcCharSetHasChar(charset, codepoint)) {
      continue;
    }

    FT_Face face = match_face(raster, raster->fallback->fonts[i]);
    if (face && (*glyph_index = FT_Get_Char_Index(face, codepoint))) {
      return face;
    }
  }

  return NULL;
}

static GLYPH *glyph(CTUI_WM_RASTER *raster, uint32_t codepoint) {
  GLYPH **slot = &raster->glyphs[codepoint % BUCKETS];
  for (GLYPH *glyph = *slot; glyph; glyph = glyph->next) {
    if (glyph->cp == codepoint) {
      return glyph;
    }
  }

  GLYPH *glyph = calloc(1, sizeof *glyph);
  if (!glyph) {
    return NULL;
  }

  glyph->cp = codepoint;
  glyph->next = *slot;
  *slot = glyph;
  FT_UInt glyph_index;
  FT_Face face = face_for(raster, codepoint, &glyph_index);

  if (!face || FT_Load_Glyph(face, glyph_index, FT_LOAD_TARGET_LIGHT) ||
      FT_Render_Glyph(face->glyph, FT_RENDER_MODE_LIGHT)) {
    return glyph;
  }

  FT_Bitmap *bitmap = &face->glyph->bitmap;
  glyph->found = 1;
  glyph->advance = (int)(face->glyph->advance.x >> 6);

  if (bitmap->pixel_mode != FT_PIXEL_MODE_GRAY || !bitmap->width ||
      !bitmap->rows) {
    return glyph;
  }

  glyph->w = (int)bitmap->width;
  glyph->h = (int)bitmap->rows;
  glyph->left = face->glyph->bitmap_left;
  glyph->top = face->glyph->bitmap_top;
  glyph->alpha = malloc((size_t)glyph->w * (size_t)glyph->h);

  if (!glyph->alpha) {
    return glyph;
  }

  for (int y = 0; y < glyph->h; y++) {
    memcpy(glyph->alpha + (size_t)y * (size_t)glyph->w,
           bitmap->buffer + (ptrdiff_t)y * bitmap->pitch, (size_t)glyph->w);
  }

  return glyph;
}

int ctui_wm_raster_coverage(CTUI_WM_RASTER *raster, uint32_t codepoint,
                            unsigned char *cov, int w, int h, int base) {
  memset(cov, 0, (size_t)w * (size_t)h);
  GLYPH *glyph_at = glyph(raster, codepoint);

  if (!glyph_at || !glyph_at->found) {
    return -1;
  }

  int x0 = (w - glyph_at->advance) / 2 + glyph_at->left;
  int y0 = base - glyph_at->top;

  for (int y = 0; glyph_at->alpha && y < glyph_at->h; y++) {
    int py = y0 + y;
    if (py < 0 || py >= h) {
      continue;
    }

    for (int x = 0; x < glyph_at->w; x++) {
      int px = x0 + x;
      if (px >= 0 && px < w) {
        cov[(size_t)py * (size_t)w + (size_t)px] =
            glyph_at->alpha[(size_t)y * (size_t)glyph_at->w + (size_t)x];
      }
    }
  }

  return 0;
}

/* family through fontconfig with weight and slant: the match, NULL */
static FcPattern *styled_match(const char *family, int weight, int slant) {
  FcPattern *pattern = FcNameParse((const FcChar8 *)family);
  if (!pattern) {
    return NULL;
  }

  FcPatternDel(pattern, FC_WEIGHT);
  FcPatternDel(pattern, FC_SLANT);
  FcPatternAddInteger(pattern, FC_WEIGHT, weight);
  FcPatternAddInteger(pattern, FC_SLANT, slant);
  FcConfigSubstitute(NULL, pattern, FcMatchPattern);
  FcDefaultSubstitute(pattern);
  FcResult res;
  FcPattern *best = FcFontMatch(NULL, pattern, &res);

  FcPatternDestroy(pattern);
  return best;
}

int ctui_wm_raster_face_file(const char *family, int bold, int italic,
                             char *path, size_t cap) {
  if (!FcInit()) {
    return -1;
  }

  family = family ? family : "monospace";
  FcPattern *reg = styled_match(family, FC_WEIGHT_REGULAR, FC_SLANT_ROMAN);
  FcPattern *best =
      styled_match(family, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR,
                   italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
  FcChar8 *rfam = NULL;
  FcChar8 *fam = NULL;
  FcChar8 *file = NULL;
  int weight = 0;
  int slant = 0;
  int index = 0;
  FcBool emb = FcFalse;
  FcBool var = FcFalse;
  int ok = reg && best &&
           FcPatternGetString(reg, FC_FAMILY, 0, &rfam) == FcResultMatch &&
           FcPatternGetString(best, FC_FAMILY, 0, &fam) == FcResultMatch &&
           strcmp((const char *)rfam, (const char *)fam) == 0 &&
           FcPatternGetString(best, FC_FILE, 0, &file) == FcResultMatch &&
           FcPatternGetInteger(best, FC_WEIGHT, 0, &weight) == FcResultMatch &&
           FcPatternGetInteger(best, FC_SLANT, 0, &slant) == FcResultMatch;

  if (ok) {
    FcPatternGetInteger(best, FC_INDEX, 0, &index);
    FcPatternGetBool(best, FC_EMBOLDEN, 0, &emb);
    FcPatternGetBool(best, FC_VARIABLE, 0, &var);
  }

  ok = ok && index == 0 && !emb && !var &&
       (bold ? weight >= FC_WEIGHT_DEMIBOLD : weight < FC_WEIGHT_DEMIBOLD) &&
       (italic ? slant != FC_SLANT_ROMAN : slant == FC_SLANT_ROMAN) &&
       strlen((const char *)file) < cap;
  if (ok) {
    snprintf(path, cap, "%s", (const char *)file);
  }

  if (reg) {
    FcPatternDestroy(reg);
  }

  if (best) {
    FcPatternDestroy(best);
  }

  return ok ? 0 : -1;
}

CTUI_WM_RASTER *ctui_wm_raster_open(const char *family, double px) {
  CTUI_WM_RASTER *raster = calloc(1, sizeof *raster);
  if (!raster || FT_Init_FreeType(&raster->ft) != 0 || !FcInit()) {
    ctui_log(E_ERR, "[CTUI_WM:RASTER] - freetype/fontconfig won't start\n");
    free(raster);
    return NULL;
  }

  raster->px = px < 4 ? 4 : (int)lround(px);
  raster->pattern =
      FcNameParse((const FcChar8 *)(family ? family : "monospace"));
  FcPatternAddDouble(raster->pattern, FC_PIXEL_SIZE, raster->px);
  FcConfigSubstitute(NULL, raster->pattern, FcMatchPattern);
  FcDefaultSubstitute(raster->pattern);
  FcResult res;
  FcPattern *best = FcFontMatch(NULL, raster->pattern, &res);
  FT_Face face = best ? match_face(raster, best) : NULL;

  if (!face) {
    ctui_logf(E_ERR, "[CTUI_WM:RASTER] - no font for \"%s\"\n",
              family ? family : "monospace");
    if (best) {
      FcPatternDestroy(best);
    }

    ctui_wm_raster_free(raster);
    return NULL;
  }

  FcChar8 *name = NULL;
  FcPatternGetString(best, FC_FULLNAME, 0, &name);
  raster->baseline = (int)((face->size->metrics.ascender + 63) >> 6);
  raster->cell_h =
      raster->baseline + (int)((-face->size->metrics.descender + 63) >> 6);
  raster->cell_w = FT_Load_Char(face, 'M', FT_LOAD_DEFAULT) == 0
                       ? (int)((face->glyph->advance.x + 32) >> 6)
                       : raster->px / 2;

  if (raster->cell_w < 1) {
    raster->cell_w = 1;
  }

  ctui_logf(E_INF, "[CTUI_WM:RASTER] - %s at %d px: cells %dx%d @ tick %d\n",
            name ? (const char *)name : "?", raster->px, raster->cell_w,
            raster->cell_h, ctui_tick_advance());
  FcPatternDestroy(best);
  return raster;
}

void ctui_wm_raster_free(CTUI_WM_RASTER *raster) {
  if (!raster) {
    return;
  }

  for (int i = 0; i < BUCKETS; i++) {
    for (GLYPH *glyph = raster->glyphs[i], *next; glyph; glyph = next) {
      next = glyph->next;
      free(glyph->alpha);
      free(glyph);
    }
  }

  for (int i = 0; i < raster->face_count; i++) {
    FT_Done_Face(raster->faces[i].face);
    free(raster->faces[i].file);
  }

  if (raster->fallback) {
    FcFontSetDestroy(raster->fallback);
  }

  if (raster->pattern) {
    FcPatternDestroy(raster->pattern);
  }

  FT_Done_FreeType(raster->ft);
  free(raster);
}

void ctui_wm_raster_cell(const CTUI_WM_RASTER *raster, int *w, int *h) {
  *w = raster->cell_w;
  *h = raster->cell_h;
}

/* --- drawing --- */

void ctui_wm_raster_fill(uint32_t *pixels, int stride, int width, int height,
                         int x, int y, int w, int h, uint32_t rgb) {
  int x1 = x + w > width ? width : x + w;
  int y1 = y + h > height ? height : y + h;

  for (int j = y < 0 ? 0 : y; j < y1; j++) {
    uint32_t *row = pixels + (size_t)j * (size_t)stride;
    for (int i = x < 0 ? 0 : x; i < x1; i++) {
      row[i] = rgb;
    }
  }
}

static uint32_t mix(uint32_t bg, uint32_t fg, unsigned a) {
  uint32_t out = 0;
  for (int shown_h = 0; shown_h <= 16; shown_h += 8) {
    unsigned b = bg >> shown_h & 0xff;
    unsigned fg_part = fg >> shown_h & 0xff;

    out |= (uint32_t)((b * (255 - a) + fg_part * a + 127) / 255) << shown_h;
  }

  return out;
}

typedef struct {
  uint32_t *pixels;
  int stride, width, height;
} TARGET;

/* U+2580-U+259F as rectangles in eighths of the cell (x0, y0, x1, y1), or
 * a shade: 1 if `codepoint` is one */
static int block(const TARGET *target, uint32_t codepoint, int x, int y, int w,
                 int h, uint32_t fg, uint32_t bg) {
  if (codepoint < 0x2580 || codepoint > 0x259f) {
    return 0;
  }

  int rects[4][4];
  int count = 0;
  unsigned shade = 0;

  if (codepoint == 0x2580) {
    memcpy(rects[count++], (int[4]){0, 0, 8, 4}, sizeof rects[0]);
  }

  else if (codepoint <= 0x2588) {
    memcpy(rects[count++], (int[4]){0, 8 - (int)(codepoint - 0x2580), 8, 8},
           sizeof rects[0]);
  }

  else if (codepoint <= 0x258f) {
    memcpy(rects[count++], (int[4]){0, 0, 8 - (int)(codepoint - 0x2588), 8},
           sizeof rects[0]);
  }

  else if (codepoint == 0x2590) {
    memcpy(rects[count++], (int[4]){4, 0, 8, 8}, sizeof rects[0]);
  }

  else if (codepoint <= 0x2593) {
    shade = 64 * (codepoint - 0x2590);
  }

  else if (codepoint == 0x2594) {
    memcpy(rects[count++], (int[4]){0, 0, 8, 1}, sizeof rects[0]);
  }

  else if (codepoint == 0x2595) {
    memcpy(rects[count++], (int[4]){7, 0, 8, 8}, sizeof rects[0]);
  }

  else {
    /* quadrants, bits: upper left, upper right, lower left, lower right */
    static const unsigned char QUADRANTS[10] = {4, 8,  1, 13, 9,
                                                7, 11, 2, 6,  14};
    static const int QUAD_RECTS[4][4] = {
        {0, 0, 4, 4}, {4, 0, 8, 4}, {0, 4, 4, 8}, {4, 4, 8, 8}};

    for (int bit_at = 0; bit_at < 4; bit_at++) {
      if (QUADRANTS[codepoint - 0x2596] & 1 << bit_at) {
        memcpy(rects[count++], QUAD_RECTS[bit_at], sizeof rects[0]);
      }
    }
  }

  ctui_wm_raster_fill(target->pixels, target->stride, target->width,
                      target->height, x, y, w, h,
                      shade ? mix(bg, fg, shade) : bg);
  for (int i = 0; i < count; i++) {
    int x0 = x + w * rects[i][0] / 8;
    int y0 = y + h * rects[i][1] / 8;
    int x1 = x + w * rects[i][2] / 8;
    int y1 = y + h * rects[i][3] / 8;

    ctui_wm_raster_fill(target->pixels, target->stride, target->width,
                        target->height, x0, y0, x1 - x0, y1 - y0, fg);
  }

  return 1;
}

/* one cell (w: one or two cells wide) */
static void draw_cell(CTUI_WM_RASTER *raster, const TARGET *target,
                      const CTUI_CELL *cell, const CTUI_WM_PALETTE *palette,
                      int x, int y, int w) {
  uint32_t fg = ctui_wm_palette_fg(palette, cell);
  uint32_t bg = ctui_wm_palette_bg(palette, cell);
  int h = raster->cell_h;

  if (block(target, cell->ch, x, y, w, h, fg, bg)) {
    return;
  }

  ctui_wm_raster_fill(target->pixels, target->stride, target->width,
                      target->height, x, y, w, h, bg);
  GLYPH *glyph_at = cell->ch > ' ' ? glyph(raster, cell->ch) : NULL;

  if (!glyph_at || !glyph_at->alpha) {
    return;
  }

  /* a wide glyph narrower than its two cells (an icon) sits centred */
  int grid_x =
      x + glyph_at->left +
      (w > raster->cell_w && glyph_at->advance < w ? (w - glyph_at->advance) / 2
                                                   : 0);
  int glyph_y = y + raster->baseline - glyph_at->top;

  for (int j = 0; j < glyph_at->h; j++) {
    int py = glyph_y + j;
    if (py < y || py >= y + h || py < 0 || py >= target->height) {
      continue;
    }

    uint32_t *row = target->pixels + (size_t)py * (size_t)target->stride;
    const unsigned char *alpha_row =
        glyph_at->alpha + (size_t)j * (size_t)glyph_at->w;

    for (int i = 0; i < glyph_at->w; i++) {
      int px = grid_x + i;
      if (alpha_row[i] && px >= x && px < x + w && px >= 0 &&
          px < target->width) {
        row[px] = alpha_row[i] == 255 ? fg : mix(row[px], fg, alpha_row[i]);
      }
    }
  }
}

static int same(const CTUI_CELL *a, const CTUI_CELL *b) {
  return memcmp(a, b, sizeof *a) == 0;
}

void ctui_wm_raster_draw(CTUI_WM_RASTER *raster, const CTUI_SCREEN *screen,
                         CTUI_CELL *shown, const CTUI_WM_PALETTE *palette,
                         uint32_t *pixels, int stride, int width, int height,
                         int ox, int oy) {
  TARGET target = {pixels, stride, width, height};
  int drawn = 0;

  for (int row = 0; row < screen->rows; row++) {
    for (int col = 0; col < screen->cols; col++) {
      size_t at = (size_t)row * (size_t)screen->cols + (size_t)col;
      const CTUI_CELL *cell = &screen->cells[at];
      int wide = col + 1 < screen->cols && cell[1].ch == CTUI_CELL_CONT;
      int dirty = !shown || !same(cell, &shown[at]) ||
                  (wide && !same(&cell[1], &shown[at + 1]));

      if (cell->ch == CTUI_CELL_CONT || !dirty) {
        continue;
      }

      draw_cell(raster, &target, cell, palette, ox + col * raster->cell_w,
                oy + row * raster->cell_h, raster->cell_w * (wide ? 2 : 1));
      drawn++;
    }
  }

  if (shown) {
    memcpy(shown, screen->cells,
           (size_t)screen->rows * (size_t)screen->cols * sizeof *shown);
  }

  ctui_logf(E_DBG, "[CTUI_WM:RASTER] - %d cells drawn @ tick %d\n", drawn,
            ctui_tick_advance());
}
