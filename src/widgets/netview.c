/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/netview.h"

#include "look/drawn.h"
#include "widgets/lookbits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLYPH_WIRED "🖧"
#define GLYPH_LOCK "🔒"
#define GLYPH_SCAN "↻"
#define GLYPH_DISCONNECT "✕"
#define GLYPH_CONNECTING "…"

static const char *const g_bars[] = {"▂", "▄", "▆", "█"};

CTUI_WM_NETVIEW ctui_wm_netview_make(void) {
  return (CTUI_WM_NETVIEW){.fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .good_fg = CTUI_COLOR_GREEN,
                           .warn_fg = CTUI_COLOR_YELLOW,
                           .bad_fg = CTUI_COLOR_RED,
                           .empty = "no network",
                           .conn = {.fd = -1}};
}

void ctui_wm_netview_clear(CTUI_WM_NETVIEW *view) {
  for (int i = 0; i < view->wired_count; i++) {
    free(view->wired[i].device);
    free(view->wired[i].connection);
  }

  for (int i = 0; i < view->net_count; i++) {
    free(view->nets[i].ssid);
  }

  free(view->wired);
  free(view->nets);
  free(view->primary_name);
  view->wired = NULL;
  view->nets = NULL;
  view->primary_name = NULL;
  view->wired_count = view->net_count = 0;
  view->has_primary = 0;
  view->loaded = 0;
}

static void copy(char *dst, size_t cap, const CTUI_JSON *value) {
  snprintf(dst, cap, "%s", ctui_json_str(value, ""));
}

int ctui_wm_netview_load(CTUI_WM_NETVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *network = ctui_json_get(msg, "network");
  if (!network || network->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  ctui_wm_netview_clear(view);
  view->loaded = ctui_json_bool(ctui_json_get(network, "loaded"), 0);
  copy(view->state, sizeof view->state, ctui_json_get(network, "state"));
  copy(view->connectivity, sizeof view->connectivity,
       ctui_json_get(network, "connectivity"));
  const CTUI_JSON *wifi = ctui_json_get(network, "wifi");

  view->wifi_enabled = ctui_json_bool(ctui_json_get(wifi, "enabled"), 0);
  view->wifi_hardware = ctui_json_bool(ctui_json_get(wifi, "hardware"), 0);
  view->wifi_device = ctui_json_bool(ctui_json_get(wifi, "device"), 0);

  const CTUI_JSON *part = ctui_json_get(network, "primary");
  if (part && part->type == CTUI_JSON_OBJECT) {
    view->has_primary = 1;
    view->primary_name = strdup(ctui_json_str(ctui_json_get(part, "name"), ""));
    copy(view->primary_type, sizeof view->primary_type,
         ctui_json_get(part, "type"));
    view->primary_strength = ctui_json_int(ctui_json_get(part, "strength"), -1);
  }

  const CTUI_JSON *wired = ctui_json_get(network, "wired");
  if (wired && wired->type == CTUI_JSON_ARRAY && wired->count) {
    view->wired = calloc((size_t)wired->count, sizeof *view->wired);
    for (int i = 0; i < wired->count; i++) {
      const CTUI_JSON *json = &wired->items[i];
      const char *state = ctui_json_str(ctui_json_get(json, "state"), "");

      /* no cable: nothing to click */
      if (strcmp(state, "unavailable") == 0) {
        continue;
      }

      CTUI_WM_NETVIEW_WIRED *w = &view->wired[view->wired_count++];
      w->device = strdup(ctui_json_str(ctui_json_get(json, "device"), ""));
      w->connection =
          strdup(ctui_json_str(ctui_json_get(json, "connection"), ""));
      w->connected = strcmp(state, "connected") == 0;
      w->connecting = strcmp(state, "connecting") == 0;
    }
  }

  const CTUI_JSON *nets = ctui_json_get(network, "networks");
  if (nets && nets->type == CTUI_JSON_ARRAY && nets->count) {
    view->nets = calloc((size_t)nets->count, sizeof *view->nets);
    for (int i = 0; i < nets->count; i++) {
      const CTUI_JSON *json = &nets->items[i];
      CTUI_WM_NETVIEW_NET *net = &view->nets[view->net_count++];
      const char *state = ctui_json_str(ctui_json_get(json, "state"), "");

      net->ssid = strdup(ctui_json_str(ctui_json_get(json, "ssid"), ""));
      net->strength = ctui_json_int(ctui_json_get(json, "strength"), 0);
      net->secure = ctui_json_bool(ctui_json_get(json, "secure"), 0);
      net->known = ctui_json_bool(ctui_json_get(json, "known"), 0);
      net->active = strcmp(state, "active") == 0;
      net->connecting = strcmp(state, "connecting") == 0;
    }
  }

  if (view->first >= view->net_count) {
    view->first = view->net_count > 0 ? view->net_count - 1 : 0;
  }

  return 1;
}

static void add_hit(CTUI_WM_NETVIEW *view, int row, int col0, int col1,
                    CTUI_WM_NETVIEW_WHAT what, int wired, int item) {
  if (view->hit_count < CTUI_WM_NETVIEW_MAX_HITS && col1 > col0) {
    view->hits[view->hit_count++] = (CTUI_WM_NETVIEW_HIT){.row = row,
                                                          .col0 = col0,
                                                          .col1 = col1,
                                                          .what = what,
                                                          .wired = wired,
                                                          .item = item};
  }
}

/* how many of the 4 bars a signal strength fills (nmcli's steps) */
static int bars_of(int strength) {
  return strength > 80   ? 4
         : strength > 55 ? 3
         : strength > 30 ? 2
         : strength > 5  ? 1
                         : 0;
}

/* ▂▄▆█ at (row, col), the unfilled ones dimmed; 4 columns */
static int put_bars(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    CTUI_WM_NETVIEW *view, int row, int col, int strength,
                    unsigned char fg) {
  int filled = bars_of(strength);
  CTUI_LOOK_CONTROL control = {
      .kind = CTUI_LOOK_CTL_SIGNAL, .value = filled, .max = 4};

  if (ctui_drawn_or_text(self, comp, row, col, &control, 4, NULL, self->w - col,
                         fg, view->bg)) {
    return 4;
  }

  for (int i = 0; i < 4 && col + i < self->w; i++) {
    ctui_widget_puts(self, comp, row, col + i, g_bars[i],
                     i < filled ? fg : view->dim_fg, view->bg);
  }

  return 4;
}

/* "(limited)" etc. when connected without full connectivity; NULL if
 * there's nothing to say */
static const char *connectivity_note(const CTUI_WM_NETVIEW *view) {
  if (strcmp(view->state, "connected") != 0) {
    return NULL;
  }

  if (strcmp(view->connectivity, "limited") == 0) {
    return "limited";
  }

  if (strcmp(view->connectivity, "portal") == 0) {
    return "portal";
  }

  if (strcmp(view->connectivity, "none") == 0) {
    return "no internet";
  }

  return NULL;
}

/* one row: ▂▄▆_ HomeWLAN (limited) */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_NETVIEW *view) {
  int col = 0;
  if (view->has_primary) {
    if (view->primary_strength >= 0) {
      col += put_bars(self, comp, view, 0, 0, view->primary_strength, view->fg);
    }

    else {
      int wired = strcmp(view->primary_type, "ethernet") == 0;
      col += ctui_drawn_picto(
          self, comp, 0, 0,
          wired ? CTUI_LOOK_PICTO_WIRED : CTUI_LOOK_PICTO_TRANSFER, 0, 0, 0,
          wired ? GLYPH_WIRED : "⇅", self->w, view->fg, view->bg);
    }

    col += 1;
    col += ctui_widget_puts_cut(self, comp, 0, col, view->primary_name,
                                self->w - col, view->fg, view->bg);
    const char *note = connectivity_note(view);

    if (note) {
      char buf[32];
      snprintf(buf, sizeof buf, " (%s)", note);
      ctui_widget_puts_cut(self, comp, 0, col, buf, self->w - col,
                           view->warn_fg, view->bg);
    }

    return;
  }

  if (strcmp(view->state, "connecting") == 0) {
    ctui_widget_puts_cut(self, comp, 0, 0, GLYPH_CONNECTING " connecting",
                         self->w, view->warn_fg, view->bg);
  }

  else if (view->wifi_device && !view->wifi_enabled && !view->wired_count) {
    ctui_widget_puts_cut(self, comp, 0, 0, "wifi off", self->w, view->dim_fg,
                         view->bg);
  }

  else {
    ctui_widget_puts_cut(self, comp, 0, 0, "offline", self->w, view->bad_fg,
                         view->bg);
  }
}

/* Wi-Fi on    limited    ↻ */
static void render_header(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_NETVIEW *view) {
  int col = 0;
  if (view->wifi_device) {
    col += ctui_widget_puts_cut(self, comp, 0, 0, "Wi-Fi ", self->w, view->fg,
                                view->bg);
    const char *swatch = !view->wifi_hardware ? "off (switch)"
                         : view->wifi_enabled ? "on"
                                              : "off";
    CTUI_LOOK_CONTROL toggle = {
        .kind = CTUI_LOOK_CTL_TOGGLE,
        .flags = view->wifi_enabled ? CTUI_LOOK_CTL_CHECKED : 0};
    /* the hardware switch's state stays words: not ours to flip */
    int w = ctui_drawn_or_text(
        self, comp, 0, col, view->wifi_hardware ? &toggle : NULL,
        CTUI_DRAWN_TOGGLE_COLS, swatch, self->w - col,
        view->wifi_enabled ? view->good_fg : view->dim_fg, view->bg);

    /* the hardware switch can't be flipped from here */
    if (view->wifi_hardware) {
      add_hit(view, 0, 0, col + w, CTUI_WM_NETVIEW_WIFI, 0, 0);
    }

    col += w;
    if (view->wifi_enabled && self->w >= col + 3) {
      ctui_wm_look_end_chip(&view->hover, self, comp, 0,
                            CTUI_LOOK_GLYPH_REFRESH, GLYPH_SCAN, view->fg,
                            view->bg);
      add_hit(view, 0, self->w - 2, self->w, CTUI_WM_NETVIEW_SCAN, 0, 0);
    }
  }

  else {
    col += ctui_widget_puts_cut(self, comp, 0, 0, "Network", self->w, view->fg,
                                view->bg);
  }

  const char *note = connectivity_note(view);
  if (!note && strcmp(view->state, "connected") != 0) {
    note = view->state;
  }

  if (note && self->w - col > 4) {
    col += 2;
    ctui_widget_puts_cut(self, comp, 0, col, note, self->w - col - 2,
                         strcmp(view->state, "connected") == 0 ? view->warn_fg
                                                               : view->bad_fg,
                         view->bg);
  }
}

/* the ✕ or … at the right end, which disconnects */
static void put_end(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    CTUI_WM_NETVIEW *view, int row, int connecting, int wired,
                    int item) {
  ctui_wm_look_end_chip(&view->hover, self, comp, row,
                        connecting ? CTUI_LOOK_GLYPH_BUSY
                                   : CTUI_LOOK_GLYPH_CLOSE,
                        connecting ? GLYPH_CONNECTING : GLYPH_DISCONNECT,
                        connecting ? view->warn_fg : view->fg, view->bg);
  add_hit(view, row, self->w - 2, self->w, CTUI_WM_NETVIEW_DISCONNECT, wired,
          item);
}

/* 🖧 Wired connection 1          ✕ */
static void render_wired(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_NETVIEW *view, int row, int i) {
  const CTUI_WM_NETVIEW_WIRED *w = &view->wired[i];
  int on = w->connected || w->connecting;
  unsigned char tone = w->connected ? view->good_fg
                       : on         ? view->warn_fg
                                    : view->fg;
  ctui_drawn_picto(self, comp, row, 0, CTUI_LOOK_PICTO_WIRED, 0, 0,
                   !w->connected, GLYPH_WIRED, 2, tone, view->bg);
  const char *name = w->connection[0] ? w->connection : w->device;

  ctui_widget_puts_cut(self, comp, row, 5, name, self->w - 5 - 2, tone,
                       view->bg);
  if (on) {
    put_end(self, comp, view, row, w->connecting, 1, i);
  }

  add_hit(view, row, 0, self->w, CTUI_WM_NETVIEW_CONNECT, 1, i);
}

/* ▂▄▆█ HomeWLAN-5G      🔒 ✕ */
static void render_net(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_NETVIEW *view, int row, int i) {
  const CTUI_WM_NETVIEW_NET *net = &view->nets[i];
  int on = net->active || net->connecting;
  unsigned char tone = net->active       ? view->good_fg
                       : net->connecting ? view->warn_fg
                       : net->known      ? view->fg
                                         : view->dim_fg;
  put_bars(self, comp, view, row, 0, net->strength,
           net->active ? view->good_fg : view->fg);
  /* the ✕/… column and a space, kept on every row so the 🔒s line up */
  int end = self->w - 2;

  if (net->secure && end - 2 > 5) {
    ctui_drawn_picto(self, comp, row, end - 2, CTUI_LOOK_PICTO_LOCK, 0, 0, 0,
                     GLYPH_LOCK, 2, view->dim_fg, view->bg);
    end -= 3;
  }

  ctui_widget_puts_cut(self, comp, row, 5, net->ssid, end - 5, tone, view->bg);
  if (on) {
    put_end(self, comp, view, row, net->connecting, 0, i);
  }

  add_hit(view, row, 0, self->w, CTUI_WM_NETVIEW_CONNECT, 0, i);
}

void ctui_wm_netview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_NETVIEW *view = self->widget_data;
  view->hit_count = 0;
  view->bar_rows = 0;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  if (!view->loaded) {
    ctui_widget_puts_cut(self, comp, 0, 0, view->empty, self->w, view->dim_fg,
                         view->bg);
    return;
  }

  if (self->h < 2) {
    render_bar(self, comp, view);
    return;
  }

  render_header(self, comp, view);
  int row = 1;

  for (int i = 0; i < view->wired_count && row < self->h; i++) {
    render_wired(self, comp, view, row++, i);
  }

  if (!view->wifi_enabled) {
    return;
  }

  /* more than fit: a scrollbar in the last column, the rows beside it */
  int rows = self->h - row;
  view->bar_row = row;
  view->bar_rows = view->net_count > rows && self->w > 12 ? rows : 0;
  self->w -= view->bar_rows > 0;

  for (int i = view->first; i < view->net_count && row < self->h; i++) {
    render_net(self, comp, view, row++, i);
  }

  self->w += view->bar_rows > 0;
  if (view->bar_rows) {
    ctui_wm_look_scrollbar(self, comp, view->bar_row, self->w - 1,
                           view->bar_rows, view->net_count, view->first,
                           view->fg, view->dim_fg, view->bg);
  }
}

int ctui_wm_netview_click(const CTUI_WM_NETVIEW *view, int row, int col,
                          char *out, size_t cap) {
  for (int h = 0; h < view->hit_count; h++) {
    const CTUI_WM_NETVIEW_HIT *hit = &view->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }

    CTUI_BUF buf = {0};
    if (hit->what == CTUI_WM_NETVIEW_WIFI) {
      ctui_buf_printf(&buf,
                      "{\"cmd\":\"network\",\"action\":\"wifi\","
                      "\"value\":%d}",
                      !view->wifi_enabled);
    }

    else if (hit->what == CTUI_WM_NETVIEW_SCAN) {
      ctui_buf_printf(&buf, "{\"cmd\":\"network\",\"action\":\"scan\"}");
    }

    else {
      int on = hit->wired ? view->wired[hit->item].connected ||
                                view->wired[hit->item].connecting
                          : view->nets[hit->item].active ||
                                view->nets[hit->item].connecting;
      /* a click on the row of the one in use does nothing: only ✕ drops
       * it */
      if (hit->what == CTUI_WM_NETVIEW_CONNECT && on) {
        return 0;
      }

      ctui_buf_printf(&buf, "{\"cmd\":\"network\",\"action\":\"%s\",",
                      hit->what == CTUI_WM_NETVIEW_CONNECT ? "connect"
                                                           : "disconnect");
      if (hit->wired) {
        ctui_buf_add(&buf, "\"device\":", 9);
        ctui_json_quote(&buf, view->wired[hit->item].device);
      }

      else {
        ctui_buf_add(&buf, "\"ssid\":", 7);
        ctui_json_quote(&buf, view->nets[hit->item].ssid);
      }

      ctui_buf_add(&buf, "}", 1);
    }

    return ctui_buf_move(&buf, out, cap);
  }

  return 0;
}

/* the click test as hover.h asks it */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_netview_click(data, row, col, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_NETVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (view->bar_rows > 0 &&
      (ctui_scrollbar_held(mouse) ||
       ctui_widget_contains(self, mouse->row, mouse->col))) {
    int to = ctui_scrollbar_mouse(&view->bar, self, view->bar_row, self->w - 1,
                                  view->bar_rows, view->net_count,
                                  view->bar_rows, view->first, mouse);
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
    if (self->h < 2 || first < 0 || first >= view->net_count) {
      return 0;
    }

    view->first = first;
    return 1;
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 0;
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_netview_click(view, mouse->row - self->y, mouse->col - self->x,
                            cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_NETVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_netview_clear(view);
    return 1;
  }

  return ctui_wm_netview_load(view, msg);
}

void ctui_wm_netview_setup(CTUI_WIDGET *self) {
  CTUI_WM_NETVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "network", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&view->conn);
}
