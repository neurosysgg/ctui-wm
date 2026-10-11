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

void ctui_wm_btview_clear(CTUI_WM_BTVIEW *bv) {
  for (int i = 0; i < bv->count; i++) {
    free(bv->devices[i].address);
    free(bv->devices[i].name);
  }
  free(bv->devices);
  bv->devices = NULL;
  bv->count = 0;
  bv->loaded = bv->has_adapter = 0;
}

int ctui_wm_btview_load(CTUI_WM_BTVIEW *bv, const CTUI_JSON *msg) {
  const CTUI_JSON *b = ctui_json_get(msg, "bluetooth");
  if (!b || b->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  ctui_wm_btview_clear(bv);
  bv->loaded = ctui_json_bool(ctui_json_get(b, "loaded"), 0);
  const CTUI_JSON *a = ctui_json_get(b, "adapter");
  if (a && a->type == CTUI_JSON_OBJECT) {
    bv->has_adapter = 1;
    bv->powered = ctui_json_bool(ctui_json_get(a, "powered"), 0);
    bv->blocked = ctui_json_bool(ctui_json_get(a, "blocked"), 0);
    bv->discovering = ctui_json_bool(ctui_json_get(a, "discovering"), 0);
  }
  const CTUI_JSON *devs = ctui_json_get(b, "devices");
  if (devs && devs->type == CTUI_JSON_ARRAY && devs->count) {
    bv->devices = calloc((size_t)devs->count, sizeof *bv->devices);
    for (int i = 0; i < devs->count; i++) {
      const CTUI_JSON *j = &devs->items[i];
      CTUI_WM_BTVIEW_DEV *d = &bv->devices[bv->count++];
      const char *state = ctui_json_str(ctui_json_get(j, "state"), "");
      d->address = strdup(ctui_json_str(ctui_json_get(j, "address"), ""));
      d->name = strdup(ctui_json_str(ctui_json_get(j, "name"), ""));
      snprintf(d->kind, sizeof d->kind, "%s",
               ctui_json_str(ctui_json_get(j, "kind"), ""));
      d->connected = strcmp(state, "connected") == 0;
      d->connecting = strcmp(state, "connecting") == 0;
      d->paired = strcmp(state, "new") != 0;
      d->battery = ctui_json_int(ctui_json_get(j, "battery"), -1);
    }
  }
  if (bv->first >= bv->count) {
    bv->first = bv->count > 0 ? bv->count - 1 : 0;
  }
  return 1;
}

static void add_hit(CTUI_WM_BTVIEW *bv, int row, int col0, int col1,
                    CTUI_WM_BTVIEW_WHAT what, int item) {
  if (bv->hit_count < CTUI_WM_BTVIEW_MAX_HITS && col1 > col0) {
    bv->hits[bv->hit_count++] = (CTUI_WM_BTVIEW_HIT){
        .row = row, .col0 = col0, .col1 = col1, .what = what, .item = item};
  }
}

/* a device's glyph, and its pictogram in a look (drawn.h) into *picto */
static const char *glyph(const CTUI_WM_BTVIEW_DEV *d, CTUI_LOOK_PICTO *picto) {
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
    if (strcmp(d->kind, glyphs[i].kind) == 0) {
      *picto = glyphs[i].picto;
      return glyphs[i].glyph;
    }
  }
  *picto = CTUI_LOOK_PICTO_BLUETOOTH;
  return GLYPH_BT;
}

/* one row: ᛒ AirPods 80%, Mouse */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_BTVIEW *bv) {
  int any = 0;
  for (int i = 0; i < bv->count; i++) {
    any |= bv->devices[i].connected;
  }
  int col = ctui_drawn_picto(self, comp, 0, 0, CTUI_LOOK_PICTO_BLUETOOTH, 0, 0,
                             !bv->powered || bv->blocked, GLYPH_BT, self->w,
                             any           ? bv->good_fg
                             : bv->powered ? bv->fg
                                           : bv->dim_fg,
                             bv->bg);
  col += 1;
  if (!any) {
    ctui_widget_puts_cut(self, comp, 0, col,
                         bv->blocked   ? "blocked"
                         : bv->powered ? "on"
                                       : "off",
                         self->w - col, bv->dim_fg, bv->bg);
    return;
  }
  int n = 0;
  for (int i = 0; i < bv->count && col < self->w; i++) {
    const CTUI_WM_BTVIEW_DEV *d = &bv->devices[i];
    if (!d->connected) {
      continue;
    }
    if (n++) {
      col += ctui_widget_puts_cut(self, comp, 0, col, ", ", self->w - col,
                                  bv->dim_fg, bv->bg);
    }
    col += ctui_widget_puts_cut(self, comp, 0, col, d->name, self->w - col,
                                bv->fg, bv->bg);
    if (d->battery >= 0) {
      char pct[16];
      snprintf(pct, sizeof pct, " %d%%", d->battery);
      col += ctui_widget_puts_cut(self, comp, 0, col, pct, self->w - col,
                                  bv->dim_fg, bv->bg);
    }
  }
}

/* Bluetooth on                ↻ */
static void render_header(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_BTVIEW *bv) {
  int col = ctui_widget_puts_cut(self, comp, 0, 0, "Bluetooth ", self->w,
                                 bv->fg, bv->bg);
  const char *sw = bv->blocked ? "off (blocked)" : bv->powered ? "on" : "off";
  /* blocked stays words: rfkill's to undo, not ours */
  CTUI_LOOK_CONTROL toggle = {.kind = CTUI_LOOK_CTL_TOGGLE,
                              .flags = bv->powered ? CTUI_LOOK_CTL_CHECKED : 0};
  int w = ctui_drawn_or_text(self, comp, 0, col, bv->blocked ? NULL : &toggle,
                             CTUI_DRAWN_TOGGLE_COLS, sw, self->w - col,
                             bv->powered ? bv->good_fg : bv->dim_fg, bv->bg);
  /* rfkill: switching it back on is rfkill's (or the key's) job */
  if (!bv->blocked) {
    add_hit(bv, 0, 0, col + w, CTUI_WM_BTVIEW_POWER, 0);
  }
  if (bv->powered && self->w >= col + w + 3) {
    ctui_wm_look_end_chip(&bv->hover, self, comp, 0,
                          bv->discovering ? CTUI_LOOK_GLYPH_BUSY
                                          : CTUI_LOOK_GLYPH_REFRESH,
                          bv->discovering ? GLYPH_BUSY : GLYPH_SCAN,
                          bv->discovering ? bv->warn_fg : bv->fg, bv->bg);
    add_hit(bv, 0, self->w - 2, self->w, CTUI_WM_BTVIEW_SCAN, 0);
  }
}

/* 🎧 AirPods                  80% ✕ */
static void render_device(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_BTVIEW *bv, int row, int i) {
  const CTUI_WM_BTVIEW_DEV *d = &bv->devices[i];
  int on = d->connected || d->connecting;
  unsigned char tone = d->connected    ? bv->good_fg
                       : d->connecting ? bv->warn_fg
                       : d->paired     ? bv->fg
                                       : bv->dim_fg;
  CTUI_LOOK_PICTO picto;
  const char *g = glyph(d, &picto);
  /* greyed: not in use (in range, or paired and away) */
  ctui_drawn_picto(self, comp, row, 0, picto, 0, 0, !on && !d->paired, g, 2,
                   tone, bv->bg);
  int end = self->w;
  if (on) {
    ctui_wm_look_end_chip(&bv->hover, self, comp, row,
                          d->connecting ? CTUI_LOOK_GLYPH_BUSY
                                        : CTUI_LOOK_GLYPH_CLOSE,
                          d->connecting ? GLYPH_BUSY : GLYPH_DISCONNECT,
                          d->connecting ? bv->warn_fg : bv->fg, bv->bg);
    add_hit(bv, row, self->w - 2, self->w, CTUI_WM_BTVIEW_DISCONNECT, i);
    end -= 2;
  }
  if (d->battery >= 0) {
    char pct[16];
    snprintf(pct, sizeof pct, "%d%%", d->battery);
    int pw = (int)strlen(pct);
    if (end - pw - 1 > 8) {
      end -= pw + 1;
      ctui_widget_puts_cut(self, comp, row, end + 1, pct, pw, bv->dim_fg,
                           bv->bg);
    }
  }
  ctui_widget_puts_cut(self, comp, row, 3, d->name, end - 3, tone, bv->bg);
  add_hit(bv, row, 0, self->w, CTUI_WM_BTVIEW_CONNECT, i);
}

void ctui_wm_btview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_BTVIEW *bv = self->widget_data;
  bv->hit_count = 0;
  bv->bar_rows = 0;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (!bv->loaded || !bv->has_adapter) {
    ctui_widget_puts_cut(self, comp, 0, 0, bv->empty, self->w, bv->dim_fg,
                         bv->bg);
    return;
  }
  if (self->h < 2) {
    render_bar(self, comp, bv);
    return;
  }
  render_header(self, comp, bv);
  if (!bv->powered) {
    return;
  }
  int row = 1;
  /* more than fit: a scrollbar in the last column, the rows beside it */
  int rows = self->h - row;
  bv->bar_row = row;
  bv->bar_rows = bv->count > rows && self->w > 12 ? rows : 0;
  self->w -= bv->bar_rows > 0;
  for (int i = bv->first; i < bv->count && row < self->h; i++) {
    render_device(self, comp, bv, row++, i);
  }
  self->w += bv->bar_rows > 0;
  if (bv->bar_rows) {
    ctui_wm_look_scrollbar(self, comp, bv->bar_row, self->w - 1, bv->bar_rows,
                           bv->count, bv->first, bv->fg, bv->dim_fg, bv->bg);
  }
}

int ctui_wm_btview_click(const CTUI_WM_BTVIEW *bv, int row, int col, char *out,
                         size_t cap) {
  for (int h = 0; h < bv->hit_count; h++) {
    const CTUI_WM_BTVIEW_HIT *hit = &bv->hits[h];
    if (row != hit->row || col < hit->col0 || col >= hit->col1) {
      continue;
    }
    if (hit->what == CTUI_WM_BTVIEW_POWER || hit->what == CTUI_WM_BTVIEW_SCAN) {
      int power = hit->what == CTUI_WM_BTVIEW_POWER;
      snprintf(
          out, cap, "{\"cmd\":\"bluetooth\",\"action\":\"%s\",\"value\":%d}",
          power ? "power" : "scan", power ? !bv->powered : !bv->discovering);
      return 1;
    }
    const CTUI_WM_BTVIEW_DEV *d = &bv->devices[hit->item];
    const char *action;
    if (hit->what == CTUI_WM_BTVIEW_DISCONNECT) {
      action = "disconnect";
    } else if (d->connected || d->connecting) {
      /* the row of one in use: only ✕ drops it */
      return 0;
    } else {
      action = d->paired ? "connect" : "pair";
    }
    CTUI_BUF b = {0};
    ctui_buf_printf(&b,
                    "{\"cmd\":\"bluetooth\",\"action\":\"%s\","
                    "\"address\":",
                    action);
    ctui_json_quote(&b, d->address);
    ctui_buf_add(&b, "}", 1);
    return ctui_buf_move(&b, out, cap);
  }
  return 0;
}

/* the click test as hover.h asks it */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_btview_click(data, row, col, out, cap);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_BTVIEW *bv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (bv->bar_rows > 0 &&
      (ctui_scrollbar_held(m) || ctui_widget_contains(self, m->row, m->col))) {
    int to = ctui_scrollbar_mouse(&bv->bar, self, bv->bar_row, self->w - 1,
                                  bv->bar_rows, bv->count, bv->bar_rows,
                                  bv->first, m);
    if (to >= 0) {
      bv->first = to;
      return 1;
    }
  }
  if (ctui_wm_hover_motion(m)) { /* the popup's form: the hand, a chip lit */
    return self->h >= 2 &&
           ctui_wm_hover_click(&bv->hover, self, m, bv, click_of);
  }
  if (!ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int first = bv->first + (m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    if (self->h < 2 || first < 0 || first >= bv->count) {
      return 0;
    }
    bv->first = first;
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  if (ctui_wm_btview_click(bv, m->row - self->y, m->col - self->x, cmd,
                           sizeof cmd)) {
    ctui_wm_hubconn_send(&bv->conn, cmd);
  }
  return 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_BTVIEW *bv = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_btview_clear(bv);
    return 1;
  }
  return ctui_wm_btview_load(bv, msg);
}

void ctui_wm_btview_setup(CTUI_WIDGET *self) {
  CTUI_WM_BTVIEW *bv = self->widget_data;
  bv->conn = (CTUI_WM_HUBCONN){
      .role = "bluetooth", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* hover */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_wm_hubconn_start(&bv->conn);
}
