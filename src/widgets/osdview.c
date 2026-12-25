#include "widgets/osdview.h"

#include "look/drawn.h"

#include <stdio.h>
#include <string.h>

CTUI_WM_OSDVIEW ctui_wm_osdview_make(void) {
  return (CTUI_WM_OSDVIEW){.fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .bar_fg = CTUI_COLOR_CYAN,
                           .dim_fg = CTUI_COLOR_DEFAULT,
                           .state = {.value = -1},
                           .conn = {.fd = -1}};
}

int ctui_wm_osdview_load(CTUI_WM_OSDVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *object = ctui_json_get(msg, "osd");
  if (!object || object->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  CTUI_WM_OSD_STATE *osd_state = &view->state;
  osd_state->visible = ctui_json_bool(ctui_json_get(object, "visible"), 0);
  snprintf(osd_state->label, sizeof osd_state->label, "%s",
           ctui_json_str(ctui_json_get(object, "label"), ""));
  snprintf(osd_state->text, sizeof osd_state->text, "%s",
           ctui_json_str(ctui_json_get(object, "text"), ""));
  osd_state->value = ctui_json_int(ctui_json_get(object, "value"), -1);
  osd_state->max = ctui_json_int(ctui_json_get(object, "max"), 100);
  osd_state->seq = ctui_json_uint(ctui_json_get(object, "seq"), 0);

  if (osd_state->max <= 0) {
    osd_state->max = 100;
  }

  view->have_state = 1;
  return 1;
}

/* `text` centered on row, cut to the width */
static void put_centered(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         const char *text, unsigned char fg, unsigned char bg) {
  int w;
  size_t cut = ctui_utf8_prefix(text, self->w, &w);
  char line[cut + 1];

  memcpy(line, text, cut);
  line[cut] = '\0';
  ctui_widget_puts(self, comp, row, (self->w - w) / 2, line, fg, bg);
}

void ctui_wm_osdview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_OSDVIEW *view = self->widget_data;
  const CTUI_WM_OSD_STATE *osd_state = &view->state;

  if (!osd_state->visible || self->w < 4 || self->h < 1) {
    return;
  }

  int row = (self->h - 1) / 2;
  if (osd_state->value < 0) {
    put_centered(self, comp, row, osd_state->text, view->fg, view->bg);
    return;
  }

  /* " Label  ████████░░░░  60% " -- the bar takes what's left */
  /* the number gets a fixed field as wide as the biggest it can be
   * ("100%", "150%"), right-aligned: sized by the current value instead,
   * the bar would lose a cell going 99 -> 100 and its end would jump */
  char value[16];
  char widest[16];

  snprintf(value, sizeof value, "%d%%", osd_state->value);
  snprintf(widest, sizeof widest, "%d%%",
           osd_state->value > osd_state->max ? osd_state->value
                                             : osd_state->max);
  int label_w = ctui_utf8_width(osd_state->label);
  int value_w = (int)strlen(widest);
  int col = 1;

  if (label_w + value_w + 12 > self->w) {
    label_w = 0; /* too narrow: drop the label, keep the bar */
  }

  if (label_w) {
    ctui_widget_puts(self, comp, row, col, osd_state->label, view->fg,
                     view->bg);
    col += label_w + 2;
  }

  int bar = self->w - col - value_w - 3;
  if (bar < 1) {
    bar = 1;
  }

  int value_clamped = osd_state->value < 0                ? 0
                      : osd_state->value > osd_state->max ? osd_state->max
                                                          : osd_state->value;
  int filled = (int)((long)value_clamped * bar / osd_state->max);
  CTUI_LOOK_CONTROL level = {.kind = CTUI_LOOK_CTL_LEVEL,
                             .value = value_clamped,
                             .max = osd_state->max};
  int drawn = ctui_drawn_or_text(self, comp, row, col, &level, bar, NULL, bar,
                                 view->bar_fg, view->bg);

  for (int i = 0; i < bar && !drawn; i++) {
    ctui_widget_puts(self, comp, row, col + i,
                     i < filled ? "\xe2\x96\x88" : "\xe2\x96\x91",
                     i < filled ? view->bar_fg : view->dim_fg, view->bg);
  }

  ctui_widget_puts(self, comp, row,
                   col + bar + 2 + value_w - (int)strlen(value), value,
                   view->fg, view->bg);
  if (osd_state->text[0] && self->h >= 3) {
    put_centered(self, comp, row + 1, osd_state->text, view->dim_fg, view->bg);
  }
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_OSDVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_app_quit(); /* the supervisor's gone: nobody will hide us */
    return 0;
  }

  if (!ctui_wm_osdview_load(view, msg)) {
    return 0;
  }

  if (!view->state.visible) {
    ctui_logf(E_INF, "[CTUI_WM:OSD] - hidden, closing @ tick %d\n",
              ctui_tick_advance());
    ctui_app_quit();
  }

  return 1;
}

void ctui_wm_osdview_setup(CTUI_WIDGET *self) {
  CTUI_WM_OSDVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "osd", .widget = self, .on_message = on_message};
  ctui_wm_hubconn_start(&view->conn);

  if (!ctui_wm_hubconn_connected(&view->conn)) {
    ctui_app_quit();
  }
}
