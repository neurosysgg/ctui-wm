#include "widgets/drawn.h"

#include "base/config.h"
#include "look/filter.h"
#include "widgets/icon.h"
#include "xdg/icons.h"
#include "xdg/png.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_cw, g_ch;
static CTUI_WM_LOOK g_look;
static int g_has_look;

/* icons this small are period art (the look's filter, a hand-made one):
 * scaled up by whole factors, not by kitty (which blurs) */
#define PIXEL_ICON 32

static int min2(int a, int b) { return a < b ? a : b; }

/* icon.h's prepare hook in a look: a small PNG at the cells' exact px,
 * nearest neighbour, centred ($XDG_RUNTIME_DIR/ctui-wm/icon-KEY.png) */
static int prepare_icon(const char *path, int cols, int rows, char *out,
                        size_t cap) {
  int sw, sh, cw, ch;
  struct stat st;
  if (ctui_wm_png_size(path, &sw, &sh) != 0 || sw > PIXEL_ICON ||
      sh > PIXEL_ICON || ctui_wm_drawn_cell_px(&cw, &ch) != 0) {
    return 0;
  }
  int w = cols * cw, h = rows * ch;
  /* its bigger sibling (icons.h) where that fills more of the cells: 16 px
   * once in 28x30, but 24 */
  char sibling[4096];
  int bw, bh, side = ctui_wm_icons_big_path(path, sw, sibling, sizeof sibling);
  if (side && sw == sh && ctui_wm_png_size(sibling, &bw, &bh) == 0 &&
      bw == side && bh == side && side <= w && side <= h &&
      min2(w / side, h / side) * side > min2(w / sw, h / sh) * sw) {
    path = sibling;
    sw = sh = side;
  }
  if (stat(path, &st) != 0) {
    return 0;
  }
  if (w / sw < 1 || h / sh < 1 || (sw == w && sh == h)) {
    return 0; /* too big for the cells, or their size already (a control) */
  }
  uint64_t k = 0xcbf29ce484222325u;
  for (const char *p = path; *p; p++) {
    k = (k ^ (unsigned char)*p) * 0x100000001b3u;
  }
  const uint64_t v[] = {(uint64_t)st.st_size, (uint64_t)st.st_mtime,
                        (uint64_t)w, (uint64_t)h};
  for (size_t i = 0; i < sizeof v / sizeof *v; i++) {
    for (int b = 0; b < 8; b++) {
      k = (k ^ ((v[i] >> (8 * b)) & 0xff)) * 0x100000001b3u;
    }
  }
  snprintf(out, cap, "%s/icon-%016" PRIx64 ".png", ctui_wm_runtime_dir(), k);
  struct stat done;
  if (stat(out, &done) == 0) {
    return 1;
  }
  unsigned char *src;
  if (ctui_wm_png_load(path, &src, &sw, &sh) != 0) {
    return 0;
  }
  unsigned char *big = malloc((size_t)w * (size_t)h * 4);
  mkdir(ctui_wm_runtime_dir(), 0700);
  int ok = ctui_wm_filter_upscale(src, sw, sh, big, w, h) == 0 &&
           ctui_wm_icons_write_png(out, big, w, h) == 0;
  free(src);
  free(big);
  return ok;
}

void ctui_wm_drawn_set_look(const CTUI_WM_LOOK *l) {
  g_has_look = l != NULL;
  if (l) {
    g_look = *l;
  }
  ctui_wm_icon_set_prepare(l ? prepare_icon : NULL);
}

const CTUI_WM_LOOK *ctui_wm_drawn_look(void) {
  return g_has_look ? &g_look : NULL;
}

int ctui_wm_drawn_on(void) { return g_has_look && ctui_wm_icon_enabled(); }

void ctui_wm_drawn_cell(int cw, int ch) {
  g_cw = cw;
  g_ch = ch;
}

int ctui_wm_drawn_cell_px(int *cw, int *ch) {
  if (g_cw > 0 && g_ch > 0) {
    *cw = g_cw;
    *ch = g_ch;
    return 0;
  }
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0 || !ws.ws_col || !ws.ws_row ||
      !ws.ws_xpixel || !ws.ws_ypixel) {
    return -1;
  }
  *cw = ws.ws_xpixel / ws.ws_col;
  *ch = ws.ws_ypixel / ws.ws_row;
  return *cw > 0 && *ch > 0 ? 0 : -1;
}

void ctui_wm_drawn_path(const CTUI_WM_CONTROL *c, const CTUI_WM_LOOK *l, int w,
                        int h, char *out, size_t cap) {
  snprintf(out, cap, "%s/look-%016" PRIx64 ".png", ctui_wm_runtime_dir(),
           ctui_wm_control_key(c, l, w, h));
}

unsigned int ctui_wm_drawn_id(const CTUI_WM_CONTROL *c, const CTUI_WM_LOOK *l,
                              int cols, int rows) {
  int cw, ch;
  if (!ctui_wm_icon_enabled() || cols <= 0 || rows <= 0 ||
      ctui_wm_drawn_cell_px(&cw, &ch) != 0) {
    return 0;
  }
  int w = cols * cw, h = rows * ch;
  char path[4096];
  ctui_wm_drawn_path(c, l, w, h, path, sizeof path);
  struct stat st;
  if (stat(path, &st) != 0) {
    mkdir(ctui_wm_runtime_dir(), 0700);
    unsigned char *rgba = malloc((size_t)w * (size_t)h * 4);
    ctui_wm_control_paint(c, l, rgba, w, h);
    int r = ctui_wm_icons_write_png(path, rgba, w, h);
    free(rgba);
    if (r != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:DRAWN] - can't write %s\n", path);
      return 0;
    }
  }
  return ctui_wm_icon_id_box(path, cols, rows);
}

void ctui_wm_drawn_put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                       int col, unsigned int id, int cols, int rows,
                       unsigned char bg) {
  if (id) {
    ctui_widget_put_kitty_placeholder(self, comp, row, col, id, cols, rows, bg);
  }
}

int ctui_wm_drawn_or_text(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                          int col, const CTUI_WM_CONTROL *c, int cols,
                          const char *text, int max_w, unsigned char fg,
                          unsigned char bg) {
  const CTUI_WM_LOOK *l = ctui_wm_drawn_look();
  unsigned int id = l && c && cols <= max_w && col + cols <= self->w
                        ? ctui_wm_drawn_id(c, l, cols, 1)
                        : 0;
  if (!id) {
    return text
               ? ctui_widget_puts_cut(self, comp, row, col, text, max_w, fg, bg)
               : 0;
  }
  ctui_wm_drawn_put(self, comp, row, col, id, cols, 1, bg);
  return cols;
}

int ctui_wm_drawn_picto(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                        int col, CTUI_WM_PICTO p, int value, int max, int off,
                        const char *glyph, int max_w, unsigned char fg,
                        unsigned char bg) {
  CTUI_WM_CONTROL c = {.kind = CTUI_WM_CTL_PICTO,
                       .picto = p,
                       .value = value,
                       .max = max,
                       .flags = off ? CTUI_WM_CTL_OFF : 0};
  return ctui_wm_drawn_or_text(self, comp, row, col, &c,
                               CTUI_WM_DRAWN_PICTO_COLS, glyph, max_w, fg, bg);
}

int ctui_wm_drawn_chip(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                       int col, CTUI_WM_GLYPH g, unsigned flags,
                       const char *text, int max_w, unsigned char fg,
                       unsigned char bg) {
  CTUI_WM_CONTROL c = {.kind = CTUI_WM_CTL_CHIP, .glyph = g, .flags = flags};
  return ctui_wm_drawn_or_text(self, comp, row, col, &c,
                               CTUI_WM_DRAWN_PICTO_COLS, text, max_w, fg, bg);
}

void ctui_wm_drawn_end_chip(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                            CTUI_WM_GLYPH g, const char *text, unsigned char fg,
                            unsigned char bg) {
  int col = self->w - CTUI_WM_DRAWN_PICTO_COLS;
  if (col < 0 || !ctui_wm_drawn_chip(self, comp, row, col, g, 0, NULL,
                                     CTUI_WM_DRAWN_PICTO_COLS, fg, bg)) {
    ctui_widget_puts_cut(self, comp, row, self->w - 1, text, 1, fg, bg);
  }
}

/* --- controls under text --- */

static unsigned int g_under_bases;

void ctui_wm_drawn_under_begin(CTUI_WM_DRAWN_UNDER *u) {
  if (!u->base) {
    u->base = ++g_under_bases << 16;
  }
  u->nnext = 0;
}

int ctui_wm_drawn_under(CTUI_WM_DRAWN_UNDER *u, const CTUI_WIDGET *self,
                        int row, int col, const CTUI_WM_CONTROL *c, int cols) {
  return ctui_wm_drawn_under_rows(u, self, row, col, c, cols, 1);
}

int ctui_wm_drawn_under_rows(CTUI_WM_DRAWN_UNDER *u, const CTUI_WIDGET *self,
                             int row, int col, const CTUI_WM_CONTROL *c,
                             int cols, int rows) {
  return ctui_wm_drawn_under_z(u, self, row, col, c, cols, rows,
                               CTUI_WM_DRAWN_UNDER_Z);
}

int ctui_wm_drawn_under_z(CTUI_WM_DRAWN_UNDER *u, const CTUI_WIDGET *self,
                          int row, int col, const CTUI_WM_CONTROL *c, int cols,
                          int rows, int z) {
  const CTUI_WM_LOOK *l = ctui_wm_drawn_look();
  if (!l || cols < 1 || rows < 1 || col < 0 || row < 0 ||
      col + cols > self->w || row + rows > self->h || u->nnext >= 0xffff) {
    return 0;
  }
  unsigned int id = ctui_wm_drawn_id(c, l, cols, rows);
  if (!id) {
    return 0;
  }
  if (u->nnext == u->cap_next) {
    int cap = u->cap_next ? u->cap_next * 2 : 16;
    CTUI_WM_DRAWN_PUT *p = realloc(u->next, (size_t)cap * sizeof *p);
    if (p == NULL) {
      return 0;
    }
    u->next = p;
    u->cap_next = cap;
  }
  u->next[u->nnext++] = (CTUI_WM_DRAWN_PUT){
      id, self->y + row + 1, self->x + col + 1, cols, rows, z};
  return 1;
}

/* placement i's id: the slot it has in the list */
static unsigned int put_id(const CTUI_WM_DRAWN_UNDER *u, int i) {
  return u->base + (unsigned)i + 1;
}

void ctui_wm_drawn_under_end(CTUI_WM_DRAWN_UNDER *u) {
  for (int i = 0; i < u->nput || i < u->nnext; i++) {
    const CTUI_WM_DRAWN_PUT *was = i < u->nput ? &u->put[i] : NULL;
    const CTUI_WM_DRAWN_PUT *now = i < u->nnext ? &u->next[i] : NULL;
    if (was && now && !memcmp(was, now, sizeof *was)) {
      continue;
    }
    /* the same pair again moves it; another image's leaves */
    if (was && (!now || was->id != now->id)) {
      ctui_gfx_kitty_unput(was->id, put_id(u, i));
    }
    if (now) {
      ctui_gfx_kitty_put(now->id, put_id(u, i), now->row, now->col, now->cols,
                         now->rows, now->z);
    }
  }
  CTUI_WM_DRAWN_PUT *t = u->put;
  int cap = u->cap_put;
  u->put = u->next;
  u->cap_put = u->cap_next;
  u->nput = u->nnext;
  u->next = t;
  u->cap_next = cap;
  u->nnext = 0;
}

void ctui_wm_drawn_under_clear(CTUI_WM_DRAWN_UNDER *u) {
  ctui_wm_drawn_under_begin(u);
  ctui_wm_drawn_under_end(u);
  free(u->put);
  free(u->next);
  unsigned int base = u->base;
  *u = (CTUI_WM_DRAWN_UNDER){.base = base};
}
