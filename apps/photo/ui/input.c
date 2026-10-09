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
  CTUI_WM_PHOTO_RECT r;
  if (ctui_wm_photo_doc_sel_box(&ui->doc, &r) == 0) {
    return r;
  }
  return ctui_wm_photo_full_rect(ui);
}

void ctui_wm_photo_path_add(PHOTO_UI *ui, double x, double y) {
  if (ui->npath == ui->cappath) {
    int cap = ui->cappath ? ui->cappath * 2 : 256;
    double *np = realloc(ui->path, (size_t)cap * 2 * sizeof *np);
    if (!np) {
      return;
    }
    ui->path = np;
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
  unsigned char *m = mask ? ctui_wm_photo_sel_combine(
                                ui->doc.mask, mask, ui->doc.w, ui->doc.h, mode)
                          : NULL;
  free(mask);
  double feather = ctui_wm_photo_opt(ui, ui->tool, "feather", 0);
  if (m && feather > 0) {
    ui->ops->modify(m, ui->doc.w, ui->doc.h, "feather", feather, NULL, 0);
  }
  ctui_wm_photo_doc_select(&ui->doc, label, m);
  ui->undo_toggled = 0;
  ctui_wm_photo_dirty_all(ui);
}

void ctui_wm_photo_set_tool(PHOTO_UI *ui, PHOTO_TOOL t) {
  if (ui->crop && t != PHOTO_TOOL_CROP) {
    ui->crop = 0;
    ui->over = PHOTO_OVER_NONE;
  }
  ui->tool = t;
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
static int ctrl_of(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type != CTUI_KEY_CHAR) {
    return 0;
  }
  if (kp->ch >= 1 && kp->ch <= 26) {
    return (int)('a' + kp->ch - 1);
  }
  if ((kp->mods & CTUI_MOD_CTRL) && kp->ch < 128) {
    return tolower((int)kp->ch);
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
  } A[] = {{'l', 0, 0, "levels"},     {'m', 0, 0, "curves"},
           {'l', 1, 0, "autoLevels"}, {'u', 0, 0, "hueSaturation"},
           {'u', 1, 0, "desaturate"}, {'b', 0, 0, "colorBalance"},
           {'b', 1, 1, "blackWhite"}, {'i', 0, 0, "invert"}};
  for (size_t i = 0; i < sizeof A / sizeof *A; i++) {
    if (A[i].key == letter && A[i].shift == shift && A[i].alt == alt) {
      for (int k = 0; k < ui->menus.nitems; k++) {
        if (!strcmp(ui->menus.items[k]->id, A[i].id)) {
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
  } K[] = {{'m', PHOTO_TOOL_MARQUEE, PHOTO_TOOL_ELLIPSE},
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
  int c = ch < 128 ? tolower((int)ch) : 0;
  if (c == 'o') { /* Dodge, Burn, Sponge + and - in turn */
    if (ui->tool == PHOTO_TOOL_TONE) {
      CTUI_WM_PHOTO_PARAM *k = &ui->tools[PHOTO_TOOL_TONE].opt[0];
      k->value = ((int)k->value + 1) % (k->nchoices ? k->nchoices : 1);
      ctui_wm_photo_dirty_all(ui);
    } else {
      ctui_wm_photo_set_tool(ui, PHOTO_TOOL_TONE);
    }
    return 1;
  }
  for (size_t i = 0; i < sizeof K / sizeof *K; i++) {
    if (K[i].key == c) {
      ctui_wm_photo_set_tool(ui, ui->tool == K[i].a ? K[i].b : K[i].a);
      return 1;
    }
  }
  return 0;
}

/* [ and ]: the brush's size by Photoshop's steps */
static void brush_size(PHOTO_UI *ui, int dir) {
  for (int i = 0; i < ui->tools[ui->tool].nopt; i++) {
    CTUI_WM_PHOTO_PARAM *p = &ui->tools[ui->tool].opt[i];
    if (!strcmp(p->key, "size")) {
      double v = p->value;
      double step = v < 10 ? 1 : v < 100 ? 10 : v < 200 ? 25 : 50;
      p->value = ctui_wm_photo_param_snap(p, v + dir * step);
      ctui_wm_photo_dirty_all(ui);
    }
  }
}

int ctui_wm_photo_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  PHOTO_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (ctui_wm_photo_raw_open(ui)) {
    return ctui_wm_photo_raw_key(ui, kp);
  }
  if (ctui_wm_photo_dlg_open(ui)) {
    return ctui_wm_photo_dlg_key(ui, kp);
  }
  if (ctui_wm_photo_busy(ui)) {
    if (kp->type == CTUI_KEY_ESC) {
      ctui_wm_photo_job_cancel(ui);
    }
    return 1;
  }
  int act = 0, arg = 0;
  int r = ctui_wm_photo_menus_key(&ui->menus, kp, &act, &arg);
  if (r == CTUI_WM_PHOTO_MENU_CHOSEN) {
    ctui_wm_photo_dirty_all(ui);
    ctui_wm_photo_act(ui, act, arg);
    return 1;
  }
  if (r != CTUI_WM_PHOTO_MENU_NONE) {
    ctui_wm_photo_dirty_all(ui);
    return 1;
  }
  int shift = (kp->mods & CTUI_MOD_SHIFT) != 0,
      alt = (kp->mods & CTUI_MOD_ALT) != 0;
  int letter = ctrl_of(kp);
  if (letter) {
    if (letter >= 'a' && letter <= 'z' && (kp->ch >= 1 && kp->ch <= 26) == 0) {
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
  switch (kp->type) {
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
    } else if (ui->tool == PHOTO_TOOL_POLYGON && ui->npath >= 3) {
      ctui_wm_photo_polygon_close(ui);
    }
    ctui_wm_photo_dirty_all(ui);
    return 1;
  case CTUI_KEY_DELETE:
    if (ui->have_doc) {
      if (alt) {
        ctui_wm_photo_fill(ui, "Fill", ui->fg, 1);
      } else {
        ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_CLEAR, 0);
      }
    }
    return 1;
  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    if (kp->type == CTUI_KEY_BACKTAB || shift) {
      ui->hide_pals = !ui->hide_pals;
    } else {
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
    } else {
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
    if (ui->have_doc) { /* the arrows scroll */
      double step = (kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT
                         ? ui->view.vw
                         : ui->view.vh) /
                    (shift ? 2.0 : 10.0) / ui->view.zoom;
      if (kp->type == CTUI_KEY_LEFT) {
        ui->view.cx -= step;
      } else if (kp->type == CTUI_KEY_RIGHT) {
        ui->view.cx += step;
      } else if (kp->type == CTUI_KEY_UP) {
        ui->view.cy -= step;
      } else {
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
  if (alt && kp->ch != 8 && kp->ch != 127) {
    return 0;
  }
  switch (kp->ch) {
  case 8:
  case 127: { /* Backspace: as Delete */
    CTUI_KEYPRESS_EVENT_DATA del = {.type = CTUI_KEY_DELETE, .mods = kp->mods};
    CTUI_EVENT e = {.event_data = &del};
    return ctui_wm_photo_on_key(&ui->root, &e);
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
    unsigned char t[3];
    memcpy(t, ui->fg, 3);
    memcpy(ui->fg, ui->bg, 3);
    memcpy(ui->bg, t, 3);
    ctui_wm_photo_rgb_sync(ui);
    ctui_wm_photo_dirty_all(ui);
    return 1;
  }
  case '?':
    ctui_wm_photo_act(ui, CTUI_WM_PHOTO_ACT_KEYS, 0);
    return 1;
  default:
    return tool_key(ui, kp->ch);
  }
}

/* --- the mouse --- */

/* the pointer's shape (kitty's OSC 22, CSS names): the tool's over the
 * picture, the arrow elsewhere; sent only when it changes */
static void pointer(PHOTO_UI *ui, const char *shape) {
  if (ui->in.pointer == shape) {
    return;
  }
  ui->in.pointer = shape;
  printf("\x1b]22;=%s\x1b\\", shape);
  fflush(stdout);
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

static int menus_mouse_now(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *m, int px,
                           int py);

/* the menus' part of the mouse: 1 when it was theirs (-1: and nothing to
 * draw: a motion over the same item), 0 not theirs; the chrome repainted
 * only when what's open or highlighted changed */
static int menus_mouse(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *m, int px,
                       int py) {
  int open = ui->menus.open, depth = ui->menus.depth;
  int cur[CTUI_WM_PHOTO_DEPTH];
  memcpy(cur, ui->menus.cur, sizeof cur);
  int dirty = ui->chrome_dirty;
  int r = menus_mouse_now(ui, m, px, py);
  if (!dirty && m->action == CTUI_MOUSE_MOTION && open == ui->menus.open &&
      depth == ui->menus.depth && !memcmp(cur, ui->menus.cur, sizeof cur)) {
    ui->chrome_dirty = 0;
    return r ? -1 : 0;
  }
  return r;
}

static int menus_mouse_now(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *m, int px,
                           int py) {
  int col = px / ui->cw, row = py / ui->ch;
  /* the drop-downs, deepest first */
  for (int k = ui->menus.depth - 1; k >= 0; k--) {
    PHOTO_BOX b;
    if (!ctui_wm_photo_menu_box(ui, k, &b) ||
        !ctui_wm_photo_in(ui, &b, px, py)) {
      continue;
    }
    int i = row - b.row - 1;
    if (m->action == CTUI_MOUSE_MOTION) {
      ctui_wm_photo_menus_hover(&ui->menus, k, i);
    } else if (m->action == CTUI_MOUSE_RELEASE ||
               m->action == CTUI_MOUSE_PRESS) {
      int act = 0, arg = 0;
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
      int w, c = ctui_wm_photo_title_col(i, &w);
      if (col >= c && col < c + w) {
        if (m->action == CTUI_MOUSE_PRESS) {
          if (ui->menus.open == i) {
            ctui_wm_photo_menus_close(&ui->menus);
          } else {
            ctui_wm_photo_menus_open(&ui->menus, i);
          }
        } else if (m->action == CTUI_MOUSE_MOTION && ui->menus.open >= 0 &&
                   ui->menus.open != i) {
          ctui_wm_photo_menus_open(&ui->menus, i);
        }
        ui->chrome_dirty = 1;
        return 1;
      }
    }
  }
  if (ui->menus.open >= 0) {
    if (m->action == CTUI_MOUSE_PRESS) {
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
  const PHOTO_BOX *b = vertical ? &ui->lay.vscroll : &ui->lay.hscroll;
  double t = vertical ? (double)(py - b->row * ui->ch) / (b->rows * ui->ch)
                      : (double)(px - b->col * ui->cw) / (b->cols * ui->cw);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  if (vertical) {
    ui->view.cy = t * ui->doc.h;
  } else {
    ui->view.cx = t * ui->doc.w;
  }
  ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
  ui->fitted = 0;
  ctui_wm_photo_dirty_all(ui);
}

/* a press anywhere outside the picture: 1 when something took it */
static int chrome_press(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *m, int px,
                        int py) {
  /* the options bar */
  if (ctui_wm_photo_in(ui, &ui->lay.options, px, py)) {
    for (int i = 0; i < ui->tools[ui->tool].nopt; i++) {
      int col, part;
      PHOTO_ROWFMT f;
      if (ctui_wm_photo_options_row(ui, i, &col, &f) && px >= col * ui->cw &&
          px < (col + ctui_wm_photo_row_cols(&f)) * ui->cw) {
        ctui_wm_photo_row_mouse(ui, &ui->tools[ui->tool].opt[i],
                                ui->lay.options.row, col, &f, px, 1, &part);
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
      PHOTO_BOX b = ctui_wm_photo_tool_box(ui, i);
      if (ctui_wm_photo_in(ui, &b, px, py)) {
        ctui_wm_photo_set_tool(ui, (PHOTO_TOOL)i);
        return 1;
      }
    }
    int s = ctui_wm_photo_swatch_at(ui, px, py);
    if (s == 2 || s == 3) {
      CTUI_KEYPRESS_EVENT_DATA kp = {.type = CTUI_KEY_CHAR,
                                     .ch = s == 2 ? 'x' : 'd'};
      CTUI_EVENT ev = {.event_data = &kp};
      ctui_wm_photo_on_key(&ui->root, &ev);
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
      } else if (ctui_wm_photo_nav_at(ui, px, py)) {
        ui->in.drag = DRAG_NAV;
        ctui_wm_photo_dirty_all(ui);
      }
      return 1;
    }
    for (int k = 0; k < 3; k++) {
      int row, col, part;
      PHOTO_ROWFMT f;
      if (ctui_wm_photo_rgb_row(ui, k, &row, &col, &f) && py / ui->ch == row) {
        ctui_wm_photo_row_mouse(ui, &ui->rgb[k], row, col, &f, px, 1, &part);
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
      int s = first + py / ui->ch - h->row - 1;
      if (s >= 0 && s <= ui->doc.n) {
        int w = ui->doc.w, hh = ui->doc.h;
        ctui_wm_photo_doc_goto(&ui->doc, s);
        if (w != ui->doc.w || hh != ui->doc.h) {
          ctui_wm_photo_reset_view(ui);
        } else {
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
  (void)m;
  return 0;
}

int ctui_wm_photo_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  PHOTO_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int px = m->px >= 0 ? m->px : m->col * ui->cw + ui->cw / 2;
  int py = m->py >= 0 ? m->py : m->row * ui->ch + ui->ch / 2;
  if (ctui_wm_photo_raw_open(ui) || ctui_wm_photo_dlg_open(ui) ||
      ui->menus.open >= 0) {
    pointer(ui, "default");
  }
  if (ctui_wm_photo_raw_open(ui)) {
    return ctui_wm_photo_raw_mouse(ui, m, px, py);
  }
  if (ctui_wm_photo_dlg_open(ui)) {
    return ctui_wm_photo_dlg_mouse(ui, m, px, py);
  }
  if (ctui_wm_photo_busy(ui)) {
    return 0;
  }
  if ((ui->menus.open >= 0 || py < ui->ch) && ui->in.drag == DRAG_NONE) {
    int r = menus_mouse(ui, m, px, py);
    if (r) {
      return r > 0;
    }
  }
  int over_pic = ui->have_doc && ctui_wm_photo_in(ui, &ui->lay.canvas, px, py);
  pointer(ui, ui->in.drag == DRAG_PAN ? "grabbing"
              : over_pic || ui->in.drag == DRAG_TOOL
                  ? tool_pointer(ui, (int)m->mods)
                  : "default");
  /* the Info palette (text: no repaint) and the brush's outline follow
   * the pointer */
  int moved = 0;
  if (m->action == CTUI_MOUSE_MOTION || m->action == CTUI_MOUSE_PRESS) {
    int x = -1, y = -1;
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
      double ix, iy;
      ctui_wm_photo_to_pic(ui, px, py, &ix, &iy);
      ui->ox1 = ix;
      ui->oy1 = iy;
      ui->pic_dirty = 1;
    }
  }
  switch (m->action) {
  case CTUI_MOUSE_SCROLL_UP:
  case CTUI_MOUSE_SCROLL_DOWN: {
    if (!over_pic) {
      return 0;
    }
    int dir = m->action == CTUI_MOUSE_SCROLL_UP ? 1 : -1;
    if (m->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT)) {
      ctui_wm_photo_zoom_to(ui, ctui_wm_photo_view_step(ui->view.zoom, dir),
                            px - ui->lay.canvas.col * ui->cw,
                            py - ui->lay.canvas.row * ui->ch);
    } else {
      double step = 3.0 * ui->ch / ui->view.zoom * dir;
      if (m->mods & CTUI_MOD_SHIFT) {
        ui->view.cx -= step;
      } else {
        ui->view.cy -= step;
      }
      ctui_wm_photo_view_clamp(&ui->view, ui->doc.w, ui->doc.h);
      ui->fitted = 0;
      ctui_wm_photo_dirty_all(ui);
    }
    return 1;
  }
  case CTUI_MOUSE_PRESS:
    if (m->button == 1 && over_pic) { /* the middle button pans, any tool */
      ui->in.drag = DRAG_PAN;
      ui->in.pan_cx = ui->view.cx;
      ui->in.pan_cy = ui->view.cy;
      ui->in.pan_px = px;
      ui->in.pan_py = py;
      return 1;
    }
    if (m->button != 0 && !(m->button == 2 && ui->tool == PHOTO_TOOL_ZOOM)) {
      return 0;
    }
    if (chrome_press(ui, m, px, py)) {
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
      ctui_wm_photo_tool_press(ui, px, py, m->mods, m->button);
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
      int col, part;
      PHOTO_ROWFMT f;
      if (ctui_wm_photo_options_row(ui, ui->in.drag_i, &col, &f)) {
        ctui_wm_photo_row_mouse(ui, &ui->tools[ui->tool].opt[ui->in.drag_i],
                                ui->lay.options.row, col, &f, px, 0, &part);
        ui->chrome_dirty = 1;
      }
      return 1;
    }
    case DRAG_RGB: {
      int row, col, part;
      PHOTO_ROWFMT f;
      if (ctui_wm_photo_rgb_row(ui, ui->in.drag_i, &row, &col, &f)) {
        ctui_wm_photo_row_mouse(ui, &ui->rgb[ui->in.drag_i], row, col, &f, px,
                                0, &part);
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
      if (m->button >= 0) {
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
    DRAG d = ui->in.drag;
    ui->in.drag = DRAG_NONE;
    if (d == DRAG_TOOL) {
      ctui_wm_photo_tool_release(ui, px, py);
      return 1;
    }
    return d != DRAG_NONE;
  }
  default:
    return 0;
  }
}

/* the tick: the ants march, a frame kitty wasn't ready for is retried */
int ctui_wm_photo_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  PHOTO_UI *ui = self->widget_data;
  (void)ev;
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
