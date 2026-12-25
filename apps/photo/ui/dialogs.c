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

#define MAX_PARAMS PHOTO_MAX_PARAMS
#define PREV_COLS 26
#define PREV_ROWS 12

int ctui_wm_photo_dlg_open(PHOTO_UI *ui) {
  return ui->dlg.kind != PHOTO_DLG_NONE;
}

static void request(PHOTO_UI *ui);

/* --- where things are --- */

static PHOTO_ROWFMT row_fmt(void) {
  PHOTO_ROWFMT format = {16, 18, 10};
  return format;
}

static int rows_col(PHOTO_UI *ui) {
  return ui->dlg.box.col + 2 +
         (ui->dlg.boxed || ui->dlg.graph ? PREV_COLS + 2 : 0);
}

static int row_of(PHOTO_UI *ui, int i) { return ui->dlg.box.row + 2 + i * 2; }

static PHOTO_BOX prev_box(PHOTO_UI *ui) {
  return (PHOTO_BOX){ui->dlg.box.col + 2, ui->dlg.box.row + 2, PREV_COLS,
                     PREV_ROWS};
}

/* the button row and button i's box */
static PHOTO_BOX button_box(PHOTO_UI *ui, int i) {
  int w = 11;
  int col =
      ui->dlg.box.col + ui->dlg.box.cols - 2 - (ui->dlg.nbuttons - i) * (w + 1);
  return (PHOTO_BOX){col, ui->dlg.box.row + ui->dlg.box.rows - 2, w, 1};
}

static PHOTO_BOX check_box(PHOTO_UI *ui) {
  return (PHOTO_BOX){ui->dlg.box.col + 2,
                     ui->dlg.box.row + ui->dlg.box.rows - 2, 12, 1};
}

static int has_check(PHOTO_UI *ui) { return ui->dlg.boxed || ui->dlg.adjust; }

static int nfocus(PHOTO_UI *ui) {
  return ui->dlg.nparams + (has_check(ui) ? 1 : 0) + ui->dlg.nbuttons;
}

/* the wrapped message's lines */
static int wrap(const char *text, int width, char lines[][160], int max) {
  int count = 0;
  const char *str = text;

  while (*str && count < max) {
    const char *newline = strchr(str, '\n');
    int len = newline ? (int)(newline - str) : (int)strlen(str);

    if (len > width) {
      int cut = width;
      while (cut > 0 && str[cut] != ' ') {
        cut--;
      }

      len = cut > 0 ? cut : width;
      newline = NULL;
    }

    snprintf(lines[count++], 160, "%.*s", len < 159 ? len : 159, str);
    str += len;

    while (*str == ' ' || (*str == '\n')) {
      if (*str == '\n') {
        str++;
        break;
      }

      str++;
    }

    (void)newline;
  }

  return count;
}

static void layout(PHOTO_UI *ui) {
  PHOTO_ROWFMT format = row_fmt();
  int w;
  int h;

  if (ui->dlg.kind == PHOTO_DLG_MESSAGE || ui->dlg.kind == PHOTO_DLG_KEYS) {
    w = ui->dlg.kind == PHOTO_DLG_KEYS ? 66 : 54;
    char lines[64][160];
    int count = wrap(ui->dlg.text, w - 4, lines, 64);

    h = count + 5;
  }

  else {
    int right_w = ctui_wm_photo_row_cols(&format);
    w = 4 + right_w + (ui->dlg.boxed || ui->dlg.graph ? PREV_COLS + 2 : 0);
    int content = ui->dlg.nparams * 2;

    if ((ui->dlg.boxed || ui->dlg.graph) && content < PREV_ROWS) {
      content = PREV_ROWS;
    }

    h = 2 + content + 3;
  }

  if (w > ui->cols) {
    w = ui->cols;
  }

  if (h > ui->rows - 2) {
    h = ui->rows - 2;
  }

  ui->dlg.box = (PHOTO_BOX){(ui->cols - w) / 2, (ui->rows - h) / 2, w, h};
}

/* --- opening --- */

static void reset(PHOTO_UI *ui) {
  free(ui->dlg.prev);
  free(ui->proxy);
  ui->proxy = NULL;
  memset(&ui->dlg, 0, sizeof ui->dlg);
}

static void open_params(PHOTO_UI *ui, PHOTO_DLG_KIND kind, const char *title,
                        CTUI_WM_PHOTO_PARAM *params, int count) {
  int gen = ui->dlg.gen;
  reset(ui);
  ui->dlg.gen = gen + 1;
  ui->dlg.kind = kind;
  snprintf(ui->dlg.title, sizeof ui->dlg.title, "%s", title);
  ui->dlg.params = params;
  ui->dlg.nparams = count;
  ui->dlg.buttons[0] = "OK";
  ui->dlg.buttons[1] = "Cancel";
  ui->dlg.nbuttons = 2;
  ui->dlg.preview = 1;
  layout(ui);
  ui->chrome_dirty = ui->pic_dirty = 1;
}

void ctui_wm_photo_dlg_item(PHOTO_UI *ui, CTUI_WM_PHOTO_ITEM *photo_item) {
  char title[80];
  snprintf(title, sizeof title, "%s", photo_item->label);
  char *dots = strstr(title, "\xe2\x80\xa6");

  if (dots) {
    *dots = '\0';
  }

  open_params(ui, PHOTO_DLG_ITEM, title, photo_item->params,
              photo_item->nparams);
  ui->dlg.item = photo_item;
  ui->dlg.adjust = strstr(photo_item->base, "\"adjust\"") != NULL;
  ui->dlg.boxed = !ui->dlg.adjust;

  if (!strcmp(photo_item->id, "curves")) {
    ui->dlg.graph = 1;
    ctui_wm_photo_curves_reset(ui);
  }

  ui->dlg.pcx = ui->view.cx;
  ui->dlg.pcy = ui->view.cy;
  layout(ui);
  request(ui);
}

void ctui_wm_photo_dlg_kind(PHOTO_UI *ui, PHOTO_DLG_KIND kind, int arg) {
  int count = 0;
  CTUI_WM_PHOTO_PARAM params[8];
  const char *title;

  switch (kind) {
  case PHOTO_DLG_NEW: {
    static const char *const CONTENTS[] = {
        "white",       "White",       "background", "Background Color",
        "transparent", "Transparent", NULL};
    title = "New";
    params[count++] =
        ctui_wm_photo_param_num("w", "Width", 1, 30000, 1920, 1, "px");
    params[count++] =
        ctui_wm_photo_param_num("h", "Height", 1, 30000, 1080, 1, "px");
    params[count++] =
        ctui_wm_photo_param_choice("contents", "Contents", CONTENTS);
    break;
  }

  case PHOTO_DLG_SIZE:
    title = "Image Size";
    params[count++] =
        ctui_wm_photo_param_num("w", "Width", 1, 30000, ui->doc.w, 1, "px");
    params[count++] =
        ctui_wm_photo_param_num("h", "Height", 1, 30000, ui->doc.h, 1, "px");
    params[count++] =
        ctui_wm_photo_param_bool("keep", "Constrain Proportions", 1);
    break;
  case PHOTO_DLG_CANVAS: {
    static const char *const ANCHOR[] = {
        "c",      "Center", "tl",           "Top Left",    "t",
        "Top",    "tr",     "Top Right",    "l",           "Left",
        "r",      "Right",  "bl",           "Bottom Left", "b",
        "Bottom", "br",     "Bottom Right", NULL};
    title = "Canvas Size";
    params[count++] =
        ctui_wm_photo_param_num("w", "Width", 1, 30000, ui->doc.w, 1, "px");
    params[count++] =
        ctui_wm_photo_param_num("h", "Height", 1, 30000, ui->doc.h, 1, "px");
    params[count++] = ctui_wm_photo_param_choice("anchor", "Anchor", ANCHOR);
    break;
  }

  case PHOTO_DLG_MODIFY: {
    static const char *const TITLES[] = {
        "Border Selection", "Smooth Selection", "Expand Selection",
        "Contract Selection", "Feather Selection"};
    static const char *const LABELS[] = {"Width", "Sample Radius", "Expand By",
                                         "Contract By", "Feather Radius"};

    title = TITLES[arg < 0 || arg > 4 ? 4 : arg];
    params[count++] = ctui_wm_photo_param_num(
        "r", LABELS[arg < 0 || arg > 4 ? 4 : arg], 1, arg == 4 ? 250 : 100,
        arg == 0 ? 10 : 2, 1, "px");
    break;
  }

  case PHOTO_DLG_FILL: {
    static const char *const USE[] = {
        "fg",    "Foreground Color", "bg",    "Background Color",
        "aware", "Content-Aware",    "black", "Black",
        "gray",  "50% Gray",         "white", "White",
        NULL};
    title = "Fill";
    params[count++] = ctui_wm_photo_param_choice("use", "Use", USE);
    params[count++] =
        ctui_wm_photo_param_num("opacity", "Opacity", 1, 100, 100, 1, "%");
    break;
  }

  case PHOTO_DLG_JPEG:
    title = "JPEG Options";
    params[count++] =
        ctui_wm_photo_param_num("q", "Quality", 1, 100, arg ? arg : 92, 1, "");
    break;
  case PHOTO_DLG_KEYS:
    reset(ui);
    ui->dlg.kind = kind;
    snprintf(ui->dlg.title, sizeof ui->dlg.title, "Keyboard Shortcuts");
    snprintf(
        ui->dlg.text, sizeof ui->dlg.text, "%s",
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
    ui->dlg.buttons[0] = "OK";
    ui->dlg.nbuttons = 1;
    layout(ui);
    ui->chrome_dirty = 1;
    return;
  default:
    return;
  }

  open_params(ui, kind, title, ui->dlg.own,
              count); /* resets D: the rows after */
  for (int i = 0; i < count; i++) {
    ui->dlg.own[i] = params[i];
  }

  ui->dlg.arg = arg;
  if (kind == PHOTO_DLG_NEW || kind == PHOTO_DLG_SIZE ||
      kind == PHOTO_DLG_CANVAS) {
    ui->dlg.focus = 0;
  }
}

void ctui_wm_photo_dlg_message(PHOTO_UI *ui, const char *title,
                               const char *text, const char *b0, const char *b1,
                               const char *b2,
                               void (*done)(PHOTO_UI *ui, int button)) {
  reset(ui);
  ui->dlg.kind = PHOTO_DLG_MESSAGE;
  snprintf(ui->dlg.title, sizeof ui->dlg.title, "%s", title);
  snprintf(ui->dlg.text, sizeof ui->dlg.text, "%s", text ? text : "");
  ui->dlg.buttons[0] = b0 ? b0 : "OK";
  ui->dlg.buttons[1] = b1;
  ui->dlg.buttons[2] = b2;
  ui->dlg.nbuttons = b2 ? 3 : b1 ? 2 : 1;
  ui->dlg.done = done;
  layout(ui);
  ui->chrome_dirty = 1;
}

/* --- Curves (curves.c) --- */

static int channel(PHOTO_UI *ui) {
  int channel_at = ui->dlg.nparams > 0 ? (int)ui->dlg.params[0].value : 0;
  return channel_at < 0 || channel_at > 3 ? 0 : channel_at;
}

/* what to send: the item's JSON, Curves' with every channel's points */
static int dlg_json(PHOTO_UI *ui, CTUI_BUF *buf) {
  if (!ui->dlg.graph) {
    return ctui_wm_photo_item_json(ui->dlg.item, buf);
  }

  ctui_wm_photo_curves_json(ui, buf);
  return 0;
}

/* --- the preview --- */

typedef struct {
  unsigned char *px, *mask;
  int w, h, gen, rc, adjust;
  char *json;
  int ox, oy, cw, ch; /* the part shown (a crop's margin dropped) */
} PREV_JOB;

static void prev_work(PHOTO_UI *ui, void *arg, const int *cancel) {
  PREV_JOB *j = arg;
  j->rc = ui->ops->apply(j->px, j->w, j->h, j->mask, j->json, cancel, NULL,
                         NULL, 0);
}

static void prev_done(PHOTO_UI *ui, void *arg) {
  PREV_JOB *j = arg;
  ui->dlg.running = 0;

  if (j->gen == ui->dlg.gen && j->rc == 0 && ctui_wm_photo_dlg_open(ui)) {
    if (j->adjust) {
      free(ui->proxy);
      ui->proxy = j->px;
      ui->proxy_w = j->w;
      ui->proxy_h = j->h;
      j->px = NULL;
      ui->pic_dirty = 1;
    }

    else {
      free(ui->dlg.prev);
      ui->dlg.prev = malloc((size_t)j->cw * (size_t)j->ch * 4);

      if (ui->dlg.prev) {
        for (int y = 0; y < j->ch; y++) {
          memcpy(ui->dlg.prev + (size_t)y * (size_t)j->cw * 4,
                 j->px +
                     ((size_t)(j->oy + y) * (size_t)j->w + (size_t)j->ox) * 4,
                 (size_t)j->cw * 4);
        }

        ui->dlg.pw = j->cw;
        ui->dlg.ph = j->ch;
      }

      ui->chrome_dirty = 1;
    }
  }

  free(j->px);
  free(j->mask);
  free(j->json);
  free(j);

  if (ui->dlg.wanted && ctui_wm_photo_dlg_open(ui)) {
    ui->dlg.wanted = 0;
    request(ui);
  }
}

/* the view's pixels (and the selection under them), the picture's image's
 * size, for an adjustment's preview */
static int view_pixels(PHOTO_UI *ui, PREV_JOB *j) {
  int w = ui->lay.canvas.cols * ui->cw;
  int h = ui->lay.canvas.rows * ui->ch;

  j->px = malloc((size_t)w * (size_t)h * 4);
  if (!j->px) {
    return -1;
  }

  CTUI_WM_PHOTO_VIEW photo_view = ui->view;
  photo_view.vw = w;
  photo_view.vh = h;
  ctui_wm_photo_view_render(&photo_view, &ui->pyr, j->px, w * 4,
                            ctui_wm_photo_role(ui, CTUI_LOOK_SHADOW));
  j->w = w;
  j->h = h;
  /* the pasteboard isn't the picture: kept out like an unselected part */
  j->mask = malloc((size_t)w * (size_t)h);

  if (!j->mask) {
    return -1;
  }

  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      double image_x;
      double image_y;
      ctui_wm_photo_view_to_pic(&photo_view, x + 0.5, y + 0.5, &image_x,
                                &image_y);

      int in = image_x >= 0 && image_y >= 0 && image_x < ui->doc.w &&
               image_y < ui->doc.h;
      unsigned char mask_px = 0;

      if (in) {
        mask_px = ui->doc.mask
                      ? ui->doc.mask[(size_t)image_y * (size_t)ui->doc.w +
                                     (size_t)image_x]
                      : 255;
      }

      j->mask[(size_t)y * (size_t)w + (size_t)x] = mask_px;
    }
  }

  return 0;
}

/* a 100% crop round (pcx, pcy) with a margin for the filter's reach */
static int crop_pixels(PHOTO_UI *ui, PREV_JOB *j) {
  PHOTO_BOX page_box = prev_box(ui);
  int cell_w = page_box.cols * ui->cw - 4;
  int cell_h = page_box.rows * ui->ch - 4;

  if (ui->dlg.item &&
      (ui->dlg.item->global || strstr(ui->dlg.item->base, "\"centerX\""))) {
    /* a filter placed on the picture (a centre, a band) sees it whole */
    /* the whole picture scaled down into the square */
    j->px = malloc((size_t)cell_w * (size_t)cell_h * 4);
    if (!j->px) {
      return -1;
    }

    CTUI_WM_PHOTO_VIEW view = {.vw = cell_w, .vh = cell_h};
    ctui_wm_photo_view_fit(&view, ui->doc.w, ui->doc.h);
    double z = fmin((double)cell_w / ui->doc.w, (double)cell_h / ui->doc.h);

    view.zoom = z;
    ctui_wm_photo_view_render(&view, &ui->pyr, j->px, cell_w * 4,
                              ctui_wm_photo_role(ui, CTUI_LOOK_FACE));
    j->w = j->cw = cell_w;
    j->h = j->ch = cell_h;

    return 0;
  }

  int margin = 48;
  int x0 = (int)lround(ui->dlg.pcx) - cell_w / 2 - margin;
  int y0 = (int)lround(ui->dlg.pcy) - cell_h / 2 - margin;
  int w = cell_w + 2 * margin;
  int h = cell_h + 2 * margin;
  CTUI_WM_PHOTO_RECT rect = ctui_wm_photo_rect_clip(
      (CTUI_WM_PHOTO_RECT){x0, y0, w, h}, ui->doc.w, ui->doc.h);

  if (rect.w <= 0) {
    return -1;
  }

  j->px = malloc((size_t)rect.w * (size_t)rect.h * 4);
  j->mask = ui->doc.mask ? malloc((size_t)rect.w * (size_t)rect.h) : NULL;

  if (!j->px || (ui->doc.mask && !j->mask)) {
    return -1;
  }

  for (int y = 0; y < rect.h; y++) {
    size_t at = (size_t)(rect.y + y) * (size_t)ui->doc.w + (size_t)rect.x;
    memcpy(j->px + (size_t)y * (size_t)rect.w * 4, ui->doc.px + at * 4,
           (size_t)rect.w * 4);

    if (j->mask) {
      memcpy(j->mask + (size_t)y * (size_t)rect.w, ui->doc.mask + at,
             (size_t)rect.w);
    }
  }

  j->w = rect.w;
  j->h = rect.h;
  /* the shown part: the middle, as much of it as there is */
  j->cw = cell_w < rect.w ? cell_w : rect.w;
  j->ch = cell_h < rect.h ? cell_h : rect.h;
  j->ox = (int)lround(ui->dlg.pcx) - cell_w / 2 - rect.x;
  j->oy = (int)lround(ui->dlg.pcy) - cell_h / 2 - rect.y;
  j->ox = j->ox < 0 ? 0 : j->ox > rect.w - j->cw ? rect.w - j->cw : j->ox;
  j->oy = j->oy < 0 ? 0 : j->oy > rect.h - j->ch ? rect.h - j->ch : j->oy;

  return 0;
}

static void request(PHOTO_UI *ui) {
  if (ui->dlg.kind != PHOTO_DLG_ITEM || !ui->dlg.preview || !ui->have_doc) {
    return;
  }

  ui->dlg.gen++;
  if (ui->dlg.running) {
    ui->dlg.wanted = 1;
    return;
  }

  PREV_JOB *j = calloc(1, sizeof *j);
  CTUI_BUF buf = {0};

  if (!j || dlg_json(ui, &buf) != 0) {
    free(j);
    free(buf.s);
    return;
  }

  j->json = buf.s;
  j->gen = ui->dlg.gen;
  j->adjust = ui->dlg.adjust;

  if ((ui->dlg.adjust ? view_pixels(ui, j) : crop_pixels(ui, j)) != 0) {
    free(j->px);
    free(j->mask);
    free(j->json);
    free(j);

    return;
  }

  ui->dlg.running = 1;
  ctui_wm_photo_job(ui, prev_work, prev_done, j, 0);
}

/* --- finishing --- */

static void new_doc(PHOTO_UI *ui) { ctui_wm_photo_image_new(ui, ui->params); }

/* button b (0 OK) picked, or -1 (Esc) */
static void finish(PHOTO_UI *ui, int button) {
  PHOTO_DLG_KIND kind = ui->dlg.kind;
  int arg = ui->dlg.arg;
  void (*done)(PHOTO_UI *, int) = ui->dlg.done;
  CTUI_WM_PHOTO_ITEM *item = ui->dlg.item;
  /* what the rows said, before the dialog lets go of them */
  double values[MAX_PARAMS] = {0};

  for (int i = 0; i < ui->dlg.nparams && i < MAX_PARAMS; i++) {
    values[i] = ui->dlg.params[i].value;
  }

  CTUI_WM_PHOTO_PARAM own[MAX_PARAMS];
  memcpy(own, ui->dlg.own, sizeof own);
  CTUI_BUF script_text = {0};

  if (kind == PHOTO_DLG_ITEM && button == 0 &&
      dlg_json(ui, &script_text) != 0) {
    free(script_text.s);
    script_text.s = NULL;
  }

  int gen = ui->dlg.gen;
  reset(ui);
  ui->dlg.gen = gen + 1; /* a preview still running is stale now */
  ui->chrome_dirty = ui->pic_dirty = 1;

  if (kind == PHOTO_DLG_MESSAGE) {
    if (done) {
      done(ui, button);
    }

    return;
  }

  if (button != 0) {
    return;
  }

  memcpy(ui->params, item ? item->params : own,
         sizeof *ui->params *
             (size_t)(item ? (item->nparams < MAX_PARAMS ? item->nparams
                                                         : MAX_PARAMS)
                           : MAX_PARAMS));
  switch (kind) {
  case PHOTO_DLG_ITEM: {
    if (item && script_text.s) {
      ctui_wm_photo_run_item(ui, item->label, script_text.s);
      if (!strstr(item->base, "\"adjust\"")) {
        snprintf(ui->last_filter, sizeof ui->last_filter, "%s", item->id);
      }
    }

    break;
  }

  case PHOTO_DLG_NEW:
    ctui_wm_photo_unsaved_then(ui, new_doc);
    break;
  case PHOTO_DLG_SIZE:
    ctui_wm_photo_image_size(ui, ui->params);
    break;
  case PHOTO_DLG_CANVAS:
    ctui_wm_photo_canvas_size(ui, ui->params);
    break;
  case PHOTO_DLG_MODIFY:
    ctui_wm_photo_modify(ui, arg, values[0]);
    break;
  case PHOTO_DLG_FILL:
    ctui_wm_photo_fill_use(ui, ui->params);
    break;
  case PHOTO_DLG_JPEG:
    ctui_wm_photo_save_jpeg(ui, (int)values[0]);
    break;
  default:
    break;
  }

  free(script_text.s);
}

/* a row changed: dependants follow, the preview again */
static void changed(PHOTO_UI *ui, int i) {
  if (ui->dlg.kind == PHOTO_DLG_SIZE && ui->dlg.nparams >= 3 &&
      ui->dlg.params[2].value != 0 && i < 2 && ui->doc.w > 0 && ui->doc.h > 0) {
    if (i == 0) {
      ui->dlg.params[1].value = ctui_wm_photo_param_snap(
          &ui->dlg.params[1], ui->dlg.params[0].value * ui->doc.h / ui->doc.w);
    }

    else {
      ui->dlg.params[0].value = ctui_wm_photo_param_snap(
          &ui->dlg.params[0], ui->dlg.params[1].value * ui->doc.w / ui->doc.h);
    }
  }

  request(ui);
  ui->chrome_dirty = 1;
}

/* --- painting --- */

void ctui_wm_photo_dlg_paint(PHOTO_UI *ui) {
  if (!ui->dlg.kind) {
    return;
  }

  layout(ui);
  int x = ui->dlg.box.col * ui->cw;
  int y = ui->dlg.box.row * ui->ch;
  int w = ui->dlg.box.cols * ui->cw;
  int h = ui->dlg.box.rows * ui->ch;
  ctui_look_paint_box(ui->cv, x, y, w, h, &ui->look, CTUI_LOOK_PAINT_RAISED, 2,
                      1, ctui_wm_photo_role(ui, CTUI_LOOK_FACE));
  PHOTO_BOX photo_box = {ui->dlg.box.col, ui->dlg.box.row, ui->dlg.box.cols, 1};

  ctui_wm_photo_titlebar(ui, &photo_box, 1);
  if (ui->dlg.graph) {
    PHOTO_BOX grid_box = prev_box(ui);
    ctui_wm_photo_curves_paint(ui, &grid_box, channel(ui));
  }

  if (ui->dlg.kind == PHOTO_DLG_ITEM && ui->dlg.boxed) {
    PHOTO_BOX page_box = prev_box(ui);
    int px = page_box.col * ui->cw;
    int py = page_box.row * ui->ch;
    int px_w = page_box.cols * ui->cw;
    int px_h = page_box.rows * ui->ch;

    ctui_look_paint_box(ui->cv, px, py, px_w, px_h, &ui->look,
                        CTUI_LOOK_PAINT_SUNKEN, 2, 0,
                        ctui_wm_photo_role(ui, CTUI_LOOK_FACE));
    if (ui->dlg.prev) {
      int ox = px + (px_w - ui->dlg.pw) / 2;
      int oy = py + (px_h - ui->dlg.ph) / 2;

      for (int r = 0; r < ui->dlg.ph; r++) {
        if (oy + r >= 0 && oy + r < ui->cv->h) {
          memcpy(ui->cv->px +
                     ((size_t)(oy + r) * (size_t)ui->cv->w + (size_t)ox) * 4,
                 ui->dlg.prev + (size_t)r * (size_t)ui->dlg.pw * 4,
                 (size_t)ui->dlg.pw * 4);
        }
      }
    }
  }

  PHOTO_ROWFMT format = row_fmt();
  for (int i = 0; i < ui->dlg.nparams; i++) {
    ctui_wm_photo_row_paint(ui, &ui->dlg.params[i], row_of(ui, i), rows_col(ui),
                            &format, ui->dlg.focus == i);
  }

  if (has_check(ui)) {
    PHOTO_BOX clip_box = check_box(ui);
    CTUI_WM_PHOTO_PARAM preview =
        ctui_wm_photo_param_bool("p", "Preview", ui->dlg.preview);
    PHOTO_ROWFMT row_format = {clip_box.cols, 0, 0};

    ctui_wm_photo_row_paint(ui, &preview, clip_box.row, clip_box.col,
                            &row_format, ui->dlg.focus == ui->dlg.nparams);
  }

  for (int i = 0; i < ui->dlg.nbuttons; i++) {
    PHOTO_BOX bounds = button_box(ui, i);
    int focus_at = ui->dlg.nparams + (has_check(ui) ? 1 : 0) + i;
    CTUI_LOOK_CONTROL control = {
        .kind = CTUI_LOOK_CTL_BUTTON,
        .flags = ui->dlg.focus == focus_at ||
                         (i == 0 && ui->dlg.focus < ui->dlg.nparams)
                     ? CTUI_LOOK_CTL_FOCUSED
                     : 0};

    ctui_wm_photo_ctl(ui, &control, bounds.col * ui->cw,
                      bounds.row * ui->ch - ui->ch / 4, bounds.cols * ui->cw,
                      ui->ch + ui->ch / 2);
  }
}

void ctui_wm_photo_dlg_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp) {
  if (!ui->dlg.kind) {
    return;
  }

  ctui_wm_photo_blank(ui, comp, &ui->dlg.box);
  ctui_wm_photo_text(ui, comp, ui->dlg.box.row, ui->dlg.box.col + 1,
                     ui->dlg.title, ui->dlg.box.cols - 2, CTUI_LOOK_ACCENT_TEXT,
                     CTUI_ATTR_BOLD);

  if (ui->dlg.kind == PHOTO_DLG_MESSAGE || ui->dlg.kind == PHOTO_DLG_KEYS) {
    char lines[64][160];
    int count = wrap(ui->dlg.text, ui->dlg.box.cols - 4, lines, 64);

    for (int i = 0; i < count && 2 + i < ui->dlg.box.rows - 3; i++) {
      ctui_wm_photo_text(ui, comp, ui->dlg.box.row + 2 + i, ui->dlg.box.col + 2,
                         lines[i], ui->dlg.box.cols - 4, CTUI_LOOK_TEXT, 0);
    }
  }

  PHOTO_ROWFMT format = row_fmt();
  for (int i = 0; i < ui->dlg.nparams; i++) {
    ctui_wm_photo_row_text(ui, comp, &ui->dlg.params[i], row_of(ui, i),
                           rows_col(ui), &format, ui->dlg.focus == i,
                           ui->dlg.editing && ui->dlg.focus == i ? ui->dlg.edit
                                                                 : NULL);
  }

  if (has_check(ui)) {
    PHOTO_BOX clip_box = check_box(ui);
    CTUI_WM_PHOTO_PARAM preview =
        ctui_wm_photo_param_bool("p", "Preview", ui->dlg.preview);
    PHOTO_ROWFMT row_format = {clip_box.cols, 0, 0};

    ctui_wm_photo_row_text(ui, comp, &preview, clip_box.row, clip_box.col,
                           &row_format, 0, NULL);
  }

  for (int i = 0; i < ui->dlg.nbuttons; i++) {
    PHOTO_BOX bounds = button_box(ui, i);
    int len = (int)strlen(ui->dlg.buttons[i]);

    ctui_wm_photo_text(ui, comp, bounds.row,
                       bounds.col + (bounds.cols - len) / 2, ui->dlg.buttons[i],
                       bounds.cols, CTUI_LOOK_TEXT, 0);
  }
}

/* --- input --- */

static void edit_commit(PHOTO_UI *ui) {
  if (ui->dlg.editing && ui->dlg.focus < ui->dlg.nparams && ui->dlg.edit[0]) {
    CTUI_WM_PHOTO_PARAM *param = &ui->dlg.params[ui->dlg.focus];
    param->value = ctui_wm_photo_param_snap(param, strtod(ui->dlg.edit, NULL));
    changed(ui, ui->dlg.focus);
  }

  ui->dlg.editing = 0;
  ui->dlg.edit[0] = '\0';
}

int ctui_wm_photo_dlg_key(PHOTO_UI *ui,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  ui->chrome_dirty = 1;
  int field_count = nfocus(ui);

  if (ui->dlg.editing) {
    size_t len = strlen(ui->dlg.edit);
    if (keypress->type == CTUI_KEY_ENTER || keypress->type == CTUI_KEY_TAB) {
      edit_commit(ui);
    }

    else if (keypress->type == CTUI_KEY_ESC) {
      ui->dlg.editing = 0;
    }

    else if (keypress->type == CTUI_KEY_CHAR &&
             (keypress->ch == 127 || keypress->ch == 8)) {
      if (len) {
        ui->dlg.edit[len - 1] = '\0';
      }
    }

    else if (keypress->type == CTUI_KEY_CHAR && keypress->ch < 128 &&
             (isdigit((int)keypress->ch) || keypress->ch == '.' ||
              keypress->ch == '-') &&
             len + 1 < sizeof ui->dlg.edit) {
      ui->dlg.edit[len] = (char)keypress->ch;
      ui->dlg.edit[len + 1] = '\0';
    }

    return 1;
  }

  switch (keypress->type) {
  case CTUI_KEY_ESC:
    finish(ui, -1);
    return 1;
  case CTUI_KEY_ENTER: {
    int button_at = ui->dlg.focus - ui->dlg.nparams - (has_check(ui) ? 1 : 0);
    finish(ui, button_at >= 0 ? button_at : 0);
    return 1;
  }

  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    if (field_count) {
      int back = keypress->type == CTUI_KEY_BACKTAB ||
                 (keypress->mods & CTUI_MOD_SHIFT);
      ui->dlg.focus =
          (ui->dlg.focus + (back ? field_count - 1 : 1)) % field_count;
    }

    return 1;
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    if (ui->dlg.nparams && ui->dlg.focus < ui->dlg.nparams) {
      ui->dlg.focus =
          (ui->dlg.focus +
           (keypress->type == CTUI_KEY_UP ? ui->dlg.nparams - 1 : 1)) %
          ui->dlg.nparams;
      return 1;
    }

    break;
  default:
    break;
  }

  if (ui->dlg.focus < ui->dlg.nparams) {
    CTUI_WM_PHOTO_PARAM *param = &ui->dlg.params[ui->dlg.focus];
    if (keypress->type == CTUI_KEY_CHAR && param->kind == CTUI_WM_PHOTO_NUM &&
        keypress->ch < 128 &&
        (isdigit((int)keypress->ch) || keypress->ch == '-' ||
         keypress->ch == '.')) {
      ui->dlg.editing = 1;
      ui->dlg.edit[0] = (char)keypress->ch;
      ui->dlg.edit[1] = '\0';

      return 1;
    }

    if (ctui_wm_photo_row_key(param, keypress)) {
      changed(ui, ui->dlg.focus);
    }

    return 1;
  }

  if (has_check(ui) && ui->dlg.focus == ui->dlg.nparams &&
      (keypress->type == CTUI_KEY_CHAR && keypress->ch == ' ')) {
    ui->dlg.preview = !ui->dlg.preview;
    if (!ui->dlg.preview) {
      free(ui->proxy);
      ui->proxy = NULL;
      ui->pic_dirty = 1;
    }

    else {
      request(ui);
    }

    return 1;
  }

  if (ui->dlg.kind == PHOTO_DLG_MESSAGE && keypress->type == CTUI_KEY_CHAR) {
    /* a button's first letter */
    for (int i = 0; i < ui->dlg.nbuttons; i++) {
      if (keypress->ch < 128 &&
          tolower((int)keypress->ch) ==
              tolower((unsigned char)ui->dlg.buttons[i][0])) {
        finish(ui, i);
        return 1;
      }
    }
  }

  if ((keypress->type == CTUI_KEY_LEFT || keypress->type == CTUI_KEY_RIGHT) &&
      field_count) {
    ui->dlg.focus = (ui->dlg.focus +
                     (keypress->type == CTUI_KEY_LEFT ? field_count - 1 : 1)) %
                    field_count;
  }

  return 1;
}

int ctui_wm_photo_dlg_mouse(PHOTO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse,
                            int px, int py) {
  PHOTO_ROWFMT format = row_fmt();
  if (mouse->action == CTUI_MOUSE_RELEASE) {
    if (ui->dlg.dragging) {
      ui->dlg.dragging = 0;
      request(ui);
      return 1;
    }

    return 0;
  }

  if (mouse->action == CTUI_MOUSE_MOTION) {
    if (ui->dlg.dragging == 1) {
      int part;
      if (ctui_wm_photo_row_mouse(ui, &ui->dlg.params[ui->dlg.drag_row],
                                  row_of(ui, ui->dlg.drag_row), rows_col(ui),
                                  &format, px, 0, &part)) {
        changed(ui, ui->dlg.drag_row);
      }

      return 1;
    }

    if (ui->dlg.dragging == 3) {
      /* a curve's point */
      PHOTO_BOX grid_box = prev_box(ui);
      ctui_wm_photo_curves_mouse(ui, &grid_box, channel(ui), px, py, 0);
      changed(ui, 0);

      return 1;
    }

    if (ui->dlg.dragging == 2) {
      /* the preview square: the picture follows */
      ui->dlg.pcx = ui->dlg.drag_cx - (px - ui->dlg.drag_px);
      ui->dlg.pcy = ui->dlg.drag_cy - (py - ui->dlg.drag_py);
      ui->dlg.pcx = fmax(0, fmin(ui->doc.w, ui->dlg.pcx));
      ui->dlg.pcy = fmax(0, fmin(ui->doc.h, ui->dlg.pcy));
      request(ui);

      return 1;
    }

    return 0;
  }

  if (mouse->action != CTUI_MOUSE_PRESS) {
    return 0;
  }

  ui->chrome_dirty = 1;
  if (ui->dlg.editing) {
    edit_commit(ui);
  }

  for (int i = 0; i < ui->dlg.nbuttons; i++) {
    PHOTO_BOX bounds = button_box(ui, i);
    if (ctui_wm_photo_in(ui, &bounds, px, py)) {
      finish(ui, i);
      return 1;
    }
  }

  if (has_check(ui)) {
    PHOTO_BOX clip_box = check_box(ui);
    if (ctui_wm_photo_in(ui, &clip_box, px, py)) {
      ui->dlg.focus = ui->dlg.nparams;
      CTUI_KEYPRESS_EVENT_DATA space_key = {.type = CTUI_KEY_CHAR, .ch = ' '};
      return ctui_wm_photo_dlg_key(ui, &space_key);
    }
  }

  if (ui->dlg.graph) {
    PHOTO_BOX page_box = prev_box(ui);
    if (ctui_wm_photo_in(ui, &page_box, px, py)) {
      ctui_wm_photo_curves_mouse(ui, &page_box, channel(ui), px, py, 1);
      ui->dlg.dragging = 3;
      changed(ui, 0);

      return 1;
    }
  }

  if (ui->dlg.kind == PHOTO_DLG_ITEM && ui->dlg.boxed) {
    PHOTO_BOX page_box = prev_box(ui);
    if (ctui_wm_photo_in(ui, &page_box, px, py)) {
      ui->dlg.dragging = 2;
      ui->dlg.drag_px = px;
      ui->dlg.drag_py = py;
      ui->dlg.drag_cx = ui->dlg.pcx;
      ui->dlg.drag_cy = ui->dlg.pcy;

      return 1;
    }
  }

  int row = py / ui->ch;
  for (int i = 0; i < ui->dlg.nparams; i++) {
    if (row == row_of(ui, i) && px >= rows_col(ui) * ui->cw &&
        px < (rows_col(ui) + ctui_wm_photo_row_cols(&format)) * ui->cw) {
      int part;
      ui->dlg.focus = i;

      if (ctui_wm_photo_row_mouse(ui, &ui->dlg.params[i], row, rows_col(ui),
                                  &format, px, 1, &part)) {
        changed(ui, i);
      }

      if (part == 1 && ui->dlg.params[i].kind == CTUI_WM_PHOTO_NUM) {
        ui->dlg.dragging = 1;
        ui->dlg.drag_row = i;
      }

      else if (part == 2 && ui->dlg.params[i].kind == CTUI_WM_PHOTO_NUM) {
        ui->dlg.editing = 1;
        ui->dlg.edit[0] = '\0';
      }

      return 1;
    }
  }

  return 1; /* modal: nothing behind it */
}
