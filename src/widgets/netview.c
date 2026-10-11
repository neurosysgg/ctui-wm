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

void ctui_wm_netview_clear(CTUI_WM_NETVIEW *nv) {
  for (int i = 0; i < nv->wired_count; i++) {
    free(nv->wired[i].device);
    free(nv->wired[i].connection);
  }
  for (int i = 0; i < nv->net_count; i++) {
    free(nv->nets[i].ssid);
  }
  free(nv->wired);
  free(nv->nets);
  free(nv->primary_name);
  nv->wired = NULL;
  nv->nets = NULL;
  nv->primary_name = NULL;
  nv->wired_count = nv->net_count = 0;
  nv->has_primary = 0;
  nv->loaded = 0;
}

static void copy(char *dst, size_t cap, const CTUI_JSON *v) {
  snprintf(dst, cap, "%s", ctui_json_str(v, ""));
}

int ctui_wm_netview_load(CTUI_WM_NETVIEW *nv, const CTUI_JSON *msg) {
  const CTUI_JSON *n = ctui_json_get(msg, "network");
  if (!n || n->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  ctui_wm_netview_clear(nv);
  nv->loaded = ctui_json_bool(ctui_json_get(n, "loaded"), 0);
  copy(nv->state, sizeof nv->state, ctui_json_get(n, "state"));
  copy(nv->connectivity, sizeof nv->connectivity,
       ctui_json_get(n, "connectivity"));
  const CTUI_JSON *wifi = ctui_json_get(n, "wifi");
  nv->wifi_enabled = ctui_json_bool(ctui_json_get(wifi, "enabled"), 0);
  nv->wifi_hardware = ctui_json_bool(ctui_json_get(wifi, "hardware"), 0);
  nv->wifi_device = ctui_json_bool(ctui_json_get(wifi, "device"), 0);

  const CTUI_JSON *p = ctui_json_get(n, "primary");
  if (p && p->type == CTUI_JSON_OBJECT) {
    nv->has_primary = 1;
    nv->primary_name = strdup(ctui_json_str(ctui_json_get(p, "name"), ""));
    copy(nv->primary_type, sizeof nv->primary_type, ctui_json_get(p, "type"));
    nv->primary_strength = ctui_json_int(ctui_json_get(p, "strength"), -1);
  }

  const CTUI_JSON *wired = ctui_json_get(n, "wired");
  if (wired && wired->type == CTUI_JSON_ARRAY && wired->count) {
    nv->wired = calloc((size_t)wired->count, sizeof *nv->wired);
    for (int i = 0; i < wired->count; i++) {
      const CTUI_JSON *j = &wired->items[i];
      const char *state = ctui_json_str(ctui_json_get(j, "state"), "");
      /* no cable: nothing to click */
      if (strcmp(state, "unavailable") == 0) {
        continue;
      }
      CTUI_WM_NETVIEW_WIRED *w = &nv->wired[nv->wired_count++];
      w->device = strdup(ctui_json_str(ctui_json_get(j, "device"), ""));
      w->connection = strdup(ctui_json_str(ctui_json_get(j, "connection"), ""));
      w->connected = strcmp(state, "connected") == 0;
      w->connecting = strcmp(state, "connecting") == 0;
    }
  }

  const CTUI_JSON *nets = ctui_json_get(n, "networks");
  if (nets && nets->type == CTUI_JSON_ARRAY && nets->count) {
    nv->nets = calloc((size_t)nets->count, sizeof *nv->nets);
    for (int i = 0; i < nets->count; i++) {
      const CTUI_JSON *j = &nets->items[i];
      CTUI_WM_NETVIEW_NET *net = &nv->nets[nv->net_count++];
      const char *state = ctui_json_str(ctui_json_get(j, "state"), "");
      net->ssid = strdup(ctui_json_str(ctui_json_get(j, "ssid"), ""));
      net->strength = ctui_json_int(ctui_json_get(j, "strength"), 0);
      net->secure = ctui_json_bool(ctui_json_get(j, "secure"), 0);
      net->known = ctui_json_bool(ctui_json_get(j, "known"), 0);
      net->active = strcmp(state, "active") == 0;
      net->connecting = strcmp(state, "connecting") == 0;
    }
  }
  if (nv->first >= nv->net_count) {
    nv->first = nv->net_count > 0 ? nv->net_count - 1 : 0;
  }
  return 1;
}

static void add_hit(CTUI_WM_NETVIEW *nv, int row, int col0, int col1,
                    CTUI_WM_NETVIEW_WHAT what, int wired, int item) {
  if (nv->hit_count < CTUI_WM_NETVIEW_MAX_HITS && col1 > col0) {
    nv->hits[nv->hit_count++] = (CTUI_WM_NETVIEW_HIT){.row = row,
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
                    CTUI_WM_NETVIEW *nv, int row, int col, int strength,
                    unsigned char fg) {
  int filled = bars_of(strength);
  CTUI_LOOK_CONTROL c = {
      .kind = CTUI_LOOK_CTL_SIGNAL, .value = filled, .max = 4};
  if (ctui_drawn_or_text(self, comp, row, col, &c, 4, NULL, self->w - col, fg,
                         nv->bg)) {
    return 4;
  }
  for (int i = 0; i < 4 && col + i < self->w; i++) {
    ctui_widget_puts(self, comp, row, col + i, g_bars[i],
                     i < filled ? fg : nv->dim_fg, nv->bg);
  }
  return 4;
}

/* "(limited)" etc. when connected without full connectivity; NULL if
 * there's nothing to say */
static const char *connectivity_note(const CTUI_WM_NETVIEW *nv) {
  if (strcmp(nv->state, "connected") != 0) {
    return NULL;
  }
  if (strcmp(nv->connectivity, "limited") == 0) {
    return "limited";
  }
  if (strcmp(nv->connectivity, "portal") == 0) {
    return "portal";
  }
  if (strcmp(nv->connectivity, "none") == 0) {
    return "no internet";
  }
  return NULL;
}

/* one row: ▂▄▆_ HomeWLAN (limited) */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_NETVIEW *nv) {
  int col = 0;
  if (nv->has_primary) {
    if (nv->primary_strength >= 0) {
      col += put_bars(self, comp, nv, 0, 0, nv->primary_strength, nv->fg);
    } else {
      int wired = strcmp(nv->primary_type, "ethernet") == 0;
      col += ctui_drawn_picto(
          self, comp, 0, 0,
          wired ? CTUI_LOOK_PICTO_WIRED : CTUI_LOOK_PICTO_TRANSFER, 0, 0, 0,
          wired ? GLYPH_WIRED : "⇅", self->w, nv->fg, nv->bg);
    }
    col += 1;
    col += ctui_widget_puts_cut(self, comp, 0, col, nv->primary_name,
                                self->w - col, nv->fg, nv->bg);
    const char *note = connectivity_note(nv);
    if (note) {
      char buf[32];
      snprintf(buf, sizeof buf, " (%s)", note);
      ctui_widget_puts_cut(self, comp, 0, col, buf, self->w - col, nv->warn_fg,
                           nv->bg);
    }
    return;
  }
  if (strcmp(nv->state, "connecting") == 0) {
    ctui_widget_puts_cut(self, comp, 0, 0, GLYPH_CONNECTING " connecting",
                         self->w, nv->warn_fg, nv->bg);
  } else if (nv->wifi_device && !nv->wifi_enabled && !nv->wired_count) {
    ctui_widget_puts_cut(self, comp, 0, 0, "wifi off", self->w, nv->dim_fg,
                         nv->bg);
  } else {
    ctui_widget_puts_cut(self, comp, 0, 0, "offline", self->w, nv->bad_fg,
                         nv->bg);
  }
}

/* Wi-Fi on    limited    ↻ */
static void render_header(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_NETVIEW *nv) {
  int col = 0;
  if (nv->wifi_device) {
    col += ctui_widget_puts_cut(self, comp, 0, 0, "Wi-Fi ", self->w, nv->fg,
                                nv->bg);
    const char *sw = !nv->wifi_hardware ? "off (switch)"
                     : nv->wifi_enabled ? "on"
                                        : "off";
    CTUI_LOOK_CONTROL toggle = {
        .kind = CTUI_LOOK_CTL_TOGGLE,
        .flags = nv->wifi_enabled ? CTUI_LOOK_CTL_CHECKED : 0};
    /* the hardware switch's state stays words: not ours to flip */
    int w = ctui_drawn_or_text(
        self, comp, 0, col, nv->wifi_hardware ? &toggle : NULL,
        CTUI_DRAWN_TOGGLE_COLS, sw, self->w - col,
        nv->wifi_enabled ? nv->good_fg : nv->dim_fg, nv->bg);
    /* the hardware switch can't be flipped from here */
    if (nv->wifi_hardware) {
      add_hit(nv, 0, 0, col + w, CTUI_WM_NETVIEW_WIFI, 0, 0);
    }
    col += w;
    if (nv->wifi_enabled && self->w >= col + 3) {
      ctui_wm_look_end_chip(&nv->hover, self, comp, 0, CTUI_LOOK_GLYPH_REFRESH,
                            GLYPH_SCAN, nv->fg, nv->bg);
      add_hit(nv, 0, self->w - 2, self->w, CTUI_WM_NETVIEW_SCAN, 0, 0);
    }
  } else {
    col += ctui_widget_puts_cut(self, comp, 0, 0, "Network", self->w, nv->fg,
                                nv->bg);
  }
  const char *note = connectivity_note(nv);
  if (!note && strcmp(nv->state, "connected") != 0) {
    note = nv->state;
  }
  if (note && self->w - col > 4) {
    col += 2;
    ctui_widget_puts_cut(
        self, comp, 0, col, note, self->w - col - 2,
        strcmp(nv->state, "connected") == 0 ? nv->warn_fg : nv->bad_fg, nv->bg);
  }
}

/* the ✕ or … at the right end, which disconnects */
static void put_end(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    CTUI_WM_NETVIEW *nv, int row, int connecting, int wired,
                    int item) {
  ctui_wm_look_end_chip(&nv->hover, self, comp, row,
                        connecting ? CTUI_LOOK_GLYPH_BUSY
                                   : CTUI_LOOK_GLYPH_CLOSE,
                        connecting ? GLYPH_CONNECTING : GLYPH_DISCONNECT,
                        connecting ? nv->warn_fg : nv->fg, nv->bg);
  add_hit(nv, row, self->w - 2, self->w, CTUI_WM_NETVIEW_DISCONNECT, wired,
          item);
}

/* 🖧 Wired connection 1          ✕ */
static void render_wired(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_NETVIEW *nv, int row, int i) {
  const CTUI_WM_NETVIEW_WIRED *w = &nv->wired[i];
  int on = w->connected || w->connecting;
  unsigned char tone = w->connected ? nv->good_fg : on ? nv->warn_fg : nv->fg;
  ctui_drawn_picto(self, comp, row, 0, CTUI_LOOK_PICTO_WIRED, 0, 0,
                   !w->connected, GLYPH_WIRED, 2, tone, nv->bg);
  const char *name = w->connection[0] ? w->connection : w->device;
  ctui_widget_puts_cut(self, comp, row, 5, name, self->w - 5 - 2, tone, nv->bg);
  if (on) {
    put_end(self, comp, nv, row, w->connecting, 1, i);
  }
  add_hit(nv, row, 0, self->w, CTUI_WM_NETVIEW_CONNECT, 1, i);
}

/* ▂▄▆█ HomeWLAN-5G      🔒 ✕ */
static void render_net(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_NETVIEW *nv, int row, int i) {
  const CTUI_WM_NETVIEW_NET *net = &nv->nets[i];
  int on = net->active || net->connecting;
  unsigned char tone = net->active       ? nv->good_fg
                       : net->connecting ? nv->warn_fg
                       : net->known      ? nv->fg
                                         : nv->dim_fg;
  put_bars(self, comp, nv, row, 0, net->strength,
           net->active ? nv->good_fg : nv->fg);
  /* the ✕/… column and a space, kept on every row so the 🔒s line up */
  int end = self->w - 2;
  if (net->secure && end - 2 > 5) {
    ctui_drawn_picto(self, comp, row, end - 2, CTUI_LOOK_PICTO_LOCK, 0, 0, 0,
                     GLYPH_LOCK, 2, nv->dim_fg, nv->bg);
    end -= 3;
  }
  ctui_widget_puts_cut(self, comp, row, 5, net->ssid, end - 5, tone, nv->bg);
  if (on) {
    put_end(self, comp, nv, row, net->connecting, 0, i);
  }
  add_hit(nv, row, 0, self->w, CTUI_WM_NETVIEW_CONNECT, 0, i);
}

void ctui_wm_netview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_NETVIEW *nv = self->widget_data;
  nv->hit_count = 0;
  nv->bar_rows = 0;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (!nv->loaded) {
    ctui_widget_puts_cut(self, comp, 0, 0, nv->empty, self->w, nv->dim_fg,
                         nv->bg);
    return;
  }
  if (self->h < 2) {
    render_bar(self, comp, nv);
    return;
  }
  render_header(self, comp, nv);
  int row = 1;
  for (int i = 0; i < nv->wired_count && row < self->h; i++) {
    render_wired(self, comp, nv, row++, i);
  }
  if (!nv->wifi_enabled) {
    return;
  }
  /* more than fit: a scrollbar in the last column, the rows beside it */
  int rows = self->h - row;
  nv->bar_row = row;
  nv->bar_rows = nv->net_count > rows && self->w > 12 ? rows : 0;
  self->w -= nv->bar_rows > 0;
  for (int i = nv->first; i < nv->net_count && row < self->h; i++) {
    render_net(self, comp, nv, row++, i);
  }
  self->w += nv->bar_rows > 0;
  if (nv->bar_rows) {
    ctui_wm_look_scrollbar(self, comp, nv->bar_row, self->w - 1, nv->bar_rows,
                           nv->net_count, nv->first, nv->fg, nv->dim_fg,
                           nv->bg);
  }
}

int ctui_wm_netview_click(const CTUI_WM_NETVIEW *nv, int row, int col,
                          char *out, size_t cap) {
  for (int h = 0; h < nv->hit_count; h++) {
    const CTUI_WM_NETVIEW_HIT *hit = &nv->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    CTUI_BUF b = {0};
    if (hit->what == CTUI_WM_NETVIEW_WIFI) {
      ctui_buf_printf(&b,
                      "{\"cmd\":\"network\",\"action\":\"wifi\","
                      "\"value\":%d}",
                      !nv->wifi_enabled);
    } else if (hit->what == CTUI_WM_NETVIEW_SCAN) {
      ctui_buf_printf(&b, "{\"cmd\":\"network\",\"action\":\"scan\"}");
    } else {
      int on = hit->wired ? nv->wired[hit->item].connected ||
                                nv->wired[hit->item].connecting
                          : nv->nets[hit->item].active ||
                                nv->nets[hit->item].connecting;
      /* a click on the row of the one in use does nothing: only ✕ drops
       * it */
      if (hit->what == CTUI_WM_NETVIEW_CONNECT && on) {
        return 0;
      }
      ctui_buf_printf(&b, "{\"cmd\":\"network\",\"action\":\"%s\",",
                      hit->what == CTUI_WM_NETVIEW_CONNECT ? "connect"
                                                           : "disconnect");
      if (hit->wired) {
        ctui_buf_add(&b, "\"device\":", 9);
        ctui_json_quote(&b, nv->wired[hit->item].device);
      } else {
        ctui_buf_add(&b, "\"ssid\":", 7);
        ctui_json_quote(&b, nv->nets[hit->item].ssid);
      }
      ctui_buf_add(&b, "}", 1);
    }
    return ctui_buf_move(&b, out, cap);
  }
  return 0;
}

/* the click test as hover.h asks it */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_netview_click(data, row, col, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_NETVIEW *nv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (nv->bar_rows > 0 &&
      (ctui_scrollbar_held(m) || ctui_widget_contains(self, m->row, m->col))) {
    int to = ctui_scrollbar_mouse(&nv->bar, self, nv->bar_row, self->w - 1,
                                  nv->bar_rows, nv->net_count, nv->bar_rows,
                                  nv->first, m);
    if (to >= 0) {
      nv->first = to;
      return 1;
    }
  }
  if (ctui_wm_hover_motion(m)) { /* the popup's form: the hand, a chip lit */
    return self->h >= 2 &&
           ctui_wm_hover_click(&nv->hover, self, m, nv, click_of);
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int first = nv->first + (m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    if (self->h < 2 || first < 0 || first >= nv->net_count) {
      return 0;
    }
    nv->first = first;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_netview_click(nv, m->row - self->y, m->col - self->x, cmd,
                            sizeof cmd)) {
    ctui_wm_hubconn_send(&nv->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_NETVIEW *nv = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_netview_clear(nv);
    return 1;
  }
  return ctui_wm_netview_load(nv, msg);
}

void ctui_wm_netview_setup(CTUI_WIDGET *self) {
  CTUI_WM_NETVIEW *nv = self->widget_data;
  nv->conn = (CTUI_WM_HUBCONN){
      .role = "network", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&nv->conn);
}
