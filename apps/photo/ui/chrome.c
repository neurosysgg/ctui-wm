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

const unsigned char *ctui_wm_photo_role(PHOTO_UI *ui, int role) {
  return ui->look.color[role >= 0 && role < CTUI_LOOK_ROLES ? role : 0];
}

void ctui_wm_photo_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp, int row, int col,
                        const char *text, int max_cols, int role, int attr) {
  if (!text || max_cols <= 0) {
    return;
  }

  const unsigned char *bytes = ctui_wm_photo_role(ui, role);
  CTUI_CELL cell = {.color_mode = CTUI_COLOR_MODE_RGB_FG,
                    .fg_r = bytes[0],
                    .fg_g = bytes[1],
                    .fg_b = bytes[2],
                    .attr = (unsigned char)attr};

  ctui_widget_puts_cut_cell(&ui->root, comp, row, col, text, max_cols, &cell);
}

void ctui_wm_photo_blank(PHOTO_UI *ui, CTUI_COMPOSITOR *comp,
                         const PHOTO_BOX *box) {
  CTUI_CELL cell = {0};
  for (int r = 0; r < box->rows; r++) {
    for (int c = 0; c < box->cols; c++) {
      ctui_widget_putc_cell(&ui->root, comp, box->row + r, box->col + c, ' ',
                            &cell);
    }
  }
}

/* --- painting helpers --- */

static void rect(PHOTO_UI *ui, int x, int y, int w, int h, int role) {
  ctui_look_paint_rect(ui->cv, x, y, w, h, ctui_wm_photo_role(ui, role));
}

static void rect_rgb(PHOTO_UI *ui, int x, int y, int w, int h,
                     const unsigned char rgb[3]) {
  ctui_look_paint_rect(ui->cv, x, y, w, h, rgb);
}

/* the box's pixels */
static void bpx(PHOTO_UI *ui, const PHOTO_BOX *box, int *x, int *y, int *w,
                int *h) {
  *x = box->col * ui->cw;
  *y = box->row * ui->ch;
  *w = box->cols * ui->cw;
  *h = box->rows * ui->ch;
}

/* clears to transparent (the picture under it shows) */
static void clear(PHOTO_UI *ui, int x, int y, int w, int h) {
  for (int r = y < 0 ? 0 : y; r < y + h && r < ui->cv->h; r++) {
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w > ui->cv->w ? ui->cv->w : x + w;

    if (x1 > x0) {
      memset(ui->cv->px + ((size_t)r * (size_t)ui->cv->w + (size_t)x0) * 4, 0,
             (size_t)(x1 - x0) * 4);
    }
  }
}

void ctui_wm_photo_ctl(PHOTO_UI *ui, const CTUI_LOOK_CONTROL *control, int x,
                       int y, int w, int h) {
  if (w <= 0 || h <= 0) {
    return;
  }

  unsigned char *tmp = malloc((size_t)w * (size_t)h * 4);
  if (!tmp) {
    return;
  }

  ctui_look_control_paint(control, &ui->look, tmp, w, h);
  for (int r = 0; r < h; r++) {
    int yy = y + r;
    if (yy < 0 || yy >= ui->cv->h) {
      continue;
    }

    for (int k = 0; k < w; k++) {
      int cell_x = x + k;
      const unsigned char *bytes =
          tmp + ((size_t)r * (size_t)w + (size_t)k) * 4;

      if (cell_x < 0 || cell_x >= ui->cv->w || bytes[3] == 0) {
        continue;
      }

      unsigned char *data =
          ui->cv->px + ((size_t)yy * (size_t)ui->cv->w + (size_t)cell_x) * 4;
      if (bytes[3] == 255) {
        memcpy(data, bytes, 4);
      }

      else {
        for (int ch = 0; ch < 3; ch++) {
          data[ch] = (unsigned char)((bytes[ch] * bytes[3] +
                                      data[ch] * (255 - bytes[3])) /
                                     255);
        }

        data[3] = data[3] > bytes[3] ? data[3] : bytes[3];
      }
    }
  }

  free(tmp);
}

void ctui_wm_photo_panel(PHOTO_UI *ui, const PHOTO_BOX *box, int sunken) {
  int x;
  int y;
  int w;
  int h;
  bpx(ui, box, &x, &y, &w, &h);
  ctui_look_paint_box(ui->cv, x, y, w, h, &ui->look,
                      sunken ? CTUI_LOOK_PAINT_SUNKEN : CTUI_LOOK_PAINT_RAISED,
                      ui->look.bevel > 0 ? ui->look.bevel : 1, 0,
                      ctui_wm_photo_role(ui, CTUI_LOOK_FACE));
}

/* 98's title bar: the accent fading towards a lighter one */
void ctui_wm_photo_titlebar(PHOTO_UI *ui, const PHOTO_BOX *box, int active) {
  int x;
  int y;
  int w;
  int h;
  bpx(ui, box, &x, &y, &w, &h);
  h = ui->ch;
  const unsigned char *accent =
      ctui_wm_photo_role(ui, active ? CTUI_LOOK_ACCENT : CTUI_LOOK_SHADOW);
  const unsigned char *hi = ctui_wm_photo_role(ui, CTUI_LOOK_HIGHLIGHT);

  for (int k = 0; k < w; k++) {
    double frac = w > 1 ? (double)k / (w - 1) * 0.55 : 0;
    unsigned char bytes[3];

    for (int ch = 0; ch < 3; ch++) {
      bytes[ch] =
          (unsigned char)lround(accent[ch] + (hi[ch] - accent[ch]) * frac);
    }

    rect_rgb(ui, x + k, y + 1, 1, h - 2, bytes);
  }
}

/* --- the menu bar --- */

int ctui_wm_photo_title_col(int i, int *w) {
  int col = 1;
  for (int k = 0; k < CTUI_WM_PHOTO_MENUS; k++) {
    char text[32];
    int letter;
    ctui_wm_photo_menus_label(ctui_wm_photo_menu_title(k), text, sizeof text,
                              &letter);

    int text_w = (int)strlen(text) + 2;
    if (k == i) {
      *w = text_w;
      return col;
    }

    col += text_w;
  }

  *w = 0;
  return col;
}

/* text with its '&' letter underlined */
static void label_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp, int row, int col,
                       const char *label, int max, int role) {
  char title[96];
  int letter;
  ctui_wm_photo_menus_label(label, title, sizeof title, &letter);
  ctui_wm_photo_text(ui, comp, row, col, title, max, role, 0);

  if (letter >= 0 && letter < max) {
    /* the letter again, underlined (ASCII letters: one byte each) */
    char one[8] = {0};
    int col_at = 0;

    for (const char *text = title; *text; text++) {
      if (((unsigned char)*text & 0xc0) == 0x80) {
        continue;
      }

      if (col_at == letter) {
        size_t count = 1;
        while (text[count] && ((unsigned char)text[count] & 0xc0) == 0x80) {
          count++;
        }

        memcpy(one, text, count < 7 ? count : 7);
        break;
      }

      col_at++;
    }

    ctui_wm_photo_text(ui, comp, row, col + letter, one, 1, role,
                       CTUI_ATTR_UNDERLINE);
  }
}

static void menubar_paint(PHOTO_UI *ui) {
  if (ui->menus.open >= 0) {
    int w;
    int col = ctui_wm_photo_title_col(ui->menus.open, &w);

    rect(ui, col * ui->cw, 0, w * ui->cw, ui->ch, CTUI_LOOK_ACCENT);
  }
}

static void menubar_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp) {
  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    int w;
    int col = ctui_wm_photo_title_col(i, &w);

    label_text(ui, comp, 0, col + 1, ctui_wm_photo_menu_title(i), w - 1,
               i == ui->menus.open ? CTUI_LOOK_ACCENT_TEXT : CTUI_LOOK_TEXT);
  }
}

/* --- drop-downs --- */

int ctui_wm_photo_menu_box(PHOTO_UI *ui, int level, PHOTO_BOX *box) {
  CTUI_WM_PHOTO_MLIST *masks = ctui_wm_photo_menus_level(&ui->menus, level);
  if (!masks) {
    return 0;
  }

  int w = ctui_wm_photo_menus_cols(masks);
  int h = masks->n + 2;
  int col;
  int row;

  if (level == 0) {
    int text_w;
    col = ctui_wm_photo_title_col(ui->menus.open, &text_w);
    row = 1;
  }

  else {
    PHOTO_BOX up;
    if (!ctui_wm_photo_menu_box(ui, level - 1, &up)) {
      return 0;
    }

    col = up.col + up.cols - 1;
    if (col + w > ui->cols) {
      col = up.col - w + 1;
    }

    row = up.row + 1 + ui->menus.cur[level - 1] - 1;
  }

  if (h > ui->rows - 1) {
    h = ui->rows - 1;
  }

  if (row + h > ui->rows) {
    row = ui->rows - h;
  }

  if (col + w > ui->cols) {
    col = ui->cols - w;
  }

  *box = (PHOTO_BOX){col < 0 ? 0 : col, row < 1 ? 1 : row, w, h};
  return 1;
}

void ctui_wm_photo_menus_paint(PHOTO_UI *ui) {
  for (int k = 0; k < ui->menus.depth; k++) {
    PHOTO_BOX box;
    CTUI_WM_PHOTO_MLIST *masks = ctui_wm_photo_menus_level(&ui->menus, k);

    if (!masks || !ctui_wm_photo_menu_box(ui, k, &box)) {
      continue;
    }

    int x;
    int y;
    int w;
    int h;
    bpx(ui, &box, &x, &y, &w, &h);
    ctui_look_paint_box(ui->cv, x, y, w, h, &ui->look, CTUI_LOOK_PAINT_RAISED,
                        2, 0, ctui_wm_photo_role(ui, CTUI_LOOK_FACE));

    for (int i = 0; i < masks->n && i < box.rows - 2; i++) {
      int item_y = y + (i + 1) * ui->ch;
      if (masks->items[i].flags & CTUI_WM_PHOTO_ITEM_SEP) {
        rect(ui, x + 3, item_y + ui->ch / 2 - 1, w - 6, 1, CTUI_LOOK_SHADOW);
        rect(ui, x + 3, item_y + ui->ch / 2, w - 6, 1, CTUI_LOOK_HIGHLIGHT);
      }

      else if (i == ui->menus.cur[k]) {
        rect(ui, x + 3, item_y, w - 6, ui->ch, CTUI_LOOK_ACCENT);
      }
    }
  }
}

void ctui_wm_photo_menus_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp) {
  for (int k = 0; k < ui->menus.depth; k++) {
    PHOTO_BOX box;
    CTUI_WM_PHOTO_MLIST *masks = ctui_wm_photo_menus_level(&ui->menus, k);

    if (!masks || !ctui_wm_photo_menu_box(ui, k, &box)) {
      continue;
    }

    ctui_wm_photo_blank(ui, comp, &box);
    for (int i = 0; i < masks->n && i < box.rows - 2; i++) {
      const CTUI_WM_PHOTO_MITEM *item = &masks->items[i];
      if (item->flags & CTUI_WM_PHOTO_ITEM_SEP) {
        continue;
      }

      int row = box.row + 1 + i;
      int role = i == ui->menus.cur[k]                  ? CTUI_LOOK_ACCENT_TEXT
                 : item->flags & CTUI_WM_PHOTO_ITEM_OFF ? CTUI_LOOK_DISABLED
                                                        : CTUI_LOOK_TEXT;

      if (item->flags & CTUI_WM_PHOTO_ITEM_CHECKED) {
        ctui_wm_photo_text(ui, comp, row, box.col + 1, "\xe2\x9c\x93", 1, role,
                           0);
      }

      label_text(ui, comp, row, box.col + 3, item->label, box.cols - 5, role);
      int len = (int)strlen(item->keys);

      if (len) {
        ctui_wm_photo_text(ui, comp, row, box.col + box.cols - 3 - len,
                           item->keys, len, role, 0);
      }

      if (item->sub) {
        ctui_wm_photo_text(ui, comp, row, box.col + box.cols - 2,
                           "\xe2\x96\xb8", 1, role, 0);
      }
    }
  }
}

/* --- the options bar --- */

/* the options bar's row i: its column and widths (0 when it doesn't fit) */
int ctui_wm_photo_options_row(PHOTO_UI *ui, int i, int *col,
                              PHOTO_ROWFMT *format) {
  int col_at = 4 + 8 + 2; /* the longest a tool's name in the bar can be... */
  if ((int)strlen(ui->tools[ui->tool].name) > 8) {
    col_at = 4 + (int)strlen(ui->tools[ui->tool].name) + 2; /* ...or longer */
  }

  for (int k = 0; k <= i && k < ui->tools[ui->tool].nopt; k++) {
    const CTUI_WM_PHOTO_PARAM *param = &ui->tools[ui->tool].opt[k];
    int label_w = (int)strlen(param->label) + 2;
    PHOTO_ROWFMT rowfmt =
        param->kind == CTUI_WM_PHOTO_BOOL ? (PHOTO_ROWFMT){label_w + 1, 0, 0}
        : param->kind == CTUI_WM_PHOTO_CHOICE ? (PHOTO_ROWFMT){label_w, 9, 3}
                                              : (PHOTO_ROWFMT){label_w, 12, 8};

    if (k == i) {
      if (col_at + ctui_wm_photo_row_cols(&rowfmt) > ui->cols) {
        return 0;
      }

      *col = col_at;
      *format = rowfmt;
      return 1;
    }

    col_at += ctui_wm_photo_row_cols(&rowfmt) + 2;
  }

  return 0;
}

static void options_paint(PHOTO_UI *ui) {
  int x;
  int y;
  int w;
  int h;
  bpx(ui, &ui->lay.options, &x, &y, &w, &h);
  ctui_look_paint_box(ui->cv, x, y, w, h, &ui->look, CTUI_LOOK_PAINT_RAISED, 1,
                      0, NULL);
  const CTUI_LOOK_MASK *mask = ctui_wm_photo_icon(ui->tool);

  if (mask) {
    ctui_look_paint_mask(ui->cv, ui->cw, y + 1, 2 * ui->cw, ui->ch - 2, mask,
                         &ui->look, 0);
  }

  for (int i = 0; i < ui->tools[ui->tool].nopt; i++) {
    int col;
    PHOTO_ROWFMT format;

    if (ctui_wm_photo_options_row(ui, i, &col, &format)) {
      ctui_wm_photo_row_paint(ui, &ui->tools[ui->tool].opt[i],
                              ui->lay.options.row, col, &format, 0);
    }
  }
}

static void options_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp) {
  ctui_wm_photo_text(ui, comp, ui->lay.options.row, 4,
                     ui->tool == PHOTO_TOOL_TONE ? ctui_wm_photo_tone_name(ui)
                                                 : ui->tools[ui->tool].name,
                     ui->cols - 4, CTUI_LOOK_TEXT, CTUI_ATTR_BOLD);
  for (int i = 0; i < ui->tools[ui->tool].nopt; i++) {
    int col;
    PHOTO_ROWFMT format;

    if (ctui_wm_photo_options_row(ui, i, &col, &format)) {
      ctui_wm_photo_row_text(ui, comp, &ui->tools[ui->tool].opt[i],
                             ui->lay.options.row, col, &format, 0, NULL);
    }
  }
}

/* --- the toolbox --- */

/* tool i's cells */
PHOTO_BOX ctui_wm_photo_tool_box(PHOTO_UI *ui, int i) {
  return (PHOTO_BOX){1 + (i % 2) * 2, ui->lay.tools.row + 1 + i / 2, 2, 1};
}

static void swatch_px(PHOTO_UI *ui, int which, int *x, int *y, int *side_px) {
  int bx;
  int by;
  int box_w;
  int box_h;
  bpx(ui, &ui->lay.swatch, &bx, &by, &box_w, &box_h);

  int side = (box_w < box_h ? box_w : box_h) * 2 / 3;
  *side_px = side;
  *x = which ? bx + box_w - side - 1 : bx + 1;
  *y = which ? by + box_h - side - 1 : by + 1;
}

/* 0 fg, 1 bg, 2 swap, 3 default: which part of the swatches px is on, -1 */
int ctui_wm_photo_swatch_at(PHOTO_UI *ui, int px, int py) {
  if (!ctui_wm_photo_in(ui, &ui->lay.swatch, px, py)) {
    return -1;
  }

  int x;
  int y;
  int side;
  swatch_px(ui, 0, &x, &y, &side);

  if (px >= x && px < x + side && py >= y && py < y + side) {
    return 0;
  }

  swatch_px(ui, 1, &x, &y, &side);
  if (px >= x && px < x + side && py >= y && py < y + side) {
    return 1;
  }

  int bx;
  int by;
  int box_w;
  int box_h;
  bpx(ui, &ui->lay.swatch, &bx, &by, &box_w, &box_h);

  return px > bx + box_w / 2 && py < by + box_h / 2 ? 2 : 3;
}

static void toolbox_paint(PHOTO_UI *ui) {
  ctui_wm_photo_panel(ui, &ui->lay.tools, 0);
  /* its little caption strip */
  PHOTO_BOX strip = {0, ui->lay.tools.row, ui->lay.tools.cols, 1};
  int x;
  int y;
  int w;
  int h;
  bpx(ui, &strip, &x, &y, &w, &h);
  rect(ui, x + 3, y + 3, w - 6, h / 3, CTUI_LOOK_ACCENT);

  for (int i = 0; i < PHOTO_TOOLS; i++) {
    PHOTO_BOX box = ctui_wm_photo_tool_box(ui, i);
    bpx(ui, &box, &x, &y, &w, &h);

    if (i == (int)ui->tool) {
      ctui_look_paint_box(ui->cv, x, y, w, h, &ui->look, CTUI_LOOK_PAINT_SUNKEN,
                          1, 0, ctui_wm_photo_role(ui, CTUI_LOOK_LIGHT));
    }

    const CTUI_LOOK_MASK *mask = ctui_wm_photo_icon(i);
    if (mask) {
      ctui_look_paint_mask(ui->cv, x + 1, y + 1, w - 2, h - 2, mask, &ui->look,
                           0);
    }
  }

  /* the colours: background behind, foreground in front */
  int sx;
  int sy;
  int side;
  swatch_px(ui, 1, &sx, &sy, &side);
  ctui_look_paint_box(ui->cv, sx, sy, side, side, &ui->look,
                      CTUI_LOOK_PAINT_RAISED, 1, 1, ui->bg);
  swatch_px(ui, 0, &sx, &sy, &side);
  ctui_look_paint_box(ui->cv, sx, sy, side, side, &ui->look,
                      CTUI_LOOK_PAINT_RAISED, 1, 1, ui->fg);
  bpx(ui, &ui->lay.swatch, &x, &y, &w, &h);
  ctui_look_paint_mask(ui->cv, x + w - 9, y, 9, 9, ctui_wm_photo_icon_swap(),
                       &ui->look, 0);
  /* the default colours' little black-over-white */
  static const unsigned char WHITE[3] = {255, 255, 255};
  static const unsigned char BLACK[3] = {0, 0, 0};

  ctui_look_paint_box(ui->cv, x + 3, y + h - 7, 5, 5, &ui->look,
                      CTUI_LOOK_PAINT_FLAT, 0, 1, WHITE);
  ctui_look_paint_box(ui->cv, x + 1, y + h - 9, 5, 5, &ui->look,
                      CTUI_LOOK_PAINT_FLAT, 0, 1, BLACK);
}

/* --- the document's window --- */

static void doc_paint(PHOTO_UI *ui) {
  int x;
  int y;
  int w;
  int h;
  bpx(ui, &ui->lay.doc, &x, &y, &w, &h);

  if (!ui->have_doc) {
    /* the empty workspace: Photoshop's grey */
    ctui_look_paint_box(ui->cv, x, y, w, h, &ui->look, CTUI_LOOK_PAINT_SUNKEN,
                        1, 0, ctui_wm_photo_role(ui, CTUI_LOOK_SHADOW));
    return;
  }

  rect(ui, x, y, w, ui->ch, CTUI_LOOK_FACE);
  ctui_wm_photo_titlebar(ui, &ui->lay.title, 1);
  int cx;
  int cy;
  int cell_w;
  int cell_h;
  bpx(ui, &ui->lay.canvas, &cx, &cy, &cell_w, &cell_h);
  clear(ui, cx, cy, cell_w, cell_h);
  /* scroll bars: where the view is over the picture */
  double view_w = ui->view.vw / ui->view.zoom;
  double view_h = ui->view.vh / ui->view.zoom;
  int span_x = (int)fmin(1000, 1000 * view_w / ui->doc.w);
  int span_y = (int)fmin(1000, 1000 * view_h / ui->doc.h);
  int first_x = (int)fmax(0, 1000 * (ui->view.cx - view_w / 2) / ui->doc.w);
  int first_y = (int)fmax(0, 1000 * (ui->view.cy - view_h / 2) / ui->doc.h);
  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_SCROLL,
                               .value = first_y,
                               .max = 1000,
                               .span = span_y < 30 ? 30 : span_y};
  int sx;
  int sy;
  int shown_w;
  int shown_h;
  bpx(ui, &ui->lay.vscroll, &sx, &sy, &shown_w, &shown_h);
  ctui_wm_photo_ctl(ui, &control, sx, sy, shown_w, shown_h);
  CTUI_LOOK_CONTROL shc = {.kind = CTUI_LOOK_CTL_SCROLL,
                           .value = first_x,
                           .max = 1000,
                           .span = span_x < 30 ? 30 : span_x};

  bpx(ui, &ui->lay.hscroll, &sx, &sy, &shown_w, &shown_h);
  ctui_wm_photo_ctl(ui, &shc, sx, sy + shown_h / 4, shown_w,
                    shown_h - shown_h / 4);
  rect(ui, sx + shown_w, sy, ui->cw, shown_h, CTUI_LOOK_FACE);
}

static void doc_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp) {
  if (!ui->have_doc) {
    const char *text = "File > Open (Ctrl+O) or New (Ctrl+N)";
    int col = ui->lay.doc.col + (ui->lay.doc.cols - (int)strlen(text)) / 2;

    ctui_wm_photo_text(ui, comp, ui->lay.doc.row + ui->lay.doc.rows / 2,
                       col < ui->lay.doc.col ? ui->lay.doc.col : col, text,
                       ui->lay.doc.cols, CTUI_LOOK_HIGHLIGHT, 0);
    return;
  }

  char text[256];
  snprintf(text, sizeof text, "%s%s @ %.4g%% (RGB)", ctui_wm_photo_name(ui),
           ctui_wm_photo_doc_dirty(&ui->doc) ? "*" : "", ui->view.zoom * 100);
  ctui_wm_photo_text(ui, comp, ui->lay.title.row, ui->lay.title.col + 1, text,
                     ui->lay.title.cols - 2, CTUI_LOOK_ACCENT_TEXT,
                     CTUI_ATTR_BOLD);
}

/* --- the palettes --- */

/* a palette's frame: its tab at the top-left, the face under it */
static void pal_frame(PHOTO_UI *ui, int i, const char *name) {
  const PHOTO_BOX *box = &ui->lay.pal[i];
  ctui_wm_photo_panel(ui, box, 0);
  int x;
  int y;
  int w;
  int h;
  bpx(ui, box, &x, &y, &w, &h);

  int text_w = ((int)strlen(name) + 2) * ui->cw;
  /* the tab: raised above a line along the rest */
  rect(ui, x + 2, y + ui->ch - 2, w - 4, 1, CTUI_LOOK_SHADOW);
  rect(ui, x + 2, y + ui->ch - 1, w - 4, 1, CTUI_LOOK_HIGHLIGHT);
  ctui_look_paint_box(ui->cv, x + 2, y + 2, text_w, ui->ch - 2, &ui->look,
                      CTUI_LOOK_PAINT_RAISED, 1, 0,
                      ctui_wm_photo_role(ui, CTUI_LOOK_FACE));
}

static const char *PAL_NAMES[CTUI_WM_PHOTO_PALS] = {"Navigator", "Info",
                                                    "Color", "History"};

/* the Navigator's thumbnail box (px) */
static void nav_box(PHOTO_UI *ui, int *x, int *y, int *w, int *h) {
  const PHOTO_BOX *box = &ui->lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR];
  *x = box->col * ui->cw + ui->cw;
  *y = (box->row + 1) * ui->ch + ui->ch / 2;
  *w = (box->cols - 2) * ui->cw;
  *h = (box->rows - 3) * ui->ch;
}

/* the navigator's view of the picture: its zoom, the box (px) it's in */
static void nav_view(PHOTO_UI *ui, CTUI_WM_PHOTO_VIEW *view, int *x, int *y) {
  int w;
  int h;
  nav_box(ui, x, y, &w, &h);
  view->vw = w;
  view->vh = h;
  ctui_wm_photo_view_fit(view, ui->doc.w, ui->doc.h);
  double zoom_x = (double)w / ui->doc.w;
  double zoom_y = (double)h / ui->doc.h;

  view->zoom = zoom_x < zoom_y ? zoom_x : zoom_y;
}

/* the Navigator's zoom slider: log2 of the zoom, 3% to 3200% */
static CTUI_WM_PHOTO_PARAM nav_zoom(PHOTO_UI *ui, int *row, int *col,
                                    PHOTO_ROWFMT *format) {
  const PHOTO_BOX *box = &ui->lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR];
  CTUI_WM_PHOTO_PARAM param =
      ctui_wm_photo_param_num("zoom", "", -5, 5, 0, 0.01, "");

  param.value = ui->view.zoom > 0 ? log2(ui->view.zoom) : 0;
  *row = box->row + box->rows - 2;
  *col = box->col + 1;
  *format = (PHOTO_ROWFMT){8, box->cols - 10, 0};

  return param;
}

/* a press or drag on the Navigator's zoom slider: 1 when it zoomed */
int ctui_wm_photo_nav_zoom_at(PHOTO_UI *ui, int px, int py, int press) {
  if (!ui->have_doc || ui->lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR].rows == 0) {
    return 0;
  }

  int row;
  int col;
  int part;
  PHOTO_ROWFMT format;
  CTUI_WM_PHOTO_PARAM param = nav_zoom(ui, &row, &col, &format);

  if (press && (py / ui->ch != row || px / ui->cw < col + format.label)) {
    return 0;
  }

  ctui_wm_photo_row_mouse(ui, &param, row, col, &format, px, 0, &part);
  ctui_wm_photo_view_zoom_at(&ui->view, pow(2, param.value), ui->view.vw / 2.0,
                             ui->view.vh / 2.0);
  ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
  ui->fitted = 0;

  return 1;
}

/* a press in the navigator: the view centred there */
int ctui_wm_photo_nav_at(PHOTO_UI *ui, int px, int py) {
  if (!ui->have_doc || ui->lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR].rows == 0) {
    return 0;
  }

  CTUI_WM_PHOTO_VIEW photo_view;
  int x;
  int y;
  nav_view(ui, &photo_view, &x, &y);

  if (px < x || py < y || px >= x + photo_view.vw || py >= y + photo_view.vh) {
    return 0;
  }

  ctui_wm_photo_view_to_pic(&photo_view, px - x, py - y, &ui->view.cx,
                            &ui->view.cy);
  ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
  ui->fitted = 0;

  return 1;
}

static void nav_paint(PHOTO_UI *ui) {
  if (!ui->have_doc) {
    return;
  }

  CTUI_WM_PHOTO_VIEW photo_view;
  int x;
  int y;
  nav_view(ui, &photo_view, &x, &y);

  unsigned char *tmp =
      malloc((size_t)photo_view.vw * (size_t)photo_view.vh * 4);
  if (!tmp) {
    return;
  }

  ctui_wm_photo_view_render(&photo_view, &ui->pyr, tmp, photo_view.vw * 4,
                            ctui_wm_photo_role(ui, CTUI_LOOK_FACE));
  for (int r = 0; r < photo_view.vh && y + r < ui->cv->h; r++) {
    memcpy(ui->cv->px + ((size_t)(y + r) * (size_t)ui->cv->w + (size_t)x) * 4,
           tmp + (size_t)r * (size_t)photo_view.vw * 4,
           (size_t)photo_view.vw * 4);
  }

  free(tmp);
  /* the window's part: Photoshop's red box */
  double ax;
  double ay;
  double bx;
  double by;

  ctui_wm_photo_view_to_screen(
      &photo_view, ui->view.cx - ui->view.vw / 2.0 / ui->view.zoom,
      ui->view.cy - ui->view.vh / 2.0 / ui->view.zoom, &ax, &ay);
  ctui_wm_photo_view_to_screen(
      &photo_view, ui->view.cx + ui->view.vw / 2.0 / ui->view.zoom,
      ui->view.cy + ui->view.vh / 2.0 / ui->view.zoom, &bx, &by);
  static const unsigned char RED[3] = {230, 30, 30};
  int x0 = x + (int)fmax(0, ax);
  int y0 = y + (int)fmax(0, ay);
  int x1 = x + (int)fmin(photo_view.vw - 1, bx);
  int y1 = y + (int)fmin(photo_view.vh - 1, by);

  rect_rgb(ui, x0, y0, x1 - x0 + 1, 1, RED);
  rect_rgb(ui, x0, y1, x1 - x0 + 1, 1, RED);
  rect_rgb(ui, x0, y0, 1, y1 - y0 + 1, RED);
  rect_rgb(ui, x1, y0, 1, y1 - y0 + 1, RED);
}

/* the Color palette's rows: R, G, B of the foreground */
static const PHOTO_ROWFMT RGB_FMT = {3, 20, 6};

void ctui_wm_photo_rgb_sync(PHOTO_UI *ui) {
  static const char *const NAMES[3] = {"R", "G", "B"};
  for (int i = 0; i < 3; i++) {
    ui->rgb[i] = ctui_wm_photo_param_num(NAMES[i], NAMES[i], 0, 255, 0, 1, "");
    ui->rgb[i].value = ui->fg[i];
  }
}

/* the Color palette's row i (cells) */
int ctui_wm_photo_rgb_row(PHOTO_UI *ui, int i, int *row, int *col,
                          PHOTO_ROWFMT *format) {
  const PHOTO_BOX *box = &ui->lay.pal[CTUI_WM_PHOTO_PAL_COLOR];
  if (box->rows < 5) {
    return 0;
  }

  *row = box->row + 1 + i;
  *col = box->col + 1;
  *format = RGB_FMT;
  format->slider = box->cols - 2 - format->label - format->value;

  return 1;
}

/* the History palette's first shown state and how many show */
int ctui_wm_photo_history_rows(PHOTO_UI *ui, int *first) {
  const PHOTO_BOX *box = &ui->lay.pal[CTUI_WM_PHOTO_PAL_HISTORY];
  int rows = box->rows - 2;
  int count = ui->have_doc ? ui->doc.n + 1 : 0;
  int first_row = 0;

  if (count > rows && rows > 0) {
    first_row = ui->doc.at - rows / 2;
    first_row = first_row < 0              ? 0
                : first_row > count - rows ? count - rows
                                           : first_row;
  }

  *first = first_row;
  return rows;
}

static void palettes_paint(PHOTO_UI *ui) {
  if (ui->lay.palettes.cols == 0) {
    return;
  }

  rect(ui, ui->lay.palettes.col * ui->cw, ui->lay.palettes.row * ui->ch,
       ui->lay.palettes.cols * ui->cw, ui->lay.palettes.rows * ui->ch,
       CTUI_LOOK_FACE);
  for (int i = 0; i < CTUI_WM_PHOTO_PALS; i++) {
    if (ui->lay.pal[i].rows == 0) {
      continue;
    }

    pal_frame(ui, i, PAL_NAMES[i]);
    if (i == CTUI_WM_PHOTO_PAL_NAVIGATOR) {
      nav_paint(ui);
      if (ui->have_doc) {
        int row;
        int col;
        PHOTO_ROWFMT format;
        CTUI_WM_PHOTO_PARAM z = nav_zoom(ui, &row, &col, &format);

        ctui_wm_photo_row_paint(ui, &z, row, col, &format, 0);
      }
    }

    else if (i == CTUI_WM_PHOTO_PAL_COLOR) {
      for (int k = 0; k < 3; k++) {
        int row;
        int col;
        PHOTO_ROWFMT format;

        if (ctui_wm_photo_rgb_row(ui, k, &row, &col, &format)) {
          ctui_wm_photo_row_paint(ui, &ui->rgb[k], row, col, &format, 0);
        }
      }
    }

    else if (i == CTUI_WM_PHOTO_PAL_HISTORY && ui->have_doc) {
      const PHOTO_BOX *box = &ui->lay.pal[i];
      int first;
      int rows = ctui_wm_photo_history_rows(ui, &first);
      int x = (box->col + 1) * ui->cw;
      int w = (box->cols - 2) * ui->cw;

      ctui_look_paint_box(ui->cv, x - 2, (box->row + 1) * ui->ch - 1, w + 4,
                          rows * ui->ch + 2, &ui->look, CTUI_LOOK_PAINT_SUNKEN,
                          1, 0, ctui_wm_photo_role(ui, CTUI_LOOK_GROOVE));
      for (int r = 0; r < rows && first + r <= ui->doc.n; r++) {
        if (first + r == ui->doc.at) {
          rect(ui, x, (box->row + 1 + r) * ui->ch, w, ui->ch, CTUI_LOOK_ACCENT);
        }
      }
    }
  }
}

static void palettes_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp) {
  if (ui->lay.palettes.cols == 0) {
    return;
  }

  for (int i = 0; i < CTUI_WM_PHOTO_PALS; i++) {
    const PHOTO_BOX *box = &ui->lay.pal[i];
    if (box->rows == 0) {
      continue;
    }

    ctui_wm_photo_text(ui, comp, box->row, box->col + 1, PAL_NAMES[i],
                       box->cols - 2, CTUI_LOOK_TEXT, 0);
    char text[96];

    if (i == CTUI_WM_PHOTO_PAL_NAVIGATOR && ui->have_doc) {
      snprintf(text, sizeof text, "%.4g%%", ui->view.zoom * 100);
      ctui_wm_photo_text(ui, comp, box->row + box->rows - 2, box->col + 1, text,
                         10, CTUI_LOOK_TEXT, 0);
    }

    else if (i == CTUI_WM_PHOTO_PAL_INFO) {
      if (ui->have_doc && ui->info_x >= 0 && ui->info_x < ui->doc.w &&
          ui->info_y < ui->doc.h && ui->info_y >= 0) {
        const unsigned char *bytes =
            ui->doc.px +
            ((size_t)ui->info_y * (size_t)ui->doc.w + (size_t)ui->info_x) * 4;
        snprintf(text, sizeof text, "R: %3d   G: %3d   B: %3d", bytes[0],
                 bytes[1], bytes[2]);
        ctui_wm_photo_text(ui, comp, box->row + 1, box->col + 1, text,
                           box->cols - 2, CTUI_LOOK_TEXT, 0);
        snprintf(text, sizeof text, "X: %5d  Y: %5d", ui->info_x, ui->info_y);
        ctui_wm_photo_text(ui, comp, box->row + 2, box->col + 1, text,
                           box->cols - 2, CTUI_LOOK_TEXT, 0);
      }

      CTUI_WM_PHOTO_RECT rect;
      if (ui->have_doc && ctui_wm_photo_doc_sel_box(&ui->doc, &rect) == 0) {
        snprintf(text, sizeof text, "W: %5d  H: %5d", rect.w, rect.h);
        ctui_wm_photo_text(ui, comp, box->row + 3, box->col + 1, text,
                           box->cols - 2, CTUI_LOOK_TEXT, 0);
      }
    }

    else if (i == CTUI_WM_PHOTO_PAL_COLOR) {
      for (int k = 0; k < 3; k++) {
        int row;
        int col;
        PHOTO_ROWFMT format;

        if (ctui_wm_photo_rgb_row(ui, k, &row, &col, &format)) {
          ctui_wm_photo_row_text(ui, comp, &ui->rgb[k], row, col, &format, 0,
                                 NULL);
        }
      }
    }

    else if (i == CTUI_WM_PHOTO_PAL_HISTORY && ui->have_doc) {
      int first;
      int rows = ctui_wm_photo_history_rows(ui, &first);

      for (int r = 0; r < rows && first + r <= ui->doc.n; r++) {
        int swatch = first + r;
        int role = swatch == ui->doc.at  ? CTUI_LOOK_ACCENT_TEXT
                   : swatch > ui->doc.at ? CTUI_LOOK_DISABLED
                                         : CTUI_LOOK_TEXT;

        ctui_wm_photo_text(ui, comp, box->row + 1 + r, box->col + 1,
                           ctui_wm_photo_doc_state(&ui->doc, swatch),
                           box->cols - 2, role, 0);
      }
    }
  }
}

/* --- the status bar --- */

static void status_paint(PHOTO_UI *ui) {
  int x;
  int y;
  int w;
  int h;
  bpx(ui, &ui->lay.status, &x, &y, &w, &h);
  rect(ui, x, y, w, h, CTUI_LOOK_FACE);
  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_PANEL};

  ctui_wm_photo_ctl(ui, &control, x + 2, y + 1, 9 * ui->cw - 4, h - 2);
  ctui_wm_photo_ctl(ui, &control, x + 9 * ui->cw, y + 1, 30 * ui->cw - 4,
                    h - 2);
  ctui_wm_photo_ctl(ui, &control, x + 39 * ui->cw, y + 1, w - 39 * ui->cw - 2,
                    h - 2);
}

static void status_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp) {
  int row = ui->lay.status.row;
  char text[96];

  if (ui->have_doc) {
    snprintf(text, sizeof text, "%.4g%%", ui->view.zoom * 100);
    ctui_wm_photo_text(ui, comp, row, 1, text, 7, CTUI_LOOK_TEXT, 0);
    double mb = (double)ui->doc.w * ui->doc.h * 3 / (1024.0 * 1024.0);

    snprintf(text, sizeof text, "%d x %d  Doc: %.1fM", ui->doc.w, ui->doc.h,
             mb);
    ctui_wm_photo_text(ui, comp, row, 10, text, 28, CTUI_LOOK_TEXT, 0);
  }

  char work[64];
  int per_mille = __atomic_load_n(&ui->progress, __ATOMIC_RELAXED);

  if (per_mille > 0) {
    snprintf(work, sizeof work, "Working... %d%% (Esc cancels)",
             per_mille / 10);
  }

  else {
    snprintf(work, sizeof work, "Working... (Esc cancels)");
  }

  const char *msg = ctui_wm_photo_busy(ui) ? work
                    : ui->status[0]        ? ui->status
                                           : ui->tools[ui->tool].hint;
  ctui_wm_photo_text(ui, comp, row, 40, msg, ui->cols - 41, CTUI_LOOK_TEXT, 0);
}

/* --- the whole window --- */

static void paint_all(PHOTO_UI *ui) {
  ctui_wm_photo_menus_sync(ui);
  rect(ui, 0, 0, ui->cv->w, ui->cv->h, CTUI_LOOK_FACE);

  if (ctui_wm_photo_raw_open(ui)) {
    ctui_wm_photo_raw_paint(ui);
    return;
  }

  menubar_paint(ui);
  if (ui->lay.options.rows) {
    options_paint(ui);
  }

  if (ui->lay.tools.cols) {
    toolbox_paint(ui);
  }

  doc_paint(ui);
  palettes_paint(ui);
  status_paint(ui);
  ctui_wm_photo_menus_paint(ui);

  if (ctui_wm_photo_dlg_open(ui)) {
    ctui_wm_photo_dlg_paint(ui);
  }
}

void ctui_wm_photo_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  PHOTO_UI *ui = self->widget_data;
  if (ui->cw <= 0 || ui->ch <= 0) {
    return;
  }

  if (ctui_wm_photo_raw_open(ui)) {
    ctui_wm_photo_raw_text(ui, comp);
    return;
  }

  ctui_wm_photo_menus_sync(ui);
  menubar_text(ui, comp);

  if (ui->lay.options.rows) {
    options_text(ui, comp);
  }

  doc_text(ui, comp);
  palettes_text(ui, comp);
  status_text(ui, comp);
  ctui_wm_photo_menus_text(ui, comp);

  if (ctui_wm_photo_dlg_open(ui)) {
    ctui_wm_photo_dlg_text(ui, comp);
  }
}

/* where the picture's image goes now (0: nowhere) */
static int pic_box(PHOTO_UI *ui, PHOTO_BOX *box) {
  if (ctui_wm_photo_raw_open(ui)) {
    return ctui_wm_photo_raw_preview(ui, box);
  }

  if (!ui->have_doc || ui->lay.canvas.cols <= 0 || ui->lay.canvas.rows <= 0) {
    return 0;
  }

  *box = ui->lay.canvas;
  return 1;
}

void ctui_wm_photo_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  PHOTO_UI *ui = self->widget_data;
  (void)comp;

  if (ui->cw <= 0 || ui->ch <= 0) {
    return;
  }

  if (!ui->chrome_img) {
    ui->chrome_img = ctui_gfx_kitty_image_new(PHOTO_IMG_CHROME);
    ui->pic_img = ctui_gfx_kitty_image_new(PHOTO_IMG_PIC);
  }

  int w = ui->cols * ui->cw;
  int h = ui->rows * ui->ch;

  if (ui->chrome_dirty || w != ui->chrome_w || h != ui->chrome_h) {
    unsigned char *px =
        ui->chrome_img ? ctui_gfx_kitty_image_begin(ui->chrome_img, w, h, 0)
                       : NULL;
    if (px) {
      CTUI_LOOK_CANVAS canvas = {px, w, h};
      ui->cv = &canvas;
      paint_all(ui);
      ui->cv = NULL;
      ctui_gfx_kitty_image_commit(ui->chrome_img, 1, 1, ui->cols, ui->rows, -2);
      ui->chrome_dirty = 0;
      ui->chrome_w = w;
      ui->chrome_h = h;
    }
  }

  PHOTO_BOX box;
  if (!pic_box(ui, &box)) {
    if (ui->pic_shown) {
      ctui_gfx_kitty_delete(PHOTO_IMG_PIC);
      ui->pic_shown = 0;
    }

    return;
  }

  if (memcmp(&box, &ui->pic_at, sizeof box) != 0) {
    ui->pic_dirty = 1;
  }

  if (!ui->pic_dirty && ui->pic_shown) {
    return;
  }

  int px_w = box.cols * ui->cw;
  int px_h = box.rows * ui->ch;
  unsigned char *px =
      ui->pic_img ? ctui_gfx_kitty_image_begin(ui->pic_img, px_w, px_h, 0)
                  : NULL;

  if (!px) {
    return; /* all its buffers unread yet: the next tick tries again */
  }

  if (ctui_wm_photo_raw_open(ui)) {
    ctui_wm_photo_raw_pic(ui, px, px_w, px_h);
  }

  else {
    ctui_wm_photo_canvas_paint(ui, px, px_w, px_h);
  }

  ctui_gfx_kitty_image_commit(ui->pic_img, box.row + 1, box.col + 1, box.cols,
                              box.rows, -3); /* 1-based */
  ui->pic_at = box;
  ui->pic_shown = 1;
  ui->pic_dirty = 0;
}

void ctui_wm_photo_images_free(PHOTO_UI *ui) {
  ctui_gfx_kitty_image_free(ui->chrome_img);
  ctui_gfx_kitty_image_free(ui->pic_img);
  ui->chrome_img = ui->pic_img = NULL;
}
