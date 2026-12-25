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

int ctui_wm_photo_in(PHOTO_UI *ui, const PHOTO_BOX *box, int px, int py) {
  return box->cols > 0 && box->rows > 0 && px >= box->col * ui->cw &&
         px < (box->col + box->cols) * ui->cw && py >= box->row * ui->ch &&
         py < (box->row + box->rows) * ui->ch;
}

void ctui_wm_photo_layout(PHOTO_UI *ui, int rows, int cols) {
  ui->rows = rows;
  ui->cols = cols;
  PHOTO_LAYOUT *layout = &ui->lay;

  *layout = (PHOTO_LAYOUT){0};
  layout->menu = (PHOTO_BOX){0, 0, cols, 1};
  /* Tab hides the options bar, the toolbox and the palettes */
  int bar = !ui->hide_all;
  int text_w = ui->hide_all ? 0 : TOOLS_W;

  layout->options = (PHOTO_BOX){0, 1, cols, bar};
  layout->status = (PHOTO_BOX){0, rows - 1, cols, 1};
  int top = 1 + bar;
  int h = rows - 2 - bar;
  layout->tools = (PHOTO_BOX){0, top, text_w, h};
  /* the palettes only where there's room for a picture beside them */
  int any = 0;

  for (int i = 0; i < CTUI_WM_PHOTO_PALS; i++) {
    any |= ui->pal[i];
  }

  int pals_w =
      any && !ui->hide_all && !ui->hide_pals && cols >= text_w + PAL_W + 40
          ? PAL_W
          : 0;
  layout->palettes = (PHOTO_BOX){cols - pals_w, top, pals_w, h};
  layout->doc = (PHOTO_BOX){text_w, top, cols - text_w - pals_w, h};
  layout->title =
      (PHOTO_BOX){layout->doc.col, layout->doc.row, layout->doc.cols, 1};
  layout->canvas = (PHOTO_BOX){layout->doc.col, layout->doc.row + 1,
                               layout->doc.cols - 1, layout->doc.rows - 2};
  layout->vscroll = (PHOTO_BOX){layout->doc.col + layout->doc.cols - 1,
                                layout->canvas.row, 1, layout->canvas.rows};
  layout->hscroll =
      (PHOTO_BOX){layout->doc.col, layout->doc.row + layout->doc.rows - 1,
                  layout->canvas.cols, 1};
  /* the palettes: fixed heights, History takes what's left */
  static const int HEIGHTS[CTUI_WM_PHOTO_PALS] = {NAV_ROWS, INFO_ROWS,
                                                  COLOR_ROWS, 0};
  int row_at = top;

  for (int i = 0; i < CTUI_WM_PHOTO_PALS && pals_w; i++) {
    if (!ui->pal[i]) {
      continue;
    }

    int pal_h = HEIGHTS[i] ? HEIGHTS[i] : top + h - row_at;
    if (row_at + pal_h > top + h) {
      pal_h = top + h - row_at;
    }

    if (pal_h < 3) {
      break;
    }

    layout->pal[i] = (PHOTO_BOX){layout->palettes.col, row_at, pals_w, pal_h};
    row_at += pal_h;
  }

  /* the toolbox: its strip, the tools two by two, then the swatches */
  int tool_rows = (PHOTO_TOOLS + 1) / 2;
  layout->swatch = (PHOTO_BOX){1, top + 2 + tool_rows, TOOLS_W - 2, 3};

  if (!text_w) {
    layout->swatch = (PHOTO_BOX){0, 0, 0, 0};
  }
}
