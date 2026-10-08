/* ctui-photo's window (photo_internal.h): the chrome's pixels under the
 * text -- painted in the look's roles (win95's silver, nt-dark's greys)
 * with ctui's paint primitives and drawn controls -- and the text over
 * them; the two kitty images committed. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include "look/control.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

CTUI_LOOK_CANVAS *g_cv;

static CTUI_GFX_KITTY_IMAGE *g_chrome_img, *g_pic_img;
static int g_chrome_w, g_chrome_h; /* the last committed chrome's size */
static PHOTO_BOX g_pic_at;         /* where the picture's image was put */
static int g_pic_shown;

const unsigned char *ctui_wm_photo_role(int role) {
  return g_look.color[role >= 0 && role < CTUI_LOOK_ROLES ? role : 0];
}

void ctui_wm_photo_text(CTUI_COMPOSITOR *comp, int row, int col, const char *s,
                        int max_cols, int role, int attr) {
  if (!s || max_cols <= 0) {
    return;
  }
  const unsigned char *c = ctui_wm_photo_role(role);
  CTUI_CELL cell = {.color_mode = CTUI_COLOR_MODE_RGB_FG,
                    .fg_r = c[0],
                    .fg_g = c[1],
                    .fg_b = c[2],
                    .attr = (unsigned char)attr};
  ctui_widget_puts_cut_cell(&g_root, comp, row, col, s, max_cols, &cell);
}

void ctui_wm_photo_blank(CTUI_COMPOSITOR *comp, const PHOTO_BOX *b) {
  CTUI_CELL cell = {0};
  for (int r = 0; r < b->rows; r++) {
    for (int c = 0; c < b->cols; c++) {
      ctui_widget_putc_cell(&g_root, comp, b->row + r, b->col + c, ' ', &cell);
    }
  }
}

/* --- painting helpers --- */

static void rect(int x, int y, int w, int h, int role) {
  ctui_look_paint_rect(g_cv, x, y, w, h, ctui_wm_photo_role(role));
}

static void rect_rgb(int x, int y, int w, int h, const unsigned char rgb[3]) {
  ctui_look_paint_rect(g_cv, x, y, w, h, rgb);
}

/* the box's pixels */
static void bpx(const PHOTO_BOX *b, int *x, int *y, int *w, int *h) {
  *x = b->col * g_cw;
  *y = b->row * g_ch;
  *w = b->cols * g_cw;
  *h = b->rows * g_ch;
}

/* clears to transparent (the picture under it shows) */
static void clear(int x, int y, int w, int h) {
  for (int r = y < 0 ? 0 : y; r < y + h && r < g_cv->h; r++) {
    int x0 = x < 0 ? 0 : x, x1 = x + w > g_cv->w ? g_cv->w : x + w;
    if (x1 > x0) {
      memset(g_cv->px + ((size_t)r * (size_t)g_cv->w + (size_t)x0) * 4, 0,
             (size_t)(x1 - x0) * 4);
    }
  }
}

void ctui_wm_photo_ctl(const CTUI_LOOK_CONTROL *c, int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) {
    return;
  }
  unsigned char *tmp = malloc((size_t)w * (size_t)h * 4);
  if (!tmp) {
    return;
  }
  ctui_look_control_paint(c, &g_look, tmp, w, h);
  for (int r = 0; r < h; r++) {
    int yy = y + r;
    if (yy < 0 || yy >= g_cv->h) {
      continue;
    }
    for (int k = 0; k < w; k++) {
      int xx = x + k;
      const unsigned char *s = tmp + ((size_t)r * (size_t)w + (size_t)k) * 4;
      if (xx < 0 || xx >= g_cv->w || s[3] == 0) {
        continue;
      }
      unsigned char *d =
          g_cv->px + ((size_t)yy * (size_t)g_cv->w + (size_t)xx) * 4;
      if (s[3] == 255) {
        memcpy(d, s, 4);
      } else {
        for (int ch = 0; ch < 3; ch++) {
          d[ch] = (unsigned char)((s[ch] * s[3] + d[ch] * (255 - s[3])) / 255);
        }
        d[3] = d[3] > s[3] ? d[3] : s[3];
      }
    }
  }
  free(tmp);
}

void ctui_wm_photo_panel(const PHOTO_BOX *b, int sunken) {
  int x, y, w, h;
  bpx(b, &x, &y, &w, &h);
  ctui_look_paint_box(g_cv, x, y, w, h, &g_look,
                      sunken ? CTUI_LOOK_PAINT_SUNKEN : CTUI_LOOK_PAINT_RAISED,
                      g_look.bevel > 0 ? g_look.bevel : 1, 0,
                      ctui_wm_photo_role(CTUI_LOOK_FACE));
}

/* 98's title bar: the accent fading towards a lighter one */
void ctui_wm_photo_titlebar(const PHOTO_BOX *b, int active) {
  int x, y, w, h;
  bpx(b, &x, &y, &w, &h);
  h = g_ch;
  const unsigned char *a =
      ctui_wm_photo_role(active ? CTUI_LOOK_ACCENT : CTUI_LOOK_SHADOW);
  const unsigned char *hi = ctui_wm_photo_role(CTUI_LOOK_HIGHLIGHT);
  for (int k = 0; k < w; k++) {
    double t = w > 1 ? (double)k / (w - 1) * 0.55 : 0;
    unsigned char c[3];
    for (int ch = 0; ch < 3; ch++) {
      c[ch] = (unsigned char)lround(a[ch] + (hi[ch] - a[ch]) * t);
    }
    rect_rgb(x + k, y + 1, 1, h - 2, c);
  }
}

/* --- the menu bar --- */

int ctui_wm_photo_title_col(int i, int *w) {
  int col = 1;
  for (int k = 0; k < CTUI_WM_PHOTO_MENUS; k++) {
    char t[32];
    int letter;
    ctui_wm_photo_menus_label(ctui_wm_photo_menu_title(k), t, sizeof t,
                              &letter);
    int tw = (int)strlen(t) + 2;
    if (k == i) {
      *w = tw;
      return col;
    }
    col += tw;
  }
  *w = 0;
  return col;
}

/* text with its '&' letter underlined */
static void label_text(CTUI_COMPOSITOR *comp, int row, int col,
                       const char *label, int max, int role) {
  char t[96];
  int letter;
  ctui_wm_photo_menus_label(label, t, sizeof t, &letter);
  ctui_wm_photo_text(comp, row, col, t, max, role, 0);
  if (letter >= 0 && letter < max) {
    /* the letter again, underlined (ASCII letters: one byte each) */
    char one[8] = {0};
    int c = 0;
    for (const char *s = t; *s; s++) {
      if (((unsigned char)*s & 0xc0) == 0x80) {
        continue;
      }
      if (c == letter) {
        size_t n = 1;
        while (s[n] && ((unsigned char)s[n] & 0xc0) == 0x80) {
          n++;
        }
        memcpy(one, s, n < 7 ? n : 7);
        break;
      }
      c++;
    }
    ctui_wm_photo_text(comp, row, col + letter, one, 1, role,
                       CTUI_ATTR_UNDERLINE);
  }
}

static void menubar_paint(void) {
  if (g_menus.open >= 0) {
    int w, col = ctui_wm_photo_title_col(g_menus.open, &w);
    rect(col * g_cw, 0, w * g_cw, g_ch, CTUI_LOOK_ACCENT);
  }
}

static void menubar_text(CTUI_COMPOSITOR *comp) {
  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    int w, col = ctui_wm_photo_title_col(i, &w);
    label_text(comp, 0, col + 1, ctui_wm_photo_menu_title(i), w - 1,
               i == g_menus.open ? CTUI_LOOK_ACCENT_TEXT : CTUI_LOOK_TEXT);
  }
}

/* --- drop-downs --- */

int ctui_wm_photo_menu_box(int k, PHOTO_BOX *b) {
  CTUI_WM_PHOTO_MLIST *l = ctui_wm_photo_menus_level(&g_menus, k);
  if (!l) {
    return 0;
  }
  int w = ctui_wm_photo_menus_cols(l), h = l->n + 2;
  int col, row;
  if (k == 0) {
    int tw;
    col = ctui_wm_photo_title_col(g_menus.open, &tw);
    row = 1;
  } else {
    PHOTO_BOX up;
    if (!ctui_wm_photo_menu_box(k - 1, &up)) {
      return 0;
    }
    col = up.col + up.cols - 1;
    if (col + w > g_cols) {
      col = up.col - w + 1;
    }
    row = up.row + 1 + g_menus.cur[k - 1] - 1;
  }
  if (h > g_rows - 1) {
    h = g_rows - 1;
  }
  if (row + h > g_rows) {
    row = g_rows - h;
  }
  if (col + w > g_cols) {
    col = g_cols - w;
  }
  *b = (PHOTO_BOX){col < 0 ? 0 : col, row < 1 ? 1 : row, w, h};
  return 1;
}

void ctui_wm_photo_menus_paint(void) {
  for (int k = 0; k < g_menus.depth; k++) {
    PHOTO_BOX b;
    CTUI_WM_PHOTO_MLIST *l = ctui_wm_photo_menus_level(&g_menus, k);
    if (!l || !ctui_wm_photo_menu_box(k, &b)) {
      continue;
    }
    int x, y, w, h;
    bpx(&b, &x, &y, &w, &h);
    ctui_look_paint_box(g_cv, x, y, w, h, &g_look, CTUI_LOOK_PAINT_RAISED, 2, 0,
                        ctui_wm_photo_role(CTUI_LOOK_FACE));
    for (int i = 0; i < l->n && i < b.rows - 2; i++) {
      int iy = y + (i + 1) * g_ch;
      if (l->items[i].flags & CTUI_WM_PHOTO_ITEM_SEP) {
        rect(x + 3, iy + g_ch / 2 - 1, w - 6, 1, CTUI_LOOK_SHADOW);
        rect(x + 3, iy + g_ch / 2, w - 6, 1, CTUI_LOOK_HIGHLIGHT);
      } else if (i == g_menus.cur[k]) {
        rect(x + 3, iy, w - 6, g_ch, CTUI_LOOK_ACCENT);
      }
    }
  }
}

void ctui_wm_photo_menus_text(CTUI_COMPOSITOR *comp) {
  for (int k = 0; k < g_menus.depth; k++) {
    PHOTO_BOX b;
    CTUI_WM_PHOTO_MLIST *l = ctui_wm_photo_menus_level(&g_menus, k);
    if (!l || !ctui_wm_photo_menu_box(k, &b)) {
      continue;
    }
    ctui_wm_photo_blank(comp, &b);
    for (int i = 0; i < l->n && i < b.rows - 2; i++) {
      const CTUI_WM_PHOTO_MITEM *it = &l->items[i];
      if (it->flags & CTUI_WM_PHOTO_ITEM_SEP) {
        continue;
      }
      int row = b.row + 1 + i;
      int role = i == g_menus.cur[k]                  ? CTUI_LOOK_ACCENT_TEXT
                 : it->flags & CTUI_WM_PHOTO_ITEM_OFF ? CTUI_LOOK_DISABLED
                                                      : CTUI_LOOK_TEXT;
      if (it->flags & CTUI_WM_PHOTO_ITEM_CHECKED) {
        ctui_wm_photo_text(comp, row, b.col + 1, "\xe2\x9c\x93", 1, role, 0);
      }
      label_text(comp, row, b.col + 3, it->label, b.cols - 5, role);
      int kw = (int)strlen(it->keys);
      if (kw) {
        ctui_wm_photo_text(comp, row, b.col + b.cols - 3 - kw, it->keys, kw,
                           role, 0);
      }
      if (it->sub) {
        ctui_wm_photo_text(comp, row, b.col + b.cols - 2, "\xe2\x96\xb8", 1,
                           role, 0);
      }
    }
  }
}

/* --- the options bar --- */

/* the options bar's row i: its column and widths (0 when it doesn't fit) */
int ctui_wm_photo_options_row(int i, int *col, PHOTO_ROWFMT *f) {
  int c = 4 + 8 + 2; /* the longest a tool's name in the bar can be... */
  if ((int)strlen(g_tools[g_tool].name) > 8) {
    c = 4 + (int)strlen(g_tools[g_tool].name) + 2; /* ...or longer */
  }
  for (int k = 0; k <= i && k < g_tools[g_tool].nopt; k++) {
    const CTUI_WM_PHOTO_PARAM *p = &g_tools[g_tool].opt[k];
    int lw = (int)strlen(p->label) + 2;
    PHOTO_ROWFMT rf =
        p->kind == CTUI_WM_PHOTO_BOOL     ? (PHOTO_ROWFMT){lw + 1, 0, 0}
        : p->kind == CTUI_WM_PHOTO_CHOICE ? (PHOTO_ROWFMT){lw, 9, 3}
                                          : (PHOTO_ROWFMT){lw, 12, 8};
    if (k == i) {
      if (c + ctui_wm_photo_row_cols(&rf) > g_cols) {
        return 0;
      }
      *col = c;
      *f = rf;
      return 1;
    }
    c += ctui_wm_photo_row_cols(&rf) + 2;
  }
  return 0;
}

static void options_paint(void) {
  int x, y, w, h;
  bpx(&g_lay.options, &x, &y, &w, &h);
  ctui_look_paint_box(g_cv, x, y, w, h, &g_look, CTUI_LOOK_PAINT_RAISED, 1, 0,
                      NULL);
  const CTUI_LOOK_MASK *m = ctui_wm_photo_icon(g_tool);
  if (m) {
    ctui_look_paint_mask(g_cv, g_cw, y + 1, 2 * g_cw, g_ch - 2, m, &g_look, 0);
  }
  for (int i = 0; i < g_tools[g_tool].nopt; i++) {
    int col;
    PHOTO_ROWFMT f;
    if (ctui_wm_photo_options_row(i, &col, &f)) {
      ctui_wm_photo_row_paint(&g_tools[g_tool].opt[i], g_lay.options.row, col,
                              &f, 0);
    }
  }
}

static void options_text(CTUI_COMPOSITOR *comp) {
  ctui_wm_photo_text(comp, g_lay.options.row, 4,
                     g_tool == PHOTO_TOOL_TONE ? ctui_wm_photo_tone_name()
                                               : g_tools[g_tool].name,
                     g_cols - 4, CTUI_LOOK_TEXT, CTUI_ATTR_BOLD);
  for (int i = 0; i < g_tools[g_tool].nopt; i++) {
    int col;
    PHOTO_ROWFMT f;
    if (ctui_wm_photo_options_row(i, &col, &f)) {
      ctui_wm_photo_row_text(comp, &g_tools[g_tool].opt[i], g_lay.options.row,
                             col, &f, 0, NULL);
    }
  }
}

/* --- the toolbox --- */

/* tool i's cells */
PHOTO_BOX ctui_wm_photo_tool_box(int i) {
  return (PHOTO_BOX){1 + (i % 2) * 2, g_lay.tools.row + 1 + i / 2, 2, 1};
}

static void swatch_px(int which, int *x, int *y, int *s) {
  int bx, by, bw, bh;
  bpx(&g_lay.swatch, &bx, &by, &bw, &bh);
  int side = (bw < bh ? bw : bh) * 2 / 3;
  *s = side;
  *x = which ? bx + bw - side - 1 : bx + 1;
  *y = which ? by + bh - side - 1 : by + 1;
}

/* 0 fg, 1 bg, 2 swap, 3 default: which part of the swatches px is on, -1 */
int ctui_wm_photo_swatch_at(int px, int py) {
  if (!ctui_wm_photo_in(&g_lay.swatch, px, py)) {
    return -1;
  }
  int x, y, s;
  swatch_px(0, &x, &y, &s);
  if (px >= x && px < x + s && py >= y && py < y + s) {
    return 0;
  }
  swatch_px(1, &x, &y, &s);
  if (px >= x && px < x + s && py >= y && py < y + s) {
    return 1;
  }
  int bx, by, bw, bh;
  bpx(&g_lay.swatch, &bx, &by, &bw, &bh);
  return px > bx + bw / 2 && py < by + bh / 2 ? 2 : 3;
}

static void toolbox_paint(void) {
  ctui_wm_photo_panel(&g_lay.tools, 0);
  /* its little caption strip */
  PHOTO_BOX strip = {0, g_lay.tools.row, g_lay.tools.cols, 1};
  int x, y, w, h;
  bpx(&strip, &x, &y, &w, &h);
  rect(x + 3, y + 3, w - 6, h / 3, CTUI_LOOK_ACCENT);
  for (int i = 0; i < PHOTO_TOOLS; i++) {
    PHOTO_BOX b = ctui_wm_photo_tool_box(i);
    bpx(&b, &x, &y, &w, &h);
    if (i == (int)g_tool) {
      ctui_look_paint_box(g_cv, x, y, w, h, &g_look, CTUI_LOOK_PAINT_SUNKEN, 1,
                          0, ctui_wm_photo_role(CTUI_LOOK_LIGHT));
    }
    const CTUI_LOOK_MASK *m = ctui_wm_photo_icon(i);
    if (m) {
      ctui_look_paint_mask(g_cv, x + 1, y + 1, w - 2, h - 2, m, &g_look, 0);
    }
  }
  /* the colours: background behind, foreground in front */
  int sx, sy, s;
  swatch_px(1, &sx, &sy, &s);
  ctui_look_paint_box(g_cv, sx, sy, s, s, &g_look, CTUI_LOOK_PAINT_RAISED, 1, 1,
                      g_bg);
  swatch_px(0, &sx, &sy, &s);
  ctui_look_paint_box(g_cv, sx, sy, s, s, &g_look, CTUI_LOOK_PAINT_RAISED, 1, 1,
                      g_fg);
  bpx(&g_lay.swatch, &x, &y, &w, &h);
  ctui_look_paint_mask(g_cv, x + w - 9, y, 9, 9, ctui_wm_photo_icon_swap(),
                       &g_look, 0);
  /* the default colours' little black-over-white */
  static const unsigned char WHITE[3] = {255, 255, 255}, BLACK[3] = {0, 0, 0};
  ctui_look_paint_box(g_cv, x + 3, y + h - 7, 5, 5, &g_look,
                      CTUI_LOOK_PAINT_FLAT, 0, 1, WHITE);
  ctui_look_paint_box(g_cv, x + 1, y + h - 9, 5, 5, &g_look,
                      CTUI_LOOK_PAINT_FLAT, 0, 1, BLACK);
}

/* --- the document's window --- */

static void doc_paint(void) {
  int x, y, w, h;
  bpx(&g_lay.doc, &x, &y, &w, &h);
  if (!g_have_doc) {
    /* the empty workspace: Photoshop's grey */
    ctui_look_paint_box(g_cv, x, y, w, h, &g_look, CTUI_LOOK_PAINT_SUNKEN, 1, 0,
                        ctui_wm_photo_role(CTUI_LOOK_SHADOW));
    return;
  }
  rect(x, y, w, g_ch, CTUI_LOOK_FACE);
  ctui_wm_photo_titlebar(&g_lay.title, 1);
  int cx, cy, cw, ch;
  bpx(&g_lay.canvas, &cx, &cy, &cw, &ch);
  clear(cx, cy, cw, ch);
  /* scroll bars: where the view is over the picture */
  double vw = g_view.vw / g_view.zoom, vh = g_view.vh / g_view.zoom;
  int span_x = (int)fmin(1000, 1000 * vw / g_doc.w);
  int span_y = (int)fmin(1000, 1000 * vh / g_doc.h);
  int first_x = (int)fmax(0, 1000 * (g_view.cx - vw / 2) / g_doc.w);
  int first_y = (int)fmax(0, 1000 * (g_view.cy - vh / 2) / g_doc.h);
  CTUI_LOOK_CONTROL sv = {.kind = CTUI_LOOK_CTL_SCROLL,
                          .value = first_y,
                          .max = 1000,
                          .span = span_y < 30 ? 30 : span_y};
  int sx, sy, sw, sh;
  bpx(&g_lay.vscroll, &sx, &sy, &sw, &sh);
  ctui_wm_photo_ctl(&sv, sx, sy, sw, sh);
  CTUI_LOOK_CONTROL shc = {.kind = CTUI_LOOK_CTL_SCROLL,
                           .value = first_x,
                           .max = 1000,
                           .span = span_x < 30 ? 30 : span_x};
  bpx(&g_lay.hscroll, &sx, &sy, &sw, &sh);
  ctui_wm_photo_ctl(&shc, sx, sy + sh / 4, sw, sh - sh / 4);
  rect(sx + sw, sy, g_cw, sh, CTUI_LOOK_FACE);
}

static void doc_text(CTUI_COMPOSITOR *comp) {
  if (!g_have_doc) {
    const char *t = "File > Open (Ctrl+O) or New (Ctrl+N)";
    int col = g_lay.doc.col + (g_lay.doc.cols - (int)strlen(t)) / 2;
    ctui_wm_photo_text(comp, g_lay.doc.row + g_lay.doc.rows / 2,
                       col < g_lay.doc.col ? g_lay.doc.col : col, t,
                       g_lay.doc.cols, CTUI_LOOK_HIGHLIGHT, 0);
    return;
  }
  char t[256];
  snprintf(t, sizeof t, "%s%s @ %.4g%% (RGB)", ctui_wm_photo_name(),
           ctui_wm_photo_doc_dirty(&g_doc) ? "*" : "", g_view.zoom * 100);
  ctui_wm_photo_text(comp, g_lay.title.row, g_lay.title.col + 1, t,
                     g_lay.title.cols - 2, CTUI_LOOK_ACCENT_TEXT,
                     CTUI_ATTR_BOLD);
}

/* --- the palettes --- */

/* a palette's frame: its tab at the top-left, the face under it */
static void pal_frame(int i, const char *name) {
  const PHOTO_BOX *b = &g_lay.pal[i];
  ctui_wm_photo_panel(b, 0);
  int x, y, w, h;
  bpx(b, &x, &y, &w, &h);
  int tw = ((int)strlen(name) + 2) * g_cw;
  /* the tab: raised above a line along the rest */
  rect(x + 2, y + g_ch - 2, w - 4, 1, CTUI_LOOK_SHADOW);
  rect(x + 2, y + g_ch - 1, w - 4, 1, CTUI_LOOK_HIGHLIGHT);
  ctui_look_paint_box(g_cv, x + 2, y + 2, tw, g_ch - 2, &g_look,
                      CTUI_LOOK_PAINT_RAISED, 1, 0,
                      ctui_wm_photo_role(CTUI_LOOK_FACE));
}

static const char *PAL_NAMES[CTUI_WM_PHOTO_PALS] = {"Navigator", "Info",
                                                    "Color", "History"};

/* the Navigator's thumbnail box (px) */
static void nav_box(int *x, int *y, int *w, int *h) {
  const PHOTO_BOX *b = &g_lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR];
  *x = b->col * g_cw + g_cw;
  *y = (b->row + 1) * g_ch + g_ch / 2;
  *w = (b->cols - 2) * g_cw;
  *h = (b->rows - 3) * g_ch;
}

/* the navigator's view of the picture: its zoom, the box (px) it's in */
static void nav_view(CTUI_WM_PHOTO_VIEW *v, int *x, int *y) {
  int w, h;
  nav_box(x, y, &w, &h);
  v->vw = w;
  v->vh = h;
  ctui_wm_photo_view_fit(v, g_doc.w, g_doc.h);
  double zx = (double)w / g_doc.w, zy = (double)h / g_doc.h;
  v->zoom = zx < zy ? zx : zy;
}

/* the Navigator's zoom slider: log2 of the zoom, 3% to 3200% */
static CTUI_WM_PHOTO_PARAM nav_zoom(int *row, int *col, PHOTO_ROWFMT *f) {
  const PHOTO_BOX *b = &g_lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR];
  CTUI_WM_PHOTO_PARAM p =
      ctui_wm_photo_param_num("zoom", "", -5, 5, 0, 0.01, "");
  p.value = g_view.zoom > 0 ? log2(g_view.zoom) : 0;
  *row = b->row + b->rows - 2;
  *col = b->col + 1;
  *f = (PHOTO_ROWFMT){8, b->cols - 10, 0};
  return p;
}

/* a press or drag on the Navigator's zoom slider: 1 when it zoomed */
int ctui_wm_photo_nav_zoom_at(int px, int py, int press) {
  if (!g_have_doc || g_lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR].rows == 0) {
    return 0;
  }
  int row, col, part;
  PHOTO_ROWFMT f;
  CTUI_WM_PHOTO_PARAM p = nav_zoom(&row, &col, &f);
  if (press && (py / g_ch != row || px / g_cw < col + f.label)) {
    return 0;
  }
  ctui_wm_photo_row_mouse(&p, row, col, &f, px, 0, &part);
  ctui_wm_photo_view_zoom_at(&g_view, pow(2, p.value), g_view.vw / 2.0,
                             g_view.vh / 2.0);
  ctui_wm_photo_view_clamp(&g_view, g_doc.w, g_doc.h);
  g_fitted = 0;
  return 1;
}

/* a press in the navigator: the view centred there */
int ctui_wm_photo_nav_at(int px, int py) {
  if (!g_have_doc || g_lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR].rows == 0) {
    return 0;
  }
  CTUI_WM_PHOTO_VIEW v;
  int x, y;
  nav_view(&v, &x, &y);
  if (px < x || py < y || px >= x + v.vw || py >= y + v.vh) {
    return 0;
  }
  ctui_wm_photo_view_to_pic(&v, px - x, py - y, &g_view.cx, &g_view.cy);
  ctui_wm_photo_view_clamp(&g_view, g_doc.w, g_doc.h);
  g_fitted = 0;
  return 1;
}

static void nav_paint(void) {
  if (!g_have_doc) {
    return;
  }
  CTUI_WM_PHOTO_VIEW v;
  int x, y;
  nav_view(&v, &x, &y);
  unsigned char *tmp = malloc((size_t)v.vw * (size_t)v.vh * 4);
  if (!tmp) {
    return;
  }
  ctui_wm_photo_view_render(&v, &g_pyr, tmp, v.vw * 4,
                            ctui_wm_photo_role(CTUI_LOOK_FACE));
  for (int r = 0; r < v.vh && y + r < g_cv->h; r++) {
    memcpy(g_cv->px + ((size_t)(y + r) * (size_t)g_cv->w + (size_t)x) * 4,
           tmp + (size_t)r * (size_t)v.vw * 4, (size_t)v.vw * 4);
  }
  free(tmp);
  /* the window's part: Photoshop's red box */
  double ax, ay, bx, by;
  ctui_wm_photo_view_to_screen(&v, g_view.cx - g_view.vw / 2.0 / g_view.zoom,
                               g_view.cy - g_view.vh / 2.0 / g_view.zoom, &ax,
                               &ay);
  ctui_wm_photo_view_to_screen(&v, g_view.cx + g_view.vw / 2.0 / g_view.zoom,
                               g_view.cy + g_view.vh / 2.0 / g_view.zoom, &bx,
                               &by);
  static const unsigned char RED[3] = {230, 30, 30};
  int x0 = x + (int)fmax(0, ax), y0 = y + (int)fmax(0, ay);
  int x1 = x + (int)fmin(v.vw - 1, bx), y1 = y + (int)fmin(v.vh - 1, by);
  rect_rgb(x0, y0, x1 - x0 + 1, 1, RED);
  rect_rgb(x0, y1, x1 - x0 + 1, 1, RED);
  rect_rgb(x0, y0, 1, y1 - y0 + 1, RED);
  rect_rgb(x1, y0, 1, y1 - y0 + 1, RED);
}

/* the Color palette's rows: R, G, B of the foreground */
CTUI_WM_PHOTO_PARAM g_rgb[3];
static const PHOTO_ROWFMT RGB_FMT = {3, 20, 6};

void ctui_wm_photo_rgb_sync(void) {
  static const char *const N[3] = {"R", "G", "B"};
  for (int i = 0; i < 3; i++) {
    g_rgb[i] = ctui_wm_photo_param_num(N[i], N[i], 0, 255, 0, 1, "");
    g_rgb[i].value = g_fg[i];
  }
}

/* the Color palette's row i (cells) */
int ctui_wm_photo_rgb_row(int i, int *row, int *col, PHOTO_ROWFMT *f) {
  const PHOTO_BOX *b = &g_lay.pal[CTUI_WM_PHOTO_PAL_COLOR];
  if (b->rows < 5) {
    return 0;
  }
  *row = b->row + 1 + i;
  *col = b->col + 1;
  *f = RGB_FMT;
  f->slider = b->cols - 2 - f->label - f->value;
  return 1;
}

/* the History palette's first shown state and how many show */
int ctui_wm_photo_history_rows(int *first) {
  const PHOTO_BOX *b = &g_lay.pal[CTUI_WM_PHOTO_PAL_HISTORY];
  int rows = b->rows - 2, n = g_have_doc ? g_doc.n + 1 : 0;
  int f = 0;
  if (n > rows && rows > 0) {
    f = g_doc.at - rows / 2;
    f = f < 0 ? 0 : f > n - rows ? n - rows : f;
  }
  *first = f;
  return rows;
}

static void palettes_paint(void) {
  if (g_lay.palettes.cols == 0) {
    return;
  }
  rect(g_lay.palettes.col * g_cw, g_lay.palettes.row * g_ch,
       g_lay.palettes.cols * g_cw, g_lay.palettes.rows * g_ch, CTUI_LOOK_FACE);
  for (int i = 0; i < CTUI_WM_PHOTO_PALS; i++) {
    if (g_lay.pal[i].rows == 0) {
      continue;
    }
    pal_frame(i, PAL_NAMES[i]);
    if (i == CTUI_WM_PHOTO_PAL_NAVIGATOR) {
      nav_paint();
      if (g_have_doc) {
        int row, col;
        PHOTO_ROWFMT f;
        CTUI_WM_PHOTO_PARAM z = nav_zoom(&row, &col, &f);
        ctui_wm_photo_row_paint(&z, row, col, &f, 0);
      }
    } else if (i == CTUI_WM_PHOTO_PAL_COLOR) {
      for (int k = 0; k < 3; k++) {
        int row, col;
        PHOTO_ROWFMT f;
        if (ctui_wm_photo_rgb_row(k, &row, &col, &f)) {
          ctui_wm_photo_row_paint(&g_rgb[k], row, col, &f, 0);
        }
      }
    } else if (i == CTUI_WM_PHOTO_PAL_HISTORY && g_have_doc) {
      const PHOTO_BOX *b = &g_lay.pal[i];
      int first, rows = ctui_wm_photo_history_rows(&first);
      int x = (b->col + 1) * g_cw, w = (b->cols - 2) * g_cw;
      ctui_look_paint_box(g_cv, x - 2, (b->row + 1) * g_ch - 1, w + 4,
                          rows * g_ch + 2, &g_look, CTUI_LOOK_PAINT_SUNKEN, 1,
                          0, ctui_wm_photo_role(CTUI_LOOK_GROOVE));
      for (int r = 0; r < rows && first + r <= g_doc.n; r++) {
        if (first + r == g_doc.at) {
          rect(x, (b->row + 1 + r) * g_ch, w, g_ch, CTUI_LOOK_ACCENT);
        }
      }
    }
  }
}

static void palettes_text(CTUI_COMPOSITOR *comp) {
  if (g_lay.palettes.cols == 0) {
    return;
  }
  for (int i = 0; i < CTUI_WM_PHOTO_PALS; i++) {
    const PHOTO_BOX *b = &g_lay.pal[i];
    if (b->rows == 0) {
      continue;
    }
    ctui_wm_photo_text(comp, b->row, b->col + 1, PAL_NAMES[i], b->cols - 2,
                       CTUI_LOOK_TEXT, 0);
    char t[96];
    if (i == CTUI_WM_PHOTO_PAL_NAVIGATOR && g_have_doc) {
      snprintf(t, sizeof t, "%.4g%%", g_view.zoom * 100);
      ctui_wm_photo_text(comp, b->row + b->rows - 2, b->col + 1, t, 10,
                         CTUI_LOOK_TEXT, 0);
    } else if (i == CTUI_WM_PHOTO_PAL_INFO) {
      if (g_have_doc && g_info_x >= 0 && g_info_x < g_doc.w &&
          g_info_y < g_doc.h && g_info_y >= 0) {
        const unsigned char *p =
            g_doc.px +
            ((size_t)g_info_y * (size_t)g_doc.w + (size_t)g_info_x) * 4;
        snprintf(t, sizeof t, "R: %3d   G: %3d   B: %3d", p[0], p[1], p[2]);
        ctui_wm_photo_text(comp, b->row + 1, b->col + 1, t, b->cols - 2,
                           CTUI_LOOK_TEXT, 0);
        snprintf(t, sizeof t, "X: %5d  Y: %5d", g_info_x, g_info_y);
        ctui_wm_photo_text(comp, b->row + 2, b->col + 1, t, b->cols - 2,
                           CTUI_LOOK_TEXT, 0);
      }
      CTUI_WM_PHOTO_RECT r;
      if (g_have_doc && ctui_wm_photo_doc_sel_box(&g_doc, &r) == 0) {
        snprintf(t, sizeof t, "W: %5d  H: %5d", r.w, r.h);
        ctui_wm_photo_text(comp, b->row + 3, b->col + 1, t, b->cols - 2,
                           CTUI_LOOK_TEXT, 0);
      }
    } else if (i == CTUI_WM_PHOTO_PAL_COLOR) {
      for (int k = 0; k < 3; k++) {
        int row, col;
        PHOTO_ROWFMT f;
        if (ctui_wm_photo_rgb_row(k, &row, &col, &f)) {
          ctui_wm_photo_row_text(comp, &g_rgb[k], row, col, &f, 0, NULL);
        }
      }
    } else if (i == CTUI_WM_PHOTO_PAL_HISTORY && g_have_doc) {
      int first, rows = ctui_wm_photo_history_rows(&first);
      for (int r = 0; r < rows && first + r <= g_doc.n; r++) {
        int s = first + r;
        int role = s == g_doc.at  ? CTUI_LOOK_ACCENT_TEXT
                   : s > g_doc.at ? CTUI_LOOK_DISABLED
                                  : CTUI_LOOK_TEXT;
        ctui_wm_photo_text(comp, b->row + 1 + r, b->col + 1,
                           ctui_wm_photo_doc_state(&g_doc, s), b->cols - 2,
                           role, 0);
      }
    }
  }
}

/* --- the status bar --- */

static void status_paint(void) {
  int x, y, w, h;
  bpx(&g_lay.status, &x, &y, &w, &h);
  rect(x, y, w, h, CTUI_LOOK_FACE);
  CTUI_LOOK_CONTROL p = {.kind = CTUI_LOOK_CTL_PANEL};
  ctui_wm_photo_ctl(&p, x + 2, y + 1, 9 * g_cw - 4, h - 2);
  ctui_wm_photo_ctl(&p, x + 9 * g_cw, y + 1, 30 * g_cw - 4, h - 2);
  ctui_wm_photo_ctl(&p, x + 39 * g_cw, y + 1, w - 39 * g_cw - 2, h - 2);
}

static void status_text(CTUI_COMPOSITOR *comp) {
  int row = g_lay.status.row;
  char t[96];
  if (g_have_doc) {
    snprintf(t, sizeof t, "%.4g%%", g_view.zoom * 100);
    ctui_wm_photo_text(comp, row, 1, t, 7, CTUI_LOOK_TEXT, 0);
    double mb = (double)g_doc.w * g_doc.h * 3 / (1024.0 * 1024.0);
    snprintf(t, sizeof t, "%d x %d  Doc: %.1fM", g_doc.w, g_doc.h, mb);
    ctui_wm_photo_text(comp, row, 10, t, 28, CTUI_LOOK_TEXT, 0);
  }
  char work[64];
  int pm = __atomic_load_n(&g_progress, __ATOMIC_RELAXED);
  if (pm > 0) {
    snprintf(work, sizeof work, "Working... %d%% (Esc cancels)", pm / 10);
  } else {
    snprintf(work, sizeof work, "Working... (Esc cancels)");
  }
  const char *msg = ctui_wm_photo_busy() ? work
                    : g_status[0]        ? g_status
                                         : g_tools[g_tool].hint;
  ctui_wm_photo_text(comp, row, 40, msg, g_cols - 41, CTUI_LOOK_TEXT, 0);
}

/* --- the whole window --- */

static void paint_all(void) {
  ctui_wm_photo_menus_sync();
  rect(0, 0, g_cv->w, g_cv->h, CTUI_LOOK_FACE);
  if (ctui_wm_photo_raw_open()) {
    ctui_wm_photo_raw_paint();
    return;
  }
  menubar_paint();
  if (g_lay.options.rows) {
    options_paint();
  }
  if (g_lay.tools.cols) {
    toolbox_paint();
  }
  doc_paint();
  palettes_paint();
  status_paint();
  ctui_wm_photo_menus_paint();
  if (ctui_wm_photo_dlg_open()) {
    ctui_wm_photo_dlg_paint();
  }
}

void ctui_wm_photo_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)self;
  if (g_cw <= 0 || g_ch <= 0) {
    return;
  }
  if (ctui_wm_photo_raw_open()) {
    ctui_wm_photo_raw_text(comp);
    return;
  }
  ctui_wm_photo_menus_sync();
  menubar_text(comp);
  if (g_lay.options.rows) {
    options_text(comp);
  }
  doc_text(comp);
  palettes_text(comp);
  status_text(comp);
  ctui_wm_photo_menus_text(comp);
  if (ctui_wm_photo_dlg_open()) {
    ctui_wm_photo_dlg_text(comp);
  }
}

/* where the picture's image goes now (0: nowhere) */
static int pic_box(PHOTO_BOX *b) {
  if (ctui_wm_photo_raw_open()) {
    return ctui_wm_photo_raw_preview(b);
  }
  if (!g_have_doc || g_lay.canvas.cols <= 0 || g_lay.canvas.rows <= 0) {
    return 0;
  }
  *b = g_lay.canvas;
  return 1;
}

void ctui_wm_photo_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)self;
  (void)comp;
  if (g_cw <= 0 || g_ch <= 0) {
    return;
  }
  if (!g_chrome_img) {
    g_chrome_img = ctui_gfx_kitty_image_new(PHOTO_IMG_CHROME);
    g_pic_img = ctui_gfx_kitty_image_new(PHOTO_IMG_PIC);
  }
  int w = g_cols * g_cw, h = g_rows * g_ch;
  if (g_chrome_dirty || w != g_chrome_w || h != g_chrome_h) {
    unsigned char *px =
        g_chrome_img ? ctui_gfx_kitty_image_begin(g_chrome_img, w, h, 0) : NULL;
    if (px) {
      CTUI_LOOK_CANVAS cv = {px, w, h};
      g_cv = &cv;
      paint_all();
      g_cv = NULL;
      ctui_gfx_kitty_image_commit(g_chrome_img, 1, 1, g_cols, g_rows, -2);
      g_chrome_dirty = 0;
      g_chrome_w = w;
      g_chrome_h = h;
    }
  }
  PHOTO_BOX b;
  if (!pic_box(&b)) {
    if (g_pic_shown) {
      ctui_gfx_kitty_delete(PHOTO_IMG_PIC);
      g_pic_shown = 0;
    }
    return;
  }
  if (memcmp(&b, &g_pic_at, sizeof b) != 0) {
    g_pic_dirty = 1;
  }
  if (!g_pic_dirty && g_pic_shown) {
    return;
  }
  int pw = b.cols * g_cw, ph = b.rows * g_ch;
  unsigned char *px =
      g_pic_img ? ctui_gfx_kitty_image_begin(g_pic_img, pw, ph, 0) : NULL;
  if (!px) {
    return; /* all its buffers unread yet: the next tick tries again */
  }
  if (ctui_wm_photo_raw_open()) {
    ctui_wm_photo_raw_pic(px, pw, ph);
  } else {
    ctui_wm_photo_canvas_paint(px, pw, ph);
  }
  ctui_gfx_kitty_image_commit(g_pic_img, b.row + 1, b.col + 1, b.cols, b.rows,
                              -3); /* 1-based */
  g_pic_at = b;
  g_pic_shown = 1;
  g_pic_dirty = 0;
}

void ctui_wm_photo_images_free(void) {
  ctui_gfx_kitty_image_free(g_chrome_img);
  ctui_gfx_kitty_image_free(g_pic_img);
  g_chrome_img = g_pic_img = NULL;
}
