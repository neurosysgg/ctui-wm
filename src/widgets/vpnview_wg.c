/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* The vpn widget's WireGuard card: NetworkManager's tunnels, apart from
 * Mullvad (vpnview.h). */

#include "widgets/vpnview_internal.h"

#include "widgets/lookbits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLYPH_SHIELD "🛡"
#define GLYPH_CLOSE "✕"
#define GLYPH_BUSY "…"
#define GLYPH_CARET "▏"

void ctui_wm_vpnview_wg_clear(CTUI_WM_VPNVIEW *view) {
  for (int i = 0; i < view->ntunnels; i++) {
    CTUI_WM_VPNVIEW_TUNNEL *tunnel = &view->tunnels[i];
    free(tunnel->name);
    free(tunnel->uuid);
    free(tunnel->endpoint);
    free(tunnel->address);
  }

  free(view->tunnels);
  free(view->wg_message);
  view->tunnels = NULL;
  view->wg_message = NULL;
  view->ntunnels = 0;
  view->wg_loaded = 0;
}

static char *dup_str(const CTUI_JSON *value) {
  return strdup(ctui_json_str(value, ""));
}

void ctui_wm_vpnview_wg_load(CTUI_WM_VPNVIEW *view, const CTUI_JSON *wg_json) {
  if (!wg_json || wg_json->type != CTUI_JSON_OBJECT) {
    return;
  }

  view->wg_loaded = ctui_json_bool(ctui_json_get(wg_json, "loaded"), 0);
  view->wg_message = dup_str(ctui_json_get(wg_json, "message"));
  const CTUI_JSON *tunnels_json = ctui_json_get(wg_json, "tunnels");

  if (!tunnels_json || tunnels_json->type != CTUI_JSON_ARRAY ||
      !tunnels_json->count) {
    return;
  }

  view->tunnels = calloc((size_t)tunnels_json->count, sizeof *view->tunnels);
  for (int i = 0; view->tunnels && i < tunnels_json->count; i++) {
    const CTUI_JSON *item = &tunnels_json->items[i];
    CTUI_WM_VPNVIEW_TUNNEL *tunnel = &view->tunnels[view->ntunnels++];

    tunnel->name = dup_str(ctui_json_get(item, "name"));
    tunnel->uuid = dup_str(ctui_json_get(item, "uuid"));
    tunnel->endpoint = dup_str(ctui_json_get(item, "endpoint"));
    tunnel->address = dup_str(ctui_json_get(item, "address"));
    snprintf(tunnel->state, sizeof tunnel->state, "%s",
             ctui_json_str(ctui_json_get(item, "state"), ""));
    tunnel->full = ctui_json_bool(ctui_json_get(item, "full"), 0);
  }
}

int ctui_wm_vpnview_wg_count(const CTUI_WM_VPNVIEW *view, const char *state) {
  int count = 0;
  for (int i = 0; i < view->ntunnels; i++) {
    count += strcmp(view->tunnels[i].state, state) == 0;
  }

  return count;
}

static int tunnel_at(int at) { return CTUI_WM_VPNVIEW_AT_TUNNEL - at; }

/* --- drawing --- */

/* WireGuard                              [Import]
 * WireGuard  (the path field open)              ✕ */
static void render_title(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_VPNVIEW *view, int row, int in) {
  int right = self->w - in;
  ctui_widget_puts_cut(self, comp, row, in, "WireGuard", right - in, view->fg,
                       view->bg);
  int sel = view->cur == CTUI_WM_VPNVIEW_AT_IMPORT;
  int from = right;

  if (view->importing && right - in >= 14) {
    ctui_wm_vpnview_chip(self, comp, view, row, right, CTUI_LOOK_GLYPH_CLOSE,
                         GLYPH_CLOSE, view->fg, sel);
    from = right - 2;
  }

  else if (!view->importing) {
    int box_w =
        ctui_wm_vpnview_button(self, comp, view, row, right, "Import", sel);
    from = right - box_w;
  }

  if (from < right) {
    ctui_wm_vpnview_hit(view, row, from, right, CTUI_WM_VPNVIEW_WG_IMPORT, 0,
                        CTUI_WM_VPNVIEW_AT_IMPORT);
    view->has_import = 1;
  }
}

/* 🛡 work   10.8.0.2/24 · vpn.example.com:51820        ✕
 * 🛡 home   10.9.0.5/32 · 1.2.3.4:51820       [Connect] */
static void render_tunnel(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VPNVIEW *view, int i, int row, int in) {
  const CTUI_WM_VPNVIEW_TUNNEL *tunnel = &view->tunnels[i];
  int right = self->w - in;
  int at = CTUI_WM_VPNVIEW_AT_TUNNEL - i;
  int sel = view->cur == at;
  int up = strcmp(tunnel->state, "connected") == 0;
  int busy = tunnel->state[0] && !up;
  unsigned char tone = up ? view->good_fg : busy ? view->warn_fg : view->fg;
  int end = right;

  if (view->deleting == i) {
    int box_w =
        ctui_wm_vpnview_button(self, comp, view, row, end, "Delete", sel);
    if (box_w) {
      ctui_wm_vpnview_hit(view, row, end - box_w, end,
                          CTUI_WM_VPNVIEW_WG_DELETE, i, at);
      end -= box_w + 1;
    }

    char ask[160];
    snprintf(ask, sizeof ask, "Delete %s?", tunnel->name);
    ctui_widget_puts_cut(self, comp, row, in, ask, end - in, view->warn_fg,
                         view->bg);

    return;
  }

  const unsigned char *rgb = NULL;
  if (up || busy) {
    /* ✕ drops it (… on the way: cancels), as network's does */
    ctui_wm_vpnview_chip(self, comp, view, row, right,
                         busy ? CTUI_LOOK_GLYPH_BUSY : CTUI_LOOK_GLYPH_CLOSE,
                         busy ? GLYPH_BUSY : GLYPH_CLOSE,
                         busy ? view->warn_fg : view->fg, sel);
    ctui_wm_vpnview_hit(view, row, right - 2, right, CTUI_WM_VPNVIEW_WG_DOWN, i,
                        at);
    end -= 3;
  }

  else {
    int box_w =
        ctui_wm_vpnview_button(self, comp, view, row, end, "Connect", sel);
    if (box_w) {
      ctui_wm_vpnview_hit(view, row, end - box_w, end, CTUI_WM_VPNVIEW_WG_UP, i,
                          at);
      end -= box_w + 1;
    }

    else if (sel) {
      rgb = ctui_wm_vpnview_cursor(self, comp, view, row, in, right - in);
    }
  }

  ctui_drawn_picto(self, comp, row, in, CTUI_LOOK_PICTO_SHIELD, up, 1, 0,
                   GLYPH_SHIELD, end - in, tone, view->bg);
  int col = in + 3;
  col +=
      ctui_wm_vpnview_put(self, comp, view, row, col, tunnel->name, end - col,
                          up ? view->good_fg : view->fg, sel && rgb, rgb);
  char where[200];

  snprintf(where, sizeof where, "%s%s%s", tunnel->address,
           tunnel->address[0] && tunnel->endpoint[0] ? " \xc2\xb7 " : "",
           tunnel->endpoint);
  if (where[0] && end - col > 4) {
    ctui_widget_puts_cut(self, comp, row, col + 2, where, end - col - 2,
                         view->dim_fg, view->bg);
  }

  /* the row itself: a click connects a tunnel that's down */
  if (!up && !busy) {
    ctui_wm_vpnview_hit(view, row, in, end, CTUI_WM_VPNVIEW_WG_UP, i, at);
  }
}

/* the path field: a sunken field in a look */
static void render_field(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_VPNVIEW *view, int row, int in) {
  int right = self->w - in;
  ctui_wm_look_field(&view->under, self, row, in, right - in);
  int col = in + 1;

  if (!view->path[0]) {
    ctui_widget_puts_cut(self, comp, row, col, "path to a wg-quick .conf",
                         right - col, view->dim_fg, view->bg);
    return;
  }

  /* the end of a long path: what's being typed */
  const char *cur = view->path;
  int room = right - col - 1;

  while (room > 0 && ctui_utf8_width(cur) > room) {
    cur++;
    while ((*cur & 0xc0) == 0x80) {
      cur++;
    }
  }

  col += ctui_widget_puts_cut(self, comp, row, col, cur, right - col, view->fg,
                              view->bg);
  ctui_widget_puts_cut(self, comp, row, col, GLYPH_CARET, right - col, view->fg,
                       view->bg);
}

int ctui_wm_vpnview_wg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                              CTUI_WM_VPNVIEW *view, int row, int in) {
  int top = row;
  render_title(self, comp, view, row++, in);

  for (int i = 0; i < view->ntunnels && row < self->h - 1; i++) {
    render_tunnel(self, comp, view, i, row++, in);
  }

  if (view->importing && row < self->h) {
    render_field(self, comp, view, row++, in);
  }

  ctui_wm_vpnview_card(self, view, top, row - top, self->w);
  return row;
}

int ctui_wm_vpnview_wg_stops(const CTUI_WM_VPNVIEW *view, int *stops, int cap) {
  int count = 0;
  if (!view->has_import) {
    return 0;
  }

  stops[count++] = CTUI_WM_VPNVIEW_AT_IMPORT;
  for (int i = 0; i < view->ntunnels && count < cap; i++) {
    stops[count++] = CTUI_WM_VPNVIEW_AT_TUNNEL - i;
  }

  return count;
}

/* --- what clicks and keys do --- */

/* {"cmd":"vpn","action":ACTION,"name":KEY} for tunnel i (by its uuid) */
static int command(const CTUI_WM_VPNVIEW *view, const char *action, int i,
                   char *out, size_t cap) {
  if (i < 0 || i >= view->ntunnels) {
    return 0;
  }

  const CTUI_WM_VPNVIEW_TUNNEL *tunnel = &view->tunnels[i];
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"cmd\":\"vpn\",\"action\":\"%s\",\"name\":", action);
  ctui_json_quote(&buf, tunnel->uuid[0] ? tunnel->uuid : tunnel->name);
  ctui_buf_add(&buf, "}", 1);

  return ctui_buf_move(&buf, out, cap);
}

/* the path field sent as an import (closed); 2 if there's nothing in it */
static int import(CTUI_WM_VPNVIEW *view, char *out, size_t cap) {
  if (!view->path[0] || strcmp(view->path, "~/") == 0) {
    return 2;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"vpn\",\"action\":\"wg-import\",\"path\":");
  ctui_json_quote(&buf, view->path);
  ctui_buf_add(&buf, "}", 1);
  view->importing = 0;
  view->path[0] = '\0';

  return ctui_buf_move(&buf, out, cap);
}

int ctui_wm_vpnview_wg_act(CTUI_WM_VPNVIEW *view, CTUI_WM_VPNVIEW_WHAT what,
                           int item, char *out, size_t cap) {
  switch (what) {
  case CTUI_WM_VPNVIEW_WG_UP:
    view->deleting = -1;
    return command(view, "wg-up", item, out, cap);
  case CTUI_WM_VPNVIEW_WG_DOWN:
    view->deleting = -1;
    return command(view, "wg-down", item, out, cap);
  case CTUI_WM_VPNVIEW_WG_DELETE:
    view->deleting = -1;
    return command(view, "wg-delete", item, out, cap);
  case CTUI_WM_VPNVIEW_WG_IMPORT:
    view->importing = !view->importing;
    if (view->importing && !view->path[0]) {
      snprintf(view->path, sizeof view->path, "~/");
    }

    view->cur = CTUI_WM_VPNVIEW_AT_IMPORT;
    return 2;
  default:
    return 0;
  }
}

/* typing into the path field */
static int type(CTUI_WM_VPNVIEW *view,
                const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  size_t len = strlen(view->path);
  if (keypress->ch == 0x7f || keypress->ch == 0x08) {
    while (len > 0 && ((unsigned char)view->path[len - 1] & 0xc0) == 0x80) {
      len--;
    }

    view->path[len ? len - 1 : 0] = '\0';
    return 2;
  }

  if (keypress->ch == 0x15) {
    /* ctrl+u */
    view->path[0] = '\0';
    return 2;
  }

  if (keypress->ch < 0x20 ||
      (keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    return -1;
  }

  char url[8];
  int char_len = ctui_utf8_encode(keypress->ch, url);

  if (char_len > 0 && len + (size_t)char_len < sizeof view->path) {
    memcpy(view->path + len, url, (size_t)char_len);
    view->path[len + (size_t)char_len] = '\0';
  }

  return 2;
}

int ctui_wm_vpnview_wg_key(CTUI_WM_VPNVIEW *view,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress, char *out,
                           size_t cap) {
  int i = tunnel_at(view->cur);
  int on_tunnel = view->cur <= CTUI_WM_VPNVIEW_AT_TUNNEL && i < view->ntunnels;

  if (view->deleting >= 0) {
    if (keypress->type == CTUI_KEY_ENTER && view->deleting == i) {
      return ctui_wm_vpnview_wg_act(view, CTUI_WM_VPNVIEW_WG_DELETE, i, out,
                                    cap);
    }

    /* anything else takes the question back; Esc does nothing more */
    view->deleting = -1;
    if (keypress->type == CTUI_KEY_ESC) {
      return 2;
    }
  }

  if (view->importing) {
    switch (keypress->type) {
    case CTUI_KEY_ENTER:
      return import(view, out, cap);
    case CTUI_KEY_ESC:
      view->importing = 0;
      return 2;
    case CTUI_KEY_CHAR:
      return type(view, keypress);
    default:
      break;
    }
  }

  if (keypress->type == CTUI_KEY_ENTER &&
      view->cur == CTUI_WM_VPNVIEW_AT_IMPORT && view->has_import) {
    return ctui_wm_vpnview_wg_act(view, CTUI_WM_VPNVIEW_WG_IMPORT, 0, out, cap);
  }

  if (!on_tunnel) {
    return -1;
  }

  const char *state = view->tunnels[i].state;
  if (keypress->type == CTUI_KEY_ENTER) {
    return ctui_wm_vpnview_wg_act(
        view, state[0] ? CTUI_WM_VPNVIEW_WG_DOWN : CTUI_WM_VPNVIEW_WG_UP, i,
        out, cap);
  }

  if (keypress->type == CTUI_KEY_DELETE) {
    view->deleting = i;
    return 2;
  }

  return -1;
}

const char *ctui_wm_vpnview_wg_note(const CTUI_WM_VPNVIEW *view, int mullvad_up,
                                    char *buf, size_t cap) {
  if (view->wg_message && view->wg_message[0]) {
    return view->wg_message;
  }

  for (int i = 0; mullvad_up && i < view->ntunnels; i++) {
    const CTUI_WM_VPNVIEW_TUNNEL *tunnel = &view->tunnels[i];
    if (tunnel->full && strcmp(tunnel->state, "connected") == 0) {
      snprintf(buf, cap, "%s takes all traffic, inside Mullvad's",
               tunnel->name);
      return buf;
    }
  }

  return "";
}
