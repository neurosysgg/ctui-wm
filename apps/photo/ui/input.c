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

/* what a press started and the drag carries on */
typedef enum {
  DRAG_NONE,
  DRAG_OPTION,  /* an options bar row: g_drag_i */
  DRAG_RGB,     /* a Color palette row */
  DRAG_NAV,     /* the Navigator's box */
  DRAG_NAVZOOM, /* its zoom slider */
  DRAG_VSCROLL,
  DRAG_HSCROLL,
  DRAG_TOOL, /* the tool on the picture */
  DRAG_PAN,  /* the hand, or the middle button */
} DRAG;

static DRAG g_drag;
static int g_drag_i;
static int g_last_px, g_last_py;  /* the pointer's last pixel */
static double g_pan_cx, g_pan_cy; /* the view's centre at the press */
static int g_pan_px, g_pan_py;
int g_undo_toggled; /* Ctrl+Z just undid: again redoes */

/* --- small helpers --- */

void ctui_wm_photo_dirty_all(void) { g_chrome_dirty = g_pic_dirty = 1; }

CTUI_WM_PHOTO_RECT ctui_wm_photo_full_rect(void) {
  return (CTUI_WM_PHOTO_RECT){0, 0, g_doc.w, g_doc.h};
}

/* where a change inside the selection lands: its box, else everything */
CTUI_WM_PHOTO_RECT ctui_wm_photo_work_rect(void) {
  CTUI_WM_PHOTO_RECT r;
  if (ctui_wm_photo_doc_sel_box(&g_doc, &r) == 0) {
    return r;
  }
  return ctui_wm_photo_full_rect();
}

void ctui_wm_photo_path_add(double x, double y) {
  if (g_npath == g_cappath) {
    int cap = g_cappath ? g_cappath * 2 : 256;
    double *np = realloc(g_path, (size_t)cap * 2 * sizeof *np);
    if (!np) {
      return;
    }
    g_path = np;
    g_cappath = cap;
  }
  g_path[2 * g_npath] = x;
  g_path[2 * g_npath + 1] = y;
  g_npath++;
}

/* a new selection step from mask (taken over; NULL clears) met with the
 * current one by mode, feathered by the tool's option */
void ctui_wm_photo_select_with(const char *label, unsigned char *mask,
                               CTUI_WM_PHOTO_SEL_MODE mode) {
  unsigned char *m =
      mask ? ctui_wm_photo_sel_combine(g_doc.mask, mask, g_doc.w, g_doc.h, mode)
           : NULL;
  free(mask);
  double feather = ctui_wm_photo_opt(g_tool, "feather", 0);
  if (m && feather > 0) {
    g_ops->modify(m, g_doc.w, g_doc.h, "feather", feather, NULL, 0);
  }
  ctui_wm_photo_doc_select(&g_doc, label, m);
  g_undo_toggled = 0;
  ctui_wm_photo_dirty_all();
}

void ctui_wm_photo_set_tool(PHOTO_TOOL t) {
  if (g_crop && t != PHOTO_TOOL_CROP) {
    g_crop = 0;
    g_over = PHOTO_OVER_NONE;
  }
  g_tool = t;
  g_npath = 0;
  g_over = g_crop ? g_over : PHOTO_OVER_NONE;
  g_status[0] = '\0';
  ctui_wm_photo_dirty_all();
}

void ctui_wm_photo_zoom_to(double z, double sx, double sy) {
  if (!g_have_doc) {
    return;
  }
  ctui_wm_photo_view_zoom_at(&g_view, z, sx, sy);
  ctui_wm_photo_view_clamp(&g_view, g_doc.w, g_doc.h);
  g_fitted = 0;
  ctui_wm_photo_dirty_all();
}

void ctui_wm_photo_zoom_step(int dir) {
  ctui_wm_photo_zoom_to(ctui_wm_photo_view_step(g_view.zoom, dir),
                        g_view.vw / 2.0, g_view.vh / 2.0);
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
static int adjust_key(int letter, int shift, int alt) {
  static const struct {
    int key, shift, alt;
    const char *id;
  } A[] = {{'l', 0, 0, "levels"},     {'m', 0, 0, "curves"},
           {'l', 1, 0, "autoLevels"}, {'u', 0, 0, "hueSaturation"},
           {'u', 1, 0, "desaturate"}, {'b', 0, 0, "colorBalance"},
           {'b', 1, 1, "blackWhite"}, {'i', 0, 0, "invert"}};
  for (size_t i = 0; i < sizeof A / sizeof *A; i++) {
    if (A[i].key == letter && A[i].shift == shift && A[i].alt == alt) {
      for (int k = 0; k < g_menus.nitems; k++) {
        if (!strcmp(g_menus.items[k]->id, A[i].id)) {
          ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_ITEM, k);
          return 1;
        }
      }
    }
  }
  return 0;
}

static int tool_key(uint32_t ch) {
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
    if (g_tool == PHOTO_TOOL_TONE) {
      CTUI_WM_PHOTO_PARAM *k = &g_tools[PHOTO_TOOL_TONE].opt[0];
      k->value = ((int)k->value + 1) % (k->nchoices ? k->nchoices : 1);
      ctui_wm_photo_dirty_all();
    } else {
      ctui_wm_photo_set_tool(PHOTO_TOOL_TONE);
    }
    return 1;
  }
  for (size_t i = 0; i < sizeof K / sizeof *K; i++) {
    if (K[i].key == c) {
      ctui_wm_photo_set_tool(g_tool == K[i].a ? K[i].b : K[i].a);
      return 1;
    }
  }
  return 0;
}

/* [ and ]: the brush's size by Photoshop's steps */
static void brush_size(int dir) {
  for (int i = 0; i < g_tools[g_tool].nopt; i++) {
    CTUI_WM_PHOTO_PARAM *p = &g_tools[g_tool].opt[i];
    if (!strcmp(p->key, "size")) {
      double v = p->value;
      double step = v < 10 ? 1 : v < 100 ? 10 : v < 200 ? 25 : 50;
      p->value = ctui_wm_photo_param_snap(p, v + dir * step);
      ctui_wm_photo_dirty_all();
    }
  }
}

int ctui_wm_photo_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (ctui_wm_photo_raw_open()) {
    return ctui_wm_photo_raw_key(kp);
  }
  if (ctui_wm_photo_dlg_open()) {
    return ctui_wm_photo_dlg_key(kp);
  }
  if (ctui_wm_photo_busy()) {
    if (kp->type == CTUI_KEY_ESC) {
      ctui_wm_photo_job_cancel();
    }
    return 1;
  }
  int act = 0, arg = 0;
  int r = ctui_wm_photo_menus_key(&g_menus, kp, &act, &arg);
  if (r == CTUI_WM_PHOTO_MENU_CHOSEN) {
    ctui_wm_photo_dirty_all();
    ctui_wm_photo_act(act, arg);
    return 1;
  }
  if (r != CTUI_WM_PHOTO_MENU_NONE) {
    ctui_wm_photo_dirty_all();
    return 1;
  }
  int shift = (kp->mods & CTUI_MOD_SHIFT) != 0,
      alt = (kp->mods & CTUI_MOD_ALT) != 0;
  int letter = ctrl_of(kp);
  if (letter) {
    if (letter >= 'a' && letter <= 'z' && (kp->ch >= 1 && kp->ch <= 26) == 0) {
      /* a kitty report: shift came as a mod */
    }
    if (adjust_key(letter, shift, alt)) {
      return 1;
    }
    for (size_t i = 0; i < sizeof SHORTCUTS / sizeof *SHORTCUTS; i++) {
      if (SHORTCUTS[i].key == letter && SHORTCUTS[i].shift == shift &&
          SHORTCUTS[i].alt == alt) {
        ctui_wm_photo_act(SHORTCUTS[i].act, SHORTCUTS[i].arg);
        return 1;
      }
    }
    return 1;
  }
  switch (kp->type) {
  case CTUI_KEY_ESC:
    if (g_over != PHOTO_OVER_NONE || g_crop || g_npath) {
      g_crop = 0;
      g_npath = 0;
      g_over = PHOTO_OVER_NONE;
      ctui_wm_photo_dirty_all();
    }
    return 1;
  case CTUI_KEY_ENTER:
    if (g_crop) {
      ctui_wm_photo_crop_box();
    } else if (g_tool == PHOTO_TOOL_POLYGON && g_npath >= 3) {
      ctui_wm_photo_polygon_close();
    }
    ctui_wm_photo_dirty_all();
    return 1;
  case CTUI_KEY_DELETE:
    if (g_have_doc) {
      if (alt) {
        ctui_wm_photo_fill("Fill", g_fg, 1);
      } else {
        ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_CLEAR, 0);
      }
    }
    return 1;
  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    if (kp->type == CTUI_KEY_BACKTAB || shift) {
      g_hide_pals = !g_hide_pals;
    } else {
      g_hide_all = !g_hide_all;
    }
    ctui_wm_photo_layout(g_rows, g_cols);
    ctui_wm_photo_canvas_resize();
    ctui_wm_photo_dirty_all();
    return 1;
  case CTUI_KEY_F1:
    ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_KEYS, 0);
    return 1;
  case CTUI_KEY_F5:
    if (shift) {
      ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_FILL, 0);
    }
    return 1;
  case CTUI_KEY_F6:
    if (shift) {
      ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_MODIFY, 4);
    } else {
      ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_PALETTE, CTUI_WM_PHOTO_PAL_COLOR);
    }
    return 1;
  case CTUI_KEY_F8:
    ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_PALETTE, CTUI_WM_PHOTO_PAL_INFO);
    return 1;
  case CTUI_KEY_F12:
    ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_REVERT, 0);
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT:
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    if (g_have_doc) { /* the arrows scroll */
      double step = (kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT
                         ? g_view.vw
                         : g_view.vh) /
                    (shift ? 2.0 : 10.0) / g_view.zoom;
      if (kp->type == CTUI_KEY_LEFT) {
        g_view.cx -= step;
      } else if (kp->type == CTUI_KEY_RIGHT) {
        g_view.cx += step;
      } else if (kp->type == CTUI_KEY_UP) {
        g_view.cy -= step;
      } else {
        g_view.cy += step;
      }
      ctui_wm_photo_view_clamp(&g_view, g_doc.w, g_doc.h);
      g_fitted = 0;
      ctui_wm_photo_dirty_all();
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
    return ctui_wm_photo_on_key(&g_root, &e);
  }
  case '[':
    brush_size(-1);
    return 1;
  case ']':
    brush_size(1);
    return 1;
  case 'd':
  case 'D':
    memset(g_fg, 0, 3);
    memset(g_bg, 255, 3);
    ctui_wm_photo_rgb_sync();
    ctui_wm_photo_dirty_all();
    return 1;
  case 'x':
  case 'X': {
    unsigned char t[3];
    memcpy(t, g_fg, 3);
    memcpy(g_fg, g_bg, 3);
    memcpy(g_bg, t, 3);
    ctui_wm_photo_rgb_sync();
    ctui_wm_photo_dirty_all();
    return 1;
  }
  case '?':
    ctui_wm_photo_act(CTUI_WM_PHOTO_ACT_KEYS, 0);
    return 1;
  default:
    return tool_key(kp->ch);
  }
}

/* --- the mouse --- */

/* the pointer's shape (kitty's OSC 22, CSS names): the tool's over the
 * picture, the arrow elsewhere; sent only when it changes */
static void pointer(const char *shape) {
  static const char *now;
  if (now == shape) {
    return;
  }
  now = shape;
  printf("\x1b]22;=%s\x1b\\", shape);
  fflush(stdout);
}

static const char *tool_pointer(int mods) {
  switch (g_tool) {
  case PHOTO_TOOL_HAND:
    return g_drag == DRAG_PAN ? "grabbing" : "grab";
  case PHOTO_TOOL_ZOOM:
    return mods & CTUI_MOD_ALT ? "zoom-out" : "zoom-in";
  default:
    return "crosshair";
  }
}

static int menus_mouse_now(const CTUI_MOUSE_EVENT_DATA *m, int px, int py);

/* the menus' part of the mouse: 1 when it was theirs (-1: and nothing to
 * draw: a motion over the same item), 0 not theirs; the chrome repainted
 * only when what's open or highlighted changed */
static int menus_mouse(const CTUI_MOUSE_EVENT_DATA *m, int px, int py) {
  int open = g_menus.open, depth = g_menus.depth;
  int cur[CTUI_WM_PHOTO_DEPTH];
  memcpy(cur, g_menus.cur, sizeof cur);
  int dirty = g_chrome_dirty;
  int r = menus_mouse_now(m, px, py);
  if (!dirty && m->action == CTUI_MOUSE_MOTION && open == g_menus.open &&
      depth == g_menus.depth && !memcmp(cur, g_menus.cur, sizeof cur)) {
    g_chrome_dirty = 0;
    return r ? -1 : 0;
  }
  return r;
}

static int menus_mouse_now(const CTUI_MOUSE_EVENT_DATA *m, int px, int py) {
  int col = px / g_cw, row = py / g_ch;
  /* the drop-downs, deepest first */
  for (int k = g_menus.depth - 1; k >= 0; k--) {
    PHOTO_BOX b;
    if (!ctui_wm_photo_menu_box(k, &b) || !ctui_wm_photo_in(&b, px, py)) {
      continue;
    }
    int i = row - b.row - 1;
    if (m->action == CTUI_MOUSE_MOTION) {
      ctui_wm_photo_menus_hover(&g_menus, k, i);
    } else if (m->action == CTUI_MOUSE_RELEASE ||
               m->action == CTUI_MOUSE_PRESS) {
      int act = 0, arg = 0;
      if (ctui_wm_photo_menus_pick(&g_menus, k, i, &act, &arg) ==
          CTUI_WM_PHOTO_MENU_CHOSEN) {
        ctui_wm_photo_dirty_all();
        ctui_wm_photo_act(act, arg);
      }
    }
    g_chrome_dirty = 1;
    return 1;
  }
  if (row == 0) {
    for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
      int w, c = ctui_wm_photo_title_col(i, &w);
      if (col >= c && col < c + w) {
        if (m->action == CTUI_MOUSE_PRESS) {
          if (g_menus.open == i) {
            ctui_wm_photo_menus_close(&g_menus);
          } else {
            ctui_wm_photo_menus_open(&g_menus, i);
          }
        } else if (m->action == CTUI_MOUSE_MOTION && g_menus.open >= 0 &&
                   g_menus.open != i) {
          ctui_wm_photo_menus_open(&g_menus, i);
        }
        g_chrome_dirty = 1;
        return 1;
      }
    }
  }
  if (g_menus.open >= 0) {
    if (m->action == CTUI_MOUSE_PRESS) {
      ctui_wm_photo_menus_close(&g_menus);
      g_chrome_dirty = 1;
    }
    return 1;
  }
  return 0;
}

static void pan_to(int px, int py) {
  g_view.cx = g_pan_cx - (px - g_pan_px) / g_view.zoom;
  g_view.cy = g_pan_cy - (py - g_pan_py) / g_view.zoom;
  ctui_wm_photo_view_clamp(&g_view, g_doc.w, g_doc.h);
  g_fitted = 0;
  ctui_wm_photo_dirty_all();
}

/* a scroll bar's press / drag: the view centred where it points */
static void scroll_to(int vertical, int px, int py) {
  const PHOTO_BOX *b = vertical ? &g_lay.vscroll : &g_lay.hscroll;
  double t = vertical ? (double)(py - b->row * g_ch) / (b->rows * g_ch)
                      : (double)(px - b->col * g_cw) / (b->cols * g_cw);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  if (vertical) {
    g_view.cy = t * g_doc.h;
  } else {
    g_view.cx = t * g_doc.w;
  }
  ctui_wm_photo_view_clamp(&g_view, g_doc.w, g_doc.h);
  g_fitted = 0;
  ctui_wm_photo_dirty_all();
}

/* a press anywhere outside the picture: 1 when something took it */
static int chrome_press(const CTUI_MOUSE_EVENT_DATA *m, int px, int py) {
  /* the options bar */
  if (ctui_wm_photo_in(&g_lay.options, px, py)) {
    for (int i = 0; i < g_tools[g_tool].nopt; i++) {
      int col, part;
      PHOTO_ROWFMT f;
      if (ctui_wm_photo_options_row(i, &col, &f) && px >= col * g_cw &&
          px < (col + ctui_wm_photo_row_cols(&f)) * g_cw) {
        ctui_wm_photo_row_mouse(&g_tools[g_tool].opt[i], g_lay.options.row, col,
                                &f, px, 1, &part);
        g_drag = DRAG_OPTION;
        g_drag_i = i;
        g_chrome_dirty = 1;
        return 1;
      }
    }
    return 1;
  }
  /* the toolbox */
  if (ctui_wm_photo_in(&g_lay.tools, px, py)) {
    for (int i = 0; i < PHOTO_TOOLS; i++) {
      PHOTO_BOX b = ctui_wm_photo_tool_box(i);
      if (ctui_wm_photo_in(&b, px, py)) {
        ctui_wm_photo_set_tool((PHOTO_TOOL)i);
        return 1;
      }
    }
    int s = ctui_wm_photo_swatch_at(px, py);
    if (s == 2 || s == 3) {
      CTUI_KEYPRESS_EVENT_DATA kp = {.type = CTUI_KEY_CHAR,
                                     .ch = s == 2 ? 'x' : 'd'};
      CTUI_EVENT ev = {.event_data = &kp};
      ctui_wm_photo_on_key(&g_root, &ev);
    }
    return 1;
  }
  /* the palettes */
  if (ctui_wm_photo_in(&g_lay.palettes, px, py)) {
    if (ctui_wm_photo_in(&g_lay.pal[CTUI_WM_PHOTO_PAL_NAVIGATOR], px, py)) {
      if (ctui_wm_photo_nav_zoom_at(px, py, 1)) {
        g_drag = DRAG_NAVZOOM;
        ctui_wm_photo_dirty_all();
      } else if (ctui_wm_photo_nav_at(px, py)) {
        g_drag = DRAG_NAV;
        ctui_wm_photo_dirty_all();
      }
      return 1;
    }
    for (int k = 0; k < 3; k++) {
      int row, col, part;
      PHOTO_ROWFMT f;
      if (ctui_wm_photo_rgb_row(k, &row, &col, &f) && py / g_ch == row) {
        ctui_wm_photo_row_mouse(&g_rgb[k], row, col, &f, px, 1, &part);
        g_fg[k] = (unsigned char)g_rgb[k].value;
        g_drag = DRAG_RGB;
        g_drag_i = k;
        g_chrome_dirty = 1;
        return 1;
      }
    }
    const PHOTO_BOX *h = &g_lay.pal[CTUI_WM_PHOTO_PAL_HISTORY];
    if (g_have_doc && ctui_wm_photo_in(h, px, py)) {
      int first;
      ctui_wm_photo_history_rows(&first);
      int s = first + py / g_ch - h->row - 1;
      if (s >= 0 && s <= g_doc.n) {
        int w = g_doc.w, hh = g_doc.h;
        ctui_wm_photo_doc_goto(&g_doc, s);
        if (w != g_doc.w || hh != g_doc.h) {
          ctui_wm_photo_reset_view();
        } else {
          ctui_wm_photo_changed((CTUI_WM_PHOTO_RECT){0, 0, 0, 0});
        }
        ctui_wm_photo_title_set();
      }
    }
    return 1;
  }
  if (g_have_doc && ctui_wm_photo_in(&g_lay.vscroll, px, py)) {
    g_drag = DRAG_VSCROLL;
    scroll_to(1, px, py);
    return 1;
  }
  if (g_have_doc && ctui_wm_photo_in(&g_lay.hscroll, px, py)) {
    g_drag = DRAG_HSCROLL;
    scroll_to(0, px, py);
    return 1;
  }
  (void)m;
  return 0;
}

int ctui_wm_photo_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int px = m->px >= 0 ? m->px : m->col * g_cw + g_cw / 2;
  int py = m->py >= 0 ? m->py : m->row * g_ch + g_ch / 2;
  g_last_px = px;
  g_last_py = py;
  if (ctui_wm_photo_raw_open() || ctui_wm_photo_dlg_open() ||
      g_menus.open >= 0) {
    pointer("default");
  }
  if (ctui_wm_photo_raw_open()) {
    return ctui_wm_photo_raw_mouse(m, px, py);
  }
  if (ctui_wm_photo_dlg_open()) {
    return ctui_wm_photo_dlg_mouse(m, px, py);
  }
  if (ctui_wm_photo_busy()) {
    return 0;
  }
  if ((g_menus.open >= 0 || py < g_ch) && g_drag == DRAG_NONE) {
    int r = menus_mouse(m, px, py);
    if (r) {
      return r > 0;
    }
  }
  int over_pic = g_have_doc && ctui_wm_photo_in(&g_lay.canvas, px, py);
  pointer(g_drag == DRAG_PAN                ? "grabbing"
          : over_pic || g_drag == DRAG_TOOL ? tool_pointer((int)m->mods)
                                            : "default");
  /* the Info palette (text: no repaint) and the brush's outline follow
   * the pointer */
  int moved = 0;
  if (m->action == CTUI_MOUSE_MOTION || m->action == CTUI_MOUSE_PRESS) {
    int x = -1, y = -1;
    if (over_pic) {
      ctui_wm_photo_pic_xy(px, py, &x, &y);
    }
    if (x != g_info_x || y != g_info_y) {
      g_info_x = x;
      g_info_y = y;
      moved = g_lay.pal[CTUI_WM_PHOTO_PAL_INFO].rows > 0;
    }
    int bx = over_pic ? px - g_lay.canvas.col * g_cw : -1;
    int by = over_pic ? py - g_lay.canvas.row * g_ch : -1;
    if (bx != g_brush_x || by != g_brush_y) {
      g_brush_x = bx;
      g_brush_y = by;
      g_pic_dirty = 1;
    }
    if (g_tool == PHOTO_TOOL_POLYGON && g_npath > 0 && over_pic) {
      double ix, iy;
      ctui_wm_photo_to_pic(px, py, &ix, &iy);
      g_ox1 = ix;
      g_oy1 = iy;
      g_pic_dirty = 1;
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
      ctui_wm_photo_zoom_to(ctui_wm_photo_view_step(g_view.zoom, dir),
                            px - g_lay.canvas.col * g_cw,
                            py - g_lay.canvas.row * g_ch);
    } else {
      double step = 3.0 * g_ch / g_view.zoom * dir;
      if (m->mods & CTUI_MOD_SHIFT) {
        g_view.cx -= step;
      } else {
        g_view.cy -= step;
      }
      ctui_wm_photo_view_clamp(&g_view, g_doc.w, g_doc.h);
      g_fitted = 0;
      ctui_wm_photo_dirty_all();
    }
    return 1;
  }
  case CTUI_MOUSE_PRESS:
    if (m->button == 1 && over_pic) { /* the middle button pans, any tool */
      g_drag = DRAG_PAN;
      g_pan_cx = g_view.cx;
      g_pan_cy = g_view.cy;
      g_pan_px = px;
      g_pan_py = py;
      return 1;
    }
    if (m->button != 0 && !(m->button == 2 && g_tool == PHOTO_TOOL_ZOOM)) {
      return 0;
    }
    if (chrome_press(m, px, py)) {
      return 1;
    }
    if (over_pic) {
      if (g_tool == PHOTO_TOOL_HAND) {
        g_drag = DRAG_PAN;
        g_pan_cx = g_view.cx;
        g_pan_cy = g_view.cy;
        g_pan_px = px;
        g_pan_py = py;
        return 1;
      }
      g_drag = DRAG_TOOL;
      ctui_wm_photo_tool_press(px, py, m->mods, m->button);
      if (g_tool == PHOTO_TOOL_POLYGON || g_tool == PHOTO_TOOL_WAND ||
          g_tool == PHOTO_TOOL_BUCKET || g_tool == PHOTO_TOOL_EYEDROPPER ||
          g_tool == PHOTO_TOOL_ZOOM) {
        g_drag = DRAG_NONE; /* a click, nothing dragged */
      }
      return 1;
    }
    return 0;
  case CTUI_MOUSE_MOTION:
    switch (g_drag) {
    case DRAG_OPTION: {
      int col, part;
      PHOTO_ROWFMT f;
      if (ctui_wm_photo_options_row(g_drag_i, &col, &f)) {
        ctui_wm_photo_row_mouse(&g_tools[g_tool].opt[g_drag_i],
                                g_lay.options.row, col, &f, px, 0, &part);
        g_chrome_dirty = 1;
      }
      return 1;
    }
    case DRAG_RGB: {
      int row, col, part;
      PHOTO_ROWFMT f;
      if (ctui_wm_photo_rgb_row(g_drag_i, &row, &col, &f)) {
        ctui_wm_photo_row_mouse(&g_rgb[g_drag_i], row, col, &f, px, 0, &part);
        g_fg[g_drag_i] = (unsigned char)g_rgb[g_drag_i].value;
        g_chrome_dirty = 1;
      }
      return 1;
    }
    case DRAG_NAV:
      ctui_wm_photo_nav_at(px, py);
      ctui_wm_photo_dirty_all();
      return 1;
    case DRAG_NAVZOOM:
      ctui_wm_photo_nav_zoom_at(px, py, 0);
      ctui_wm_photo_dirty_all();
      return 1;
    case DRAG_VSCROLL:
    case DRAG_HSCROLL:
      scroll_to(g_drag == DRAG_VSCROLL, px, py);
      return 1;
    case DRAG_PAN:
      pan_to(px, py);
      return 1;
    case DRAG_TOOL:
      if (m->button >= 0) {
        ctui_wm_photo_tool_drag(px, py);
        return 1;
      }
      /* a release we never heard: finish it here */
      g_drag = DRAG_NONE;
      ctui_wm_photo_tool_release(px, py);
      return 1;
    default:
      return moved || g_pic_dirty || g_chrome_dirty;
    }
  case CTUI_MOUSE_RELEASE: {
    DRAG d = g_drag;
    g_drag = DRAG_NONE;
    if (d == DRAG_TOOL) {
      ctui_wm_photo_tool_release(px, py);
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
  (void)self;
  (void)ev;
  int changed = 0;
  if (g_have_doc && g_doc.mask && g_edges && !ctui_wm_photo_raw_open()) {
    g_ants = (g_ants + 1) & 7;
    g_pic_dirty = 1;
    changed = 1;
  }
  /* the status bar's "Working... 40%" */
  return changed || g_pic_dirty || g_chrome_dirty || ctui_wm_photo_busy();
}
