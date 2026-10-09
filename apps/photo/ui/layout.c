/* ctui-photo's layout (photo_internal.h): Photoshop 5's arrangement on
 * the cell grid -- the menu bar, the options bar under it, the toolbox
 * down the left, the palettes stacked down the right, the document's
 * window between them, the status bar at the bottom. */

#include "photo_internal.h"

#define TOOLS_W 6
#define PAL_W 32
#define NAV_ROWS 11
#define INFO_ROWS 5
#define COLOR_ROWS 5

int ctui_wm_photo_px(PHOTO_UI *ui, int cells, int across) {
  return cells * (across ? ui->cw : ui->ch);
}

int ctui_wm_photo_in(PHOTO_UI *ui, const PHOTO_BOX *b, int px, int py) {
  return b->cols > 0 && b->rows > 0 && px >= b->col * ui->cw &&
         px < (b->col + b->cols) * ui->cw && py >= b->row * ui->ch &&
         py < (b->row + b->rows) * ui->ch;
}

void ctui_wm_photo_layout(PHOTO_UI *ui, int rows, int cols) {
  ui->rows = rows;
  ui->cols = cols;
  PHOTO_LAYOUT *l = &ui->lay;
  *l = (PHOTO_LAYOUT){0};
  l->menu = (PHOTO_BOX){0, 0, cols, 1};
  /* Tab hides the options bar, the toolbox and the palettes */
  int bar = !ui->hide_all, tw = ui->hide_all ? 0 : TOOLS_W;
  l->options = (PHOTO_BOX){0, 1, cols, bar};
  l->status = (PHOTO_BOX){0, rows - 1, cols, 1};
  int top = 1 + bar, h = rows - 2 - bar;
  l->tools = (PHOTO_BOX){0, top, tw, h};
  /* the palettes only where there's room for a picture beside them */
  int any = 0;
  for (int i = 0; i < CTUI_WM_PHOTO_PALS; i++) {
    any |= ui->pal[i];
  }
  int pw = any && !ui->hide_all && !ui->hide_pals && cols >= tw + PAL_W + 40
               ? PAL_W
               : 0;
  l->palettes = (PHOTO_BOX){cols - pw, top, pw, h};
  l->doc = (PHOTO_BOX){tw, top, cols - tw - pw, h};
  l->title = (PHOTO_BOX){l->doc.col, l->doc.row, l->doc.cols, 1};
  l->canvas =
      (PHOTO_BOX){l->doc.col, l->doc.row + 1, l->doc.cols - 1, l->doc.rows - 2};
  l->vscroll = (PHOTO_BOX){l->doc.col + l->doc.cols - 1, l->canvas.row, 1,
                           l->canvas.rows};
  l->hscroll =
      (PHOTO_BOX){l->doc.col, l->doc.row + l->doc.rows - 1, l->canvas.cols, 1};
  /* the palettes: fixed heights, History takes what's left */
  static const int H[CTUI_WM_PHOTO_PALS] = {NAV_ROWS, INFO_ROWS, COLOR_ROWS, 0};
  int r = top;
  for (int i = 0; i < CTUI_WM_PHOTO_PALS && pw; i++) {
    if (!ui->pal[i]) {
      continue;
    }
    int ph = H[i] ? H[i] : top + h - r;
    if (r + ph > top + h) {
      ph = top + h - r;
    }
    if (ph < 3) {
      break;
    }
    l->pal[i] = (PHOTO_BOX){l->palettes.col, r, pw, ph};
    r += ph;
  }
  /* the toolbox: its strip, the tools two by two, then the swatches */
  int tool_rows = (PHOTO_TOOLS + 1) / 2;
  l->swatch = (PHOTO_BOX){1, top + 2 + tool_rows, TOOLS_W - 2, 3};
  if (!tw) {
    l->swatch = (PHOTO_BOX){0, 0, 0, 0};
  }
}
