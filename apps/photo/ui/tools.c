/* ctui-photo's tools (photo_internal.h): their names, keys, hints and
 * options bars, and their work on the picture -- the marquees, lassos and
 * wand as selection steps, crop's box, the brushes stroked piece by piece
 * into one history step, spot healing, the gradient, the bucket, the
 * eyedropper, zoom. */

#include "photo_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void opt(PHOTO_UI *ui, PHOTO_TOOL tool, CTUI_WM_PHOTO_PARAM param) {
  if (ui->tools[tool].nopt < PHOTO_OPTS) {
    ui->tools[tool].opt[ui->tools[tool].nopt++] = param;
  }
}

static void def(PHOTO_UI *ui, PHOTO_TOOL tool, const char *name,
                const char *key, const char *hint) {
  ui->tools[tool].name = name;
  ui->tools[tool].key = key;
  snprintf(ui->tools[tool].hint, sizeof ui->tools[tool].hint, "%s", hint);
}

void ctui_wm_photo_tools_init(PHOTO_UI *ui) {
  memset(ui->tools, 0, sizeof ui->tools);
  def(ui, PHOTO_TOOL_MARQUEE, "Rectangular Marquee", "M",
      "Drag to select; Shift adds, Alt subtracts");
  def(ui, PHOTO_TOOL_ELLIPSE, "Elliptical Marquee", "M",
      "Drag to select an ellipse; Shift adds, Alt subtracts");
  def(ui, PHOTO_TOOL_LASSO, "Lasso", "L", "Drag round what to select");
  def(ui, PHOTO_TOOL_POLYGON, "Polygonal Lasso", "L",
      "Click the corners; double-click or Enter closes it");
  def(ui, PHOTO_TOOL_WAND, "Magic Wand", "W", "Click a colour to select it");
  def(ui, PHOTO_TOOL_CROP, "Crop", "C",
      "Drag the box; Enter crops, Esc cancels");
  def(ui, PHOTO_TOOL_HEAL, "Spot Healing Brush", "J",
      "Paint over a spot: it's filled from around it");
  def(ui, PHOTO_TOOL_CLONE, "Clone Stamp", "S",
      "Alt+click where to clone from, then paint with it");
  def(ui, PHOTO_TOOL_TONE, "Dodge", "O",
      "Drag to lighten (Dodge), darken (Burn) or change saturation (Sponge)");
  def(ui, PHOTO_TOOL_BRUSH, "Paintbrush", "B",
      "Drag to paint the foreground colour");
  def(ui, PHOTO_TOOL_PENCIL, "Pencil", "N", "Drag to draw hard-edged lines");
  def(ui, PHOTO_TOOL_ERASER, "Eraser", "E",
      "Drag to paint the background colour");
  def(ui, PHOTO_TOOL_GRADIENT, "Gradient", "G",
      "Drag from where the foreground starts to where the background ends");
  def(ui, PHOTO_TOOL_BUCKET, "Paint Bucket", "K",
      "Click to fill similar colours with the foreground");
  def(ui, PHOTO_TOOL_EYEDROPPER, "Eyedropper", "I",
      "Click to pick the foreground colour; Alt the background");
  def(ui, PHOTO_TOOL_HAND, "Hand", "H", "Drag to scroll the picture");
  def(ui, PHOTO_TOOL_ZOOM, "Zoom", "Z", "Click to zoom in; Alt zooms out");

  CTUI_WM_PHOTO_PARAM feather =
      ctui_wm_photo_param_num("feather", "Feather", 0, 250, 0, 1, "px");
  opt(ui, PHOTO_TOOL_MARQUEE, feather);
  opt(ui, PHOTO_TOOL_ELLIPSE, feather);
  opt(ui, PHOTO_TOOL_ELLIPSE,
      ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(ui, PHOTO_TOOL_LASSO, feather);
  opt(ui, PHOTO_TOOL_LASSO, ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(ui, PHOTO_TOOL_POLYGON, feather);
  opt(ui, PHOTO_TOOL_POLYGON,
      ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(ui, PHOTO_TOOL_WAND,
      ctui_wm_photo_param_num("tolerance", "Tolerance", 0, 255, 32, 1, ""));
  opt(ui, PHOTO_TOOL_WAND, ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(ui, PHOTO_TOOL_WAND,
      ctui_wm_photo_param_bool("contiguous", "Contiguous", 1));
  CTUI_WM_PHOTO_PARAM size =
      ctui_wm_photo_param_num("size", "Size", 1, 500, 20, 1, "px");
  CTUI_WM_PHOTO_PARAM opacity =
      ctui_wm_photo_param_num("opacity", "Opacity", 1, 100, 100, 1, "%");

  opt(ui, PHOTO_TOOL_BRUSH, size);
  opt(ui, PHOTO_TOOL_BRUSH,
      ctui_wm_photo_param_num("hardness", "Hardness", 0, 100, 50, 1, "%"));
  opt(ui, PHOTO_TOOL_BRUSH, opacity);
  opt(ui, PHOTO_TOOL_BRUSH,
      ctui_wm_photo_param_num("flow", "Flow", 1, 100, 100, 1, "%"));
  CTUI_WM_PHOTO_PARAM pencil = size;

  pencil.value = pencil.def = 1;
  opt(ui, PHOTO_TOOL_PENCIL, pencil);
  opt(ui, PHOTO_TOOL_PENCIL, opacity);
  opt(ui, PHOTO_TOOL_ERASER, size);
  opt(ui, PHOTO_TOOL_ERASER,
      ctui_wm_photo_param_num("hardness", "Hardness", 0, 100, 100, 1, "%"));
  opt(ui, PHOTO_TOOL_ERASER, opacity);
  opt(ui, PHOTO_TOOL_CLONE, size);
  opt(ui, PHOTO_TOOL_CLONE,
      ctui_wm_photo_param_num("hardness", "Hardness", 0, 100, 50, 1, "%"));
  opt(ui, PHOTO_TOOL_CLONE, opacity);
  opt(ui, PHOTO_TOOL_CLONE, ctui_wm_photo_param_bool("aligned", "Aligned", 1));
  static const char *const TONE[] = {"dodge",      "Dodge",    "burn",
                                     "Burn",       "saturate", "Sponge +",
                                     "desaturate", "Sponge -", NULL};
  static const char *const RANGE[] = {"midtones", "Midtones",   "shadows",
                                      "Shadows",  "highlights", "Highlights",
                                      NULL};

  opt(ui, PHOTO_TOOL_TONE, ctui_wm_photo_param_choice("kind", "Tool", TONE));
  opt(ui, PHOTO_TOOL_TONE, size);
  opt(ui, PHOTO_TOOL_TONE, ctui_wm_photo_param_choice("range", "Range", RANGE));
  opt(ui, PHOTO_TOOL_TONE,
      ctui_wm_photo_param_num("exposure", "Exposure", 1, 100, 50, 1, "%"));
  CTUI_WM_PHOTO_PARAM heal = size;

  heal.value = heal.def = 30;
  opt(ui, PHOTO_TOOL_HEAL, heal);
  static const char *const SHAPES[] = {
      "linear",    "Linear",    "radial",  "Radial",  "angle", "Angle",
      "reflected", "Reflected", "diamond", "Diamond", NULL};

  opt(ui, PHOTO_TOOL_GRADIENT,
      ctui_wm_photo_param_choice("shape", "Shape", SHAPES));
  opt(ui, PHOTO_TOOL_GRADIENT, opacity);
  opt(ui, PHOTO_TOOL_BUCKET,
      ctui_wm_photo_param_num("tolerance", "Tolerance", 0, 255, 32, 1, ""));
  opt(ui, PHOTO_TOOL_BUCKET, opacity);
  opt(ui, PHOTO_TOOL_BUCKET, ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(ui, PHOTO_TOOL_BUCKET,
      ctui_wm_photo_param_bool("contiguous", "Contiguous", 1));
}

double ctui_wm_photo_opt(PHOTO_UI *ui, PHOTO_TOOL tool, const char *key,
                         double def) {
  for (int i = 0; i < ui->tools[tool].nopt; i++) {
    if (!strcmp(ui->tools[tool].opt[i].key, key)) {
      return ui->tools[tool].opt[i].value;
    }
  }

  return def;
}

/* a press's modifiers (the selection's mode), a brush stroke's box so
 * far and its last point */

/* --- the tools on the picture --- */

int ctui_wm_photo_pic_xy(PHOTO_UI *ui, int px, int py, int *x, int *y) {
  double image_x;
  double image_y;
  ctui_wm_photo_to_pic(ui, px, py, &image_x, &image_y);
  *x = (int)floor(image_x);
  *y = (int)floor(image_y);

  return *x >= 0 && *y >= 0 && *x < ui->doc.w && *y < ui->doc.h;
}

static void dab_box(PHOTO_UI *ui, double x0, double y0, double x1, double y1,
                    double size, CTUI_WM_PHOTO_RECT *rect) {
  double pad = size / 2 + 2;
  int ax = (int)floor(fmin(x0, x1) - pad);
  int ay = (int)floor(fmin(y0, y1) - pad);
  int bx = (int)ceil(fmax(x0, x1) + pad);
  int by = (int)ceil(fmax(y0, y1) + pad);

  *rect = ctui_wm_photo_rect_clip(
      (CTUI_WM_PHOTO_RECT){ax, ay, bx - ax, by - ay}, ui->doc.w, ui->doc.h);
}

static CTUI_WM_PHOTO_BRUSH brush_now(PHOTO_UI *ui) {
  int pencil = ui->tool == PHOTO_TOOL_PENCIL;
  const unsigned char *bytes = ui->tool == PHOTO_TOOL_ERASER ? ui->bg : ui->fg;
  CTUI_WM_PHOTO_BRUSH brush = {
      .size = (float)ctui_wm_photo_opt(ui, ui->tool, "size", 20),
      .hardness =
          pencil ? 1.0f
                 : (float)ctui_wm_photo_opt(ui, ui->tool, "hardness", 50) / 100,
      .opacity = (float)ctui_wm_photo_opt(ui, ui->tool, "opacity", 100) / 100,
      .flow = (float)ctui_wm_photo_opt(ui, ui->tool, "flow", 100) / 100,
      .spacing = 0.1f,
      .color = {bytes[0] / 255.0f, bytes[1] / 255.0f, bytes[2] / 255.0f, 1},
      .aliased = pencil};

  return brush;
}

/* a stroke's piece from its last point to (x, y), grown into the step */
static void stroke_to(PHOTO_UI *ui, double x, double y) {
  CTUI_WM_PHOTO_BRUSH brush = brush_now(ui);
  CTUI_WM_PHOTO_RECT rect;
  dab_box(ui, ui->sx, ui->sy, x, y, brush.size, &rect);

  if (rect.w <= 0 ||
      ctui_wm_photo_doc_grow(&ui->doc, rect.x, rect.y, rect.w, rect.h) != 0) {
    ui->sx = x;
    ui->sy = y;
    return;
  }

  double xy[4] = {ui->sx, ui->sy, x, y};
  int box[4] = {0};

  ui->ops->stroke(ui->doc.px, ui->doc.w, ui->doc.h, &brush, xy, 2, ui->doc.mask,
                  box);
  ui->sx = x;
  ui->sy = y;

  if (box[2] > 0) {
    CTUI_WM_PHOTO_RECT photo_rect = {box[0], box[1], box[2], box[3]};
    ui->stroke = ctui_wm_photo_rect_union(ui->stroke, photo_rect);
    ctui_wm_photo_changed(ui, photo_rect);
  }
}

/* --- the Clone Stamp: soft round dabs copying from the source --- */

/* one dab at (cx, cy) from (cx + dx, cy + dy), inside the selection */
static void clone_dab(PHOTO_UI *ui, double cx, double cy, double size,
                      double hard, double opacity) {
  double radius = size / 2;
  double core = radius * hard;
  int x0 = (int)floor(cx - radius);
  int x1 = (int)ceil(cx + radius);
  int y0 = (int)floor(cy - radius);
  int y1 = (int)ceil(cy + radius);

  for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < ui->doc.h; y++) {
    for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < ui->doc.w; x++) {
      double distance = hypot(x + 0.5 - cx, y + 0.5 - cy);
      if (distance > radius) {
        continue;
      }

      int sx = (int)floor(x + ui->clone_dx);
      int sy = (int)floor(y + ui->clone_dy);

      if (sx < 0 || sy < 0 || sx >= ui->doc.w || sy >= ui->doc.h) {
        continue;
      }

      double strength = distance <= core || radius <= core
                            ? 1
                            : (radius - distance) / (radius - core);
      size_t i = (size_t)y * (size_t)ui->doc.w + (size_t)x;
      strength *= opacity * (ui->doc.mask ? ui->doc.mask[i] / 255.0 : 1);
      unsigned char *out = ui->doc.px + i * 4;
      const unsigned char *bytes =
          ui->doc.px + ((size_t)sy * (size_t)ui->doc.w + (size_t)sx) * 4;

      for (int c = 0; c < 4; c++) {
        out[c] = (unsigned char)lround(out[c] + (bytes[c] - out[c]) * strength);
      }
    }
  }
}

/* the stroke on from its last point to (x, y), a dab every tenth of the
 * size, grown into the step */
static void clone_to(PHOTO_UI *ui, double x, double y) {
  double size = ctui_wm_photo_opt(ui, ui->tool, "size", 20);
  double hard = ctui_wm_photo_opt(ui, ui->tool, "hardness", 50) / 100;
  double op = ctui_wm_photo_opt(ui, ui->tool, "opacity", 100) / 100;
  CTUI_WM_PHOTO_RECT rect;
  dab_box(ui, ui->sx, ui->sy, x, y, size, &rect);

  if (rect.w <= 0 ||
      ctui_wm_photo_doc_grow(&ui->doc, rect.x, rect.y, rect.w, rect.h) != 0) {
    return;
  }

  double len = hypot(x - ui->sx, y - ui->sy);
  double step = fmax(1, size / 10);
  int count = (int)(len / step);

  for (int k = 1; k <= count; k++) {
    clone_dab(ui, ui->sx + (x - ui->sx) * k * step / len,
              ui->sy + (y - ui->sy) * k * step / len, size, hard, op);
  }

  if (count > 0) {
    ui->sx += (x - ui->sx) * count * step / len;
    ui->sy += (y - ui->sy) * count * step / len;
  }

  ctui_wm_photo_changed(ui, rect);
}

/* --- Dodge / Burn / Sponge: the engine's kernels along each piece --- */

static const char *tone_kind(PHOTO_UI *ui) {
  const CTUI_WM_PHOTO_PARAM *param = &ui->tools[PHOTO_TOOL_TONE].opt[0];
  int i = (int)param->value;
  return i >= 0 && i < param->nchoices ? param->choice[i][0] : "dodge";
}

const char *ctui_wm_photo_tone_name(PHOTO_UI *ui) {
  const char *key = tone_kind(ui);
  return !strcmp(key, "burn")    ? "Burn"
         : !strcmp(key, "dodge") ? "Dodge"
                                 : "Sponge";
}

static void tone_to(PHOTO_UI *ui, double x, double y) {
  double size = ctui_wm_photo_opt(ui, ui->tool, "size", 20);
  CTUI_WM_PHOTO_RECT rect;
  dab_box(ui, ui->sx, ui->sy, x, y, size, &rect);

  if (rect.w <= 0 ||
      ctui_wm_photo_doc_grow(&ui->doc, rect.x, rect.y, rect.w, rect.h) != 0) {
    return;
  }

  const CTUI_WM_PHOTO_PARAM *range_param = &ui->tools[PHOTO_TOOL_TONE].opt[2];
  int range_at = (int)range_param->value;
  double xy[4] = {ui->sx, ui->sy, x, y};
  int box[4] = {0};

  /* a piece per pointer motion, each adding to the last: half the
   * exposure a piece keeps 50% from being a jump */
  ui->ops->retouch(ui->doc.px, ui->doc.w, ui->doc.h, tone_kind(ui),
                   range_at >= 0 && range_at < range_param->nchoices
                       ? range_param->choice[range_at][0]
                       : "midtones",
                   ctui_wm_photo_opt(ui, ui->tool, "exposure", 50) / 100 / 2,
                   size, 0.5, xy, 2, ui->doc.mask, box);
  ui->sx = x;
  ui->sy = y;

  if (box[2] > 0) {
    ctui_wm_photo_changed(ui,
                          (CTUI_WM_PHOTO_RECT){box[0], box[1], box[2], box[3]});
  }
}

/* the heal tool's strokes as a mask: discs along the path */
static unsigned char *heal_mask(PHOTO_UI *ui, double size) {
  unsigned char *buf = calloc((size_t)ui->doc.w * (size_t)ui->doc.h, 1);
  if (!buf) {
    return NULL;
  }

  double radius = size / 2;
  for (int i = 0; i < ui->npath; i++) {
    double ax = ui->path[2 * i];
    double ay = ui->path[2 * i + 1];
    double bx = i + 1 < ui->npath ? ui->path[2 * i + 2] : ax;
    double by = i + 1 < ui->npath ? ui->path[2 * i + 3] : ay;
    int count = (int)ceil(hypot(bx - ax, by - ay) / fmax(1, radius / 2)) + 1;

    for (int k = 0; k <= count; k++) {
      double cx = ax + (bx - ax) * k / count;
      double cy = ay + (by - ay) * k / count;

      for (int y = (int)floor(cy - radius); y <= (int)ceil(cy + radius); y++) {
        for (int x = (int)floor(cx - radius); x <= (int)ceil(cx + radius);
             x++) {
          if (x >= 0 && y >= 0 && x < ui->doc.w && y < ui->doc.h &&
              (x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius) {
            buf[(size_t)y * (size_t)ui->doc.w + (size_t)x] = 255;
          }
        }
      }
    }
  }

  return buf;
}

void ctui_wm_photo_polygon_close(PHOTO_UI *ui) {
  unsigned char *buf = malloc((size_t)ui->doc.w * (size_t)ui->doc.h);
  if (buf) {
    ui->ops->polygon(ui->path, ui->npath, ui->doc.w, ui->doc.h,
                     (int)ctui_wm_photo_opt(ui, ui->tool, "aa", 1), buf);
    ctui_wm_photo_select_with(
        ui, ui->tool == PHOTO_TOOL_POLYGON ? "Polygonal Lasso" : "Lasso", buf,
        ctui_wm_photo_sel_mode(ui->drag_mods & CTUI_MOD_SHIFT,
                               ui->drag_mods & CTUI_MOD_ALT));
  }

  ui->npath = 0;
  ui->over = PHOTO_OVER_NONE;
}

void ctui_wm_photo_tool_press(PHOTO_UI *ui, int px, int py, int mods,
                              int button) {
  double image_x;
  double image_y;
  ctui_wm_photo_to_pic(ui, px, py, &image_x, &image_y);
  ui->drag_mods = mods;
  ui->ox0 = ui->ox1 = image_x;
  ui->oy0 = ui->oy1 = image_y;
  int x;
  int y;
  int inside = ctui_wm_photo_pic_xy(ui, px, py, &x, &y);

  switch (ui->tool) {
  case PHOTO_TOOL_MARQUEE:
  case PHOTO_TOOL_CROP:
    ui->over = PHOTO_OVER_RECT;
    if (ui->tool == PHOTO_TOOL_CROP) {
      ui->crop = 1;
    }

    break;
  case PHOTO_TOOL_ELLIPSE:
    ui->over = PHOTO_OVER_ELLIPSE;
    break;
  case PHOTO_TOOL_LASSO:
  case PHOTO_TOOL_HEAL:
    ui->npath = 0;
    ctui_wm_photo_path_add(ui, image_x, image_y);
    ui->over = PHOTO_OVER_PATH;
    break;
  case PHOTO_TOOL_POLYGON:
    /* a click near the first corner closes it */
    if (ui->npath >= 3 && hypot((ui->path[0] - image_x) * ui->view.zoom,
                                (ui->path[1] - image_y) * ui->view.zoom) < 8) {
      ctui_wm_photo_polygon_close(ui);
      return;
    }

    if (ui->npath == 0) {
      ui->drag_mods = mods;
    }

    ctui_wm_photo_path_add(ui, image_x, image_y);
    ui->over = PHOTO_OVER_PATH;
    break;
  case PHOTO_TOOL_WAND:
    if (inside) {
      unsigned char *buf = malloc((size_t)ui->doc.w * (size_t)ui->doc.h);
      if (buf && ui->ops->wand(
                     ui->doc.px, ui->doc.w, ui->doc.h, x, y,
                     ctui_wm_photo_opt(ui, ui->tool, "tolerance", 32),
                     (int)ctui_wm_photo_opt(ui, ui->tool, "contiguous", 1),
                     (int)ctui_wm_photo_opt(ui, ui->tool, "aa", 1), buf) == 0) {
        ctui_wm_photo_select_with(
            ui, "Magic Wand", buf,
            ctui_wm_photo_sel_mode(mods & CTUI_MOD_SHIFT, mods & CTUI_MOD_ALT));
      }

      else {
        free(buf);
      }
    }

    break;
  case PHOTO_TOOL_BRUSH:
  case PHOTO_TOOL_PENCIL:
  case PHOTO_TOOL_ERASER: {
    static const char *const NAMES[] = {"Paintbrush", "Pencil", "Eraser"};
    const char *label = NAMES[ui->tool == PHOTO_TOOL_BRUSH    ? 0
                              : ui->tool == PHOTO_TOOL_PENCIL ? 1
                                                              : 2];
    CTUI_WM_PHOTO_RECT rect;
    dab_box(ui, image_x, image_y, image_x, image_y,
            ctui_wm_photo_opt(ui, ui->tool, "size", 20), &rect);

    if (ctui_wm_photo_doc_begin(&ui->doc, label, rect.x, rect.y, rect.w,
                                rect.h) == 0) {
      ui->stroke = (CTUI_WM_PHOTO_RECT){0, 0, 0, 0};
      ui->sx = image_x;
      ui->sy = image_y;
      stroke_to(ui, image_x + 0.01, image_y);
    }

    break;
  }

  case PHOTO_TOOL_TONE: {
    CTUI_WM_PHOTO_RECT rect;
    dab_box(ui, image_x, image_y, image_x, image_y,
            ctui_wm_photo_opt(ui, ui->tool, "size", 20), &rect);

    if (ctui_wm_photo_doc_begin(&ui->doc, ctui_wm_photo_tone_name(ui), rect.x,
                                rect.y, rect.w, rect.h) == 0) {
      ui->sx = image_x;
      ui->sy = image_y;
      tone_to(ui, image_x + 0.01, image_y);
    }

    break;
  }

  case PHOTO_TOOL_CLONE:
    if (mods & CTUI_MOD_ALT) {
      /* the source */
      ui->clone_set = 1;
      ui->clone_started = 0;
      ui->clone_ax = image_x;
      ui->clone_ay = image_y;
      ctui_wm_photo_say(ui, "Cloning from %d, %d", (int)image_x, (int)image_y);
      break;
    }

    if (!ui->clone_set) {
      ctui_wm_photo_say(ui, "Alt+click where to clone from first");
      break;
    }

    if (!ui->clone_started || !ctui_wm_photo_opt(ui, ui->tool, "aligned", 1)) {
      /* the first stroke (or each, not aligned) starts at the source */
      ui->clone_dx = ui->clone_ax - image_x;
      ui->clone_dy = ui->clone_ay - image_y;
      ui->clone_started = 1;
    }

    {
      CTUI_WM_PHOTO_RECT rect;
      double size = ctui_wm_photo_opt(ui, ui->tool, "size", 20);

      dab_box(ui, image_x, image_y, image_x, image_y, size, &rect);
      if (ctui_wm_photo_doc_begin(&ui->doc, "Clone Stamp", rect.x, rect.y,
                                  rect.w, rect.h) == 0) {
        ui->sx = image_x;
        ui->sy = image_y;
        clone_dab(ui, image_x, image_y, size,
                  ctui_wm_photo_opt(ui, ui->tool, "hardness", 50) / 100,
                  ctui_wm_photo_opt(ui, ui->tool, "opacity", 100) / 100);
        ctui_wm_photo_changed(ui, rect);
      }
    }

    break;
  case PHOTO_TOOL_GRADIENT:
    ui->over = PHOTO_OVER_LINE;
    break;
  case PHOTO_TOOL_BUCKET:
    if (inside) {
      CTUI_WM_PHOTO_RECT rect = ctui_wm_photo_full_rect(ui);
      float colour[4] = {ui->fg[0] / 255.0f, ui->fg[1] / 255.0f,
                         ui->fg[2] / 255.0f, 1};

      if (ctui_wm_photo_doc_begin(&ui->doc, "Paint Bucket", rect.x, rect.y,
                                  rect.w, rect.h) == 0) {
        if (ui->ops->bucket(
                ui->doc.px, ui->doc.w, ui->doc.h, x, y,
                ctui_wm_photo_opt(ui, ui->tool, "tolerance", 32),
                (int)ctui_wm_photo_opt(ui, ui->tool, "contiguous", 1),
                (int)ctui_wm_photo_opt(ui, ui->tool, "aa", 1), colour,
                ctui_wm_photo_opt(ui, ui->tool, "opacity", 100) / 100,
                ui->doc.mask) == 1) {
          ctui_wm_photo_doc_commit(&ui->doc);
          ctui_wm_photo_changed(ui, rect);
          ctui_wm_photo_title_set(ui);
        }

        else {
          ctui_wm_photo_doc_cancel(&ui->doc);
        }
      }
    }

    break;
  case PHOTO_TOOL_EYEDROPPER:
    if (inside) {
      const unsigned char *bytes =
          ui->doc.px + ((size_t)y * (size_t)ui->doc.w + (size_t)x) * 4;
      memcpy(mods & CTUI_MOD_ALT ? ui->bg : ui->fg, bytes, 3);
      ctui_wm_photo_rgb_sync(ui);
    }

    break;
  case PHOTO_TOOL_HAND:
    break;
  case PHOTO_TOOL_ZOOM: {
    int out = (mods & CTUI_MOD_ALT) || button == 2;
    ctui_wm_photo_zoom_to(
        ui, ctui_wm_photo_view_step(ui->view.zoom, out ? -1 : 1),
        px - ui->lay.canvas.col * ui->cw, py - ui->lay.canvas.row * ui->ch);
    break;
  }

  default:
    break;
  }

  ui->undo_toggled = 0;
  ctui_wm_photo_dirty_all(ui);
}

void ctui_wm_photo_tool_drag(PHOTO_UI *ui, int px, int py) {
  double image_x;
  double image_y;
  ctui_wm_photo_to_pic(ui, px, py, &image_x, &image_y);
  ui->ox1 = image_x;
  ui->oy1 = image_y;

  switch (ui->tool) {
  case PHOTO_TOOL_LASSO:
  case PHOTO_TOOL_HEAL:
    ctui_wm_photo_path_add(ui, image_x, image_y);
    break;
  case PHOTO_TOOL_BRUSH:
  case PHOTO_TOOL_PENCIL:
  case PHOTO_TOOL_ERASER:
    if (ui->doc.open) {
      stroke_to(ui, image_x, image_y);
    }

    break;
  case PHOTO_TOOL_CLONE:
    if (ui->doc.open) {
      clone_to(ui, image_x, image_y);
    }

    break;
  case PHOTO_TOOL_TONE:
    if (ui->doc.open) {
      tone_to(ui, image_x, image_y);
    }

    break;
  default:
    break;
  }

  ui->pic_dirty = 1;
}

void ctui_wm_photo_tool_release(PHOTO_UI *ui, int px, int py) {
  ctui_wm_photo_tool_drag(ui, px, py);
  double x0 = fmin(ui->ox0, ui->ox1);
  double y0 = fmin(ui->oy0, ui->oy1);
  double x1 = fmax(ui->ox0, ui->ox1);
  double y1 = fmax(ui->oy0, ui->oy1);
  int tiny = (x1 - x0) * ui->view.zoom < 3 && (y1 - y0) * ui->view.zoom < 3;
  CTUI_WM_PHOTO_SEL_MODE mode = ctui_wm_photo_sel_mode(
      ui->drag_mods & CTUI_MOD_SHIFT, ui->drag_mods & CTUI_MOD_ALT);

  switch (ui->tool) {
  case PHOTO_TOOL_MARQUEE:
  case PHOTO_TOOL_ELLIPSE: {
    ui->over = PHOTO_OVER_NONE;
    if (tiny) {
      /* a click: Photoshop deselects */
      if (mode == CTUI_WM_PHOTO_SEL_NEW && ui->doc.mask) {
        ctui_wm_photo_doc_select(&ui->doc, "Deselect", NULL);
      }

      break;
    }

    unsigned char *buf = malloc((size_t)ui->doc.w * (size_t)ui->doc.h);
    if (!buf) {
      break;
    }

    int rect_x = (int)lround(x0);
    int rect_y = (int)lround(y0);
    int right_w = (int)lround(x1) - rect_x;
    int rect_h = (int)lround(y1) - rect_y;

    if (ui->tool == PHOTO_TOOL_MARQUEE) {
      ctui_wm_photo_sel_rect(buf, ui->doc.w, ui->doc.h, rect_x, rect_y, right_w,
                             rect_h);
    }

    else {
      ctui_wm_photo_sel_ellipse(buf, ui->doc.w, ui->doc.h, rect_x, rect_y,
                                right_w, rect_h);
    }

    ctui_wm_photo_select_with(ui,
                              ui->tool == PHOTO_TOOL_MARQUEE
                                  ? "Rectangular Marquee"
                                  : "Elliptical Marquee",
                              buf, mode);
    break;
  }

  case PHOTO_TOOL_CROP:
    if (tiny) {
      ui->crop = 0;
      ui->over = PHOTO_OVER_NONE;
    }

    else {
      ctui_wm_photo_say(ui, "Enter crops, Esc cancels");
    }

    break;
  case PHOTO_TOOL_LASSO:
    if (ui->npath >= 3) {
      ctui_wm_photo_polygon_close(ui);
    }

    ui->npath = 0;
    ui->over = PHOTO_OVER_NONE;
    break;
  case PHOTO_TOOL_HEAL: {
    unsigned char *mask =
        heal_mask(ui, ctui_wm_photo_opt(ui, ui->tool, "size", 30));
    ui->npath = 0;
    ui->over = PHOTO_OVER_NONE;

    if (mask) {
      ctui_wm_photo_fill_aware(ui, "Spot Healing Brush", mask);
    }

    break;
  }

  case PHOTO_TOOL_BRUSH:
  case PHOTO_TOOL_PENCIL:
  case PHOTO_TOOL_ERASER:
  case PHOTO_TOOL_CLONE:
  case PHOTO_TOOL_TONE:
    if (ui->doc.open) {
      ctui_wm_photo_doc_commit(&ui->doc);
      ctui_wm_photo_title_set(ui);
    }

    break;
  case PHOTO_TOOL_GRADIENT: {
    ui->over = PHOTO_OVER_NONE;
    if (tiny) {
      break;
    }

    CTUI_WM_PHOTO_RECT rect = ctui_wm_photo_work_rect(ui);
    double xy[4] = {ui->ox0, ui->oy0, ui->ox1, ui->oy1};
    float fg[4] = {ui->fg[0] / 255.0f, ui->fg[1] / 255.0f, ui->fg[2] / 255.0f,
                   1};
    float bg[4] = {ui->bg[0] / 255.0f, ui->bg[1] / 255.0f, ui->bg[2] / 255.0f,
                   1};
    int shape = (int)ctui_wm_photo_opt(ui, ui->tool, "shape", 0);
    const CTUI_WM_PHOTO_PARAM *style_param =
        &ui->tools[PHOTO_TOOL_GRADIENT].opt[0];

    if (ctui_wm_photo_doc_begin(&ui->doc, "Gradient", rect.x, rect.y, rect.w,
                                rect.h) == 0) {
      ui->ops->gradient(ui->doc.px, ui->doc.w, ui->doc.h, xy,
                        shape >= 0 && shape < style_param->nchoices
                            ? style_param->choice[shape][0]
                            : "linear",
                        fg, bg,
                        ctui_wm_photo_opt(ui, ui->tool, "opacity", 100) / 100,
                        ui->doc.mask);
      ctui_wm_photo_doc_commit(&ui->doc);
      ctui_wm_photo_changed(ui, rect);
      ctui_wm_photo_title_set(ui);
    }

    break;
  }

  default:
    break;
  }

  ctui_wm_photo_dirty_all(ui);
}
