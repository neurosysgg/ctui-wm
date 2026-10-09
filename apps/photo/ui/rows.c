/* ctui-photo's parameter rows (photo_internal.h): a label, a drawn
 * slider, its value in a sunken field -- or a check box, or a drop-down
 * -- over cells, the way the options bar, a dialog and the Color palette
 * show them. Wide ranges (a blur's 0.1-1000 px) move on a cubic curve, so
 * the small values most pictures want have most of the slider. */

#include "photo_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

int ctui_wm_photo_row_cols(const PHOTO_ROWFMT *f) {
  return f->label + f->slider + f->value;
}

/* the slider's curve: 1 linear, 3 for wide ranges */
static double curve(const CTUI_WM_PHOTO_PARAM *p) {
  return p->min >= 0 && p->max - p->min > 250 ? 3 : 1;
}

static double pos_of(const CTUI_WM_PHOTO_PARAM *p) {
  if (p->max <= p->min) {
    return 0;
  }
  double t = (p->value - p->min) / (p->max - p->min);
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  return pow(t, 1 / curve(p));
}

static double value_at(const CTUI_WM_PHOTO_PARAM *p, double t) {
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  return ctui_wm_photo_param_snap(p, p->min +
                                         (p->max - p->min) * pow(t, curve(p)));
}

/* the slider's pixels inside its cells: a thumb's half kept in on each end */
static void slider_px(PHOTO_UI *ui, int col, const PHOTO_ROWFMT *f, int *x0,
                      int *x1) {
  int a = (col + f->label) * ui->cw, b = (col + f->label + f->slider) * ui->cw;
  int half = ui->ch / 3;
  *x0 = a + half;
  *x1 = b - half - ui->cw / 2;
  if (*x1 <= *x0) {
    *x1 = *x0 + 1;
  }
}

void ctui_wm_photo_row_paint(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *p,
                             int row, int col, const PHOTO_ROWFMT *f,
                             int focused) {
  int y = row * ui->ch, h = ui->ch;
  if (p->kind == CTUI_WM_PHOTO_BOOL) {
    int s = h * 2 / 3;
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_CHECK,
                           .flags =
                               (p->value != 0 ? CTUI_LOOK_CTL_CHECKED : 0) |
                               (focused ? CTUI_LOOK_CTL_FOCUSED : 0)};
    ctui_wm_photo_ctl(ui, &c, col * ui->cw + 1, y + (h - s) / 2, s, s);
    return;
  }
  if (p->kind == CTUI_WM_PHOTO_CHOICE) {
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_FIELD,
                           .glyph = CTUI_LOOK_GLYPH_DOWN,
                           .flags = focused ? CTUI_LOOK_CTL_FOCUSED : 0};
    ctui_wm_photo_ctl(ui, &c, (col + f->label) * ui->cw, y + 1,
                      (f->slider + f->value) * ui->cw - ui->cw / 2, h - 2);
    return;
  }
  if (f->slider > 0) {
    int x0, x1;
    slider_px(ui, col, f, &x0, &x1);
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_SLIDER,
                           .value = (int)lround(pos_of(p) * 1000),
                           .max = 1000,
                           .flags = focused ? CTUI_LOOK_CTL_FOCUSED : 0};
    int half = ui->ch / 3;
    ctui_wm_photo_ctl(ui, &c, x0 - half, y + h / 6, x1 - x0 + 2 * half,
                      h - h / 3);
  }
  if (f->value > 0) {
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_FIELD};
    ctui_wm_photo_ctl(ui, &c, (col + f->label + f->slider) * ui->cw, y + 1,
                      f->value * ui->cw - ui->cw / 2, h - 2);
  }
}

void ctui_wm_photo_row_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp,
                            const CTUI_WM_PHOTO_PARAM *p, int row, int col,
                            const PHOTO_ROWFMT *f, int focused,
                            const char *editing) {
  (void)focused;
  if (p->kind == CTUI_WM_PHOTO_BOOL) {
    ctui_wm_photo_text(ui, comp, row, col + 2, p->label,
                       ctui_wm_photo_row_cols(f) - 2, CTUI_LOOK_TEXT, 0);
    return;
  }
  char lab[64];
  snprintf(lab, sizeof lab, "%s:", p->label);
  if (f->label > 0) {
    ctui_wm_photo_text(ui, comp, row, col, lab, f->label - 1, CTUI_LOOK_TEXT,
                       focused ? CTUI_ATTR_BOLD | CTUI_ATTR_UNDERLINE : 0);
  }
  char v[64];
  if (editing) {
    snprintf(v, sizeof v, "%s_", editing);
  } else {
    ctui_wm_photo_param_text(p, v, sizeof v);
    if (p->kind == CTUI_WM_PHOTO_NUM && p->unit[0] && f->value >= 9) {
      size_t n = strlen(v);
      snprintf(v + n, sizeof v - n, " %s", p->unit);
    }
  }
  if (p->kind == CTUI_WM_PHOTO_CHOICE) {
    ctui_wm_photo_text(ui, comp, row, col + f->label + 1, v,
                       f->slider + f->value - 4, CTUI_LOOK_TEXT, 0);
    return;
  }
  if (f->value > 0) {
    int w = (int)strlen(v), room = f->value - 2;
    int at = col + f->label + f->slider + 1 + (w < room ? room - w : 0);
    ctui_wm_photo_text(ui, comp, row, at, v, room, CTUI_LOOK_TEXT, 0);
  }
}

int ctui_wm_photo_row_mouse(PHOTO_UI *ui, CTUI_WM_PHOTO_PARAM *p, int row,
                            int col, const PHOTO_ROWFMT *f, int px, int press,
                            int *part) {
  (void)row;
  int c = px / (ui->cw > 0 ? ui->cw : 1) - col;
  *part = c < f->label ? 0 : c < f->label + f->slider ? 1 : 2;
  double old = p->value;
  if (p->kind == CTUI_WM_PHOTO_BOOL) {
    if (press) {
      p->value = p->value != 0 ? 0 : 1;
    }
    return p->value != old;
  }
  if (p->kind == CTUI_WM_PHOTO_CHOICE) {
    if (press && *part > 0 && p->nchoices > 0) {
      p->value = ((int)p->value + 1) % p->nchoices;
    }
    return p->value != old;
  }
  if (*part == 1 || !press) {
    int x0, x1;
    slider_px(ui, col, f, &x0, &x1);
    p->value = value_at(p, (double)(px - x0) / (x1 - x0));
  }
  return p->value != old;
}

int ctui_wm_photo_row_key(CTUI_WM_PHOTO_PARAM *p,
                          const CTUI_KEYPRESS_EVENT_DATA *kp) {
  double old = p->value;
  int dir = kp->type == CTUI_KEY_RIGHT || kp->type == CTUI_KEY_UP    ? 1
            : kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_DOWN ? -1
                                                                     : 0;
  if (p->kind == CTUI_WM_PHOTO_BOOL) {
    if (dir || (kp->type == CTUI_KEY_CHAR && kp->ch == ' ')) {
      p->value = p->value != 0 ? 0 : 1;
    }
  } else if (p->kind == CTUI_WM_PHOTO_CHOICE) {
    if (dir && p->nchoices > 0) {
      p->value = ((int)p->value + dir + p->nchoices) % p->nchoices;
    }
  } else if (dir) {
    double step = p->step > 0 ? p->step : 1;
    if (kp->mods & CTUI_MOD_SHIFT) {
      step *= 10;
    }
    p->value = ctui_wm_photo_param_snap(p, p->value + dir * step);
  } else if (kp->type == CTUI_KEY_HOME || kp->type == CTUI_KEY_END) {
    p->value = kp->type == CTUI_KEY_HOME ? p->min : p->max;
  }
  return p->value != old;
}
