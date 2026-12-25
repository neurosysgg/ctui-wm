/* ctui-photo's parameter rows (photo_internal.h): a label, a drawn
 * slider, its value in a sunken field -- or a check box, or a drop-down
 * -- over cells, the way the options bar, a dialog and the Color palette
 * show them. Wide ranges (a blur's 0.1-1000 px) move on a cubic curve, so
 * the small values most pictures want have most of the slider. */

#include "photo_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

int ctui_wm_photo_row_cols(const PHOTO_ROWFMT *format) {
  return format->label + format->slider + format->value;
}

/* the slider's curve: 1 linear, 3 for wide ranges */
static double curve(const CTUI_WM_PHOTO_PARAM *param) {
  return param->min >= 0 && param->max - param->min > 250 ? 3 : 1;
}

static double pos_of(const CTUI_WM_PHOTO_PARAM *param) {
  if (param->max <= param->min) {
    return 0;
  }

  double frac = (param->value - param->min) / (param->max - param->min);
  frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
  return pow(frac, 1 / curve(param));
}

static double value_at(const CTUI_WM_PHOTO_PARAM *param, double frac) {
  frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
  return ctui_wm_photo_param_snap(
      param, param->min + (param->max - param->min) * pow(frac, curve(param)));
}

/* the slider's pixels inside its cells: a thumb's half kept in on each end */
static void slider_px(PHOTO_UI *ui, int col, const PHOTO_ROWFMT *format,
                      int *x0, int *x1) {
  int a = (col + format->label) * ui->cw;
  int b = (col + format->label + format->slider) * ui->cw;
  int half = ui->ch / 3;

  *x0 = a + half;
  *x1 = b - half - ui->cw / 2;

  if (*x1 <= *x0) {
    *x1 = *x0 + 1;
  }
}

void ctui_wm_photo_row_paint(PHOTO_UI *ui, const CTUI_WM_PHOTO_PARAM *param,
                             int row, int col, const PHOTO_ROWFMT *format,
                             int focused) {
  int y = row * ui->ch;
  int h = ui->ch;

  if (param->kind == CTUI_WM_PHOTO_BOOL) {
    int side = h * 2 / 3;
    CTUI_LOOK_CONTROL control = {
        .kind = CTUI_LOOK_CTL_CHECK,
        .flags = (param->value != 0 ? CTUI_LOOK_CTL_CHECKED : 0) |
                 (focused ? CTUI_LOOK_CTL_FOCUSED : 0)};

    ctui_wm_photo_ctl(ui, &control, col * ui->cw + 1, y + (h - side) / 2, side,
                      side);
    return;
  }

  if (param->kind == CTUI_WM_PHOTO_CHOICE) {
    CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_FIELD,
                                 .glyph = CTUI_LOOK_GLYPH_DOWN,
                                 .flags = focused ? CTUI_LOOK_CTL_FOCUSED : 0};
    ctui_wm_photo_ctl(ui, &control, (col + format->label) * ui->cw, y + 1,
                      (format->slider + format->value) * ui->cw - ui->cw / 2,
                      h - 2);
    return;
  }

  if (format->slider > 0) {
    int x0;
    int x1;
    slider_px(ui, col, format, &x0, &x1);

    CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_SLIDER,
                                 .value = (int)lround(pos_of(param) * 1000),
                                 .max = 1000,
                                 .flags = focused ? CTUI_LOOK_CTL_FOCUSED : 0};
    int half = ui->ch / 3;

    ctui_wm_photo_ctl(ui, &control, x0 - half, y + h / 6, x1 - x0 + 2 * half,
                      h - h / 3);
  }

  if (format->value > 0) {
    CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_FIELD};
    ctui_wm_photo_ctl(ui, &control,
                      (col + format->label + format->slider) * ui->cw, y + 1,
                      format->value * ui->cw - ui->cw / 2, h - 2);
  }
}

void ctui_wm_photo_row_text(PHOTO_UI *ui, CTUI_COMPOSITOR *comp,
                            const CTUI_WM_PHOTO_PARAM *param, int row, int col,
                            const PHOTO_ROWFMT *format, int focused,
                            const char *editing) {
  (void)focused;
  if (param->kind == CTUI_WM_PHOTO_BOOL) {
    ctui_wm_photo_text(ui, comp, row, col + 2, param->label,
                       ctui_wm_photo_row_cols(format) - 2, CTUI_LOOK_TEXT, 0);
    return;
  }

  char lab[64];
  snprintf(lab, sizeof lab, "%s:", param->label);

  if (format->label > 0) {
    ctui_wm_photo_text(ui, comp, row, col, lab, format->label - 1,
                       CTUI_LOOK_TEXT,
                       focused ? CTUI_ATTR_BOLD | CTUI_ATTR_UNDERLINE : 0);
  }

  char val[64];
  if (editing) {
    snprintf(val, sizeof val, "%s_", editing);
  }

  else {
    ctui_wm_photo_param_text(param, val, sizeof val);
    if (param->kind == CTUI_WM_PHOTO_NUM && param->unit[0] &&
        format->value >= 9) {
      size_t len = strlen(val);
      snprintf(val + len, sizeof val - len, " %s", param->unit);
    }
  }

  if (param->kind == CTUI_WM_PHOTO_CHOICE) {
    ctui_wm_photo_text(ui, comp, row, col + format->label + 1, val,
                       format->slider + format->value - 4, CTUI_LOOK_TEXT, 0);
    return;
  }

  if (format->value > 0) {
    int w = (int)strlen(val);
    int room = format->value - 2;
    int at =
        col + format->label + format->slider + 1 + (w < room ? room - w : 0);

    ctui_wm_photo_text(ui, comp, row, at, val, room, CTUI_LOOK_TEXT, 0);
  }
}

int ctui_wm_photo_row_mouse(PHOTO_UI *ui, CTUI_WM_PHOTO_PARAM *param, int row,
                            int col, const PHOTO_ROWFMT *format, int px,
                            int press, int *part) {
  (void)row;
  int col_at = px / (ui->cw > 0 ? ui->cw : 1) - col;
  *part = col_at < format->label                    ? 0
          : col_at < format->label + format->slider ? 1
                                                    : 2;
  double old = param->value;

  if (param->kind == CTUI_WM_PHOTO_BOOL) {
    if (press) {
      param->value = param->value != 0 ? 0 : 1;
    }

    return param->value != old;
  }

  if (param->kind == CTUI_WM_PHOTO_CHOICE) {
    if (press && *part > 0 && param->nchoices > 0) {
      param->value = ((int)param->value + 1) % param->nchoices;
    }

    return param->value != old;
  }

  if (*part == 1 || !press) {
    int x0;
    int x1;
    slider_px(ui, col, format, &x0, &x1);
    param->value = value_at(param, (double)(px - x0) / (x1 - x0));
  }

  return param->value != old;
}

int ctui_wm_photo_row_key(CTUI_WM_PHOTO_PARAM *param,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  double old = param->value;
  int dir =
      keypress->type == CTUI_KEY_RIGHT || keypress->type == CTUI_KEY_UP    ? 1
      : keypress->type == CTUI_KEY_LEFT || keypress->type == CTUI_KEY_DOWN ? -1
                                                                           : 0;

  if (param->kind == CTUI_WM_PHOTO_BOOL) {
    if (dir || (keypress->type == CTUI_KEY_CHAR && keypress->ch == ' ')) {
      param->value = param->value != 0 ? 0 : 1;
    }
  }

  else if (param->kind == CTUI_WM_PHOTO_CHOICE) {
    if (dir && param->nchoices > 0) {
      param->value =
          ((int)param->value + dir + param->nchoices) % param->nchoices;
    }
  }

  else if (dir) {
    double step = param->step > 0 ? param->step : 1;
    if (keypress->mods & CTUI_MOD_SHIFT) {
      step *= 10;
    }

    param->value = ctui_wm_photo_param_snap(param, param->value + dir * step);
  }

  else if (keypress->type == CTUI_KEY_HOME || keypress->type == CTUI_KEY_END) {
    param->value = keypress->type == CTUI_KEY_HOME ? param->min : param->max;
  }

  return param->value != old;
}
