#include "widgets/startview.h"

#include "base/winsize.h"

#include "look/drawn.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

CTUI_WM_STARTVIEW ctui_wm_startview_make(void) {
  return (CTUI_WM_STARTVIEW){.fg = CTUI_COLOR_DEFAULT,
                             .bg = CTUI_COLOR_DEFAULT,
                             .open_fg = CTUI_COLOR_BLACK,
                             .open_bg = CTUI_COLOR_CYAN,
                             .label = "Start",
                             .conn = {.fd = -1}};
}

int ctui_wm_startview_load(CTUI_WM_STARTVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *section = ctui_json_get(msg, "start");
  if (!section || section->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  view->open = ctui_json_bool(ctui_json_get(section, "open"), 0);
  return 1;
}

void ctui_wm_startview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_STARTVIEW *view = self->widget_data;
  view->x = self->x;
  view->y = self->y;
  view->w = 0;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  int row = (self->h - 1) / 2;
  CTUI_LOOK_CONTROL button = {.kind = CTUI_LOOK_CTL_BUTTON,
                              .picto = CTUI_LOOK_PICTO_LOGO,
                              .flags = view->open ? CTUI_LOOK_CTL_PRESSED : 0};

  view->w =
      ctui_drawn_or_text(self, comp, row, 0, &button, CTUI_WM_STARTVIEW_COLS,
                         NULL, self->w, view->fg, view->bg);
  if (!view->w) {
    /* no look: the word, lit while the menu is open */
    char text[64];
    snprintf(text, sizeof text, " %s ", view->label);
    view->w = ctui_widget_puts_cut(self, comp, row, 0, text, self->w,
                                   view->open ? view->open_fg : view->fg,
                                   view->open ? view->open_bg : view->bg);
  }
}

int ctui_wm_startview_click(const CTUI_WM_STARTVIEW *view, int col, char *out,
                            size_t cap) {
  if (col < 0 || col >= view->w) {
    return 0;
  }

  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{\"cmd\":\"start\",\"zone\":", 22);
  ctui_json_quote(&buf, view->zone ? view->zone : "");
  ctui_buf_printf(&buf,
                  ",\"col\":%d,\"cols\":%d,\"rows\":%d,\"xpixel\":%d,"
                  "\"ypixel\":%d}",
                  view->x + col, view->cols, view->rows, view->xpixel,
                  view->ypixel);

  return ctui_buf_move(&buf, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_STARTVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];

  if (ctui_widget_contains(self, mouse->row, mouse->col) &&
      ctui_wm_startview_click(view, mouse->col - self->x, cmd, sizeof cmd)) {
    ctui_pointer_shape("pointer");
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col) ||
      mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 0;
  }

  struct winsize size;
  if (ctui_wm_winsize(&size) == 0) {
    view->cols = size.ws_col;
    view->rows = size.ws_row;
    view->xpixel = size.ws_xpixel;
    view->ypixel = size.ws_ypixel;
  }

  if (ctui_wm_startview_click(view, mouse->col - self->x, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_STARTVIEW *view = conn->widget->widget_data;
  if (!msg) {
    view->open = 0;
    return 1;
  }

  return ctui_wm_startview_load(view, msg);
}

void ctui_wm_startview_setup(CTUI_WIDGET *self) {
  CTUI_WM_STARTVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "start", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand over it */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&view->conn);
}
