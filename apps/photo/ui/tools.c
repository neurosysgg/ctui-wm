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

PHOTO_TOOLDEF g_tools[PHOTO_TOOLS];
PHOTO_TOOL g_tool = PHOTO_TOOL_BRUSH;

static void opt(PHOTO_TOOL t, CTUI_WM_PHOTO_PARAM p) {
  if (g_tools[t].nopt < PHOTO_OPTS) {
    g_tools[t].opt[g_tools[t].nopt++] = p;
  }
}

static void def(PHOTO_TOOL t, const char *name, const char *key,
                const char *hint) {
  g_tools[t].name = name;
  g_tools[t].key = key;
  snprintf(g_tools[t].hint, sizeof g_tools[t].hint, "%s", hint);
}

void ctui_wm_photo_tools_init(void) {
  memset(g_tools, 0, sizeof g_tools);
  def(PHOTO_TOOL_MARQUEE, "Rectangular Marquee", "M",
      "Drag to select; Shift adds, Alt subtracts");
  def(PHOTO_TOOL_ELLIPSE, "Elliptical Marquee", "M",
      "Drag to select an ellipse; Shift adds, Alt subtracts");
  def(PHOTO_TOOL_LASSO, "Lasso", "L", "Drag round what to select");
  def(PHOTO_TOOL_POLYGON, "Polygonal Lasso", "L",
      "Click the corners; double-click or Enter closes it");
  def(PHOTO_TOOL_WAND, "Magic Wand", "W", "Click a colour to select it");
  def(PHOTO_TOOL_CROP, "Crop", "C", "Drag the box; Enter crops, Esc cancels");
  def(PHOTO_TOOL_HEAL, "Spot Healing Brush", "J",
      "Paint over a spot: it's filled from around it");
  def(PHOTO_TOOL_CLONE, "Clone Stamp", "S",
      "Alt+click where to clone from, then paint with it");
  def(PHOTO_TOOL_TONE, "Dodge", "O",
      "Drag to lighten (Dodge), darken (Burn) or change saturation (Sponge)");
  def(PHOTO_TOOL_BRUSH, "Paintbrush", "B",
      "Drag to paint the foreground colour");
  def(PHOTO_TOOL_PENCIL, "Pencil", "N", "Drag to draw hard-edged lines");
  def(PHOTO_TOOL_ERASER, "Eraser", "E", "Drag to paint the background colour");
  def(PHOTO_TOOL_GRADIENT, "Gradient", "G",
      "Drag from where the foreground starts to where the background ends");
  def(PHOTO_TOOL_BUCKET, "Paint Bucket", "K",
      "Click to fill similar colours with the foreground");
  def(PHOTO_TOOL_EYEDROPPER, "Eyedropper", "I",
      "Click to pick the foreground colour; Alt the background");
  def(PHOTO_TOOL_HAND, "Hand", "H", "Drag to scroll the picture");
  def(PHOTO_TOOL_ZOOM, "Zoom", "Z", "Click to zoom in; Alt zooms out");

  CTUI_WM_PHOTO_PARAM feather =
      ctui_wm_photo_param_num("feather", "Feather", 0, 250, 0, 1, "px");
  opt(PHOTO_TOOL_MARQUEE, feather);
  opt(PHOTO_TOOL_ELLIPSE, feather);
  opt(PHOTO_TOOL_ELLIPSE, ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(PHOTO_TOOL_LASSO, feather);
  opt(PHOTO_TOOL_LASSO, ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(PHOTO_TOOL_POLYGON, feather);
  opt(PHOTO_TOOL_POLYGON, ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(PHOTO_TOOL_WAND,
      ctui_wm_photo_param_num("tolerance", "Tolerance", 0, 255, 32, 1, ""));
  opt(PHOTO_TOOL_WAND, ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(PHOTO_TOOL_WAND, ctui_wm_photo_param_bool("contiguous", "Contiguous", 1));
  CTUI_WM_PHOTO_PARAM size =
      ctui_wm_photo_param_num("size", "Size", 1, 500, 20, 1, "px");
  CTUI_WM_PHOTO_PARAM opacity =
      ctui_wm_photo_param_num("opacity", "Opacity", 1, 100, 100, 1, "%");
  opt(PHOTO_TOOL_BRUSH, size);
  opt(PHOTO_TOOL_BRUSH,
      ctui_wm_photo_param_num("hardness", "Hardness", 0, 100, 50, 1, "%"));
  opt(PHOTO_TOOL_BRUSH, opacity);
  opt(PHOTO_TOOL_BRUSH,
      ctui_wm_photo_param_num("flow", "Flow", 1, 100, 100, 1, "%"));
  CTUI_WM_PHOTO_PARAM pencil = size;
  pencil.value = pencil.def = 1;
  opt(PHOTO_TOOL_PENCIL, pencil);
  opt(PHOTO_TOOL_PENCIL, opacity);
  opt(PHOTO_TOOL_ERASER, size);
  opt(PHOTO_TOOL_ERASER,
      ctui_wm_photo_param_num("hardness", "Hardness", 0, 100, 100, 1, "%"));
  opt(PHOTO_TOOL_ERASER, opacity);
  opt(PHOTO_TOOL_CLONE, size);
  opt(PHOTO_TOOL_CLONE,
      ctui_wm_photo_param_num("hardness", "Hardness", 0, 100, 50, 1, "%"));
  opt(PHOTO_TOOL_CLONE, opacity);
  opt(PHOTO_TOOL_CLONE, ctui_wm_photo_param_bool("aligned", "Aligned", 1));
  static const char *const TONE[] = {"dodge",      "Dodge",    "burn",
                                     "Burn",       "saturate", "Sponge +",
                                     "desaturate", "Sponge -", NULL};
  static const char *const RANGE[] = {"midtones", "Midtones",   "shadows",
                                      "Shadows",  "highlights", "Highlights",
                                      NULL};
  opt(PHOTO_TOOL_TONE, ctui_wm_photo_param_choice("kind", "Tool", TONE));
  opt(PHOTO_TOOL_TONE, size);
  opt(PHOTO_TOOL_TONE, ctui_wm_photo_param_choice("range", "Range", RANGE));
  opt(PHOTO_TOOL_TONE,
      ctui_wm_photo_param_num("exposure", "Exposure", 1, 100, 50, 1, "%"));
  CTUI_WM_PHOTO_PARAM heal = size;
  heal.value = heal.def = 30;
  opt(PHOTO_TOOL_HEAL, heal);
  static const char *const SHAPES[] = {
      "linear",    "Linear",    "radial",  "Radial",  "angle", "Angle",
      "reflected", "Reflected", "diamond", "Diamond", NULL};
  opt(PHOTO_TOOL_GRADIENT,
      ctui_wm_photo_param_choice("shape", "Shape", SHAPES));
  opt(PHOTO_TOOL_GRADIENT, opacity);
  opt(PHOTO_TOOL_BUCKET,
      ctui_wm_photo_param_num("tolerance", "Tolerance", 0, 255, 32, 1, ""));
  opt(PHOTO_TOOL_BUCKET, opacity);
  opt(PHOTO_TOOL_BUCKET, ctui_wm_photo_param_bool("aa", "Anti-aliased", 1));
  opt(PHOTO_TOOL_BUCKET,
      ctui_wm_photo_param_bool("contiguous", "Contiguous", 1));
}

double ctui_wm_photo_opt(PHOTO_TOOL t, const char *key, double def) {
  for (int i = 0; i < g_tools[t].nopt; i++) {
    if (!strcmp(g_tools[t].opt[i].key, key)) {
      return g_tools[t].opt[i].value;
    }
  }
  return def;
}

/* a press's modifiers (the selection's mode), a brush stroke's box so
 * far and its last point */
static int g_drag_mods;
static CTUI_WM_PHOTO_RECT g_stroke;
static double g_sx, g_sy;

/* --- the tools on the picture --- */

int ctui_wm_photo_pic_xy(int px, int py, int *x, int *y) {
  double ix, iy;
  ctui_wm_photo_to_pic(px, py, &ix, &iy);
  *x = (int)floor(ix);
  *y = (int)floor(iy);
  return *x >= 0 && *y >= 0 && *x < g_doc.w && *y < g_doc.h;
}

static void dab_box(double x0, double y0, double x1, double y1, double size,
                    CTUI_WM_PHOTO_RECT *r) {
  double pad = size / 2 + 2;
  int ax = (int)floor(fmin(x0, x1) - pad), ay = (int)floor(fmin(y0, y1) - pad);
  int bx = (int)ceil(fmax(x0, x1) + pad), by = (int)ceil(fmax(y0, y1) + pad);
  *r = ctui_wm_photo_rect_clip((CTUI_WM_PHOTO_RECT){ax, ay, bx - ax, by - ay},
                               g_doc.w, g_doc.h);
}

static CTUI_WM_PHOTO_BRUSH brush_now(void) {
  int pencil = g_tool == PHOTO_TOOL_PENCIL;
  const unsigned char *c = g_tool == PHOTO_TOOL_ERASER ? g_bg : g_fg;
  CTUI_WM_PHOTO_BRUSH b = {
      .size = (float)ctui_wm_photo_opt(g_tool, "size", 20),
      .hardness = pencil
                      ? 1.0f
                      : (float)ctui_wm_photo_opt(g_tool, "hardness", 50) / 100,
      .opacity = (float)ctui_wm_photo_opt(g_tool, "opacity", 100) / 100,
      .flow = (float)ctui_wm_photo_opt(g_tool, "flow", 100) / 100,
      .spacing = 0.1f,
      .color = {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, 1},
      .aliased = pencil};
  return b;
}

/* a stroke's piece from its last point to (x, y), grown into the step */
static void stroke_to(double x, double y) {
  CTUI_WM_PHOTO_BRUSH b = brush_now();
  CTUI_WM_PHOTO_RECT r;
  dab_box(g_sx, g_sy, x, y, b.size, &r);
  if (r.w <= 0 || ctui_wm_photo_doc_grow(&g_doc, r.x, r.y, r.w, r.h) != 0) {
    g_sx = x;
    g_sy = y;
    return;
  }
  double xy[4] = {g_sx, g_sy, x, y};
  int box[4] = {0};
  g_ops->stroke(g_doc.px, g_doc.w, g_doc.h, &b, xy, 2, g_doc.mask, box);
  g_sx = x;
  g_sy = y;
  if (box[2] > 0) {
    CTUI_WM_PHOTO_RECT c = {box[0], box[1], box[2], box[3]};
    g_stroke = ctui_wm_photo_rect_union(g_stroke, c);
    ctui_wm_photo_changed(c);
  }
}

/* --- the Clone Stamp: soft round dabs copying from the source --- */

int g_clone_set;
double g_clone_dx, g_clone_dy;
static double g_clone_ax, g_clone_ay; /* the source picked (Alt+click) */
static int g_clone_started;           /* aligned: the offset kept */

/* one dab at (cx, cy) from (cx + dx, cy + dy), inside the selection */
static void clone_dab(double cx, double cy, double size, double hard,
                      double opacity) {
  double r = size / 2, core = r * hard;
  int x0 = (int)floor(cx - r), x1 = (int)ceil(cx + r);
  int y0 = (int)floor(cy - r), y1 = (int)ceil(cy + r);
  for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < g_doc.h; y++) {
    for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < g_doc.w; x++) {
      double d = hypot(x + 0.5 - cx, y + 0.5 - cy);
      if (d > r) {
        continue;
      }
      int sx = (int)floor(x + g_clone_dx), sy = (int)floor(y + g_clone_dy);
      if (sx < 0 || sy < 0 || sx >= g_doc.w || sy >= g_doc.h) {
        continue;
      }
      double k = d <= core || r <= core ? 1 : (r - d) / (r - core);
      size_t i = (size_t)y * (size_t)g_doc.w + (size_t)x;
      k *= opacity * (g_doc.mask ? g_doc.mask[i] / 255.0 : 1);
      unsigned char *o = g_doc.px + i * 4;
      const unsigned char *s =
          g_doc.px + ((size_t)sy * (size_t)g_doc.w + (size_t)sx) * 4;
      for (int c = 0; c < 4; c++) {
        o[c] = (unsigned char)lround(o[c] + (s[c] - o[c]) * k);
      }
    }
  }
}

/* the stroke on from its last point to (x, y), a dab every tenth of the
 * size, grown into the step */
static void clone_to(double x, double y) {
  double size = ctui_wm_photo_opt(g_tool, "size", 20);
  double hard = ctui_wm_photo_opt(g_tool, "hardness", 50) / 100;
  double op = ctui_wm_photo_opt(g_tool, "opacity", 100) / 100;
  CTUI_WM_PHOTO_RECT r;
  dab_box(g_sx, g_sy, x, y, size, &r);
  if (r.w <= 0 || ctui_wm_photo_doc_grow(&g_doc, r.x, r.y, r.w, r.h) != 0) {
    return;
  }
  double len = hypot(x - g_sx, y - g_sy), step = fmax(1, size / 10);
  int n = (int)(len / step);
  for (int k = 1; k <= n; k++) {
    clone_dab(g_sx + (x - g_sx) * k * step / len,
              g_sy + (y - g_sy) * k * step / len, size, hard, op);
  }
  if (n > 0) {
    g_sx += (x - g_sx) * n * step / len;
    g_sy += (y - g_sy) * n * step / len;
  }
  ctui_wm_photo_changed(r);
}

/* --- Dodge / Burn / Sponge: the engine's kernels along each piece --- */

static const char *tone_kind(void) {
  const CTUI_WM_PHOTO_PARAM *p = &g_tools[PHOTO_TOOL_TONE].opt[0];
  int i = (int)p->value;
  return i >= 0 && i < p->nchoices ? p->choice[i][0] : "dodge";
}

const char *ctui_wm_photo_tone_name(void) {
  const char *k = tone_kind();
  return !strcmp(k, "burn") ? "Burn" : !strcmp(k, "dodge") ? "Dodge" : "Sponge";
}

static void tone_to(double x, double y) {
  double size = ctui_wm_photo_opt(g_tool, "size", 20);
  CTUI_WM_PHOTO_RECT r;
  dab_box(g_sx, g_sy, x, y, size, &r);
  if (r.w <= 0 || ctui_wm_photo_doc_grow(&g_doc, r.x, r.y, r.w, r.h) != 0) {
    return;
  }
  const CTUI_WM_PHOTO_PARAM *rg = &g_tools[PHOTO_TOOL_TONE].opt[2];
  int ri = (int)rg->value;
  double xy[4] = {g_sx, g_sy, x, y};
  int box[4] = {0};
  /* a piece per pointer motion, each adding to the last: half the
   * exposure a piece keeps 50% from being a jump */
  g_ops->retouch(g_doc.px, g_doc.w, g_doc.h, tone_kind(),
                 ri >= 0 && ri < rg->nchoices ? rg->choice[ri][0] : "midtones",
                 ctui_wm_photo_opt(g_tool, "exposure", 50) / 100 / 2, size, 0.5,
                 xy, 2, g_doc.mask, box);
  g_sx = x;
  g_sy = y;
  if (box[2] > 0) {
    ctui_wm_photo_changed((CTUI_WM_PHOTO_RECT){box[0], box[1], box[2], box[3]});
  }
}

/* the heal tool's strokes as a mask: discs along the path */
static unsigned char *heal_mask(double size) {
  unsigned char *m = calloc((size_t)g_doc.w * (size_t)g_doc.h, 1);
  if (!m) {
    return NULL;
  }
  double r = size / 2;
  for (int i = 0; i < g_npath; i++) {
    double ax = g_path[2 * i], ay = g_path[2 * i + 1];
    double bx = i + 1 < g_npath ? g_path[2 * i + 2] : ax;
    double by = i + 1 < g_npath ? g_path[2 * i + 3] : ay;
    int n = (int)ceil(hypot(bx - ax, by - ay) / fmax(1, r / 2)) + 1;
    for (int k = 0; k <= n; k++) {
      double cx = ax + (bx - ax) * k / n, cy = ay + (by - ay) * k / n;
      for (int y = (int)floor(cy - r); y <= (int)ceil(cy + r); y++) {
        for (int x = (int)floor(cx - r); x <= (int)ceil(cx + r); x++) {
          if (x >= 0 && y >= 0 && x < g_doc.w && y < g_doc.h &&
              (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) {
            m[(size_t)y * (size_t)g_doc.w + (size_t)x] = 255;
          }
        }
      }
    }
  }
  return m;
}

void ctui_wm_photo_polygon_close(void) {
  unsigned char *m = malloc((size_t)g_doc.w * (size_t)g_doc.h);
  if (m) {
    g_ops->polygon(g_path, g_npath, g_doc.w, g_doc.h,
                   (int)ctui_wm_photo_opt(g_tool, "aa", 1), m);
    ctui_wm_photo_select_with(
        g_tool == PHOTO_TOOL_POLYGON ? "Polygonal Lasso" : "Lasso", m,
        ctui_wm_photo_sel_mode(g_drag_mods & CTUI_MOD_SHIFT,
                               g_drag_mods & CTUI_MOD_ALT));
  }
  g_npath = 0;
  g_over = PHOTO_OVER_NONE;
}

void ctui_wm_photo_tool_press(int px, int py, int mods, int button) {
  double ix, iy;
  ctui_wm_photo_to_pic(px, py, &ix, &iy);
  g_drag_mods = mods;
  g_ox0 = g_ox1 = ix;
  g_oy0 = g_oy1 = iy;
  int x, y;
  int inside = ctui_wm_photo_pic_xy(px, py, &x, &y);
  switch (g_tool) {
  case PHOTO_TOOL_MARQUEE:
  case PHOTO_TOOL_CROP:
    g_over = PHOTO_OVER_RECT;
    if (g_tool == PHOTO_TOOL_CROP) {
      g_crop = 1;
    }
    break;
  case PHOTO_TOOL_ELLIPSE:
    g_over = PHOTO_OVER_ELLIPSE;
    break;
  case PHOTO_TOOL_LASSO:
  case PHOTO_TOOL_HEAL:
    g_npath = 0;
    ctui_wm_photo_path_add(ix, iy);
    g_over = PHOTO_OVER_PATH;
    break;
  case PHOTO_TOOL_POLYGON:
    /* a click near the first corner closes it */
    if (g_npath >= 3 && hypot((g_path[0] - ix) * g_view.zoom,
                              (g_path[1] - iy) * g_view.zoom) < 8) {
      ctui_wm_photo_polygon_close();
      return;
    }
    if (g_npath == 0) {
      g_drag_mods = mods;
    }
    ctui_wm_photo_path_add(ix, iy);
    g_over = PHOTO_OVER_PATH;
    break;
  case PHOTO_TOOL_WAND:
    if (inside) {
      unsigned char *m = malloc((size_t)g_doc.w * (size_t)g_doc.h);
      if (m && g_ops->wand(g_doc.px, g_doc.w, g_doc.h, x, y,
                           ctui_wm_photo_opt(g_tool, "tolerance", 32),
                           (int)ctui_wm_photo_opt(g_tool, "contiguous", 1),
                           (int)ctui_wm_photo_opt(g_tool, "aa", 1), m) == 0) {
        ctui_wm_photo_select_with(
            "Magic Wand", m,
            ctui_wm_photo_sel_mode(mods & CTUI_MOD_SHIFT, mods & CTUI_MOD_ALT));
      } else {
        free(m);
      }
    }
    break;
  case PHOTO_TOOL_BRUSH:
  case PHOTO_TOOL_PENCIL:
  case PHOTO_TOOL_ERASER: {
    static const char *const N[] = {"Paintbrush", "Pencil", "Eraser"};
    const char *label = N[g_tool == PHOTO_TOOL_BRUSH    ? 0
                          : g_tool == PHOTO_TOOL_PENCIL ? 1
                                                        : 2];
    CTUI_WM_PHOTO_RECT r;
    dab_box(ix, iy, ix, iy, ctui_wm_photo_opt(g_tool, "size", 20), &r);
    if (ctui_wm_photo_doc_begin(&g_doc, label, r.x, r.y, r.w, r.h) == 0) {
      g_stroke = (CTUI_WM_PHOTO_RECT){0, 0, 0, 0};
      g_sx = ix;
      g_sy = iy;
      stroke_to(ix + 0.01, iy);
    }
    break;
  }
  case PHOTO_TOOL_TONE: {
    CTUI_WM_PHOTO_RECT r;
    dab_box(ix, iy, ix, iy, ctui_wm_photo_opt(g_tool, "size", 20), &r);
    if (ctui_wm_photo_doc_begin(&g_doc, ctui_wm_photo_tone_name(), r.x, r.y,
                                r.w, r.h) == 0) {
      g_sx = ix;
      g_sy = iy;
      tone_to(ix + 0.01, iy);
    }
    break;
  }
  case PHOTO_TOOL_CLONE:
    if (mods & CTUI_MOD_ALT) { /* the source */
      g_clone_set = 1;
      g_clone_started = 0;
      g_clone_ax = ix;
      g_clone_ay = iy;
      ctui_wm_photo_say("Cloning from %d, %d", (int)ix, (int)iy);
      break;
    }
    if (!g_clone_set) {
      ctui_wm_photo_say("Alt+click where to clone from first");
      break;
    }
    if (!g_clone_started || !ctui_wm_photo_opt(g_tool, "aligned", 1)) {
      /* the first stroke (or each, not aligned) starts at the source */
      g_clone_dx = g_clone_ax - ix;
      g_clone_dy = g_clone_ay - iy;
      g_clone_started = 1;
    }
    {
      CTUI_WM_PHOTO_RECT r;
      double size = ctui_wm_photo_opt(g_tool, "size", 20);
      dab_box(ix, iy, ix, iy, size, &r);
      if (ctui_wm_photo_doc_begin(&g_doc, "Clone Stamp", r.x, r.y, r.w, r.h) ==
          0) {
        g_sx = ix;
        g_sy = iy;
        clone_dab(ix, iy, size, ctui_wm_photo_opt(g_tool, "hardness", 50) / 100,
                  ctui_wm_photo_opt(g_tool, "opacity", 100) / 100);
        ctui_wm_photo_changed(r);
      }
    }
    break;
  case PHOTO_TOOL_GRADIENT:
    g_over = PHOTO_OVER_LINE;
    break;
  case PHOTO_TOOL_BUCKET:
    if (inside) {
      CTUI_WM_PHOTO_RECT r = ctui_wm_photo_full_rect();
      float c[4] = {g_fg[0] / 255.0f, g_fg[1] / 255.0f, g_fg[2] / 255.0f, 1};
      if (ctui_wm_photo_doc_begin(&g_doc, "Paint Bucket", r.x, r.y, r.w, r.h) ==
          0) {
        if (g_ops->bucket(g_doc.px, g_doc.w, g_doc.h, x, y,
                          ctui_wm_photo_opt(g_tool, "tolerance", 32),
                          (int)ctui_wm_photo_opt(g_tool, "contiguous", 1),
                          (int)ctui_wm_photo_opt(g_tool, "aa", 1), c,
                          ctui_wm_photo_opt(g_tool, "opacity", 100) / 100,
                          g_doc.mask) == 1) {
          ctui_wm_photo_doc_commit(&g_doc);
          ctui_wm_photo_changed(r);
          ctui_wm_photo_title_set();
        } else {
          ctui_wm_photo_doc_cancel(&g_doc);
        }
      }
    }
    break;
  case PHOTO_TOOL_EYEDROPPER:
    if (inside) {
      const unsigned char *p =
          g_doc.px + ((size_t)y * (size_t)g_doc.w + (size_t)x) * 4;
      memcpy(mods & CTUI_MOD_ALT ? g_bg : g_fg, p, 3);
      ctui_wm_photo_rgb_sync();
    }
    break;
  case PHOTO_TOOL_HAND:
    break;
  case PHOTO_TOOL_ZOOM: {
    int out = (mods & CTUI_MOD_ALT) || button == 2;
    ctui_wm_photo_zoom_to(ctui_wm_photo_view_step(g_view.zoom, out ? -1 : 1),
                          px - g_lay.canvas.col * g_cw,
                          py - g_lay.canvas.row * g_ch);
    break;
  }
  default:
    break;
  }
  g_undo_toggled = 0;
  ctui_wm_photo_dirty_all();
}

void ctui_wm_photo_tool_drag(int px, int py) {
  double ix, iy;
  ctui_wm_photo_to_pic(px, py, &ix, &iy);
  g_ox1 = ix;
  g_oy1 = iy;
  switch (g_tool) {
  case PHOTO_TOOL_LASSO:
  case PHOTO_TOOL_HEAL:
    ctui_wm_photo_path_add(ix, iy);
    break;
  case PHOTO_TOOL_BRUSH:
  case PHOTO_TOOL_PENCIL:
  case PHOTO_TOOL_ERASER:
    if (g_doc.open) {
      stroke_to(ix, iy);
    }
    break;
  case PHOTO_TOOL_CLONE:
    if (g_doc.open) {
      clone_to(ix, iy);
    }
    break;
  case PHOTO_TOOL_TONE:
    if (g_doc.open) {
      tone_to(ix, iy);
    }
    break;
  default:
    break;
  }
  g_pic_dirty = 1;
}

void ctui_wm_photo_tool_release(int px, int py) {
  ctui_wm_photo_tool_drag(px, py);
  double x0 = fmin(g_ox0, g_ox1), y0 = fmin(g_oy0, g_oy1);
  double x1 = fmax(g_ox0, g_ox1), y1 = fmax(g_oy0, g_oy1);
  int tiny = (x1 - x0) * g_view.zoom < 3 && (y1 - y0) * g_view.zoom < 3;
  CTUI_WM_PHOTO_SEL_MODE mode = ctui_wm_photo_sel_mode(
      g_drag_mods & CTUI_MOD_SHIFT, g_drag_mods & CTUI_MOD_ALT);
  switch (g_tool) {
  case PHOTO_TOOL_MARQUEE:
  case PHOTO_TOOL_ELLIPSE: {
    g_over = PHOTO_OVER_NONE;
    if (tiny) {
      /* a click: Photoshop deselects */
      if (mode == CTUI_WM_PHOTO_SEL_NEW && g_doc.mask) {
        ctui_wm_photo_doc_select(&g_doc, "Deselect", NULL);
      }
      break;
    }
    unsigned char *m = malloc((size_t)g_doc.w * (size_t)g_doc.h);
    if (!m) {
      break;
    }
    int rx = (int)lround(x0), ry = (int)lround(y0);
    int rw = (int)lround(x1) - rx, rh = (int)lround(y1) - ry;
    if (g_tool == PHOTO_TOOL_MARQUEE) {
      ctui_wm_photo_sel_rect(m, g_doc.w, g_doc.h, rx, ry, rw, rh);
    } else {
      ctui_wm_photo_sel_ellipse(m, g_doc.w, g_doc.h, rx, ry, rw, rh);
    }
    ctui_wm_photo_select_with(g_tool == PHOTO_TOOL_MARQUEE
                                  ? "Rectangular Marquee"
                                  : "Elliptical Marquee",
                              m, mode);
    break;
  }
  case PHOTO_TOOL_CROP:
    if (tiny) {
      g_crop = 0;
      g_over = PHOTO_OVER_NONE;
    } else {
      ctui_wm_photo_say("Enter crops, Esc cancels");
    }
    break;
  case PHOTO_TOOL_LASSO:
    if (g_npath >= 3) {
      ctui_wm_photo_polygon_close();
    }
    g_npath = 0;
    g_over = PHOTO_OVER_NONE;
    break;
  case PHOTO_TOOL_HEAL: {
    unsigned char *m = heal_mask(ctui_wm_photo_opt(g_tool, "size", 30));
    g_npath = 0;
    g_over = PHOTO_OVER_NONE;
    if (m) {
      ctui_wm_photo_fill_aware("Spot Healing Brush", m);
    }
    break;
  }
  case PHOTO_TOOL_BRUSH:
  case PHOTO_TOOL_PENCIL:
  case PHOTO_TOOL_ERASER:
  case PHOTO_TOOL_CLONE:
  case PHOTO_TOOL_TONE:
    if (g_doc.open) {
      ctui_wm_photo_doc_commit(&g_doc);
      ctui_wm_photo_title_set();
    }
    break;
  case PHOTO_TOOL_GRADIENT: {
    g_over = PHOTO_OVER_NONE;
    if (tiny) {
      break;
    }
    CTUI_WM_PHOTO_RECT r = ctui_wm_photo_work_rect();
    double xy[4] = {g_ox0, g_oy0, g_ox1, g_oy1};
    float fg[4] = {g_fg[0] / 255.0f, g_fg[1] / 255.0f, g_fg[2] / 255.0f, 1};
    float bg[4] = {g_bg[0] / 255.0f, g_bg[1] / 255.0f, g_bg[2] / 255.0f, 1};
    int shape = (int)ctui_wm_photo_opt(g_tool, "shape", 0);
    const CTUI_WM_PHOTO_PARAM *sp = &g_tools[PHOTO_TOOL_GRADIENT].opt[0];
    if (ctui_wm_photo_doc_begin(&g_doc, "Gradient", r.x, r.y, r.w, r.h) == 0) {
      g_ops->gradient(
          g_doc.px, g_doc.w, g_doc.h, xy,
          shape >= 0 && shape < sp->nchoices ? sp->choice[shape][0] : "linear",
          fg, bg, ctui_wm_photo_opt(g_tool, "opacity", 100) / 100, g_doc.mask);
      ctui_wm_photo_doc_commit(&g_doc);
      ctui_wm_photo_changed(r);
      ctui_wm_photo_title_set();
    }
    break;
  }
  default:
    break;
  }
  ctui_wm_photo_dirty_all();
}
