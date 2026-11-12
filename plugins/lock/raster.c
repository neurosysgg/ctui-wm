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

void ctui_wm_palette_default(CTUI_WM_PALETTE *p) {
  static const int STEPS[6] = {0, 95, 135, 175, 215, 255};
  p->fg = 0xdddddd;
  p->bg = 0x000000;
  memcpy(p->color, KITTY_16, sizeof KITTY_16);
  for (int i = 0; i < 216; i++) {
    p->color[16 + i] = (uint32_t)STEPS[i / 36] << 16 |
                       (uint32_t)STEPS[i / 6 % 6] << 8 | (uint32_t)STEPS[i % 6];
  }
  for (int i = 0; i < 24; i++) {
    uint32_t v = (uint32_t)(8 + 10 * i);
    p->color[232 + i] = v << 16 | v << 8 | v;
  }
}

int ctui_wm_palette_parse(CTUI_WM_PALETTE *p, const char *text) {
  int n = 0;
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
        p->fg = rgb, n++;
      } else if (strcmp(name, "background") == 0) {
        p->bg = rgb, n++;
      } else if (sscanf(name, "color%d", &idx) == 1 && idx >= 0 && idx < 256) {
        p->color[idx] = rgb, n++;
      }
    }
    line = end ? end + 1 : NULL;
  }
  return n;
}

int ctui_wm_palette_from_kitty(CTUI_WM_PALETTE *p) {
  char pattern[4096 + 32];
  snprintf(pattern, sizeof pattern, "%s/host-*.sock", ctui_wm_runtime_dir());
  glob_t g;
  if (glob(pattern, 0, NULL, &g) != 0) {
    return -1;
  }
  int rc = -1;
  for (size_t i = 0; i < g.gl_pathc && rc != 0; i++) {
    CTUI_WM_KITTY k = {0};
    if (strlen(g.gl_pathv[i]) >= sizeof k.path) {
      continue;
    }
    snprintf(k.path, sizeof k.path, "%s", g.gl_pathv[i]);
    CTUI_JSON *data = NULL;
    if (ctui_wm_kitty_call(&k, "get-colors", NULL, &data) == 0 && data &&
        data->type == CTUI_JSON_STRING &&
        ctui_wm_palette_parse(p, data->string) > 0) {
      ctui_logf(E_INF, "[CTUI_WM:RASTER] - colours from %s @ tick %d\n", k.path,
                ctui_tick_advance());
      rc = 0;
    }
    ctui_json_free(data);
  }
  globfree(&g);
  return rc;
}

static uint32_t basic(const CTUI_WM_PALETTE *pal, unsigned char idx,
                      uint32_t dflt) {
  return idx == CTUI_COLOR_DEFAULT ? dflt : pal->color[(idx - 1) & 0xff];
}

uint32_t ctui_wm_palette_fg(const CTUI_WM_PALETTE *pal, const CTUI_CELL *c) {
  switch (c->color_mode) {
  case CTUI_COLOR_MODE_256:
    return pal->color[c->fg];
  case CTUI_COLOR_MODE_RGB:
  case CTUI_COLOR_MODE_RGB_FG:
    return (uint32_t)c->fg_r << 16 | (uint32_t)c->fg_g << 8 | c->fg_b;
  default:
    return basic(pal, c->fg, pal->fg);
  }
}

uint32_t ctui_wm_palette_bg(const CTUI_WM_PALETTE *pal, const CTUI_CELL *c) {
  switch (c->color_mode) {
  case CTUI_COLOR_MODE_256:
    return pal->color[c->bg];
  case CTUI_COLOR_MODE_RGB:
    return (uint32_t)c->bg_r << 16 | (uint32_t)c->bg_g << 8 | c->bg_b;
  default:
    return basic(pal, c->bg, pal->bg);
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
  } else if (xdg) {
    snprintf(path, sizeof path, "%s/kitty/kitty.conf", xdg);
  } else if (home) {
    snprintf(path, sizeof path, "%s/.config/kitty/kitty.conf", home);
  } else {
    return;
  }
  FILE *f = fopen(path, "r");
  if (!f) {
    return;
  }
  char line[512];
  while (fgets(line, sizeof line, f)) {
    char *v = line + strspn(line, " \t");
    v[strcspn(v, "\r\n")] = '\0';
    if (strncmp(v, "font_size", 9) == 0 && (v[9] == ' ' || v[9] == '\t')) {
      double s = atof(v + 9);
      if (s > 0) {
        *size = s;
      }
      continue;
    }
    if (strncmp(v, "font_family", 11) != 0 || (v[11] != ' ' && v[11] != '\t')) {
      continue;
    }
    v += 11 + strspn(v + 11, " \t");
    /* `family="Name" style=...` (kitty 0.36+) or the bare name */
    if (strncmp(v, "family=", 7) == 0) {
      v += 7;
      char quote = *v == '"' || *v == '\'' ? *v++ : ' ';
      v[strcspn(v, quote == ' ' ? " \t" : (char[]){quote, 0})] = '\0';
    }
    if (*v && strcmp(v, "auto") != 0) {
      snprintf(family, cap, "%s", v);
    }
  }
  fclose(f);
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

static FT_Face open_face(CTUI_WM_RASTER *r, const char *file, int index) {
  for (int i = 0; i < r->face_count; i++) {
    if (r->faces[i].index == index && strcmp(r->faces[i].file, file) == 0) {
      return r->faces[i].face;
    }
  }
  if (r->face_count == MAX_FACES) {
    return NULL;
  }
  FT_Face face;
  if (FT_New_Face(r->ft, file, index, &face) != 0) {
    return NULL;
  }
  /* bitmap-only colour fonts (Noto Color Emoji) would need scaling */
  if (!FT_IS_SCALABLE(face) || FT_Set_Pixel_Sizes(face, 0, (FT_UInt)r->px)) {
    FT_Done_Face(face);
    return NULL;
  }
  r->faces[r->face_count++] = (FACE){strdup(file), index, face};
  return face;
}

static FT_Face match_face(CTUI_WM_RASTER *r, FcPattern *p) {
  FcChar8 *file;
  int index = 0;
  if (FcPatternGetString(p, FC_FILE, 0, &file) != FcResultMatch) {
    return NULL;
  }
  FcPatternGetInteger(p, FC_INDEX, 0, &index);
  return open_face(r, (const char *)file, index);
}

/* the face that has cp: the font asked for, else the first fallback */
static FT_Face face_for(CTUI_WM_RASTER *r, uint32_t cp, FT_UInt *gi) {
  if ((*gi = FT_Get_Char_Index(r->faces[0].face, cp))) {
    return r->faces[0].face;
  }
  if (!r->fallback) {
    FcResult res;
    r->fallback = FcFontSort(NULL, r->pattern, FcTrue, NULL, &res);
    if (!r->fallback) {
      return NULL;
    }
  }
  for (int i = 0; i < r->fallback->nfont; i++) {
    FcCharSet *cs;
    if (FcPatternGetCharSet(r->fallback->fonts[i], FC_CHARSET, 0, &cs) !=
            FcResultMatch ||
        !FcCharSetHasChar(cs, cp)) {
      continue;
    }
    FT_Face face = match_face(r, r->fallback->fonts[i]);
    if (face && (*gi = FT_Get_Char_Index(face, cp))) {
      return face;
    }
  }
  return NULL;
}

static GLYPH *glyph(CTUI_WM_RASTER *r, uint32_t cp) {
  GLYPH **slot = &r->glyphs[cp % BUCKETS];
  for (GLYPH *g = *slot; g; g = g->next) {
    if (g->cp == cp) {
      return g;
    }
  }
  GLYPH *g = calloc(1, sizeof *g);
  if (!g) {
    return NULL;
  }
  g->cp = cp;
  g->next = *slot;
  *slot = g;
  FT_UInt gi;
  FT_Face face = face_for(r, cp, &gi);
  if (!face || FT_Load_Glyph(face, gi, FT_LOAD_TARGET_LIGHT) ||
      FT_Render_Glyph(face->glyph, FT_RENDER_MODE_LIGHT)) {
    return g;
  }
  FT_Bitmap *bm = &face->glyph->bitmap;
  g->found = 1;
  g->advance = (int)(face->glyph->advance.x >> 6);
  if (bm->pixel_mode != FT_PIXEL_MODE_GRAY || !bm->width || !bm->rows) {
    return g;
  }
  g->w = (int)bm->width;
  g->h = (int)bm->rows;
  g->left = face->glyph->bitmap_left;
  g->top = face->glyph->bitmap_top;
  g->alpha = malloc((size_t)g->w * (size_t)g->h);
  if (!g->alpha) {
    return g;
  }
  for (int y = 0; y < g->h; y++) {
    memcpy(g->alpha + (size_t)y * (size_t)g->w,
           bm->buffer + (ptrdiff_t)y * bm->pitch, (size_t)g->w);
  }
  return g;
}

int ctui_wm_raster_coverage(CTUI_WM_RASTER *r, uint32_t cp, unsigned char *cov,
                            int w, int h, int base) {
  memset(cov, 0, (size_t)w * (size_t)h);
  GLYPH *g = glyph(r, cp);
  if (!g || !g->found) {
    return -1;
  }
  int x0 = (w - g->advance) / 2 + g->left, y0 = base - g->top;
  for (int y = 0; g->alpha && y < g->h; y++) {
    int py = y0 + y;
    if (py < 0 || py >= h) {
      continue;
    }
    for (int x = 0; x < g->w; x++) {
      int px = x0 + x;
      if (px >= 0 && px < w) {
        cov[(size_t)py * (size_t)w + (size_t)px] =
            g->alpha[(size_t)y * (size_t)g->w + (size_t)x];
      }
    }
  }
  return 0;
}

/* family through fontconfig with weight and slant: the match, NULL */
static FcPattern *styled_match(const char *family, int weight, int slant) {
  FcPattern *p = FcNameParse((const FcChar8 *)family);
  if (!p) {
    return NULL;
  }
  FcPatternDel(p, FC_WEIGHT);
  FcPatternDel(p, FC_SLANT);
  FcPatternAddInteger(p, FC_WEIGHT, weight);
  FcPatternAddInteger(p, FC_SLANT, slant);
  FcConfigSubstitute(NULL, p, FcMatchPattern);
  FcDefaultSubstitute(p);
  FcResult res;
  FcPattern *best = FcFontMatch(NULL, p, &res);
  FcPatternDestroy(p);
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
  FcChar8 *rfam = NULL, *fam = NULL, *file = NULL;
  int weight = 0, slant = 0, index = 0;
  FcBool emb = FcFalse, var = FcFalse;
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
  CTUI_WM_RASTER *r = calloc(1, sizeof *r);
  if (!r || FT_Init_FreeType(&r->ft) != 0 || !FcInit()) {
    ctui_log(E_ERR, "[CTUI_WM:RASTER] - freetype/fontconfig won't start\n");
    free(r);
    return NULL;
  }
  r->px = px < 4 ? 4 : (int)lround(px);
  r->pattern = FcNameParse((const FcChar8 *)(family ? family : "monospace"));
  FcPatternAddDouble(r->pattern, FC_PIXEL_SIZE, r->px);
  FcConfigSubstitute(NULL, r->pattern, FcMatchPattern);
  FcDefaultSubstitute(r->pattern);
  FcResult res;
  FcPattern *best = FcFontMatch(NULL, r->pattern, &res);
  FT_Face face = best ? match_face(r, best) : NULL;
  if (!face) {
    ctui_logf(E_ERR, "[CTUI_WM:RASTER] - no font for \"%s\"\n",
              family ? family : "monospace");
    if (best) {
      FcPatternDestroy(best);
    }
    ctui_wm_raster_free(r);
    return NULL;
  }
  FcChar8 *name = NULL;
  FcPatternGetString(best, FC_FULLNAME, 0, &name);
  r->baseline = (int)((face->size->metrics.ascender + 63) >> 6);
  r->cell_h = r->baseline + (int)((-face->size->metrics.descender + 63) >> 6);
  r->cell_w = FT_Load_Char(face, 'M', FT_LOAD_DEFAULT) == 0
                  ? (int)((face->glyph->advance.x + 32) >> 6)
                  : r->px / 2;
  if (r->cell_w < 1) {
    r->cell_w = 1;
  }
  ctui_logf(E_INF, "[CTUI_WM:RASTER] - %s at %d px: cells %dx%d @ tick %d\n",
            name ? (const char *)name : "?", r->px, r->cell_w, r->cell_h,
            ctui_tick_advance());
  FcPatternDestroy(best);
  return r;
}

void ctui_wm_raster_free(CTUI_WM_RASTER *r) {
  if (!r) {
    return;
  }
  for (int i = 0; i < BUCKETS; i++) {
    for (GLYPH *g = r->glyphs[i], *next; g; g = next) {
      next = g->next;
      free(g->alpha);
      free(g);
    }
  }
  for (int i = 0; i < r->face_count; i++) {
    FT_Done_Face(r->faces[i].face);
    free(r->faces[i].file);
  }
  if (r->fallback) {
    FcFontSetDestroy(r->fallback);
  }
  if (r->pattern) {
    FcPatternDestroy(r->pattern);
  }
  FT_Done_FreeType(r->ft);
  free(r);
}

void ctui_wm_raster_cell(const CTUI_WM_RASTER *r, int *w, int *h) {
  *w = r->cell_w;
  *h = r->cell_h;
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
  for (int sh = 0; sh <= 16; sh += 8) {
    unsigned b = bg >> sh & 0xff, f = fg >> sh & 0xff;
    out |= (uint32_t)((b * (255 - a) + f * a + 127) / 255) << sh;
  }
  return out;
}

typedef struct {
  uint32_t *pixels;
  int stride, width, height;
} TARGET;

/* U+2580-U+259F as rectangles in eighths of the cell (x0, y0, x1, y1), or
 * a shade: 1 if cp is one */
static int block(const TARGET *t, uint32_t cp, int x, int y, int w, int h,
                 uint32_t fg, uint32_t bg) {
  if (cp < 0x2580 || cp > 0x259f) {
    return 0;
  }
  int rects[4][4], n = 0;
  unsigned shade = 0;
  if (cp == 0x2580) {
    memcpy(rects[n++], (int[4]){0, 0, 8, 4}, sizeof rects[0]);
  } else if (cp <= 0x2588) {
    memcpy(rects[n++], (int[4]){0, 8 - (int)(cp - 0x2580), 8, 8},
           sizeof rects[0]);
  } else if (cp <= 0x258f) {
    memcpy(rects[n++], (int[4]){0, 0, 8 - (int)(cp - 0x2588), 8},
           sizeof rects[0]);
  } else if (cp == 0x2590) {
    memcpy(rects[n++], (int[4]){4, 0, 8, 8}, sizeof rects[0]);
  } else if (cp <= 0x2593) {
    shade = 64 * (cp - 0x2590);
  } else if (cp == 0x2594) {
    memcpy(rects[n++], (int[4]){0, 0, 8, 1}, sizeof rects[0]);
  } else if (cp == 0x2595) {
    memcpy(rects[n++], (int[4]){7, 0, 8, 8}, sizeof rects[0]);
  } else {
    /* quadrants, bits: upper left, upper right, lower left, lower right */
    static const unsigned char Q[10] = {4, 8, 1, 13, 9, 7, 11, 2, 6, 14};
    static const int QR[4][4] = {
        {0, 0, 4, 4}, {4, 0, 8, 4}, {0, 4, 4, 8}, {4, 4, 8, 8}};
    for (int b = 0; b < 4; b++) {
      if (Q[cp - 0x2596] & 1 << b) {
        memcpy(rects[n++], QR[b], sizeof rects[0]);
      }
    }
  }
  ctui_wm_raster_fill(t->pixels, t->stride, t->width, t->height, x, y, w, h,
                      shade ? mix(bg, fg, shade) : bg);
  for (int i = 0; i < n; i++) {
    int x0 = x + w * rects[i][0] / 8, y0 = y + h * rects[i][1] / 8;
    int x1 = x + w * rects[i][2] / 8, y1 = y + h * rects[i][3] / 8;
    ctui_wm_raster_fill(t->pixels, t->stride, t->width, t->height, x0, y0,
                        x1 - x0, y1 - y0, fg);
  }
  return 1;
}

/* one cell (w: one or two cells wide) */
static void draw_cell(CTUI_WM_RASTER *r, const TARGET *t, const CTUI_CELL *c,
                      const CTUI_WM_PALETTE *pal, int x, int y, int w) {
  uint32_t fg = ctui_wm_palette_fg(pal, c), bg = ctui_wm_palette_bg(pal, c);
  int h = r->cell_h;
  if (block(t, c->ch, x, y, w, h, fg, bg)) {
    return;
  }
  ctui_wm_raster_fill(t->pixels, t->stride, t->width, t->height, x, y, w, h,
                      bg);
  GLYPH *g = c->ch > ' ' ? glyph(r, c->ch) : NULL;
  if (!g || !g->alpha) {
    return;
  }
  /* a wide glyph narrower than its two cells (an icon) sits centred */
  int gx = x + g->left +
           (w > r->cell_w && g->advance < w ? (w - g->advance) / 2 : 0);
  int gy = y + r->baseline - g->top;
  for (int j = 0; j < g->h; j++) {
    int py = gy + j;
    if (py < y || py >= y + h || py < 0 || py >= t->height) {
      continue;
    }
    uint32_t *row = t->pixels + (size_t)py * (size_t)t->stride;
    const unsigned char *a = g->alpha + (size_t)j * (size_t)g->w;
    for (int i = 0; i < g->w; i++) {
      int px = gx + i;
      if (a[i] && px >= x && px < x + w && px >= 0 && px < t->width) {
        row[px] = a[i] == 255 ? fg : mix(row[px], fg, a[i]);
      }
    }
  }
}

static int same(const CTUI_CELL *a, const CTUI_CELL *b) {
  return memcmp(a, b, sizeof *a) == 0;
}

void ctui_wm_raster_draw(CTUI_WM_RASTER *r, const CTUI_SCREEN *s,
                         CTUI_CELL *shown, const CTUI_WM_PALETTE *pal,
                         uint32_t *pixels, int stride, int width, int height,
                         int ox, int oy) {
  TARGET t = {pixels, stride, width, height};
  int drawn = 0;
  for (int row = 0; row < s->rows; row++) {
    for (int col = 0; col < s->cols; col++) {
      size_t at = (size_t)row * (size_t)s->cols + (size_t)col;
      const CTUI_CELL *c = &s->cells[at];
      int wide = col + 1 < s->cols && c[1].ch == CTUI_CELL_CONT;
      int dirty = !shown || !same(c, &shown[at]) ||
                  (wide && !same(&c[1], &shown[at + 1]));
      if (c->ch == CTUI_CELL_CONT || !dirty) {
        continue;
      }
      draw_cell(r, &t, c, pal, ox + col * r->cell_w, oy + row * r->cell_h,
                r->cell_w * (wide ? 2 : 1));
      drawn++;
    }
  }
  if (shown) {
    memcpy(shown, s->cells, (size_t)s->rows * (size_t)s->cols * sizeof *shown);
  }
  ctui_logf(E_DBG, "[CTUI_WM:RASTER] - %d cells drawn @ tick %d\n", drawn,
            ctui_tick_advance());
}
