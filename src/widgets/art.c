/* mkdir()'s mode is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/art.h"

#include "base/spawn.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* art image ids count up from here; icons count up from 1 */
#define CTUI_WM_ART_FIRST_ID 0xA70000u

/* --- ANSI text art --- */

typedef enum { ART_DEFAULT, ART_BASIC, ART_RGB } ART_KIND;

typedef struct {
  ART_KIND kind;
  unsigned char basic; /* CTUI_COLOR_* for ART_BASIC */
  unsigned char r, g, b;
} ART_COLOR;

/* xterm's defaults for the 16 ANSI colors */
static const unsigned char g_ansi16[16][3] = {
    {0x00, 0x00, 0x00}, {0xcd, 0x00, 0x00}, {0x00, 0xcd, 0x00},
    {0xcd, 0xcd, 0x00}, {0x00, 0x00, 0xee}, {0xcd, 0x00, 0xcd},
    {0x00, 0xcd, 0xcd}, {0xe5, 0xe5, 0xe5}, {0x7f, 0x7f, 0x7f},
    {0xff, 0x00, 0x00}, {0x00, 0xff, 0x00}, {0xff, 0xff, 0x00},
    {0x5c, 0x5c, 0xff}, {0xff, 0x00, 0xff}, {0x00, 0xff, 0xff},
    {0xff, 0xff, 0xff}};

static ART_COLOR rgb_color(int r, int g, int b) {
  return (ART_COLOR){.kind = ART_RGB,
                     .r = (unsigned char)r,
                     .g = (unsigned char)g,
                     .b = (unsigned char)b};
}

/* one of the 256 xterm colors: 0-7 stay basic (the terminal's theme) */
static ART_COLOR indexed_color(int i) {
  if (i < 8) {
    return (ART_COLOR){.kind = ART_BASIC,
                       .basic = (unsigned char)(CTUI_COLOR_BLACK + i)};
  }

  if (i < 16) {
    return rgb_color(g_ansi16[i][0], g_ansi16[i][1], g_ansi16[i][2]);
  }

  if (i < 232) {
    static const int level[6] = {0, 95, 135, 175, 215, 255};
    i -= 16;
    return rgb_color(level[i / 36], level[i / 6 % 6], level[i % 6]);
  }

  int value = 8 + 10 * (i - 232);
  return rgb_color(value, value, value);
}

/* ch in the colors fg/bg, the art's own colors standing in for defaults */
static CTUI_CELL make_cell(const CTUI_WM_ART *art, uint32_t ch, ART_COLOR fg,
                           ART_COLOR bg) {
  if (fg.kind == ART_DEFAULT) {
    fg = (ART_COLOR){.kind = ART_BASIC, .basic = art->fg};
  }

  if (bg.kind == ART_DEFAULT) {
    bg = (ART_COLOR){.kind = ART_BASIC, .basic = art->bg};
  }

  if (bg.kind == ART_RGB) {
    /* an RGB cell has no "default" fg: fall back to xterm's white */
    if (fg.kind == ART_BASIC) {
      int i = fg.basic == CTUI_COLOR_DEFAULT ? 7 : fg.basic - CTUI_COLOR_BLACK;
      fg = rgb_color(g_ansi16[i][0], g_ansi16[i][1], g_ansi16[i][2]);
    }

    return (CTUI_CELL){.ch = ch,
                       .color_mode = CTUI_COLOR_MODE_RGB,
                       .fg_r = fg.r,
                       .fg_g = fg.g,
                       .fg_b = fg.b,
                       .bg_r = bg.r,
                       .bg_g = bg.g,
                       .bg_b = bg.b};
  }

  if (fg.kind == ART_RGB) {
    return (CTUI_CELL){.ch = ch,
                       .color_mode = CTUI_COLOR_MODE_RGB_FG,
                       .fg_r = fg.r,
                       .fg_g = fg.g,
                       .fg_b = fg.b,
                       .bg = bg.basic};
  }

  return (CTUI_CELL){.ch = ch,
                     .color_mode = CTUI_COLOR_MODE_BASIC,
                     .fg = fg.basic,
                     .bg = bg.basic};
}

/* applies an SGR parameter list ("38;2;1;2;3") to fg/bg */
static void apply_sgr(const char *cur, size_t len, ART_COLOR *fg,
                      ART_COLOR *bg) {
  int codes[32];
  int count = 0;

  codes[0] = 0;
  for (size_t i = 0; i < len && count < 32; i++) {
    if (cur[i] == ';' || cur[i] == ':') {
      if (++count < 32) {
        codes[count] = 0;
      }
    }

    else if (cur[i] >= '0' && cur[i] <= '9' && codes[count] < 100000) {
      codes[count] =
          codes[count] * 10 + (cur[i] - '0'); /* past 255 it means nothing */
    }
  }

  if (count < 32) {
    count++;
  }

  for (int i = 0; i < count; i++) {
    int code = codes[i];
    ART_COLOR *dst =
        (code >= 40 && code <= 49) || (code >= 100 && code <= 107) ? bg : fg;

    if (code == 0) {
      *fg = *bg = (ART_COLOR){.kind = ART_DEFAULT};
    }

    else if (code == 39 || code == 49) {
      *dst = (ART_COLOR){.kind = ART_DEFAULT};
    }

    else if ((code >= 30 && code <= 37) || (code >= 40 && code <= 47)) {
      *dst = indexed_color(code % 10);
    }

    else if ((code >= 90 && code <= 97) || (code >= 100 && code <= 107)) {
      *dst = indexed_color(8 + code % 10);
    }

    else if ((code == 38 || code == 48) && i + 2 < count && codes[i + 1] == 5) {
      *dst = indexed_color(codes[i + 2] & 0xff);
      i += 2;
    }

    else if ((code == 38 || code == 48) && i + 4 < count && codes[i + 1] == 2) {
      *dst = rgb_color(codes[i + 2] & 0xff, codes[i + 3] & 0xff,
                       codes[i + 4] & 0xff);
      i += 4;
    }
  }
}

/* how many bytes the escape sequence at `text` (text[0] == ESC) spans; an SGR
 * one is applied to fg/bg on the way */
static size_t skip_escape(const char *text, ART_COLOR *fg, ART_COLOR *bg) {
  if (text[1] == '[') {
    size_t i = 2;
    while (text[i] && !(text[i] >= 0x40 && text[i] <= 0x7e)) {
      i++;
    }

    if (!text[i]) {
      return i;
    }

    if (text[i] == 'm') {
      apply_sgr(text + 2, i - 2, fg, bg);
    }

    return i + 1;
  }

  if (text[1] == ']' || text[1] == 'P' || text[1] == '_') {
    /* OSC/DCS/APC: up to BEL or ST */
    size_t i = 2;
    while (text[i] && text[i] != '\a' &&
           !(text[i] == 0x1b && text[i + 1] == '\\')) {
      i++;
    }

    return text[i] == '\a' ? i + 1 : text[i] ? i + 2 : i;
  }

  /* ESC, intermediates (ESC ( B picks a charset), a final byte */
  size_t i = 1;
  while (text[i] >= 0x20 && text[i] <= 0x2f) {
    i++;
  }

  return text[i] ? i + 1 : i;
}

typedef struct {
  CTUI_CELL *cells;
  int len, cap;
} ART_LINE;

static void line_push(ART_LINE *line, CTUI_CELL cell) {
  if (line->len == line->cap) {
    line->cap = line->cap ? line->cap * 2 : 64;
    line->cells = realloc(line->cells, (size_t)line->cap * sizeof *line->cells);
  }

  line->cells[line->len++] = cell;
}

void ctui_wm_art_parse(CTUI_WM_ART *art, const char *text) {
  ART_LINE *lines = NULL;
  int count = 0;
  int cap = 0;
  ART_COLOR fg = {.kind = ART_DEFAULT};
  ART_COLOR bg = {.kind = ART_DEFAULT};
  const char *str = text;

  while (*str || count == 0) {
    if (count == cap) {
      cap = cap ? cap * 2 : 32;
      lines = realloc(lines, (size_t)cap * sizeof *lines);
    }

    ART_LINE *line = &lines[count++];
    *line = (ART_LINE){0};

    while (*str && *str != '\n') {
      if (*str == 0x1b) {
        str += skip_escape(str, &fg, &bg);
        continue;
      }

      /* one glyph (grapheme cluster: a flag, é as e + U+0301) per cell */
      uint32_t first;
      uint32_t codepoint;
      int w;

      ctui_utf8_decode(str, &first);
      str += ctui_utf8_cluster(str, (size_t)-1, &codepoint, &w);

      if (first == '\t') {
        do {
          line_push(line, make_cell(art, ' ', fg, bg));
        } while (line->len % 8);

        continue;
      }

      if (first < 0x20 || first == 0x7f || (first >= 0x80 && first < 0xa0)) {
        continue;
      }

      if (w == 0) {
        continue;
      }

      line_push(line, make_cell(art, codepoint, fg, bg));
      if (w == 2) {
        line_push(line, make_cell(art, CTUI_CELL_CONT, fg, bg));
      }
    }

    if (*str == '\n') {
      str++;
    }
  }

  /* a trailing newline doesn't start another row */
  if (count > 1 && lines[count - 1].len == 0 && str > text && str[-1] == '\n') {
    count--;
  }

  free(art->cells);
  art->rows = count;
  art->cols = 0;

  for (int i = 0; i < count; i++) {
    if (lines[i].len > art->cols) {
      art->cols = lines[i].len;
    }
  }

  art->cells = malloc((size_t)(art->rows * art->cols + 1) * sizeof *art->cells);
  CTUI_CELL blank = make_cell(art, ' ', (ART_COLOR){.kind = ART_DEFAULT},
                              (ART_COLOR){.kind = ART_DEFAULT});

  for (int r = 0; r < count; r++) {
    for (int c = 0; c < art->cols; c++) {
      art->cells[r * art->cols + c] =
          c < lines[r].len ? lines[r].cells[c] : blank;
    }

    free(lines[r].cells);
  }

  free(lines);
  ctui_logf(E_INF, "[CTUI_WM:ART] - parsed %dx%d text art @ tick %d\n",
            art->cols, art->rows, ctui_tick_advance());
}

/* --- image art --- */

static int is_png(const char *path) {
  static const unsigned char magic[8] = {0x89, 'P',  'N',  'G',
                                         '\r', '\n', 0x1a, '\n'};
  unsigned char head[8];
  FILE *file = fopen(path, "rb");

  if (!file) {
    return 0;
  }

  size_t got = fread(head, 1, sizeof head, file);
  fclose(file);
  return got == sizeof head && memcmp(head, magic, sizeof magic) == 0;
}

/* mkdir -p */
static void make_dirs(const char *dir) {
  char buf[4096];
  snprintf(buf, sizeof buf, "%s", dir);

  for (char *cur = buf + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(buf, 0755);
      *cur = '/';
    }
  }

  mkdir(buf, 0755);
}

int ctui_wm_art_png(const char *path, const char *cache_dir, char *out,
                    size_t cap, char *err, size_t err_cap) {
  struct stat src;
  if (stat(path, &src) != 0) {
    snprintf(err, err_cap, "art: %s: %s", path, strerror(errno));
    return -1;
  }

  if (is_png(path)) {
    snprintf(out, cap, "%s", path);
    return 0;
  }

  /* FNV-1a of the path names the conversion */
  uint64_t h = 0xcbf29ce484222325ull;
  for (const char *cur = path; *cur; cur++) {
    h = (h ^ (unsigned char)*cur) * 0x100000001b3ull;
  }

  snprintf(out, cap, "%s/%016llx.png", cache_dir, (unsigned long long)h);
  struct stat png;

  if (stat(out, &png) == 0 && png.st_mtime >= src.st_mtime) {
    return 0;
  }

  make_dirs(cache_dir);
  char tmp[4200];
  char in[4200];

  snprintf(tmp, sizeof tmp, "png:%s.tmp", out);
  /* [0]: the first frame of a GIF, the first page of a PDF. A relative
   * path gets "./": ImageMagick would take a leading "-" for an option
   * and "msl:..." or "text:..." for a coder */
  snprintf(in, sizeof in, "%s%s[0]", path[0] == '/' ? "" : "./", path);
  ctui_logf(E_INF, "[CTUI_WM:ART] - converting %s @ tick %d\n", path,
            ctui_tick_advance());
  int rc = ctui_wm_spawn_run(
      (const char *[]){"magick", in, "-auto-orient", tmp, NULL}, -1);

  if (rc != 0) {
    snprintf(err, err_cap, "art: %s: %s", path,
             rc < 0 && errno == ENOENT
                 ? "not a PNG, and ImageMagick (magick) isn't installed"
                 : "ImageMagick couldn't convert it");
    unlink(tmp + 4);
    return -1;
  }

  if (rename(tmp + 4, out) != 0) {
    snprintf(err, err_cap, "art: %s: %s", out, strerror(errno));
    return -1;
  }

  return 0;
}

unsigned int ctui_wm_art_next_id(void) {
  /* kitty's image ids are the terminal's: the process's to hand out */
  static unsigned int next = CTUI_WM_ART_FIRST_ID;
  return next++;
}

/* --- render --- */

static void put_cell(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                     const CTUI_CELL *cell) {
  switch (cell->color_mode) {
  case CTUI_COLOR_MODE_RGB:
    ctui_widget_putc_rgb(self, comp, row, col, cell->ch, cell->fg_r, cell->fg_g,
                         cell->fg_b, cell->bg_r, cell->bg_g, cell->bg_b);
    break;
  case CTUI_COLOR_MODE_RGB_FG:
    ctui_widget_putc_rgb_fg(self, comp, row, col, cell->ch, cell->fg_r,
                            cell->fg_g, cell->fg_b, cell->bg);
    break;
  default:
    ctui_widget_putc(self, comp, row, col, cell->ch, cell->fg, cell->bg);
  }
}

void ctui_wm_art_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_ART *art = self->widget_data;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, r, c, ' ', art->fg, art->bg);
    }
  }

  if (art->png) {
    if (!art->image_id || self->w < 1 || self->h < 1) {
      return;
    }

    int rows =
        self->h < CTUI_GFX_KITTY_MAX_ROWS ? self->h : CTUI_GFX_KITTY_MAX_ROWS;
    if (art->placed_cols != self->w || art->placed_rows != rows) {
      ctui_gfx_kitty_place_file(art->image_id, art->png, self->w, rows);
      art->placed_cols = self->w;
      art->placed_rows = rows;
    }

    ctui_widget_put_kitty_placeholder(self, comp, 0, 0, art->image_id, self->w,
                                      rows, art->bg);
    return;
  }

  /* centered; a block bigger than the widget shows its middle */
  int top = (self->h - art->rows) / 2;
  int left = (self->w - art->cols) / 2;

  for (int r = 0; r < art->rows; r++) {
    int y = top + r;
    if (y < 0 || y >= self->h) {
      continue;
    }

    for (int c = 0; c < art->cols; c++) {
      int x = left + c;
      const CTUI_CELL *cell = &art->cells[r * art->cols + c];

      if (x < 0 || x >= self->w || cell->ch == CTUI_CELL_CONT) {
        continue;
      }

      put_cell(self, comp, y, x, cell);
    }
  }
}
