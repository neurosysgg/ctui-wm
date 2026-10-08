/* ctui-photo's dialogs (photo_internal.h): one modal box for all of
 * them -- a title bar, parameter rows (rows.c), buttons -- with, for a
 * filter, Photoshop's preview square (the picture at 100% around a point
 * you drag, the filter applied on the worker) and, for an adjustment, the
 * picture itself previewed (the view's pixels adjusted, also on the
 * worker). The app's own: New, Image Size, Canvas Size, Fill, Select >
 * Modify, JPEG Options; and message boxes, Help's keys. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include "look/control.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PARAMS 24
#define PREV_COLS 26
#define PREV_ROWS 12

unsigned char *g_proxy; /* the adjusted view, while previewing on the picture */
int g_proxy_w, g_proxy_h;

static struct {
  PHOTO_DLG_KIND kind;
  int arg;
  char title[80];
  CTUI_WM_PHOTO_ITEM *item;
  CTUI_WM_PHOTO_PARAM own[MAX_PARAMS];
  CTUI_WM_PHOTO_PARAM *params;
  int nparams;
  int adjust;  /* an adjustment: previewed on the picture */
  int boxed;   /* a filter: the preview square */
  int preview; /* "Preview" ticked */
  int focus;   /* a row, then preview's check, then the buttons */
  int editing;
  char edit[32];
  const char *buttons[3];
  int nbuttons;
  char text[1536];
  void (*done)(int);
  /* the preview square: its picture, the point it's centred on */
  unsigned char *prev;
  int pw, ph;
  double pcx, pcy;
  int gen, running, wanted;
  int dragging, drag_row; /* a slider being dragged: its row */
  int drag_px, drag_py;
  double drag_cx, drag_cy;
  PHOTO_BOX box;
  int graph; /* Curves: its graph (curves.c) in the preview's place */
} D;

int ctui_wm_photo_dlg_open(void) { return D.kind != PHOTO_DLG_NONE; }

static void request(void);

/* --- where things are --- */

static PHOTO_ROWFMT row_fmt(void) {
  PHOTO_ROWFMT f = {16, 18, 10};
  return f;
}

static int rows_col(void) {
  return D.box.col + 2 + (D.boxed || D.graph ? PREV_COLS + 2 : 0);
}

static int row_of(int i) { return D.box.row + 2 + i * 2; }

static PHOTO_BOX prev_box(void) {
  return (PHOTO_BOX){D.box.col + 2, D.box.row + 2, PREV_COLS, PREV_ROWS};
}

/* the button row and button i's box */
static PHOTO_BOX button_box(int i) {
  int w = 11;
  int col = D.box.col + D.box.cols - 2 - (D.nbuttons - i) * (w + 1);
  return (PHOTO_BOX){col, D.box.row + D.box.rows - 2, w, 1};
}

static PHOTO_BOX check_box(void) {
  return (PHOTO_BOX){D.box.col + 2, D.box.row + D.box.rows - 2, 12, 1};
}

static int has_check(void) { return D.boxed || D.adjust; }

static int nfocus(void) {
  return D.nparams + (has_check() ? 1 : 0) + D.nbuttons;
}

/* the wrapped message's lines */
static int wrap(const char *text, int width, char lines[][160], int max) {
  int n = 0;
  const char *s = text;
  while (*s && n < max) {
    const char *nl = strchr(s, '\n');
    int len = nl ? (int)(nl - s) : (int)strlen(s);
    if (len > width) {
      int cut = width;
      while (cut > 0 && s[cut] != ' ') {
        cut--;
      }
      len = cut > 0 ? cut : width;
      nl = NULL;
    }
    snprintf(lines[n++], 160, "%.*s", len < 159 ? len : 159, s);
    s += len;
    while (*s == ' ' || (*s == '\n')) {
      if (*s == '\n') {
        s++;
        break;
      }
      s++;
    }
    (void)nl;
  }
  return n;
}

static void layout(void) {
  PHOTO_ROWFMT f = row_fmt();
  int w, h;
  if (D.kind == PHOTO_DLG_MESSAGE || D.kind == PHOTO_DLG_KEYS) {
    w = D.kind == PHOTO_DLG_KEYS ? 66 : 54;
    char lines[64][160];
    int n = wrap(D.text, w - 4, lines, 64);
    h = n + 5;
  } else {
    int rw = ctui_wm_photo_row_cols(&f);
    w = 4 + rw + (D.boxed || D.graph ? PREV_COLS + 2 : 0);
    int content = D.nparams * 2;
    if ((D.boxed || D.graph) && content < PREV_ROWS) {
      content = PREV_ROWS;
    }
    h = 2 + content + 3;
  }
  if (w > g_cols) {
    w = g_cols;
  }
  if (h > g_rows - 2) {
    h = g_rows - 2;
  }
  D.box = (PHOTO_BOX){(g_cols - w) / 2, (g_rows - h) / 2, w, h};
}

/* --- opening --- */

static void reset(void) {
  free(D.prev);
  free(g_proxy);
  g_proxy = NULL;
  memset(&D, 0, sizeof D);
}

static void open_params(PHOTO_DLG_KIND kind, const char *title,
                        CTUI_WM_PHOTO_PARAM *params, int n) {
  int gen = D.gen;
  reset();
  D.gen = gen + 1;
  D.kind = kind;
  snprintf(D.title, sizeof D.title, "%s", title);
  D.params = params;
  D.nparams = n;
  D.buttons[0] = "OK";
  D.buttons[1] = "Cancel";
  D.nbuttons = 2;
  D.preview = 1;
  layout();
  g_chrome_dirty = g_pic_dirty = 1;
}

void ctui_wm_photo_dlg_item(CTUI_WM_PHOTO_ITEM *it) {
  char title[80];
  snprintf(title, sizeof title, "%s", it->label);
  char *dots = strstr(title, "\xe2\x80\xa6");
  if (dots) {
    *dots = '\0';
  }
  open_params(PHOTO_DLG_ITEM, title, it->params, it->nparams);
  D.item = it;
  D.adjust = strstr(it->base, "\"adjust\"") != NULL;
  D.boxed = !D.adjust;
  if (!strcmp(it->id, "curves")) {
    D.graph = 1;
    ctui_wm_photo_curves_reset();
  }
  D.pcx = g_view.cx;
  D.pcy = g_view.cy;
  layout();
  request();
}

void ctui_wm_photo_dlg_kind(PHOTO_DLG_KIND kind, int arg) {
  int n = 0;
  CTUI_WM_PHOTO_PARAM p[8];
  const char *title;
  switch (kind) {
  case PHOTO_DLG_NEW: {
    static const char *const CONTENTS[] = {
        "white",       "White",       "background", "Background Color",
        "transparent", "Transparent", NULL};
    title = "New";
    p[n++] = ctui_wm_photo_param_num("w", "Width", 1, 30000, 1920, 1, "px");
    p[n++] = ctui_wm_photo_param_num("h", "Height", 1, 30000, 1080, 1, "px");
    p[n++] = ctui_wm_photo_param_choice("contents", "Contents", CONTENTS);
    break;
  }
  case PHOTO_DLG_SIZE:
    title = "Image Size";
    p[n++] = ctui_wm_photo_param_num("w", "Width", 1, 30000, g_doc.w, 1, "px");
    p[n++] = ctui_wm_photo_param_num("h", "Height", 1, 30000, g_doc.h, 1, "px");
    p[n++] = ctui_wm_photo_param_bool("keep", "Constrain Proportions", 1);
    break;
  case PHOTO_DLG_CANVAS: {
    static const char *const ANCHOR[] = {
        "c",      "Center", "tl",           "Top Left",    "t",
        "Top",    "tr",     "Top Right",    "l",           "Left",
        "r",      "Right",  "bl",           "Bottom Left", "b",
        "Bottom", "br",     "Bottom Right", NULL};
    title = "Canvas Size";
    p[n++] = ctui_wm_photo_param_num("w", "Width", 1, 30000, g_doc.w, 1, "px");
    p[n++] = ctui_wm_photo_param_num("h", "Height", 1, 30000, g_doc.h, 1, "px");
    p[n++] = ctui_wm_photo_param_choice("anchor", "Anchor", ANCHOR);
    break;
  }
  case PHOTO_DLG_MODIFY: {
    static const char *const T[] = {"Border Selection", "Smooth Selection",
                                    "Expand Selection", "Contract Selection",
                                    "Feather Selection"};
    static const char *const L[] = {"Width", "Sample Radius", "Expand By",
                                    "Contract By", "Feather Radius"};
    title = T[arg < 0 || arg > 4 ? 4 : arg];
    p[n++] = ctui_wm_photo_param_num("r", L[arg < 0 || arg > 4 ? 4 : arg], 1,
                                     arg == 4 ? 250 : 100, arg == 0 ? 10 : 2, 1,
                                     "px");
    break;
  }
  case PHOTO_DLG_FILL: {
    static const char *const USE[] = {
        "fg",    "Foreground Color", "bg",    "Background Color",
        "aware", "Content-Aware",    "black", "Black",
        "gray",  "50% Gray",         "white", "White",
        NULL};
    title = "Fill";
    p[n++] = ctui_wm_photo_param_choice("use", "Use", USE);
    p[n++] = ctui_wm_photo_param_num("opacity", "Opacity", 1, 100, 100, 1, "%");
    break;
  }
  case PHOTO_DLG_JPEG:
    title = "JPEG Options";
    p[n++] =
        ctui_wm_photo_param_num("q", "Quality", 1, 100, arg ? arg : 92, 1, "");
    break;
  case PHOTO_DLG_KEYS:
    reset();
    D.kind = kind;
    snprintf(D.title, sizeof D.title, "Keyboard Shortcuts");
    snprintf(
        D.text, sizeof D.text, "%s",
        "Tools: M marquee (again: ellipse), L lasso (again: polygon), "
        "W magic wand, C crop, J spot healing, S clone stamp, O dodge / burn / sponge, B brush, N pencil, "
        "E eraser, G gradient, K bucket, I eyedropper, H hand, Z zoom\n"
        "[ ] brush size, D default colours, X swap them, Del clears to "
        "the background, Alt+Del fills with the foreground\n"
        "Shift adds to a selection, Alt subtracts, both intersect; "
        "Enter crops / closes a polygon, Esc cancels\n"
        "Ctrl+N new, Ctrl+O open, Ctrl+S save, Ctrl+Shift+S save as, "
        "Ctrl+Q quit\n"
        "Ctrl+Z undo/redo, Ctrl+Shift+Z step forward, Ctrl+Alt+Z step "
        "backward\n"
        "Ctrl+A all, Ctrl+D deselect, Ctrl+Shift+D reselect, "
        "Ctrl+Shift+I inverse, Ctrl+H edges\n"
        "Ctrl+L levels, Ctrl+M curves, Ctrl+U hue/saturation, Ctrl+B colour balance, "
        "Ctrl+I invert, Ctrl+Shift+U desaturate, Ctrl+F last filter, "
        "Ctrl+Shift+A Camera Raw\n"
        "Ctrl+0 fit, Ctrl+1 100%, Ctrl++ / Ctrl+- zoom, the wheel "
        "scrolls (Shift: across, Ctrl: zooms), the middle button "
        "pans\n"
        "Tab hides the toolbox, options and palettes (Shift+Tab: the palettes)\n"
        "F10 or Alt+letter: the menus");
    D.buttons[0] = "OK";
    D.nbuttons = 1;
    layout();
    g_chrome_dirty = 1;
    return;
  default:
    return;
  }
  open_params(kind, title, D.own, n); /* resets D: the rows after */
  for (int i = 0; i < n; i++) {
    D.own[i] = p[i];
  }
  D.arg = arg;
  if (kind == PHOTO_DLG_NEW || kind == PHOTO_DLG_SIZE ||
      kind == PHOTO_DLG_CANVAS) {
    D.focus = 0;
  }
}

void ctui_wm_photo_dlg_message(const char *title, const char *text,
                               const char *b0, const char *b1, const char *b2,
                               void (*done)(int)) {
  reset();
  D.kind = PHOTO_DLG_MESSAGE;
  snprintf(D.title, sizeof D.title, "%s", title);
  snprintf(D.text, sizeof D.text, "%s", text ? text : "");
  D.buttons[0] = b0 ? b0 : "OK";
  D.buttons[1] = b1;
  D.buttons[2] = b2;
  D.nbuttons = b2 ? 3 : b1 ? 2 : 1;
  D.done = done;
  layout();
  g_chrome_dirty = 1;
}

/* --- Curves (curves.c) --- */

static int channel(void) {
  int c = D.nparams > 0 ? (int)D.params[0].value : 0;
  return c < 0 || c > 3 ? 0 : c;
}

/* what to send: the item's JSON, Curves' with every channel's points */
static int dlg_json(CTUI_BUF *b) {
  if (!D.graph) {
    return ctui_wm_photo_item_json(D.item, b);
  }
  ctui_wm_photo_curves_json(b);
  return 0;
}

/* --- the preview --- */

typedef struct {
  unsigned char *px, *mask;
  int w, h, gen, rc, adjust;
  char *json;
  int ox, oy, cw, ch; /* the part shown (a crop's margin dropped) */
} PREV_JOB;

static void prev_work(void *arg, const int *cancel) {
  PREV_JOB *j = arg;
  j->rc =
      g_ops->apply(j->px, j->w, j->h, j->mask, j->json, cancel, NULL, NULL, 0);
}

static void prev_done(void *arg) {
  PREV_JOB *j = arg;
  D.running = 0;
  if (j->gen == D.gen && j->rc == 0 && ctui_wm_photo_dlg_open()) {
    if (j->adjust) {
      free(g_proxy);
      g_proxy = j->px;
      g_proxy_w = j->w;
      g_proxy_h = j->h;
      j->px = NULL;
      g_pic_dirty = 1;
    } else {
      free(D.prev);
      D.prev = malloc((size_t)j->cw * (size_t)j->ch * 4);
      if (D.prev) {
        for (int y = 0; y < j->ch; y++) {
          memcpy(D.prev + (size_t)y * (size_t)j->cw * 4,
                 j->px +
                     ((size_t)(j->oy + y) * (size_t)j->w + (size_t)j->ox) * 4,
                 (size_t)j->cw * 4);
        }
        D.pw = j->cw;
        D.ph = j->ch;
      }
      g_chrome_dirty = 1;
    }
  }
  free(j->px);
  free(j->mask);
  free(j->json);
  free(j);
  if (D.wanted && ctui_wm_photo_dlg_open()) {
    D.wanted = 0;
    request();
  }
}

/* the view's pixels (and the selection under them), the picture's image's
 * size, for an adjustment's preview */
static int view_pixels(PREV_JOB *j) {
  int w = g_lay.canvas.cols * g_cw, h = g_lay.canvas.rows * g_ch;
  j->px = malloc((size_t)w * (size_t)h * 4);
  if (!j->px) {
    return -1;
  }
  CTUI_WM_PHOTO_VIEW v = g_view;
  v.vw = w;
  v.vh = h;
  ctui_wm_photo_view_render(&v, &g_pyr, j->px, w * 4,
                            ctui_wm_photo_role(CTUI_LOOK_SHADOW));
  j->w = w;
  j->h = h;
  /* the pasteboard isn't the picture: kept out like an unselected part */
  j->mask = malloc((size_t)w * (size_t)h);
  if (!j->mask) {
    return -1;
  }
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      double ix, iy;
      ctui_wm_photo_view_to_pic(&v, x + 0.5, y + 0.5, &ix, &iy);
      int in = ix >= 0 && iy >= 0 && ix < g_doc.w && iy < g_doc.h;
      unsigned char m = 0;
      if (in) {
        m = g_doc.mask ? g_doc.mask[(size_t)iy * (size_t)g_doc.w + (size_t)ix]
                       : 255;
      }
      j->mask[(size_t)y * (size_t)w + (size_t)x] = m;
    }
  }
  return 0;
}

/* a 100% crop round (pcx, pcy) with a margin for the filter's reach */
static int crop_pixels(PREV_JOB *j) {
  PHOTO_BOX pb = prev_box();
  int cw = pb.cols * g_cw - 4, ch = pb.rows * g_ch - 4;
  if (D.item && (D.item->global || strstr(D.item->base, "\"centerX\""))) {
    /* a filter placed on the picture (a centre, a band) sees it whole */
    /* the whole picture scaled down into the square */
    j->px = malloc((size_t)cw * (size_t)ch * 4);
    if (!j->px) {
      return -1;
    }
    CTUI_WM_PHOTO_VIEW v = {.vw = cw, .vh = ch};
    ctui_wm_photo_view_fit(&v, g_doc.w, g_doc.h);
    double z = fmin((double)cw / g_doc.w, (double)ch / g_doc.h);
    v.zoom = z;
    ctui_wm_photo_view_render(&v, &g_pyr, j->px, cw * 4,
                              ctui_wm_photo_role(CTUI_LOOK_FACE));
    j->w = j->cw = cw;
    j->h = j->ch = ch;
    return 0;
  }
  int margin = 48;
  int x0 = (int)lround(D.pcx) - cw / 2 - margin,
      y0 = (int)lround(D.pcy) - ch / 2 - margin;
  int w = cw + 2 * margin, h = ch + 2 * margin;
  CTUI_WM_PHOTO_RECT r = ctui_wm_photo_rect_clip(
      (CTUI_WM_PHOTO_RECT){x0, y0, w, h}, g_doc.w, g_doc.h);
  if (r.w <= 0) {
    return -1;
  }
  j->px = malloc((size_t)r.w * (size_t)r.h * 4);
  j->mask = g_doc.mask ? malloc((size_t)r.w * (size_t)r.h) : NULL;
  if (!j->px || (g_doc.mask && !j->mask)) {
    return -1;
  }
  for (int y = 0; y < r.h; y++) {
    size_t at = (size_t)(r.y + y) * (size_t)g_doc.w + (size_t)r.x;
    memcpy(j->px + (size_t)y * (size_t)r.w * 4, g_doc.px + at * 4,
           (size_t)r.w * 4);
    if (j->mask) {
      memcpy(j->mask + (size_t)y * (size_t)r.w, g_doc.mask + at, (size_t)r.w);
    }
  }
  j->w = r.w;
  j->h = r.h;
  /* the shown part: the middle, as much of it as there is */
  j->cw = cw < r.w ? cw : r.w;
  j->ch = ch < r.h ? ch : r.h;
  j->ox = (int)lround(D.pcx) - cw / 2 - r.x;
  j->oy = (int)lround(D.pcy) - ch / 2 - r.y;
  j->ox = j->ox < 0 ? 0 : j->ox > r.w - j->cw ? r.w - j->cw : j->ox;
  j->oy = j->oy < 0 ? 0 : j->oy > r.h - j->ch ? r.h - j->ch : j->oy;
  return 0;
}

static void request(void) {
  if (D.kind != PHOTO_DLG_ITEM || !D.preview || !g_have_doc) {
    return;
  }
  D.gen++;
  if (D.running) {
    D.wanted = 1;
    return;
  }
  PREV_JOB *j = calloc(1, sizeof *j);
  CTUI_BUF b = {0};
  if (!j || dlg_json(&b) != 0) {
    free(j);
    free(b.s);
    return;
  }
  j->json = b.s;
  j->gen = D.gen;
  j->adjust = D.adjust;
  if ((D.adjust ? view_pixels(j) : crop_pixels(j)) != 0) {
    free(j->px);
    free(j->mask);
    free(j->json);
    free(j);
    return;
  }
  D.running = 1;
  ctui_wm_photo_job(prev_work, prev_done, j, 0);
}

/* --- finishing --- */

/* the rows as the dialog closed with them (New runs later, after a
 * question about unsaved changes) */
static CTUI_WM_PHOTO_PARAM P[MAX_PARAMS];

static void new_doc(void) { ctui_wm_photo_image_new(P); }

/* button b (0 OK) picked, or -1 (Esc) */
static void finish(int b) {
  PHOTO_DLG_KIND kind = D.kind;
  int arg = D.arg;
  void (*done)(int) = D.done;
  CTUI_WM_PHOTO_ITEM *item = D.item;
  /* what the rows said, before the dialog lets go of them */
  double v[MAX_PARAMS] = {0};
  for (int i = 0; i < D.nparams && i < MAX_PARAMS; i++) {
    v[i] = D.params[i].value;
  }
  CTUI_WM_PHOTO_PARAM own[MAX_PARAMS];
  memcpy(own, D.own, sizeof own);
  CTUI_BUF js = {0};
  if (kind == PHOTO_DLG_ITEM && b == 0 && dlg_json(&js) != 0) {
    free(js.s);
    js.s = NULL;
  }
  int gen = D.gen;
  reset();
  D.gen = gen + 1; /* a preview still running is stale now */
  g_chrome_dirty = g_pic_dirty = 1;
  if (kind == PHOTO_DLG_MESSAGE) {
    if (done) {
      done(b);
    }
    return;
  }
  if (b != 0) {
    return;
  }
  memcpy(P, item ? item->params : own,
         sizeof *P * (size_t)(item ? (item->nparams < MAX_PARAMS ? item->nparams
                                                                 : MAX_PARAMS)
                                   : MAX_PARAMS));
  switch (kind) {
  case PHOTO_DLG_ITEM: {
    if (item && js.s) {
      ctui_wm_photo_run_item(item->label, js.s);
      if (!strstr(item->base, "\"adjust\"")) {
        snprintf(g_last_filter, sizeof g_last_filter, "%s", item->id);
      }
    }
    break;
  }
  case PHOTO_DLG_NEW:
    ctui_wm_photo_unsaved_then(new_doc);
    break;
  case PHOTO_DLG_SIZE:
    ctui_wm_photo_image_size(P);
    break;
  case PHOTO_DLG_CANVAS:
    ctui_wm_photo_canvas_size(P);
    break;
  case PHOTO_DLG_MODIFY:
    ctui_wm_photo_modify(arg, v[0]);
    break;
  case PHOTO_DLG_FILL:
    ctui_wm_photo_fill_use(P);
    break;
  case PHOTO_DLG_JPEG:
    ctui_wm_photo_save_jpeg((int)v[0]);
    break;
  default:
    break;
  }
  free(js.s);
}

/* a row changed: dependants follow, the preview again */
static void changed(int i) {
  if (D.kind == PHOTO_DLG_SIZE && D.nparams >= 3 && D.params[2].value != 0 &&
      i < 2 && g_doc.w > 0 && g_doc.h > 0) {
    if (i == 0) {
      D.params[1].value = ctui_wm_photo_param_snap(
          &D.params[1], D.params[0].value * g_doc.h / g_doc.w);
    } else {
      D.params[0].value = ctui_wm_photo_param_snap(
          &D.params[0], D.params[1].value * g_doc.w / g_doc.h);
    }
  }
  request();
  g_chrome_dirty = 1;
}

/* --- painting --- */

void ctui_wm_photo_dlg_paint(void) {
  if (!D.kind) {
    return;
  }
  layout();
  int x = D.box.col * g_cw, y = D.box.row * g_ch, w = D.box.cols * g_cw,
      h = D.box.rows * g_ch;
  ctui_look_paint_box(g_cv, x, y, w, h, &g_look, CTUI_LOOK_PAINT_RAISED, 2, 1,
                      ctui_wm_photo_role(CTUI_LOOK_FACE));
  PHOTO_BOX t = {D.box.col, D.box.row, D.box.cols, 1};
  ctui_wm_photo_titlebar(&t, 1);
  if (D.graph) {
    PHOTO_BOX gb = prev_box();
    ctui_wm_photo_curves_paint(&gb, channel());
  }
  if (D.kind == PHOTO_DLG_ITEM && D.boxed) {
    PHOTO_BOX pb = prev_box();
    int px = pb.col * g_cw, py = pb.row * g_ch, pw = pb.cols * g_cw,
        ph = pb.rows * g_ch;
    ctui_look_paint_box(g_cv, px, py, pw, ph, &g_look, CTUI_LOOK_PAINT_SUNKEN,
                        2, 0, ctui_wm_photo_role(CTUI_LOOK_FACE));
    if (D.prev) {
      int ox = px + (pw - D.pw) / 2, oy = py + (ph - D.ph) / 2;
      for (int r = 0; r < D.ph; r++) {
        if (oy + r >= 0 && oy + r < g_cv->h) {
          memcpy(g_cv->px +
                     ((size_t)(oy + r) * (size_t)g_cv->w + (size_t)ox) * 4,
                 D.prev + (size_t)r * (size_t)D.pw * 4, (size_t)D.pw * 4);
        }
      }
    }
  }
  PHOTO_ROWFMT f = row_fmt();
  for (int i = 0; i < D.nparams; i++) {
    ctui_wm_photo_row_paint(&D.params[i], row_of(i), rows_col(), &f,
                            D.focus == i);
  }
  if (has_check()) {
    PHOTO_BOX cb = check_box();
    CTUI_WM_PHOTO_PARAM pv =
        ctui_wm_photo_param_bool("p", "Preview", D.preview);
    PHOTO_ROWFMT cf = {cb.cols, 0, 0};
    ctui_wm_photo_row_paint(&pv, cb.row, cb.col, &cf, D.focus == D.nparams);
  }
  for (int i = 0; i < D.nbuttons; i++) {
    PHOTO_BOX bb = button_box(i);
    int fi = D.nparams + (has_check() ? 1 : 0) + i;
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_BUTTON,
                           .flags =
                               D.focus == fi || (i == 0 && D.focus < D.nparams)
                                   ? CTUI_LOOK_CTL_FOCUSED
                                   : 0};
    ctui_wm_photo_ctl(&c, bb.col * g_cw, bb.row * g_ch - g_ch / 4,
                      bb.cols * g_cw, g_ch + g_ch / 2);
  }
}

void ctui_wm_photo_dlg_text(CTUI_COMPOSITOR *comp) {
  if (!D.kind) {
    return;
  }
  ctui_wm_photo_blank(comp, &D.box);
  ctui_wm_photo_text(comp, D.box.row, D.box.col + 1, D.title, D.box.cols - 2,
                     CTUI_LOOK_ACCENT_TEXT, CTUI_ATTR_BOLD);
  if (D.kind == PHOTO_DLG_MESSAGE || D.kind == PHOTO_DLG_KEYS) {
    char lines[64][160];
    int n = wrap(D.text, D.box.cols - 4, lines, 64);
    for (int i = 0; i < n && 2 + i < D.box.rows - 3; i++) {
      ctui_wm_photo_text(comp, D.box.row + 2 + i, D.box.col + 2, lines[i],
                         D.box.cols - 4, CTUI_LOOK_TEXT, 0);
    }
  }
  PHOTO_ROWFMT f = row_fmt();
  for (int i = 0; i < D.nparams; i++) {
    ctui_wm_photo_row_text(comp, &D.params[i], row_of(i), rows_col(), &f,
                           D.focus == i,
                           D.editing && D.focus == i ? D.edit : NULL);
  }
  if (has_check()) {
    PHOTO_BOX cb = check_box();
    CTUI_WM_PHOTO_PARAM pv =
        ctui_wm_photo_param_bool("p", "Preview", D.preview);
    PHOTO_ROWFMT cf = {cb.cols, 0, 0};
    ctui_wm_photo_row_text(comp, &pv, cb.row, cb.col, &cf, 0, NULL);
  }
  for (int i = 0; i < D.nbuttons; i++) {
    PHOTO_BOX bb = button_box(i);
    int l = (int)strlen(D.buttons[i]);
    ctui_wm_photo_text(comp, bb.row, bb.col + (bb.cols - l) / 2, D.buttons[i],
                       bb.cols, CTUI_LOOK_TEXT, 0);
  }
}

/* --- input --- */

static void edit_commit(void) {
  if (D.editing && D.focus < D.nparams && D.edit[0]) {
    CTUI_WM_PHOTO_PARAM *p = &D.params[D.focus];
    p->value = ctui_wm_photo_param_snap(p, strtod(D.edit, NULL));
    changed(D.focus);
  }
  D.editing = 0;
  D.edit[0] = '\0';
}

int ctui_wm_photo_dlg_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  g_chrome_dirty = 1;
  int nf = nfocus();
  if (D.editing) {
    size_t l = strlen(D.edit);
    if (kp->type == CTUI_KEY_ENTER || kp->type == CTUI_KEY_TAB) {
      edit_commit();
    } else if (kp->type == CTUI_KEY_ESC) {
      D.editing = 0;
    } else if (kp->type == CTUI_KEY_CHAR && (kp->ch == 127 || kp->ch == 8)) {
      if (l) {
        D.edit[l - 1] = '\0';
      }
    } else if (kp->type == CTUI_KEY_CHAR && kp->ch < 128 &&
               (isdigit((int)kp->ch) || kp->ch == '.' || kp->ch == '-') &&
               l + 1 < sizeof D.edit) {
      D.edit[l] = (char)kp->ch;
      D.edit[l + 1] = '\0';
    }
    return 1;
  }
  switch (kp->type) {
  case CTUI_KEY_ESC:
    finish(-1);
    return 1;
  case CTUI_KEY_ENTER: {
    int bi = D.focus - D.nparams - (has_check() ? 1 : 0);
    finish(bi >= 0 ? bi : 0);
    return 1;
  }
  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    if (nf) {
      int back = kp->type == CTUI_KEY_BACKTAB || (kp->mods & CTUI_MOD_SHIFT);
      D.focus = (D.focus + (back ? nf - 1 : 1)) % nf;
    }
    return 1;
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    if (D.nparams && D.focus < D.nparams) {
      D.focus =
          (D.focus + (kp->type == CTUI_KEY_UP ? D.nparams - 1 : 1)) % D.nparams;
      return 1;
    }
    break;
  default:
    break;
  }
  if (D.focus < D.nparams) {
    CTUI_WM_PHOTO_PARAM *p = &D.params[D.focus];
    if (kp->type == CTUI_KEY_CHAR && p->kind == CTUI_WM_PHOTO_NUM &&
        kp->ch < 128 &&
        (isdigit((int)kp->ch) || kp->ch == '-' || kp->ch == '.')) {
      D.editing = 1;
      D.edit[0] = (char)kp->ch;
      D.edit[1] = '\0';
      return 1;
    }
    if (ctui_wm_photo_row_key(p, kp)) {
      changed(D.focus);
    }
    return 1;
  }
  if (has_check() && D.focus == D.nparams &&
      (kp->type == CTUI_KEY_CHAR && kp->ch == ' ')) {
    D.preview = !D.preview;
    if (!D.preview) {
      free(g_proxy);
      g_proxy = NULL;
      g_pic_dirty = 1;
    } else {
      request();
    }
    return 1;
  }
  if (D.kind == PHOTO_DLG_MESSAGE && kp->type == CTUI_KEY_CHAR) {
    /* a button's first letter */
    for (int i = 0; i < D.nbuttons; i++) {
      if (kp->ch < 128 &&
          tolower((int)kp->ch) == tolower((unsigned char)D.buttons[i][0])) {
        finish(i);
        return 1;
      }
    }
  }
  if ((kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT) && nf) {
    D.focus = (D.focus + (kp->type == CTUI_KEY_LEFT ? nf - 1 : 1)) % nf;
  }
  return 1;
}

int ctui_wm_photo_dlg_mouse(const CTUI_MOUSE_EVENT_DATA *m, int px, int py) {
  PHOTO_ROWFMT f = row_fmt();
  if (m->action == CTUI_MOUSE_RELEASE) {
    if (D.dragging) {
      D.dragging = 0;
      request();
      return 1;
    }
    return 0;
  }
  if (m->action == CTUI_MOUSE_MOTION) {
    if (D.dragging == 1) {
      int part;
      if (ctui_wm_photo_row_mouse(&D.params[D.drag_row], row_of(D.drag_row),
                                  rows_col(), &f, px, 0, &part)) {
        changed(D.drag_row);
      }
      return 1;
    }
    if (D.dragging == 3) { /* a curve's point */
      PHOTO_BOX gb = prev_box();
      ctui_wm_photo_curves_mouse(&gb, channel(), px, py, 0);
      changed(0);
      return 1;
    }
    if (D.dragging == 2) { /* the preview square: the picture follows */
      D.pcx = D.drag_cx - (px - D.drag_px);
      D.pcy = D.drag_cy - (py - D.drag_py);
      D.pcx = fmax(0, fmin(g_doc.w, D.pcx));
      D.pcy = fmax(0, fmin(g_doc.h, D.pcy));
      request();
      return 1;
    }
    return 0;
  }
  if (m->action != CTUI_MOUSE_PRESS) {
    return 0;
  }
  g_chrome_dirty = 1;
  if (D.editing) {
    edit_commit();
  }
  for (int i = 0; i < D.nbuttons; i++) {
    PHOTO_BOX bb = button_box(i);
    if (ctui_wm_photo_in(&bb, px, py)) {
      finish(i);
      return 1;
    }
  }
  if (has_check()) {
    PHOTO_BOX cb = check_box();
    if (ctui_wm_photo_in(&cb, px, py)) {
      D.focus = D.nparams;
      CTUI_KEYPRESS_EVENT_DATA sp = {.type = CTUI_KEY_CHAR, .ch = ' '};
      return ctui_wm_photo_dlg_key(&sp);
    }
  }
  if (D.graph) {
    PHOTO_BOX pb = prev_box();
    if (ctui_wm_photo_in(&pb, px, py)) {
      ctui_wm_photo_curves_mouse(&pb, channel(), px, py, 1);
      D.dragging = 3;
      changed(0);
      return 1;
    }
  }
  if (D.kind == PHOTO_DLG_ITEM && D.boxed) {
    PHOTO_BOX pb = prev_box();
    if (ctui_wm_photo_in(&pb, px, py)) {
      D.dragging = 2;
      D.drag_px = px;
      D.drag_py = py;
      D.drag_cx = D.pcx;
      D.drag_cy = D.pcy;
      return 1;
    }
  }
  int row = py / g_ch;
  for (int i = 0; i < D.nparams; i++) {
    if (row == row_of(i) && px >= rows_col() * g_cw &&
        px < (rows_col() + ctui_wm_photo_row_cols(&f)) * g_cw) {
      int part;
      D.focus = i;
      if (ctui_wm_photo_row_mouse(&D.params[i], row, rows_col(), &f, px, 1,
                                  &part)) {
        changed(i);
      }
      if (part == 1 && D.params[i].kind == CTUI_WM_PHOTO_NUM) {
        D.dragging = 1;
        D.drag_row = i;
      } else if (part == 2 && D.params[i].kind == CTUI_WM_PHOTO_NUM) {
        D.editing = 1;
        D.edit[0] = '\0';
      }
      return 1;
    }
  }
  return 1; /* modal: nothing behind it */
}
