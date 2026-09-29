#include "widgets/osdview.h"

#include "widgets/drawn.h"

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

int ctui_wm_osdview_load(CTUI_WM_OSDVIEW *ov, const CTUI_WM_JSON *msg) {
  const CTUI_WM_JSON *o = ctui_wm_json_get(msg, "osd");
  if (!o || o->type != CTUI_WM_JSON_OBJECT) {
    return 0;
  }
  CTUI_WM_OSD_STATE *s = &ov->state;
  s->visible = ctui_wm_json_bool(ctui_wm_json_get(o, "visible"), 0);
  snprintf(s->label, sizeof s->label, "%s",
           ctui_wm_json_str(ctui_wm_json_get(o, "label"), ""));
  snprintf(s->text, sizeof s->text, "%s",
           ctui_wm_json_str(ctui_wm_json_get(o, "text"), ""));
  s->value = ctui_wm_json_int(ctui_wm_json_get(o, "value"), -1);
  s->max = ctui_wm_json_int(ctui_wm_json_get(o, "max"), 100);
  s->seq = ctui_wm_json_uint(ctui_wm_json_get(o, "seq"), 0);
  if (s->max <= 0) {
    s->max = 100;
  }
  ov->have_state = 1;
  return 1;
}

/* s centered on row, cut to the width */
static void put_centered(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                         const char *s, unsigned char fg, unsigned char bg) {
  int w;
  size_t n = ctui_utf8_prefix(s, self->w, &w);
  char line[n + 1];
  memcpy(line, s, n);
  line[n] = '\0';
  ctui_widget_puts(self, comp, row, (self->w - w) / 2, line, fg, bg);
}

void ctui_wm_osdview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_OSDVIEW *ov = self->widget_data;
  const CTUI_WM_OSD_STATE *s = &ov->state;
  if (!s->visible || self->w < 4 || self->h < 1) {
    return;
  }
  int row = (self->h - 1) / 2;
  if (s->value < 0) {
    put_centered(self, comp, row, s->text, ov->fg, ov->bg);
    return;
  }

  /* " Label  ████████░░░░  60% " -- the bar takes what's left */
  /* the number gets a fixed field as wide as the biggest it can be
   * ("100%", "150%"), right-aligned: sized by the current value instead,
   * the bar would lose a cell going 99 -> 100 and its end would jump */
  char value[16], widest[16];
  snprintf(value, sizeof value, "%d%%", s->value);
  snprintf(widest, sizeof widest, "%d%%",
           s->value > s->max ? s->value : s->max);
  int label_w = ctui_utf8_width(s->label);
  int value_w = (int)strlen(widest);
  int col = 1;
  if (label_w + value_w + 12 > self->w) {
    label_w = 0; /* too narrow: drop the label, keep the bar */
  }
  if (label_w) {
    ctui_widget_puts(self, comp, row, col, s->label, ov->fg, ov->bg);
    col += label_w + 2;
  }
  int bar = self->w - col - value_w - 3;
  if (bar < 1) {
    bar = 1;
  }
  int value_clamped = s->value < 0 ? 0 : s->value > s->max ? s->max : s->value;
  int filled = (int)((long)value_clamped * bar / s->max);
  CTUI_WM_CONTROL level = {
      .kind = CTUI_WM_CTL_LEVEL, .value = value_clamped, .max = s->max};
  int drawn = ctui_wm_drawn_or_text(self, comp, row, col, &level, bar, NULL,
                                    bar, ov->bar_fg, ov->bg);
  for (int i = 0; i < bar && !drawn; i++) {
    ctui_widget_puts(self, comp, row, col + i,
                     i < filled ? "\xe2\x96\x88" : "\xe2\x96\x91",
                     i < filled ? ov->bar_fg : ov->dim_fg, ov->bg);
  }
  ctui_widget_puts(self, comp, row,
                   col + bar + 2 + value_w - (int)strlen(value), value, ov->fg,
                   ov->bg);
  if (s->text[0] && self->h >= 3) {
    put_centered(self, comp, row + 1, s->text, ov->dim_fg, ov->bg);
  }
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  CTUI_WM_OSDVIEW *ov = conn->widget->widget_data;
  if (!msg) {
    ctui_app_quit(); /* the supervisor's gone: nobody will hide us */
    return 0;
  }
  if (!ctui_wm_osdview_load(ov, msg)) {
    return 0;
  }
  if (!ov->state.visible) {
    ctui_logf(E_INF, "[CTUI_WM:OSD] - hidden, closing @ tick %d\n",
              ctui_tick_advance());
    ctui_app_quit();
  }
  return 1;
}

void ctui_wm_osdview_setup(CTUI_WIDGET *self) {
  CTUI_WM_OSDVIEW *ov = self->widget_data;
  ov->conn = (CTUI_WM_HUBCONN){
      .role = "osd", .widget = self, .on_message = on_message};
  ctui_wm_hubconn_start(&ov->conn);
  if (!ctui_wm_hubconn_connected(&ov->conn)) {
    ctui_app_quit();
  }
}
