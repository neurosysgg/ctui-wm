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

void ctui_wm_vpnview_wg_clear(CTUI_WM_VPNVIEW *vv) {
  for (int i = 0; i < vv->ntunnels; i++) {
    CTUI_WM_VPNVIEW_TUNNEL *t = &vv->tunnels[i];
    free(t->name);
    free(t->uuid);
    free(t->endpoint);
    free(t->address);
  }
  free(vv->tunnels);
  free(vv->wg_message);
  vv->tunnels = NULL;
  vv->wg_message = NULL;
  vv->ntunnels = 0;
  vv->wg_loaded = 0;
}

static char *dup_str(const CTUI_JSON *v) {
  return strdup(ctui_json_str(v, ""));
}

void ctui_wm_vpnview_wg_load(CTUI_WM_VPNVIEW *vv, const CTUI_JSON *wg) {
  if (!wg || wg->type != CTUI_JSON_OBJECT) {
    return;
  }
  vv->wg_loaded = ctui_json_bool(ctui_json_get(wg, "loaded"), 0);
  vv->wg_message = dup_str(ctui_json_get(wg, "message"));
  const CTUI_JSON *ts = ctui_json_get(wg, "tunnels");
  if (!ts || ts->type != CTUI_JSON_ARRAY || !ts->count) {
    return;
  }
  vv->tunnels = calloc((size_t)ts->count, sizeof *vv->tunnels);
  for (int i = 0; vv->tunnels && i < ts->count; i++) {
    const CTUI_JSON *ti = &ts->items[i];
    CTUI_WM_VPNVIEW_TUNNEL *t = &vv->tunnels[vv->ntunnels++];
    t->name = dup_str(ctui_json_get(ti, "name"));
    t->uuid = dup_str(ctui_json_get(ti, "uuid"));
    t->endpoint = dup_str(ctui_json_get(ti, "endpoint"));
    t->address = dup_str(ctui_json_get(ti, "address"));
    snprintf(t->state, sizeof t->state, "%s",
             ctui_json_str(ctui_json_get(ti, "state"), ""));
    t->full = ctui_json_bool(ctui_json_get(ti, "full"), 0);
  }
}

int ctui_wm_vpnview_wg_count(const CTUI_WM_VPNVIEW *vv, const char *state) {
  int n = 0;
  for (int i = 0; i < vv->ntunnels; i++) {
    n += strcmp(vv->tunnels[i].state, state) == 0;
  }
  return n;
}

static int tunnel_at(int at) { return CTUI_WM_VPNVIEW_AT_TUNNEL - at; }

/* --- drawing --- */

/* WireGuard                              [Import]
 * WireGuard  (the path field open)              ✕ */
static void render_title(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_VPNVIEW *vv, int row, int in) {
  int right = self->w - in;
  ctui_widget_puts_cut(self, comp, row, in, "WireGuard", right - in, vv->fg,
                       vv->bg);
  int sel = vv->cur == CTUI_WM_VPNVIEW_AT_IMPORT;
  int from = right;
  if (vv->importing && right - in >= 14) {
    ctui_wm_vpnview_chip(self, comp, vv, row, right, CTUI_LOOK_GLYPH_CLOSE,
                         GLYPH_CLOSE, vv->fg, sel);
    from = right - 2;
  } else if (!vv->importing) {
    int bw = ctui_wm_vpnview_button(self, comp, vv, row, right, "Import", sel);
    from = right - bw;
  }
  if (from < right) {
    ctui_wm_vpnview_hit(vv, row, from, right, CTUI_WM_VPNVIEW_WG_IMPORT, 0,
                        CTUI_WM_VPNVIEW_AT_IMPORT);
    vv->has_import = 1;
  }
}

/* 🛡 work   10.8.0.2/24 · vpn.example.com:51820        ✕
 * 🛡 home   10.9.0.5/32 · 1.2.3.4:51820       [Connect] */
static void render_tunnel(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VPNVIEW *vv, int i, int row, int in) {
  const CTUI_WM_VPNVIEW_TUNNEL *t = &vv->tunnels[i];
  int right = self->w - in;
  int at = CTUI_WM_VPNVIEW_AT_TUNNEL - i;
  int sel = vv->cur == at;
  int up = strcmp(t->state, "connected") == 0;
  int busy = t->state[0] && !up;
  unsigned char tone = up ? vv->good_fg : busy ? vv->warn_fg : vv->fg;
  int end = right;
  if (vv->deleting == i) {
    int bw = ctui_wm_vpnview_button(self, comp, vv, row, end, "Delete", sel);
    if (bw) {
      ctui_wm_vpnview_hit(vv, row, end - bw, end, CTUI_WM_VPNVIEW_WG_DELETE, i,
                          at);
      end -= bw + 1;
    }
    char ask[160];
    snprintf(ask, sizeof ask, "Delete %s?", t->name);
    ctui_widget_puts_cut(self, comp, row, in, ask, end - in, vv->warn_fg,
                         vv->bg);
    return;
  }
  const unsigned char *rgb = NULL;
  if (up || busy) {
    /* ✕ drops it (… on the way: cancels), as network's does */
    ctui_wm_vpnview_chip(self, comp, vv, row, right,
                         busy ? CTUI_LOOK_GLYPH_BUSY : CTUI_LOOK_GLYPH_CLOSE,
                         busy ? GLYPH_BUSY : GLYPH_CLOSE,
                         busy ? vv->warn_fg : vv->fg, sel);
    ctui_wm_vpnview_hit(vv, row, right - 2, right, CTUI_WM_VPNVIEW_WG_DOWN, i,
                        at);
    end -= 3;
  } else {
    int bw = ctui_wm_vpnview_button(self, comp, vv, row, end, "Connect", sel);
    if (bw) {
      ctui_wm_vpnview_hit(vv, row, end - bw, end, CTUI_WM_VPNVIEW_WG_UP, i, at);
      end -= bw + 1;
    } else if (sel) {
      rgb = ctui_wm_vpnview_cursor(self, comp, vv, row, in, right - in);
    }
  }
  ctui_drawn_picto(self, comp, row, in, CTUI_LOOK_PICTO_SHIELD, up, 1, 0,
                   GLYPH_SHIELD, end - in, tone, vv->bg);
  int col = in + 3;
  col += ctui_wm_vpnview_put(self, comp, vv, row, col, t->name, end - col,
                             up ? vv->good_fg : vv->fg, sel && rgb, rgb);
  char where[200];
  snprintf(where, sizeof where, "%s%s%s", t->address,
           t->address[0] && t->endpoint[0] ? " \xc2\xb7 " : "", t->endpoint);
  if (where[0] && end - col > 4) {
    ctui_widget_puts_cut(self, comp, row, col + 2, where, end - col - 2,
                         vv->dim_fg, vv->bg);
  }
  /* the row itself: a click connects a tunnel that's down */
  if (!up && !busy) {
    ctui_wm_vpnview_hit(vv, row, in, end, CTUI_WM_VPNVIEW_WG_UP, i, at);
  }
}

/* the path field: a sunken field in a look */
static void render_field(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_VPNVIEW *vv, int row, int in) {
  int right = self->w - in;
  ctui_wm_look_field(&vv->under, self, row, in, right - in);
  int col = in + 1;
  if (!vv->path[0]) {
    ctui_widget_puts_cut(self, comp, row, col, "path to a wg-quick .conf",
                         right - col, vv->dim_fg, vv->bg);
    return;
  }
  /* the end of a long path: what's being typed */
  const char *p = vv->path;
  int room = right - col - 1;
  while (room > 0 && ctui_utf8_width(p) > room) {
    p++;
    while ((*p & 0xc0) == 0x80) {
      p++;
    }
  }
  col += ctui_widget_puts_cut(self, comp, row, col, p, right - col, vv->fg,
                              vv->bg);
  ctui_widget_puts_cut(self, comp, row, col, GLYPH_CARET, right - col, vv->fg,
                       vv->bg);
}

int ctui_wm_vpnview_wg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                              CTUI_WM_VPNVIEW *vv, int row, int in) {
  int top = row;
  render_title(self, comp, vv, row++, in);
  for (int i = 0; i < vv->ntunnels && row < self->h - 1; i++) {
    render_tunnel(self, comp, vv, i, row++, in);
  }
  if (vv->importing && row < self->h) {
    render_field(self, comp, vv, row++, in);
  }
  ctui_wm_vpnview_card(self, vv, top, row - top, self->w);
  return row;
}

int ctui_wm_vpnview_wg_stops(const CTUI_WM_VPNVIEW *vv, int *stops, int cap) {
  int n = 0;
  if (!vv->has_import) {
    return 0;
  }
  stops[n++] = CTUI_WM_VPNVIEW_AT_IMPORT;
  for (int i = 0; i < vv->ntunnels && n < cap; i++) {
    stops[n++] = CTUI_WM_VPNVIEW_AT_TUNNEL - i;
  }
  return n;
}

/* --- what clicks and keys do --- */

/* {"cmd":"vpn","action":ACTION,"name":KEY} for tunnel i (by its uuid) */
static int command(const CTUI_WM_VPNVIEW *vv, const char *action, int i,
                   char *out, size_t cap) {
  if (i < 0 || i >= vv->ntunnels) {
    return 0;
  }
  const CTUI_WM_VPNVIEW_TUNNEL *t = &vv->tunnels[i];
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"vpn\",\"action\":\"%s\",\"name\":", action);
  ctui_json_quote(&b, t->uuid[0] ? t->uuid : t->name);
  ctui_buf_add(&b, "}", 1);
  return ctui_buf_move(&b, out, cap);
}

/* the path field sent as an import (closed); 2 if there's nothing in it */
static int import(CTUI_WM_VPNVIEW *vv, char *out, size_t cap) {
  if (!vv->path[0] || strcmp(vv->path, "~/") == 0) {
    return 2;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"vpn\",\"action\":\"wg-import\",\"path\":");
  ctui_json_quote(&b, vv->path);
  ctui_buf_add(&b, "}", 1);
  vv->importing = 0;
  vv->path[0] = '\0';
  return ctui_buf_move(&b, out, cap);
}

int ctui_wm_vpnview_wg_act(CTUI_WM_VPNVIEW *vv, CTUI_WM_VPNVIEW_WHAT what,
                           int item, char *out, size_t cap) {
  switch (what) {
  case CTUI_WM_VPNVIEW_WG_UP:
    vv->deleting = -1;
    return command(vv, "wg-up", item, out, cap);
  case CTUI_WM_VPNVIEW_WG_DOWN:
    vv->deleting = -1;
    return command(vv, "wg-down", item, out, cap);
  case CTUI_WM_VPNVIEW_WG_DELETE:
    vv->deleting = -1;
    return command(vv, "wg-delete", item, out, cap);
  case CTUI_WM_VPNVIEW_WG_IMPORT:
    vv->importing = !vv->importing;
    if (vv->importing && !vv->path[0]) {
      snprintf(vv->path, sizeof vv->path, "~/");
    }
    vv->cur = CTUI_WM_VPNVIEW_AT_IMPORT;
    return 2;
  default:
    return 0;
  }
}

/* typing into the path field */
static int type(CTUI_WM_VPNVIEW *vv, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  size_t len = strlen(vv->path);
  if (kp->ch == 0x7f || kp->ch == 0x08) {
    while (len > 0 && ((unsigned char)vv->path[len - 1] & 0xc0) == 0x80) {
      len--;
    }
    vv->path[len ? len - 1 : 0] = '\0';
    return 2;
  }
  if (kp->ch == 0x15) { /* ctrl+u */
    vv->path[0] = '\0';
    return 2;
  }
  if (kp->ch < 0x20 || (kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    return -1;
  }
  char u[8];
  int n = ctui_utf8_encode(kp->ch, u);
  if (n > 0 && len + (size_t)n < sizeof vv->path) {
    memcpy(vv->path + len, u, (size_t)n);
    vv->path[len + (size_t)n] = '\0';
  }
  return 2;
}

int ctui_wm_vpnview_wg_key(CTUI_WM_VPNVIEW *vv,
                           const CTUI_KEYPRESS_EVENT_DATA *kp, char *out,
                           size_t cap) {
  int i = tunnel_at(vv->cur);
  int on_tunnel = vv->cur <= CTUI_WM_VPNVIEW_AT_TUNNEL && i < vv->ntunnels;
  if (vv->deleting >= 0) {
    if (kp->type == CTUI_KEY_ENTER && vv->deleting == i) {
      return ctui_wm_vpnview_wg_act(vv, CTUI_WM_VPNVIEW_WG_DELETE, i, out, cap);
    }
    /* anything else takes the question back; Esc does nothing more */
    vv->deleting = -1;
    if (kp->type == CTUI_KEY_ESC) {
      return 2;
    }
  }
  if (vv->importing) {
    switch (kp->type) {
    case CTUI_KEY_ENTER:
      return import(vv, out, cap);
    case CTUI_KEY_ESC:
      vv->importing = 0;
      return 2;
    case CTUI_KEY_CHAR:
      return type(vv, kp);
    default:
      break;
    }
  }
  if (kp->type == CTUI_KEY_ENTER && vv->cur == CTUI_WM_VPNVIEW_AT_IMPORT &&
      vv->has_import) {
    return ctui_wm_vpnview_wg_act(vv, CTUI_WM_VPNVIEW_WG_IMPORT, 0, out, cap);
  }
  if (!on_tunnel) {
    return -1;
  }
  const char *state = vv->tunnels[i].state;
  if (kp->type == CTUI_KEY_ENTER) {
    return ctui_wm_vpnview_wg_act(
        vv, state[0] ? CTUI_WM_VPNVIEW_WG_DOWN : CTUI_WM_VPNVIEW_WG_UP, i, out,
        cap);
  }
  if (kp->type == CTUI_KEY_DELETE) {
    vv->deleting = i;
    return 2;
  }
  return -1;
}

const char *ctui_wm_vpnview_wg_note(const CTUI_WM_VPNVIEW *vv, int mullvad_up,
                                    char *buf, size_t cap) {
  if (vv->wg_message && vv->wg_message[0]) {
    return vv->wg_message;
  }
  for (int i = 0; mullvad_up && i < vv->ntunnels; i++) {
    const CTUI_WM_VPNVIEW_TUNNEL *t = &vv->tunnels[i];
    if (t->full && strcmp(t->state, "connected") == 0) {
      snprintf(buf, cap, "%s takes all traffic, inside Mullvad's", t->name);
      return buf;
    }
  }
  return "";
}
