/* ctui-photo's input (photo_internal.h): keys (Photoshop's shortcuts),
 * the mouse over the menu bar, the options bar, the toolbox, the
 * palettes and the picture (the tools' work is tools.c's, the menus'
 * actions.c's), the pointer's shape, the tick; and the helpers those
 * share. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --- small helpers --- */

void ctui_wm_photo_dirty_all(PHOTO_UI *ui) {
  ui->chrome_dirty = ui->pic_dirty = 1;
}

CTUI_WM_PHOTO_RECT ctui_wm_photo_full_rect(PHOTO_UI *ui) {
  return (CTUI_WM_PHOTO_RECT){0, 0, ui->doc.w, ui->doc.h};
}

/* where a change inside the selection lands: its box, else everything */
CTUI_WM_PHOTO_RECT ctui_wm_photo_work_rect(PHOTO_UI *ui) {
  CTUI_WM_PHOTO_RECT rect;
  if (ctui_wm_photo_doc_sel_box(&ui->doc, &rect) == 0) {
    return rect;
  }

  return ctui_wm_photo_full_rect(ui);
}

void ctui_wm_photo_path_add(PHOTO_UI *ui, double x, double y) {
  if (ui->npath == ui->cappath) {
    int cap = ui->cappath ? ui->cappath * 2 : 256;
    double *grown = realloc(ui->path, (size_t)cap * 2 * sizeof *grown);

    if (!grown) {
      return;
    }

    ui->path = grown;
    ui->cappath = cap;
  }

  ui->path[2 * ui->npath] = x;
  ui->path[2 * ui->npath + 1] = y;
  ui->npath++;
}

/* a new selection step from mask (taken over; NULL clears) met with the
 * current one by mode, feathered by the tool's option */
void ctui_wm_photo_select_with(PHOTO_UI *ui, const char *label,
                               unsigned char *mask,
                               CTUI_WM_PHOTO_SEL_MODE mode) {
  unsigned char *mask_at =
      mask ? ctui_wm_photo_sel_combine(ui->doc.mask, mask, ui->doc.w, ui->doc.h,
                                       mode)
           : NULL;
  free(mask);
  double feather = ctui_wm_photo_opt(ui, ui->tool, "feather", 0);

  if (mask_at && feather > 0) {
    ui->ops->modify(mask_at, ui->doc.w, ui->doc.h, "feather", feather, NULL, 0);
  }

  ctui_wm_photo_doc_select(&ui->doc, label, mask_at);
  ui->undo_toggled = 0;
  ctui_wm_photo_dirty_all(ui);
}

void ctui_wm_photo_set_tool(PHOTO_UI *ui, PHOTO_TOOL photo_tool) {
  if (ui->crop && photo_tool != PHOTO_TOOL_CROP) {
    ui->crop = 0;
    ui->over = PHOTO_OVER_NONE;
  }

  ui->tool = photo_tool;
  ui->npath = 0;
  ui->over = ui->crop ? ui->over : PHOTO_OVER_NONE;
  ui->status[0] = '\0';
  ctui_wm_photo_dirty_all(ui);
}

void ctui_wm_photo_zoom_to(PHOTO_UI *ui, double z, double sx, double sy) {
  if (!ui->have_doc) {
    return;
  }

  ctui_wm_photo_view_zoom_at(&ui->view, z, sx, sy);
  ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
  ui->fitted = 0;
  ctui_wm_photo_dirty_all(ui);
}

void ctui_wm_photo_zoom_step(PHOTO_UI *ui, int dir) {
  ctui_wm_photo_zoom_to(ui, ctui_wm_photo_view_step(ui->view.zoom, dir),
                        ui->view.vw / 2.0, ui->view.vh / 2.0);
}

/* --- keys --- */

/* the letter of a Ctrl+letter (either encoding), or 0 */
static int ctrl_of(const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type != CTUI_KEY_CHAR) {
    return 0;
  }

  if (keypress->ch >= 1 && keypress->ch <= 26) {
    return (int)('a' + keypress->ch - 1);
  }

  if ((keypress->mods & CTUI_MOD_CTRL) && keypress->ch < 128) {
    return tolower((int)keypress->ch);
  }

  return 0;
}

static const struct {
  int ctrl, shift, alt;
  int key; /* a letter or digit */
  int act, arg;
} SHORTCUTS[] = {
    {1, 0, 0, 'n', CTUI_WM_PHOTO_ACT_NEW, 0},
    {1, 0, 0, 'o', CTUI_WM_PHOTO_ACT_OPEN, 0},
    {1, 1, 0, 's', CTUI_WM_PHOTO_ACT_SAVE_AS, 0},
    {1, 0, 0, 's', CTUI_WM_PHOTO_ACT_SAVE, 0},
    {1, 0, 0, 'q', CTUI_WM_PHOTO_ACT_QUIT, 0},
    {1, 0, 0, 'x', CTUI_WM_PHOTO_ACT_CUT, 0},
    {1, 0, 0, 'c', CTUI_WM_PHOTO_ACT_COPY, 0},
    {1, 0, 0, 'v', CTUI_WM_PHOTO_ACT_PASTE, 0},
    {1, 1, 0, 'z', CTUI_WM_PHOTO_ACT_STEP_FWD, 0},
    {1, 0, 1, 'z', CTUI_WM_PHOTO_ACT_STEP_BACK, 0},
    {1, 0, 0, 'z', CTUI_WM_PHOTO_ACT_UNDO, 0},
    {1, 1, 0, 'a', CTUI_WM_PHOTO_ACT_CAMERA_RAW, 0},
    {1, 0, 0, 'a', CTUI_WM_PHOTO_ACT_SELECT_ALL, 0},
    {1, 1, 0, 'd', CTUI_WM_PHOTO_ACT_RESELECT, 0},
    {1, 0, 0, 'd', CTUI_WM_PHOTO_ACT_DESELECT, 0},
    {1, 1, 0, 'i', CTUI_WM_PHOTO_ACT_INVERSE, 0},
    {1, 0, 1, 'i', CTUI_WM_PHOTO_ACT_IMAGE_SIZE, 0},
    {1, 0, 1, 'c', CTUI_WM_PHOTO_ACT_CANVAS_SIZE, 0},
    {1, 0, 0, 'f', CTUI_WM_PHOTO_ACT_LAST_FILTER, 0},
    {1, 0, 0, 'h', CTUI_WM_PHOTO_ACT_EDGES, 0},
    {1, 0, 0, '0', CTUI_WM_PHOTO_ACT_FIT, 0},
    {1, 0, 0, '1', CTUI_WM_PHOTO_ACT_ACTUAL, 0},
    {1, 0, 0, '=', CTUI_WM_PHOTO_ACT_ZOOM_IN, 0},
    {1, 0, 0, '+', CTUI_WM_PHOTO_ACT_ZOOM_IN, 0},
    {1, 0, 0, '-', CTUI_WM_PHOTO_ACT_ZOOM_OUT, 0},
};

/* Photoshop's adjustment shortcuts: Ctrl+L Levels, ... */
static int adjust_key(PHOTO_UI *ui, int letter, int shift, int alt) {
  static const struct {
    int key, shift, alt;
    const char *id;
  } ADJUSTS[] = {{'l', 0, 0, "levels"},     {'m', 0, 0, "curves"},
                 {'l', 1, 0, "autoLevels"}, {'u', 0, 0, "hueSaturation"},
                 {'u', 1, 0, "desaturate"}, {'b', 0, 0, "colorBalance"},
                 {'b', 1, 1, "blackWhite"}, {'i', 0, 0, "invert"}};
  for (size_t i = 0; i < sizeof ADJUSTS / sizeof *ADJUSTS; i++) {
    if (ADJUSTS[i].key == letter && ADJUSTS[i].shift == shift &&
        ADJUSTS[i].alt == alt) {
      for (int k = 0; k < ui->menus.nitems; k++) {
        if (!strcmp(ui->menus.items[k]->id, ADJUSTS[i].id)) {
          ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_ITEM, k);
          return 1;
        }
      }
    }
  }

  return 0;
}

static int tool_key(PHOTO_UI *ui, uint32_t ch) {
  static const struct {
    char key;
    PHOTO_TOOL a, b; /* the second on a second press (Shift in Photoshop) */
  } KEYS[] = {{'m', PHOTO_TOOL_MARQUEE, PHOTO_TOOL_ELLIPSE},
              {'l', PHOTO_TOOL_LASSO, PHOTO_TOOL_POLYGON},
              {'w', PHOTO_TOOL_WAND, PHOTO_TOOL_WAND},
              {'c', PHOTO_TOOL_CROP, PHOTO_TOOL_CROP},
              {'j', PHOTO_TOOL_HEAL, PHOTO_TOOL_HEAL},
              {'b', PHOTO_TOOL_BRUSH, PHOTO_TOOL_BRUSH},
              {'n', PHOTO_TOOL_PENCIL, PHOTO_TOOL_PENCIL},
              {'e', PHOTO_TOOL_ERASER, PHOTO_TOOL_ERASER},
              {'g', PHOTO_TOOL_GRADIENT, PHOTO_TOOL_BUCKET},
              {'k', PHOTO_TOOL_BUCKET, PHOTO_TOOL_BUCKET},
              {'i', PHOTO_TOOL_EYEDROPPER, PHOTO_TOOL_EYEDROPPER},
              {'h', PHOTO_TOOL_HAND, PHOTO_TOOL_HAND},
              {'z', PHOTO_TOOL_ZOOM, PHOTO_TOOL_ZOOM},
              {'s', PHOTO_TOOL_CLONE, PHOTO_TOOL_CLONE}};
  int byte = ch < 128 ? tolower((int)ch) : 0;

  if (byte == 'o') {
    /* Dodge, Burn, Sponge + and - in turn */
    if (ui->tool == PHOTO_TOOL_TONE) {
      CTUI_WM_PHOTO_PARAM *param = &ui->tools[PHOTO_TOOL_TONE].opt[0];
      param->value =
          ((int)param->value + 1) % (param->nchoices ? param->nchoices : 1);
      ctui_wm_photo_dirty_all(ui);
    }

    else {
      ctui_wm_photo_set_tool(ui, PHOTO_TOOL_TONE);
    }

    return 1;
  }

  for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) {
    if (KEYS[i].key == byte) {
      ctui_wm_photo_set_tool(ui, ui->tool == KEYS[i].a ? KEYS[i].b : KEYS[i].a);
      return 1;
    }
  }

  return 0;
}

/* [ and ]: the brush's size by Photoshop's steps */
static void brush_size(PHOTO_UI *ui, int dir) {
  for (int i = 0; i < ui->tools[ui->tool].nopt; i++) {
    CTUI_WM_PHOTO_PARAM *param = &ui->tools[ui->tool].opt[i];
    if (!strcmp(param->key, "size")) {
      double level = param->value;
      double step = level < 10 ? 1 : level < 100 ? 10 : level < 200 ? 25 : 50;

      param->value = ctui_wm_photo_param_snap(param, level + dir * step);
      ctui_wm_photo_dirty_all(ui);
    }
  }
}

int ctui_wm_photo_on_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  PHOTO_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  if (ctui_wm_photo_raw_open(ui)) {
    return ctui_wm_photo_raw_key(ui, keypress);
  }

  if (ctui_wm_photo_dlg_open(ui)) {
    return ctui_wm_photo_dlg_key(ui, keypress);
  }

  if (ctui_wm_photo_busy(ui)) {
    if (keypress->type == CTUI_KEY_ESC) {
      ctui_wm_photo_job_cancel(ui);
    }

    return 1;
  }

  int act = 0;
  int arg = 0;
  int result = ctui_wm_photo_menus_key(&ui->menus, keypress, &act, &arg);

  if (result == CTUI_WM_PHOTO_MENU_CHOSEN) {
    ctui_wm_photo_dirty_all(ui);
    ctui_wm_photo_act(ui, act, arg);
    return 1;
  }

  if (result != CTUI_WM_PHOTO_MENU_NONE) {
    ctui_wm_photo_dirty_all(ui);
    return 1;
  }

  int shift = (keypress->mods & CTUI_MOD_SHIFT) != 0;
  int alt = (keypress->mods & CTUI_MOD_ALT) != 0;
  int letter = ctrl_of(keypress);

  if (letter) {
    if (letter >= 'a' && letter <= 'z' &&
        (keypress->ch >= 1 && keypress->ch <= 26) == 0) {
      /* a kitty report: shift came as a mod */
    }

    if (adjust_key(ui, letter, shift, alt)) {
      return 1;
    }

    for (size_t i = 0; i < sizeof SHORTCUTS / sizeof *SHORTCUTS; i++) {
      if (SHORTCUTS[i].key == letter && SHORTCUTS[i].shift == shift &&
          SHORTCUTS[i].alt == alt) {
        ctui_wm_photo_act(ui, SHORTCUTS[i].act, SHORTCUTS[i].arg);
        return 1;
      }
    }

    return 1;
  }

  switch (keypress->type) {
  case CTUI_KEY_ESC:
    if (ui->over != PHOTO_OVER_NONE || ui->crop || ui->npath) {
      ui->crop = 0;
      ui->npath = 0;
      ui->over = PHOTO_OVER_NONE;
      ctui_wm_photo_dirty_all(ui);
    }

    return 1;
  case CTUI_KEY_ENTER:
    if (ui->crop) {
      ctui_wm_photo_crop_box(ui);
    }

    else if (ui->tool == PHOTO_TOOL_POLYGON && ui->npath >= 3) {
      ctui_wm_photo_polygon_close(ui);
    }

    ctui_wm_photo_dirty_all(ui);
    return 1;
  case CTUI_KEY_DELETE:
    if (ui->have_doc) {
      if (alt) {
        ctui_wm_photo_fill(ui, "Fill", ui->fg, 1);
      }

      else {
        ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_CLEAR, 0);
      }
    }

    return 1;
  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    if (keypress->type == CTUI_KEY_BACKTAB || shift) {
      ui->hide_pals = !ui->hide_pals;
    }

    else {
      ui->hide_all = !ui->hide_all;
    }

    ctui_wm_photo_layout(ui, ui->rows, ui->cols);
    ctui_wm_photo_canvas_resize(ui);
    ctui_wm_photo_dirty_all(ui);
    return 1;
  case CTUI_KEY_F1:
    ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_KEYS, 0);
    return 1;
  case CTUI_KEY_F5:
    if (shift) {
      ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_FILL, 0);
    }

    return 1;
  case CTUI_KEY_F6:
    if (shift) {
      ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_MODIFY, 4);
    }

    else {
      ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_PALETTE, CTUI_WM_PHOTO_PAL_COLOR);
    }

    return 1;
  case CTUI_KEY_F8:
    ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_PALETTE, CTUI_WM_PHOTO_PAL_INFO);
    return 1;
  case CTUI_KEY_F12:
    ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_REVERT, 0);
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT:
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    if (ui->have_doc) {
      /* the arrows scroll */
      double step =
          (keypress->type == CTUI_KEY_LEFT || keypress->type == CTUI_KEY_RIGHT
               ? ui->view.vw
               : ui->view.vh) /
          (shift ? 2.0 : 10.0) / ui->view.zoom;
      if (keypress->type == CTUI_KEY_LEFT) {
        ui->view.cx -= step;
      }

      else if (keypress->type == CTUI_KEY_RIGHT) {
        ui->view.cx += step;
      }

      else if (keypress->type == CTUI_KEY_UP) {
        ui->view.cy -= step;
      }

      else {
        ui->view.cy += step;
      }

      ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
      ui->fitted = 0;
      ctui_wm_photo_dirty_all(ui);
    }

    return 1;
  case CTUI_KEY_CHAR:
    break;
  default:
    return 0;
  }

  if (alt && keypress->ch != 8 && keypress->ch != 127) {
    return 0;
  }

  switch (keypress->ch) {
  case 8:
  case 127: { /* Backspace: as Delete */
    CTUI_KEYPRESS_EVENT_DATA del = {.type = CTUI_KEY_DELETE,
                                    .mods = keypress->mods};
    CTUI_EVENT del_event = {.event_data = &del};
    return ctui_wm_photo_on_key(&ui->root, &del_event);
  }

  case '[':
    brush_size(ui, -1);
    return 1;
  case ']':
    brush_size(ui, 1);
    return 1;
  case 'd':
  case 'D':
    memset(ui->fg, 0, 3);
    memset(ui->bg, 255, 3);
    ctui_wm_photo_rgb_sync(ui);
    ctui_wm_photo_dirty_all(ui);
    return 1;
  case 'x':
  case 'X': {
    unsigned char swapped[3];
    memcpy(swapped, ui->fg, 3);
    memcpy(ui->fg, ui->bg, 3);
    memcpy(ui->bg, swapped, 3);
    ctui_wm_photo_rgb_sync(ui);
    ctui_wm_photo_dirty_all(ui);

    return 1;
  }

  case '?':
    ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_KEYS, 0);
    return 1;
  default:
    return tool_key(ui, keypress->ch);
  }
}

/* --- the mouse --- */

/* the pointer's shape (CSS names): the tool's over the picture, the
 * arrow elsewhere; claimed for this mouse event (ctui_pointer_shape()) */
static void pointer(PHOTO_UI *ui, const char *shape) {
  (void)ui;
  ctui_pointer_shape(shape);
}

static const char *tool_pointer(PHOTO_UI *ui, int mods) {
  switch (ui->tool) {
  case PHOTO_TOOL_HAND:
    return ui->in.drag == DRAG_PAN ? "grabbing" : "grab";
  case PHOTO_TOOL_ZOOM:
    return mods & CTUI_MOD_ALT ? "zoom-out" : "zoom-in";
  default:
    return "crosshair";
  }
}

static int menus_mouse_now(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse,
                           int px, int py);

/* the menus' part of the mouse: 1 when it was theirs (-1: and nothing to
 * draw: a motion over the same item), 0 not theirs; the chrome repainted
 * only when what's open or highlighted changed */
static int menus_mouse(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse, int px,
                       int py) {
  int open = ui->menus.open;
  int depth = ui->menus.depth;
  int cur[CTUI_WM_PHOTO_DEPTH];
  memcpy(cur, ui->menus.cur, sizeof cur);
  int dirty = ui->chrome_dirty;
  int rc = menus_mouse_now(ui, mouse, px, py);

  if (!dirty && mouse->action == CTUI_MOUSE_MOTION && open == ui->menus.open &&
      depth == ui->menus.depth && !memcmp(cur, ui->menus.cur, sizeof cur)) {
    ui->chrome_dirty = 0;
    return rc ? -1 : 0;
  }

  return rc;
}

static int menus_mouse_now(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse,
                           int px, int py) {
  int col = px / ui->cw;
  int row = py / ui->ch;

  /* the drop-downs, deepest first */
  for (int k = ui->menus.depth - 1; k >= 0; k--) {
    PHOTO_BOX box;
    if (!ctui_wm_photo_menu_box(ui, k, &box) ||
        !ctui_wm_photo_in(ui, &box, px, py)) {
      continue;
    }

    int i = row - box.row - 1;
    if (mouse->action == CTUI_MOUSE_MOTION) {
      ctui_wm_photo_menus_hover(&ui->menus, k, i);
    }

    else if (mouse->action == CTUI_MOUSE_RELEASE ||
             mouse->action == CTUI_MOUSE_PRESS) {
      int act = 0;
      int arg = 0;

      if (ctui_wm_photo_menus_pick(&ui->menus, k, i, &act, &arg) ==
          CTUI_WM_PHOTO_MENU_CHOSEN) {
        ctui_wm_photo_dirty_all(ui);
        ctui_wm_photo_act(ui, act, arg);
      }
    }

    ui->chrome_dirty = 1;
    return 1;
  }

  if (row == 0) {
    for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
      int w;
      int title_col = ctui_wm_photo_title_col(i, &w);

      if (col >= title_col && col < title_col + w) {
        if (mouse->action == CTUI_MOUSE_PRESS) {
          if (ui->menus.open == i) {
            ctui_wm_photo_menus_close(&ui->menus);
          }

          else {
            ctui_wm_photo_menus_open(&ui->menus, i);
          }
        }

        else if (mouse->action == CTUI_MOUSE_MOTION && ui->menus.open >= 0 &&
                 ui->menus.open != i) {
          ctui_wm_photo_menus_open(&ui->menus, i);
        }

        ui->chrome_dirty = 1;
        return 1;
      }
    }
  }

  if (ui->menus.open >= 0) {
    if (mouse->action == CTUI_MOUSE_PRESS) {
      ctui_wm_photo_menus_close(&ui->menus);
      ui->chrome_dirty = 1;
    }

    return 1;
  }

  return 0;
}

static void pan_to(PHOTO_UI *ui, int px, int py) {
  ui->view.cx = ui->in.pan_cx - (px - ui->in.pan_px) / ui->view.zoom;
  ui->view.cy = ui->in.pan_cy - (py - ui->in.pan_py) / ui->view.zoom;
  ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
  ui->fitted = 0;
  ctui_wm_photo_dirty_all(ui);
}

/* a scroll bar's press / drag: the view centred where it points */
static void scroll_to(PHOTO_UI *ui, int vertical, int px, int py) {
  const PHOTO_BOX *box = vertical ? &ui->lay.vscroll : &ui->lay.hscroll;
  double frac = vertical
                    ? (double)(py - box->row * ui->ch) / (box->rows * ui->ch)
                    : (double)(px - box->col * ui->cw) / (box->cols * ui->cw);

  frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
  if (vertical) {
    ui->view.cy = frac * ui->doc.h;
  }

  else {
    ui->view.cx = frac * ui->doc.w;
  }

  ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
  ui->fitted = 0;
  ctui_wm_photo_dirty_all(ui);
}

/* a press anywhere outside the picture: 1 when something took it */
static int chrome_press(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse,
                        int px, int py) {
  /* the options bar */
  if (ctui_wm_photo_in(ui, &ui->lay.options, px, py)) {
    for (int i = 0; i < ui->tools[ui->tool].nopt; i++) {
      int col;
      int part;
      PHOTO_ROWFMT format;

      if (ctui_wm_photo_options_row(ui, i, &col, &format) &&
          px >= col * ui->cw &&
          px < (col + ctui_wm_photo_row_cols(&format)) * ui->cw) {
        ctui_wm_photo_row_mouse(ui, &ui->tools[ui->tool].opt[i],
                                ui->lay.options.row, col, &format, px, 1,
                                &part);
        ui->in.drag = DRAG_OPTION;
        ui->in.drag_i = i;
        ui->chrome_dirty = 1;

        return 1;
      }
    }

    return 1;
  }

  /* the toolbox */
  if (ctui_wm_photo_in(ui, &ui->lay.tools, px, py)) {
    for (int i = 0; i < PHOTO_TOOLS; i++) {
      PHOTO_BOX box = ctui_wm_photo_tool_box(ui, i);
      if (ctui_wm_photo_in(ui, &box, px, py)) {
        ctui_wm_photo_set_tool(ui, (PHOTO_TOOL)i);
        return 1;
      }
    }

    int found = ctui_wm_photo_swatch_at(ui, px, py);
    if (found == 2 || found == 3) {
      CTUI_KEYPRESS_EVENT_DATA keypress = {.type = CTUI_KEY_CHAR,
                                           .ch = found == 2 ? 'x' : 'd'};
      CTUI_EVENT event = {.event_data = &keypress};

      ctui_wm_photo_on_key(&ui->root, &event);
    }

    return 1;
  }

  /* the palettes */
  if (ctui_wm_photo_in(ui, &ui->lay.palettes, px, py)) {
    if (ctui_wm_photo_in(ui, &ui->lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR], px,
                         py)) {
      if (ctui_wm_photo_nav_zoom_at(ui, px, py, 1)) {
        ui->in.drag = DRAG_NAVZOOM;
        ctui_wm_photo_dirty_all(ui);
      }

      else if (ctui_wm_photo_nav_at(ui, px, py)) {
        ui->in.drag = DRAG_NAV;
        ctui_wm_photo_dirty_all(ui);
      }

      return 1;
    }

    for (int k = 0; k < 3; k++) {
      int row;
      int col;
      int part;
      PHOTO_ROWFMT format;

      if (ctui_wm_photo_rgb_row(ui, k, &row, &col, &format) &&
          py / ui->ch == row) {
        ctui_wm_photo_row_mouse(ui, &ui->rgb[k], row, col, &format, px, 1,
                                &part);
        ui->fg[k] = (unsigned char)ui->rgb[k].value;
        ui->in.drag = DRAG_RGB;
        ui->in.drag_i = k;
        ui->chrome_dirty = 1;

        return 1;
      }
    }

    const PHOTO_BOX *h = &ui->lay.pal[CTUI_WM_PHOTO_PAL_HISTORY];
    if (ui->have_doc && ctui_wm_photo_in(ui, h, px, py)) {
      int first;
      ctui_wm_photo_history_rows(ui, &first);

      int state_at = first + py / ui->ch - h->row - 1;
      if (state_at >= 0 && state_at <= ui->doc.n) {
        int w = ui->doc.w;
        int hh = ui->doc.h;

        ctui_wm_photo_doc_goto(&ui->doc, state_at);
        if (w != ui->doc.w || hh != ui->doc.h) {
          ctui_wm_photo_reset_view(ui);
        }

        else {
          ctui_wm_photo_changed(ui, (CTUI_WM_PHOTO_RECT){0, 0, 0, 0});
        }

        ctui_wm_photo_title_set(ui);
      }
    }

    return 1;
  }

  if (ui->have_doc && ctui_wm_photo_in(ui, &ui->lay.vscroll, px, py)) {
    ui->in.drag = DRAG_VSCROLL;
    scroll_to(ui, 1, px, py);
    return 1;
  }

  if (ui->have_doc && ctui_wm_photo_in(ui, &ui->lay.hscroll, px, py)) {
    ui->in.drag = DRAG_HSCROLL;
    scroll_to(ui, 0, px, py);
    return 1;
  }

  (void)mouse;
  return 0;
}

int ctui_wm_photo_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  PHOTO_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  int px = mouse->px >= 0 ? mouse->px : mouse->col * ui->cw + ui->cw / 2;
  int py = mouse->py >= 0 ? mouse->py : mouse->row * ui->ch + ui->ch / 2;

  if (ctui_wm_photo_raw_open(ui) || ctui_wm_photo_dlg_open(ui) ||
      ui->menus.open >= 0) {
    pointer(ui, "default");
  }

  if (ctui_wm_photo_raw_open(ui)) {
    return ctui_wm_photo_raw_mouse(ui, mouse, px, py);
  }

  if (ctui_wm_photo_dlg_open(ui)) {
    return ctui_wm_photo_dlg_mouse(ui, mouse, px, py);
  }

  if (ctui_wm_photo_busy(ui)) {
    pointer(ui, "wait");
    return 0;
  }

  if ((ui->menus.open >= 0 || py < ui->ch) && ui->in.drag == DRAG_NONE) {
    int rc = menus_mouse(ui, mouse, px, py);
    if (rc) {
      return rc > 0;
    }
  }

  int over_pic = ui->have_doc && ctui_wm_photo_in(ui, &ui->lay.canvas, px, py);
  pointer(ui, ui->in.drag == DRAG_PAN ? "grabbing"
              : over_pic || ui->in.drag == DRAG_TOOL
                  ? tool_pointer(ui, (int)mouse->mods)
                  : "default");
  /* the Info palette (text: no repaint) and the brush's outline follow
   * the pointer */
  int moved = 0;

  if (mouse->action == CTUI_MOUSE_MOTION || mouse->action == CTUI_MOUSE_PRESS) {
    int x = -1;
    int y = -1;

    if (over_pic) {
      ctui_wm_photo_pic_xy(ui, px, py, &x, &y);
    }

    if (x != ui->info_x || y != ui->info_y) {
      ui->info_x = x;
      ui->info_y = y;
      moved = ui->lay.pal[CTUI_WM_PHOTO_PAL_INFO].rows > 0;
    }

    int bx = over_pic ? px - ui->lay.canvas.col * ui->cw : -1;
    int by = over_pic ? py - ui->lay.canvas.row * ui->ch : -1;

    if (bx != ui->brush_x || by != ui->brush_y) {
      ui->brush_x = bx;
      ui->brush_y = by;
      ui->pic_dirty = 1;
    }

    if (ui->tool == PHOTO_TOOL_POLYGON && ui->npath > 0 && over_pic) {
      double image_x;
      double image_y;
      ctui_wm_photo_to_pic(ui, px, py, &image_x, &image_y);
      ui->ox1 = image_x;
      ui->oy1 = image_y;
      ui->pic_dirty = 1;
    }
  }

  switch (mouse->action) {
  case CTUI_MOUSE_SCROLL_UP:
  case CTUI_MOUSE_SCROLL_DOWN: {
    if (!over_pic) {
      return 0;
    }

    int dir = mouse->action == CTUI_MOUSE_SCROLL_UP ? 1 : -1;
    if (mouse->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT)) {
      ctui_wm_photo_zoom_to(ui, ctui_wm_photo_view_step(ui->view.zoom, dir),
                            px - ui->lay.canvas.col * ui->cw,
                            py - ui->lay.canvas.row * ui->ch);
    }

    else {
      double step = 3.0 * ui->ch / ui->view.zoom * dir;
      if (mouse->mods & CTUI_MOD_SHIFT) {
        ui->view.cx -= step;
      }

      else {
        ui->view.cy -= step;
      }

      ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
      ui->fitted = 0;
      ctui_wm_photo_dirty_all(ui);
    }

    return 1;
  }

  case CTUI_MOUSE_PRESS:
    if (mouse->button == 1 && over_pic) {
      /* the middle button pans, any tool */
      ui->in.drag = DRAG_PAN;
      ui->in.pan_cx = ui->view.cx;
      ui->in.pan_cy = ui->view.cy;
      ui->in.pan_px = px;
      ui->in.pan_py = py;

      return 1;
    }

    if (mouse->button != 0 &&
        !(mouse->button == 2 && ui->tool == PHOTO_TOOL_ZOOM)) {
      return 0;
    }

    if (chrome_press(ui, mouse, px, py)) {
      return 1;
    }

    if (over_pic) {
      if (ui->tool == PHOTO_TOOL_HAND) {
        ui->in.drag = DRAG_PAN;
        ui->in.pan_cx = ui->view.cx;
        ui->in.pan_cy = ui->view.cy;
        ui->in.pan_px = px;
        ui->in.pan_py = py;

        return 1;
      }

      ui->in.drag = DRAG_TOOL;
      ctui_wm_photo_tool_press(ui, px, py, mouse->mods, mouse->button);

      if (ui->tool == PHOTO_TOOL_POLYGON || ui->tool == PHOTO_TOOL_WAND ||
          ui->tool == PHOTO_TOOL_BUCKET || ui->tool == PHOTO_TOOL_EYEDROPPER ||
          ui->tool == PHOTO_TOOL_ZOOM) {
        ui->in.drag = DRAG_NONE; /* a click, nothing dragged */
      }

      return 1;
    }

    return 0;
  case CTUI_MOUSE_MOTION:
    switch (ui->in.drag) {
    case DRAG_OPTION: {
      int col;
      int part;
      PHOTO_ROWFMT format;

      if (ctui_wm_photo_options_row(ui, ui->in.drag_i, &col, &format)) {
        ctui_wm_photo_row_mouse(ui, &ui->tools[ui->tool].opt[ui->in.drag_i],
                                ui->lay.options.row, col, &format, px, 0,
                                &part);
        ui->chrome_dirty = 1;
      }

      return 1;
    }

    case DRAG_RGB: {
      int row;
      int col;
      int part;
      PHOTO_ROWFMT format;

      if (ctui_wm_photo_rgb_row(ui, ui->in.drag_i, &row, &col, &format)) {
        ctui_wm_photo_row_mouse(ui, &ui->rgb[ui->in.drag_i], row, col, &format,
                                px, 0, &part);
        ui->fg[ui->in.drag_i] = (unsigned char)ui->rgb[ui->in.drag_i].value;
        ui->chrome_dirty = 1;
      }

      return 1;
    }

    case DRAG_NAV:
      ctui_wm_photo_nav_at(ui, px, py);
      ctui_wm_photo_dirty_all(ui);
      return 1;
    case DRAG_NAVZOOM:
      ctui_wm_photo_nav_zoom_at(ui, px, py, 0);
      ctui_wm_photo_dirty_all(ui);
      return 1;
    case DRAG_VSCROLL:
    case DRAG_HSCROLL:
      scroll_to(ui, ui->in.drag == DRAG_VSCROLL, px, py);
      return 1;
    case DRAG_PAN:
      pan_to(ui, px, py);
      return 1;
    case DRAG_TOOL:
      if (mouse->button >= 0) {
        ctui_wm_photo_tool_drag(ui, px, py);
        return 1;
      }

      /* a release we never heard: finish it here */
      ui->in.drag = DRAG_NONE;
      ctui_wm_photo_tool_release(ui, px, py);
      return 1;
    default:
      return moved || ui->pic_dirty || ui->chrome_dirty;
    }

  case CTUI_MOUSE_RELEASE: {
    DRAG drag = ui->in.drag;
    ui->in.drag = DRAG_NONE;

    if (drag == DRAG_TOOL) {
      ctui_wm_photo_tool_release(ui, px, py);
      return 1;
    }

    return drag != DRAG_NONE;
  }

  default:
    return 0;
  }
}

/* the tick: the ants march, a frame kitty wasn't ready for is retried */
int ctui_wm_photo_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  PHOTO_UI *ui = self->widget_data;
  (void)event;
  int changed = 0;

  if (ui->have_doc && ui->doc.mask && ui->edges &&
      !ctui_wm_photo_raw_open(ui)) {
    ui->ants = (ui->ants + 1) & 7;
    ui->pic_dirty = 1;
    changed = 1;
  }

  /* the status bar's "Working... 40%" */
  return changed || ui->pic_dirty || ui->chrome_dirty || ctui_wm_photo_busy(ui);
}
