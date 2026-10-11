#include "widgets/startview.h"

#include "look/drawn.h"

#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

CTUI_WM_STARTVIEW ctui_wm_startview_make(void) {
  return (CTUI_WM_STARTVIEW){.fg = CTUI_COLOR_DEFAULT,
                             .bg = CTUI_COLOR_DEFAULT,
                             .open_fg = CTUI_COLOR_BLACK,
                             .open_bg = CTUI_COLOR_CYAN,
                             .label = "Start",
                             .conn = {.fd = -1}};
}

int ctui_wm_startview_load(CTUI_WM_STARTVIEW *sv, const CTUI_JSON *msg) {
  const CTUI_JSON *s = ctui_json_get(msg, "start");
  if (!s || s->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  sv->open = ctui_json_bool(ctui_json_get(s, "open"), 0);
  return 1;
}

void ctui_wm_startview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_STARTVIEW *sv = self->widget_data;
  sv->x = self->x;
  sv->y = self->y;
  sv->w = 0;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  int row = (self->h - 1) / 2;
  CTUI_LOOK_CONTROL button = {.kind = CTUI_LOOK_CTL_BUTTON,
                              .picto = CTUI_LOOK_PICTO_LOGO,
                              .flags = sv->open ? CTUI_LOOK_CTL_PRESSED : 0};
  sv->w =
      ctui_drawn_or_text(self, comp, row, 0, &button, CTUI_WM_STARTVIEW_COLS,
                         NULL, self->w, sv->fg, sv->bg);
  if (!sv->w) {
    /* no look: the word, lit while the menu is open */
    char text[64];
    snprintf(text, sizeof text, " %s ", sv->label);
    sv->w = ctui_widget_puts_cut(self, comp, row, 0, text, self->w,
                                 sv->open ? sv->open_fg : sv->fg,
                                 sv->open ? sv->open_bg : sv->bg);
  }
}

int ctui_wm_startview_click(const CTUI_WM_STARTVIEW *sv, int col, char *out,
                            size_t cap) {
  if (col < 0 || col >= sv->w) {
    return 0;
  }
  CTUI_BUF b = {0};
  ctui_buf_add(&b, "{\"cmd\":\"start\",\"zone\":", 22);
  ctui_json_quote(&b, sv->zone ? sv->zone : "");
  ctui_buf_printf(&b,
                  ",\"col\":%d,\"cols\":%d,\"rows\":%d,\"xpixel\":%d,"
                  "\"ypixel\":%d}",
                  sv->x + col, sv->cols, sv->rows, sv->xpixel, sv->ypixel);
  return ctui_buf_move(&b, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_STARTVIEW *sv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_widget_contains(self, m->row, m->col) &&
      ctui_wm_startview_click(sv, m->col - self->x, cmd, sizeof cmd)) {
    ctui_pointer_shape("pointer");
  }
  if (!ctui_widget_contains(self, m->row, m->col) ||
      m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
    sv->cols = ws.ws_col;
    sv->rows = ws.ws_row;
    sv->xpixel = ws.ws_xpixel;
    sv->ypixel = ws.ws_ypixel;
  }
  if (ctui_wm_startview_click(sv, m->col - self->x, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&sv->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_STARTVIEW *sv = conn->widget->widget_data;
  if (!msg) {
    sv->open = 0;
    return 1;
  }
  return ctui_wm_startview_load(sv, msg);
}

void ctui_wm_startview_setup(CTUI_WIDGET *self) {
  CTUI_WM_STARTVIEW *sv = self->widget_data;
  sv->conn = (CTUI_WM_HUBCONN){
      .role = "start", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand over it */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&sv->conn);
}
