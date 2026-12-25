/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/btview.h"

#include "look/drawn.h"
#include "widgets/lookbits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLYPH_BT "ᛒ"
#define GLYPH_SCAN "↻"
#define GLYPH_DISCONNECT "✕"
#define GLYPH_BUSY "…"

CTUI_WM_BTVIEW ctui_wm_btview_make(void) {
  return (CTUI_WM_BTVIEW){.fg = CTUI_COLOR_DEFAULT,
                          .bg = CTUI_COLOR_DEFAULT,
                          .dim_fg = CTUI_COLOR_BLUE,
                          .good_fg = CTUI_COLOR_GREEN,
                          .warn_fg = CTUI_COLOR_YELLOW,
                          .empty = "no bluetooth",
                          .conn = {.fd = -1}};
}

void ctui_wm_btview_clear(CTUI_WM_BTVIEW *view) {
  for (int i = 0; i < view->count; i++) {
    free(view->devices[i].address);
    free(view->devices[i].name);
  }

  free(view->devices);
  view->devices = NULL;
  view->count = 0;
  view->loaded = view->has_adapter = 0;
}

int ctui_wm_btview_load(CTUI_WM_BTVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *bluetooth = ctui_json_get(msg, "bluetooth");
  if (!bluetooth || bluetooth->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  ctui_wm_btview_clear(view);
  view->loaded = ctui_json_bool(ctui_json_get(bluetooth, "loaded"), 0);
  const CTUI_JSON *adapter = ctui_json_get(bluetooth, "adapter");

  if (adapter && adapter->type == CTUI_JSON_OBJECT) {
    view->has_adapter = 1;
    view->powered = ctui_json_bool(ctui_json_get(adapter, "powered"), 0);
    view->blocked = ctui_json_bool(ctui_json_get(adapter, "blocked"), 0);
    view->discovering =
        ctui_json_bool(ctui_json_get(adapter, "discovering"), 0);
  }

  const CTUI_JSON *devs = ctui_json_get(bluetooth, "devices");
  if (devs && devs->type == CTUI_JSON_ARRAY && devs->count) {
    view->devices = calloc((size_t)devs->count, sizeof *view->devices);
    for (int i = 0; i < devs->count; i++) {
      const CTUI_JSON *json = &devs->items[i];
      CTUI_WM_BTVIEW_DEV *device = &view->devices[view->count++];
      const char *state = ctui_json_str(ctui_json_get(json, "state"), "");

      device->address =
          strdup(ctui_json_str(ctui_json_get(json, "address"), ""));
      device->name = strdup(ctui_json_str(ctui_json_get(json, "name"), ""));
      snprintf(device->kind, sizeof device->kind, "%s",
               ctui_json_str(ctui_json_get(json, "kind"), ""));
      device->connected = strcmp(state, "connected") == 0;
      device->connecting = strcmp(state, "connecting") == 0;
      device->paired = strcmp(state, "new") != 0;
      device->battery = ctui_json_int(ctui_json_get(json, "battery"), -1);
    }
  }

  if (view->first >= view->count) {
    view->first = view->count > 0 ? view->count - 1 : 0;
  }

  return 1;
}

static void add_hit(CTUI_WM_BTVIEW *view, int row, int col0, int col1,
                    CTUI_WM_BTVIEW_WHAT what, int item) {
  if (view->hit_count < CTUI_WM_BTVIEW_MAX_HITS && col1 > col0) {
    view->hits[view->hit_count++] = (CTUI_WM_BTVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .item = item};
  }
}

/* a device's glyph, and its pictogram in a look (drawn.h) into *picto */
static const char *glyph(const CTUI_WM_BTVIEW_DEV *dev,
                         CTUI_LOOK_PICTO *picto) {
  static const struct {
    const char *kind, *glyph;
    CTUI_LOOK_PICTO picto;
  } glyphs[] = {
      {"audio", "🎧", CTUI_LOOK_PICTO_HEADPHONES},
      {"mouse", "🖱", CTUI_LOOK_PICTO_MOUSE},
      {"keyboard", "⌨", CTUI_LOOK_PICTO_KEYBOARD},
      {"phone", "📱", CTUI_LOOK_PICTO_PHONE},
      {"tablet", "📱", CTUI_LOOK_PICTO_PHONE},
      {"gaming", "🎮", CTUI_LOOK_PICTO_GAMEPAD},
      {"computer", "💻", CTUI_LOOK_PICTO_COMPUTER},
  };
  for (size_t i = 0; i < sizeof glyphs / sizeof *glyphs; i++) {
    if (strcmp(dev->kind, glyphs[i].kind) == 0) {
      *picto = glyphs[i].picto;
      return glyphs[i].glyph;
    }
  }

  *picto = CTUI_LOOK_PICTO_BLUETOOTH;
  return GLYPH_BT;
}

/* one row: ᛒ AirPods 80%, Mouse */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_BTVIEW *view) {
  int any = 0;
  for (int i = 0; i < view->count; i++) {
    any |= view->devices[i].connected;
  }

  int col = ctui_drawn_picto(self, comp, 0, 0, CTUI_LOOK_PICTO_BLUETOOTH, 0, 0,
                             !view->powered || view->blocked, GLYPH_BT, self->w,
                             any             ? view->good_fg
                             : view->powered ? view->fg
                                             : view->dim_fg,
                             view->bg);
  col += 1;

  if (!any) {
    ctui_widget_puts_cut(self, comp, 0, col,
                         view->blocked   ? "blocked"
                         : view->powered ? "on"
                                         : "off",
                         self->w - col, view->dim_fg, view->bg);
    return;
  }

  int total = 0;
  for (int i = 0; i < view->count && col < self->w; i++) {
    const CTUI_WM_BTVIEW_DEV *device = &view->devices[i];
    if (!device->connected) {
      continue;
    }

    if (total++) {
      col += ctui_widget_puts_cut(self, comp, 0, col, ", ", self->w - col,
                                  view->dim_fg, view->bg);
    }

    col += ctui_widget_puts_cut(self, comp, 0, col, device->name, self->w - col,
                                view->fg, view->bg);
    if (device->battery >= 0) {
      char pct[16];
      snprintf(pct, sizeof pct, " %d%%", device->battery);
      col += ctui_widget_puts_cut(self, comp, 0, col, pct, self->w - col,
                                  view->dim_fg, view->bg);
    }
  }
}

/* Bluetooth on                ↻ */
static void render_header(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_BTVIEW *view) {
  int col = ctui_widget_puts_cut(self, comp, 0, 0, "Bluetooth ", self->w,
                                 view->fg, view->bg);
  const char *swatch = view->blocked   ? "off (blocked)"
                       : view->powered ? "on"
                                       : "off";
  /* blocked stays words: rfkill's to undo, not ours */
  CTUI_LOOK_CONTROL toggle = {.kind = CTUI_LOOK_CTL_TOGGLE,
                              .flags =
                                  view->powered ? CTUI_LOOK_CTL_CHECKED : 0};
  int w = ctui_drawn_or_text(self, comp, 0, col, view->blocked ? NULL : &toggle,
                             CTUI_DRAWN_TOGGLE_COLS, swatch, self->w - col,
                             view->powered ? view->good_fg : view->dim_fg,
                             view->bg);

  /* rfkill: switching it back on is rfkill's (or the key's) job */
  if (!view->blocked) {
    add_hit(view, 0, 0, col + w, CTUI_WM_BTVIEW_POWER, 0);
  }

  if (view->powered && self->w >= col + w + 3) {
    ctui_wm_look_end_chip(
        &view->hover, self, comp, 0,
        view->discovering ? CTUI_LOOK_GLYPH_BUSY : CTUI_LOOK_GLYPH_REFRESH,
        view->discovering ? GLYPH_BUSY : GLYPH_SCAN,
        view->discovering ? view->warn_fg : view->fg, view->bg);
    add_hit(view, 0, self->w - 2, self->w, CTUI_WM_BTVIEW_SCAN, 0);
  }
}

/* 🎧 AirPods                  80% ✕ */
static void render_device(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_BTVIEW *view, int row, int i) {
  const CTUI_WM_BTVIEW_DEV *device = &view->devices[i];
  int on = device->connected || device->connecting;
  unsigned char tone = device->connected    ? view->good_fg
                       : device->connecting ? view->warn_fg
                       : device->paired     ? view->fg
                                            : view->dim_fg;
  CTUI_LOOK_PICTO picto;
  const char *glyph_text = glyph(device, &picto);
  /* greyed: not in use (in range, or paired and away) */
  ctui_drawn_picto(self, comp, row, 0, picto, 0, 0, !on && !device->paired,
                   glyph_text, 2, tone, view->bg);
  int end = self->w;

  if (on) {
    ctui_wm_look_end_chip(
        &view->hover, self, comp, row,
        device->connecting ? CTUI_LOOK_GLYPH_BUSY : CTUI_LOOK_GLYPH_CLOSE,
        device->connecting ? GLYPH_BUSY : GLYPH_DISCONNECT,
        device->connecting ? view->warn_fg : view->fg, view->bg);
    add_hit(view, row, self->w - 2, self->w, CTUI_WM_BTVIEW_DISCONNECT, i);
    end -= 2;
  }

  if (device->battery >= 0) {
    char pct[16];
    snprintf(pct, sizeof pct, "%d%%", device->battery);
    int len = (int)strlen(pct);

    if (end - len - 1 > 8) {
      end -= len + 1;
      ctui_widget_puts_cut(self, comp, row, end + 1, pct, len, view->dim_fg,
                           view->bg);
    }
  }

  ctui_widget_puts_cut(self, comp, row, 3, device->name, end - 3, tone,
                       view->bg);
  add_hit(view, row, 0, self->w, CTUI_WM_BTVIEW_CONNECT, i);
}

void ctui_wm_btview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_BTVIEW *view = self->widget_data;
  view->hit_count = 0;
  view->bar_rows = 0;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  if (!view->loaded || !view->has_adapter) {
    ctui_widget_puts_cut(self, comp, 0, 0, view->empty, self->w, view->dim_fg,
                         view->bg);
    return;
  }

  if (self->h < 2) {
    render_bar(self, comp, view);
    return;
  }

  render_header(self, comp, view);
  if (!view->powered) {
    return;
  }

  int row = 1;
  /* more than fit: a scrollbar in the last column, the rows beside it */
  int rows = self->h - row;

  view->bar_row = row;
  view->bar_rows = view->count > rows && self->w > 12 ? rows : 0;
  self->w -= view->bar_rows > 0;

  for (int i = view->first; i < view->count && row < self->h; i++) {
    render_device(self, comp, view, row++, i);
  }

  self->w += view->bar_rows > 0;
  if (view->bar_rows) {
    ctui_wm_look_scrollbar(self, comp, view->bar_row, self->w - 1,
                           view->bar_rows, view->count, view->first, view->fg,
                           view->dim_fg, view->bg);
  }
}

int ctui_wm_btview_click(const CTUI_WM_BTVIEW *view, int row, int col,
                         char *out, size_t cap) {
  for (int h = 0; h < view->hit_count; h++) {
    const CTUI_WM_BTVIEW_HIT *hit = &view->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }

    if (hit->what == CTUI_WM_BTVIEW_POWER || hit->what == CTUI_WM_BTVIEW_SCAN) {
      int power = hit->what == CTUI_WM_BTVIEW_POWER;
      snprintf(out, cap,
               "{\"cmd\":\"bluetooth\",\"action\":\"%s\",\"value\":%d}",
               power ? "power" : "scan",
               power ? !view->powered : !view->discovering);
      return 1;
    }

    const CTUI_WM_BTVIEW_DEV *device = &view->devices[hit->item];
    const char *action;

    if (hit->what == CTUI_WM_BTVIEW_DISCONNECT) {
      action = "disconnect";
    }

    else if (device->connected || device->connecting) {
      /* the row of one in use: only ✕ drops it */
      return 0;
    }

    else {
      action = device->paired ? "connect" : "pair";
    }

    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf,
                    "{\"cmd\":\"bluetooth\",\"action\":\"%s\","
                    "\"address\":",
                    action);
    ctui_json_quote(&buf, device->address);
    ctui_buf_add(&buf, "}", 1);

    return ctui_buf_move(&buf, out, cap);
  }

  return 0;
}

/* the click test as hover.h asks it */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_btview_click(data, row, col, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_BTVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (view->bar_rows > 0 &&
      (ctui_scrollbar_held(mouse) ||
       ctui_widget_contains(self, mouse->row, mouse->col))) {
    int to = ctui_scrollbar_mouse(&view->bar, self, view->bar_row, self->w - 1,
                                  view->bar_rows, view->count, view->bar_rows,
                                  view->first, mouse);
    if (to >= 0) {
      view->first = to;
      return 1;
    }
  }

  if (ctui_wm_hover_motion(mouse)) {
    /* the popup's form: the hand, a chip lit */
    return self->h >= 2 &&
           ctui_wm_hover_click(&view->hover, self, mouse, view, click_of);
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    int first =
        view->first + (mouse->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    if (self->h < 2 || first < 0 || first >= view->count) {
      return 0;
    }

    view->first = first;
    return 1;
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 0;
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_btview_click(view, mouse->row - self->y, mouse->col - self->x,
                           cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_BTVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_btview_clear(view);
    return 1;
  }

  return ctui_wm_btview_load(view, msg);
}

void ctui_wm_btview_setup(CTUI_WIDGET *self) {
  CTUI_WM_BTVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "bluetooth", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&view->conn);
}
