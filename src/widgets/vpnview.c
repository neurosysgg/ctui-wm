/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/vpnview.h"

#include "widgets/lookbits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLYPH_SHIELD "🛡"
#define GLYPH_PICKED "●"

CTUI_WM_VPNVIEW ctui_wm_vpnview_make(void) {
  return (CTUI_WM_VPNVIEW){.fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .good_fg = CTUI_COLOR_GREEN,
                           .warn_fg = CTUI_COLOR_YELLOW,
                           .bad_fg = CTUI_COLOR_RED,
                           .empty = "no vpn",
                           .list_row = -1,
                           .conn = {.fd = -1}};
}

void ctui_wm_vpnview_clear(CTUI_WM_VPNVIEW *vv) {
  for (int i = 0; i < vv->count; i++) {
    free(vv->countries[i].name);
  }
  free(vv->countries);
  free(vv->country);
  free(vv->city);
  free(vv->hostname);
  free(vv->cause);
  free(vv->message);
  vv->countries = NULL;
  vv->country = vv->city = vv->hostname = vv->cause = vv->message = NULL;
  vv->count = 0;
  vv->loaded = 0;
  vv->shown[0] = vv->daemon[0] = vv->relay_country[0] = '\0';
}

void ctui_wm_vpnview_free(CTUI_WM_VPNVIEW *vv) {
  ctui_wm_vpnview_clear(vv);
  ctui_drawn_under_clear(&vv->under);
}

static char *dup_str(const CTUI_JSON *v) {
  return strdup(ctui_json_str(v, ""));
}

int ctui_wm_vpnview_load(CTUI_WM_VPNVIEW *vv, const CTUI_JSON *msg) {
  const CTUI_JSON *j = ctui_json_get(msg, "vpn");
  if (!j || j->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  ctui_wm_vpnview_clear(vv);
  vv->loaded = ctui_json_bool(ctui_json_get(j, "loaded"), 0);
  snprintf(vv->shown, sizeof vv->shown, "%s",
           ctui_json_str(ctui_json_get(j, "shown"), "missing"));
  snprintf(vv->daemon, sizeof vv->daemon, "%s",
           ctui_json_str(ctui_json_get(j, "daemon"), ""));
  const CTUI_JSON *loc = ctui_json_get(j, "location");
  vv->country = dup_str(ctui_json_get(loc, "country"));
  vv->city = dup_str(ctui_json_get(loc, "city"));
  vv->hostname = dup_str(ctui_json_get(loc, "hostname"));
  vv->cause = dup_str(ctui_json_get(j, "cause"));
  vv->message = dup_str(ctui_json_get(j, "message"));
  vv->locked_down = ctui_json_bool(ctui_json_get(j, "locked_down"), 0);
  snprintf(
      vv->relay_country, sizeof vv->relay_country, "%s",
      ctui_json_str(ctui_json_get(ctui_json_get(j, "relay"), "country"), ""));
  const CTUI_JSON *cs = ctui_json_get(j, "countries");
  if (cs && cs->type == CTUI_JSON_ARRAY && cs->count) {
    vv->countries = calloc((size_t)cs->count, sizeof *vv->countries);
    for (int i = 0; i < cs->count; i++) {
      CTUI_WM_VPNVIEW_COUNTRY *c = &vv->countries[vv->count++];
      snprintf(c->code, sizeof c->code, "%s",
               ctui_json_str(ctui_json_get(&cs->items[i], "code"), ""));
      c->name = dup_str(ctui_json_get(&cs->items[i], "name"));
    }
  }
  /* "Any country" and the countries: first may point at any of them */
  if (vv->first > vv->count) {
    vv->first = vv->count;
  }
  return 1;
}

static int is(const CTUI_WM_VPNVIEW *vv, const char *state) {
  return strcmp(vv->shown, state) == 0;
}

/* the daemon is down or going: nothing but on */
static int daemon_down(const CTUI_WM_VPNVIEW *vv) {
  return is(vv, "missing") || is(vv, "off") || is(vv, "stopping");
}

/* a tunnel is up or on its way: disconnect and reconnect apply */
static int tunnel_up(const CTUI_WM_VPNVIEW *vv) {
  return is(vv, "connected") || is(vv, "connecting") || is(vv, "error");
}

/* the colour of the state */
static unsigned char tone(const CTUI_WM_VPNVIEW *vv) {
  if (is(vv, "connected")) {
    return vv->good_fg;
  }
  if (is(vv, "error")) {
    return vv->bad_fg;
  }
  if (is(vv, "connecting") || is(vv, "disconnecting") || is(vv, "starting") ||
      is(vv, "stopping") || is(vv, "waiting")) {
    return vv->warn_fg;
  }
  return daemon_down(vv) ? vv->dim_fg : vv->fg;
}

/* the shield: greyed with the daemon down, filled with a tunnel */
static int shield(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                  const CTUI_WM_VPNVIEW *vv) {
  return ctui_drawn_picto(self, comp, row, col, CTUI_LOOK_PICTO_SHIELD,
                          is(vv, "connected"), 1, daemon_down(vv), GLYPH_SHIELD,
                          self->w - col, tone(vv), vv->bg);
}

/* the state in words, for the bar and the popup's state line */
static const char *state_word(const CTUI_WM_VPNVIEW *vv) {
  static const struct {
    const char *shown, *word;
  } words[] = {
      {"off", "off"},
      {"starting", "starting\xe2\x80\xa6"},
      {"stopping", "stopping\xe2\x80\xa6"},
      {"waiting", "starting\xe2\x80\xa6"},
      {"connected", "connected"},
      {"connecting", "connecting\xe2\x80\xa6"},
      {"disconnected", "disconnected"},
      {"disconnecting", "disconnecting\xe2\x80\xa6"},
      {"error", "error"},
  };
  for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
    if (is(vv, words[i].shown)) {
      return words[i].word;
    }
  }
  return vv->shown;
}

static void add_hit(CTUI_WM_VPNVIEW *vv, int row, int col0, int col1,
                    CTUI_WM_VPNVIEW_WHAT what, int item) {
  if (vv->hit_count < CTUI_WM_VPNVIEW_MAX_HITS && col1 > col0) {
    vv->hits[vv->hit_count++] = (CTUI_WM_VPNVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .item = item};
  }
}

/* one row: 🛡 Zurich / 🛡 disconnected */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_VPNVIEW *vv) {
  int col = shield(self, comp, 0, 0, vv) + 1;
  const char *what = is(vv, "connected") && vv->city[0]      ? vv->city
                     : is(vv, "connected") && vv->country[0] ? vv->country
                                                             : state_word(vv);
  ctui_widget_puts_cut(self, comp, 0, col, what, self->w - col,
                       is(vv, "connected") ? vv->fg : tone(vv), vv->bg);
}

/* VPN [on]                · off disconnects */
static void render_header(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VPNVIEW *vv) {
  int col =
      ctui_widget_puts_cut(self, comp, 0, 0, "VPN ", self->w, vv->fg, vv->bg);
  int on = !daemon_down(vv);
  CTUI_LOOK_CONTROL toggle = {.kind = CTUI_LOOK_CTL_TOGGLE,
                              .flags = on ? CTUI_LOOK_CTL_CHECKED : 0};
  int w = ctui_drawn_or_text(
      self, comp, 0, col, &toggle, CTUI_DRAWN_TOGGLE_COLS, on ? "on" : "off",
      self->w - col, on ? vv->good_fg : vv->dim_fg, vv->bg);
  add_hit(vv, 0, 0, col + w, CTUI_WM_VPNVIEW_POWER, 0);
  col += w + 1;
  /* what off does from here, said before it's clicked */
  const char *note = !on               ? "Mullvad isn't running"
                     : vv->locked_down ? "lockdown: stays on"
                     : tunnel_up(vv)   ? "off disconnects first"
                                       : "";
  ctui_widget_puts_cut(self, comp, 0, col, note, self->w - col, vv->dim_fg,
                       vv->bg);
}

/* 🛡 connected · Zurich, Switzerland, then the relay on its own row */
static int render_state(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        CTUI_WM_VPNVIEW *vv, int row) {
  int col = shield(self, comp, row, 0, vv) + 1;
  col += ctui_widget_puts_cut(self, comp, row, col, state_word(vv),
                              self->w - col, tone(vv), vv->bg);
  char where[160] = "";
  if (is(vv, "connected") || is(vv, "connecting")) {
    snprintf(where, sizeof where, "%s%s%s", vv->city,
             vv->city[0] && vv->country[0] ? ", " : "", vv->country);
  } else if (is(vv, "error")) {
    snprintf(where, sizeof where, "%s", vv->cause);
  }
  if (where[0]) {
    col += ctui_widget_puts_cut(self, comp, row, col, " \xc2\xb7 ",
                                self->w - col, vv->dim_fg, vv->bg);
    ctui_widget_puts_cut(self, comp, row, col, where, self->w - col, vv->fg,
                         vv->bg);
  }
  row++;
  if (vv->hostname[0] && (is(vv, "connected") || is(vv, "connecting")) &&
      row < self->h) {
    ctui_widget_puts_cut(self, comp, row++, 3, vv->hostname, self->w - 3,
                         vv->dim_fg, vv->bg);
  }
  return row;
}

/* " Connect " -- raised in a look, the default one with its focus mark */
static int button(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, CTUI_WM_VPNVIEW *vv,
                  int row, int col, const char *label,
                  CTUI_WM_VPNVIEW_WHAT what, int first) {
  char text[40];
  snprintf(text, sizeof text, " %s ", label);
  int w = ctui_utf8_width(text);
  if (col + w > self->w) {
    return col;
  }
  int raised = ctui_wm_look_button(&vv->under, self, row, col, w,
                                   first ? CTUI_LOOK_CTL_FOCUSED : 0);
  /* text tier: [ Connect ] in brackets, so it reads as a button */
  if (!raised && col + w + 2 <= self->w) {
    snprintf(text, sizeof text, "[%s]", label);
    w = ctui_utf8_width(text);
  }
  ctui_widget_puts_cut(self, comp, row, col, text, w, vv->fg, vv->bg);
  add_hit(vv, row, col, col + w, what, 0);
  return col + w + 1;
}

static int render_buttons(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VPNVIEW *vv, int row) {
  int col = 0;
  if (is(vv, "off")) {
    button(self, comp, vv, row, col, "Turn on", CTUI_WM_VPNVIEW_POWER, 1);
  } else if (tunnel_up(vv)) {
    col = button(self, comp, vv, row, col, "Disconnect",
                 CTUI_WM_VPNVIEW_DISCONNECT, 1);
    button(self, comp, vv, row, col, "Reconnect", CTUI_WM_VPNVIEW_RECONNECT, 0);
  } else if (is(vv, "disconnected") || is(vv, "starting") ||
             is(vv, "waiting")) {
    /* a connect while it starts waits for the daemon (vpn.h) */
    button(self, comp, vv, row, col, "Connect", CTUI_WM_VPNVIEW_CONNECT, 1);
  } else {
    return row; /* stopping, disconnecting: nothing to press */
  }
  return row + 1;
}

/* ● Switzerland -- the countries, "Any country" first */
static void render_countries(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                             CTUI_WM_VPNVIEW *vv, int row, int end) {
  if (!vv->count || row >= end) {
    return;
  }
  ctui_wm_look_groove(&vv->under, self, row, 0, self->w);
  ctui_widget_puts_cut(self, comp, row++, 0, "Exit in", self->w, vv->dim_fg,
                       vv->bg);
  vv->list_row = row;
  for (int i = vv->first - 1; i < vv->count && row < end; i++, row++) {
    const char *code = i < 0 ? "any" : vv->countries[i].code;
    const char *name = i < 0 ? "Any country" : vv->countries[i].name;
    int picked =
        strcmp(code, vv->relay_country[0] ? vv->relay_country : "any") == 0;
    if (picked) {
      ctui_widget_puts_cut(self, comp, row, 0, GLYPH_PICKED, 1, vv->good_fg,
                           vv->bg);
    }
    ctui_widget_puts_cut(self, comp, row, 2, name, self->w - 2,
                         picked ? vv->good_fg : vv->fg, vv->bg);
    add_hit(vv, row, 0, self->w, CTUI_WM_VPNVIEW_COUNTRY_PICK, i);
  }
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_VPNVIEW *vv) {
  vv->hit_count = 0;
  vv->list_row = -1;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (!vv->shown[0] || is(vv, "missing")) {
    ctui_widget_puts_cut(self, comp, 0, 0, vv->empty, self->w, vv->dim_fg,
                         vv->bg);
    return;
  }
  if (self->h < 2) {
    render_bar(self, comp, vv);
    return;
  }
  render_header(self, comp, vv);
  int row = render_state(self, comp, vv, 1);
  /* the last row is the message's while there is one */
  int end = self->h - (vv->message[0] ? 1 : 0);
  if (row < end) {
    row = render_buttons(self, comp, vv, row);
  }
  if (!daemon_down(vv)) {
    render_countries(self, comp, vv, row, end);
  }
  if (vv->message[0]) {
    ctui_widget_puts_cut(self, comp, self->h - 1, 0, vv->message, self->w,
                         vv->warn_fg, vv->bg);
  }
}

void ctui_wm_vpnview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_VPNVIEW *vv = self->widget_data;
  ctui_drawn_under_begin(&vv->under);
  render(self, comp, vv);
  ctui_drawn_under_end(&vv->under);
}

int ctui_wm_vpnview_click(const CTUI_WM_VPNVIEW *vv, int row, int col,
                          char *out, size_t cap) {
  for (int h = 0; h < vv->hit_count; h++) {
    const CTUI_WM_VPNVIEW_HIT *hit = &vv->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    const char *action = NULL;
    switch (hit->what) {
    case CTUI_WM_VPNVIEW_POWER:
      action = daemon_down(vv) ? "on" : "off";
      break;
    case CTUI_WM_VPNVIEW_CONNECT:
      action = "connect";
      break;
    case CTUI_WM_VPNVIEW_DISCONNECT:
      action = "disconnect";
      break;
    case CTUI_WM_VPNVIEW_RECONNECT:
      action = "reconnect";
      break;
    case CTUI_WM_VPNVIEW_COUNTRY_PICK: {
      CTUI_BUF b = {0};
      ctui_buf_printf(&b, "{\"cmd\":\"vpn\",\"action\":\"location\","
                          "\"country\":");
      ctui_json_quote(&b,
                      hit->item < 0 ? "any" : vv->countries[hit->item].code);
      ctui_buf_add(&b, "}", 1);
      return ctui_buf_move(&b, out, cap);
    }
    }
    snprintf(out, cap, "{\"cmd\":\"vpn\",\"action\":\"%s\"}", action);
    return 1;
  }
  return 0;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_VPNVIEW *vv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int first = vv->first + (m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    /* the list's entries: "Any country" and the countries */
    if (self->h < 2 || vv->list_row < 0 || first < 0 || first > vv->count) {
      return 0;
    }
    vv->first = first;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_vpnview_click(vv, m->row - self->y, m->col - self->x, cmd,
                            sizeof cmd)) {
    ctui_wm_hubconn_send(&vv->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_VPNVIEW *vv = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_vpnview_clear(vv);
    return 1;
  }
  return ctui_wm_vpnview_load(vv, msg);
}

void ctui_wm_vpnview_setup(CTUI_WIDGET *self) {
  CTUI_WM_VPNVIEW *vv = self->widget_data;
  vv->conn = (CTUI_WM_HUBCONN){
      .role = "vpn", .widget = self, .on_message = on_message};
  ctui_mouse_enable(0);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&vv->conn);
}
