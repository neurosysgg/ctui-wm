/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/vpnview_internal.h"

#include "widgets/lookbits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLYPH_SHIELD "🛡"
#define GLYPH_PICKED "●"
#define GLYPH_RECONNECT "↻"
#define GLYPH_DISCONNECT "✕"
#define GLYPH_BUSY "…"
#define GLYPH_OPEN "▾"
#define GLYPH_CLOSED "▸"
#define GLYPH_CARET "▏"

/* the rows the wheel moves at a time */
#define WHEEL_ROWS 3

CTUI_WM_VPNVIEW ctui_wm_vpnview_make(void) {
  return (CTUI_WM_VPNVIEW){.fg = CTUI_COLOR_DEFAULT,
                           .bg = CTUI_COLOR_DEFAULT,
                           .dim_fg = CTUI_COLOR_BLUE,
                           .good_fg = CTUI_COLOR_GREEN,
                           .warn_fg = CTUI_COLOR_YELLOW,
                           .bad_fg = CTUI_COLOR_RED,
                           .sel_fg = CTUI_COLOR_BLACK,
                           .sel_bg = CTUI_COLOR_CYAN,
                           .empty = "no vpn",
                           .cur = CTUI_WM_VPNVIEW_AT_NONE,
                           .list_row = -1,
                           .bar_col = -1,
                           .search_row = -1,
                           .deleting = -1,
                           .conn = {.fd = -1}};
}

void ctui_wm_vpnview_clear(CTUI_WM_VPNVIEW *vv) {
  for (int i = 0; i < vv->count; i++) {
    CTUI_WM_VPNVIEW_COUNTRY *c = &vv->countries[i];
    for (int j = 0; j < c->city_count; j++) {
      for (int k = 0; k < c->cities[j].relay_count; k++) {
        free(c->cities[j].relays[k].hostname);
        free(c->cities[j].relays[k].provider);
      }
      free(c->cities[j].relays);
      free(c->cities[j].name);
    }
    free(c->cities);
    free(c->name);
  }
  free(vv->countries);
  ctui_wm_vpnview_wg_clear(vv);
  free(vv->country);
  free(vv->city);
  free(vv->hostname);
  free(vv->cause);
  free(vv->message);
  vv->countries = NULL;
  vv->country = vv->city = vv->hostname = vv->cause = vv->message = NULL;
  vv->count = 0;
  vv->nrows = 0;
  vv->loaded = 0;
  vv->shown[0] = vv->daemon[0] = vv->relay_country[0] = '\0';
  vv->relay_city[0] = vv->relay_host[0] = '\0';
}

void ctui_wm_vpnview_free(CTUI_WM_VPNVIEW *vv) {
  ctui_wm_vpnview_clear(vv);
  free(vv->rows);
  vv->rows = NULL;
  vv->cap_rows = 0;
  ctui_drawn_under_clear(&vv->under);
}

static char *dup_str(const CTUI_JSON *v) {
  return strdup(ctui_json_str(v, ""));
}

/* what the user opened or closed, by its codes: kept over a new snapshot */
typedef struct {
  char country[8], city[8];
  int open;
} KEPT;

static KEPT *kept_of(const CTUI_WM_VPNVIEW *vv, int *n) {
  KEPT *k = NULL;
  *n = 0;
  for (int i = 0; i < vv->count; i++) {
    const CTUI_WM_VPNVIEW_COUNTRY *c = &vv->countries[i];
    for (int j = -1; j < c->city_count; j++) {
      int open = j < 0 ? c->open : c->cities[j].open;
      KEPT *grown = open ? realloc(k, (size_t)(*n + 1) * sizeof *k) : NULL;
      if (!grown) {
        continue;
      }
      k = grown;
      KEPT *e = &k[(*n)++];
      snprintf(e->country, sizeof e->country, "%s", c->code);
      snprintf(e->city, sizeof e->city, "%s", j < 0 ? "" : c->cities[j].code);
      e->open = open;
    }
  }
  return k;
}

static void kept_apply(CTUI_WM_VPNVIEW *vv, const KEPT *k, int n) {
  for (int e = 0; vv->countries && e < n; e++) {
    for (int i = 0; i < vv->count; i++) {
      CTUI_WM_VPNVIEW_COUNTRY *c = &vv->countries[i];
      if (strcmp(c->code, k[e].country) != 0) {
        continue;
      }
      if (!k[e].city[0]) {
        c->open = k[e].open;
      }
      for (int j = 0; k[e].city[0] && j < c->city_count; j++) {
        if (strcmp(c->cities[j].code, k[e].city) == 0) {
          c->cities[j].open = k[e].open;
        }
      }
    }
  }
}

static void load_relays(CTUI_WM_VPNVIEW_CITY *city, const CTUI_JSON *rs) {
  if (!rs || rs->type != CTUI_JSON_ARRAY || !rs->count) {
    return;
  }
  city->relays = calloc((size_t)rs->count, sizeof *city->relays);
  for (int k = 0; city->relays && k < rs->count; k++) {
    const CTUI_JSON *ri = &rs->items[k];
    CTUI_WM_VPNVIEW_RELAY *r = &city->relays[city->relay_count++];
    r->hostname = dup_str(ctui_json_get(ri, "hostname"));
    r->provider = dup_str(ctui_json_get(ri, "provider"));
    r->owned = ctui_json_bool(ctui_json_get(ri, "owned"), 0);
  }
}

static void load_countries(CTUI_WM_VPNVIEW *vv, const CTUI_JSON *cs) {
  if (!cs || cs->type != CTUI_JSON_ARRAY || !cs->count) {
    return;
  }
  vv->countries = calloc((size_t)cs->count, sizeof *vv->countries);
  for (int i = 0; vv->countries && i < cs->count; i++) {
    const CTUI_JSON *ci = &cs->items[i];
    CTUI_WM_VPNVIEW_COUNTRY *c = &vv->countries[vv->count++];
    snprintf(c->code, sizeof c->code, "%s",
             ctui_json_str(ctui_json_get(ci, "code"), ""));
    c->name = dup_str(ctui_json_get(ci, "name"));
    const CTUI_JSON *ts = ctui_json_get(ci, "cities");
    if (!ts || ts->type != CTUI_JSON_ARRAY || !ts->count) {
      continue;
    }
    c->cities = calloc((size_t)ts->count, sizeof *c->cities);
    for (int t = 0; c->cities && t < ts->count; t++) {
      const CTUI_JSON *ti = &ts->items[t];
      CTUI_WM_VPNVIEW_CITY *city = &c->cities[c->city_count++];
      snprintf(city->code, sizeof city->code, "%s",
               ctui_json_str(ctui_json_get(ti, "code"), ""));
      city->name = dup_str(ctui_json_get(ti, "name"));
      load_relays(city, ctui_json_get(ti, "relays"));
    }
  }
}

int ctui_wm_vpnview_load(CTUI_WM_VPNVIEW *vv, const CTUI_JSON *msg) {
  const CTUI_JSON *j = ctui_json_get(msg, "vpn");
  if (!j || j->type != CTUI_JSON_OBJECT) {
    return 0;
  }
  int nkept;
  KEPT *kept = kept_of(vv, &nkept);
  /* the cursor on a tunnel and a deletion asked about follow it by uuid:
   * the tunnels may come in another order */
  int at = CTUI_WM_VPNVIEW_AT_TUNNEL - vv->cur;
  char *cur_uuid = vv->cur <= CTUI_WM_VPNVIEW_AT_TUNNEL && at < vv->ntunnels
                       ? strdup(vv->tunnels[at].uuid)
                       : NULL;
  char *del_uuid = vv->deleting >= 0 && vv->deleting < vv->ntunnels
                       ? strdup(vv->tunnels[vv->deleting].uuid)
                       : NULL;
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
  const CTUI_JSON *relay = ctui_json_get(j, "relay");
  snprintf(vv->relay_country, sizeof vv->relay_country, "%s",
           ctui_json_str(ctui_json_get(relay, "country"), ""));
  snprintf(vv->relay_city, sizeof vv->relay_city, "%s",
           ctui_json_str(ctui_json_get(relay, "city"), ""));
  snprintf(vv->relay_host, sizeof vv->relay_host, "%s",
           ctui_json_str(ctui_json_get(relay, "hostname"), ""));
  load_countries(vv, ctui_json_get(j, "countries"));
  ctui_wm_vpnview_wg_load(vv, ctui_json_get(j, "wireguard"));
  vv->deleting = -1;
  if (cur_uuid) {
    vv->cur = CTUI_WM_VPNVIEW_AT_NONE;
  }
  for (int i = 0; i < vv->ntunnels; i++) {
    if (cur_uuid && strcmp(vv->tunnels[i].uuid, cur_uuid) == 0) {
      vv->cur = CTUI_WM_VPNVIEW_AT_TUNNEL - i;
    }
    if (del_uuid && strcmp(vv->tunnels[i].uuid, del_uuid) == 0) {
      vv->deleting = i;
    }
  }
  if (vv->cur <= CTUI_WM_VPNVIEW_AT_TUNNEL &&
      CTUI_WM_VPNVIEW_AT_TUNNEL - vv->cur >= vv->ntunnels) {
    vv->cur = CTUI_WM_VPNVIEW_AT_NONE;
  }
  free(cur_uuid);
  free(del_uuid);
  kept_apply(vv, kept, nkept);
  free(kept);
  ctui_wm_vpnview_rows(vv);
  if (vv->cur >= vv->nrows) {
    vv->cur = vv->nrows ? vv->nrows - 1 : CTUI_WM_VPNVIEW_AT_NONE;
  }
  return 1;
}

/* --- the cards' rows: what's open, what the search finds --- */

/* q in s, ignoring ASCII case ("" is in everything) */
static int has(const char *s, const char *q) {
  size_t n = strlen(q);
  for (; *s; s++) {
    size_t i = 0;
    while (i < n && s[i] &&
           (s[i] == q[i] || ((s[i] | 0x20) == (q[i] | 0x20) &&
                             (s[i] | 0x20) >= 'a' && (s[i] | 0x20) <= 'z'))) {
      i++;
    }
    if (i == n) {
      return 1;
    }
  }
  return n == 0;
}

static int matches(const CTUI_WM_VPNVIEW *vv, const char *name,
                   const char *code) {
  return vv->query[0] && (has(name, vv->query) || has(code, vv->query));
}

static void push(CTUI_WM_VPNVIEW *vv, CTUI_WM_VPNVIEW_ROW row) {
  if (vv->nrows == vv->cap_rows) {
    int cap = vv->cap_rows ? vv->cap_rows * 2 : 64;
    CTUI_WM_VPNVIEW_ROW *r = realloc(vv->rows, (size_t)cap * sizeof *r);
    if (!r) {
      return;
    }
    vv->rows = r;
    vv->cap_rows = cap;
  }
  vv->rows[vv->nrows++] = row;
}

/* a city's servers: all of them, or (all 0) those the search finds */
static void push_relays(CTUI_WM_VPNVIEW *vv, int country, int city, int all) {
  const CTUI_WM_VPNVIEW_CITY *t = &vv->countries[country].cities[city];
  for (int k = 0; k < t->relay_count; k++) {
    if (all || has(t->relays[k].hostname, vv->query)) {
      push(vv, (CTUI_WM_VPNVIEW_ROW){CTUI_WM_VPNVIEW_ROW_RELAY, country, city,
                                     k, 0, 0});
    }
  }
}

static int relay_hits(const CTUI_WM_VPNVIEW *vv,
                      const CTUI_WM_VPNVIEW_CITY *t) {
  for (int k = 0; vv->query[0] && k < t->relay_count; k++) {
    if (has(t->relays[k].hostname, vv->query)) {
      return 1;
    }
  }
  return 0;
}

/* opened by the user, or (0: as the search says) for a match below it */
static int shown_open(int open, int found_below) {
  return open == 1 || (open == 0 && found_below);
}

static void push_country(CTUI_WM_VPNVIEW *vv, int i) {
  const CTUI_WM_VPNVIEW_COUNTRY *c = &vv->countries[i];
  int q = vv->query[0] != '\0';
  int cm = matches(vv, c->name, c->code);
  int lone = c->city_count == 1;
  /* what the search finds below it: cities, servers */
  int below = 0;
  for (int j = 0; q && j < c->city_count; j++) {
    below = below || matches(vv, c->cities[j].name, c->cities[j].code) ||
            relay_hits(vv, &c->cities[j]);
  }
  if (q && !cm && !below) {
    return;
  }
  int openable = lone ? c->cities[0].relay_count > 0 : c->city_count > 0;
  int open = openable && shown_open(c->open, !cm && below);
  push(vv, (CTUI_WM_VPNVIEW_ROW){CTUI_WM_VPNVIEW_ROW_COUNTRY, i, -1, -1, open,
                                 openable});
  if (!open) {
    return;
  }
  if (lone) {
    /* one city: its servers under the country, no city row between */
    push_relays(vv, i, 0,
                !q || cm || matches(vv, c->cities[0].name, c->cities[0].code));
    return;
  }
  for (int j = 0; j < c->city_count; j++) {
    const CTUI_WM_VPNVIEW_CITY *t = &c->cities[j];
    int tm = matches(vv, t->name, t->code), rh = relay_hits(vv, t);
    if (q && !cm && !tm && !rh) {
      continue;
    }
    int topen = t->relay_count > 0 && shown_open(t->open, !cm && !tm && rh);
    push(vv, (CTUI_WM_VPNVIEW_ROW){CTUI_WM_VPNVIEW_ROW_CITY, i, j, -1, topen,
                                   t->relay_count > 0});
    if (topen) {
      push_relays(vv, i, j, !q || cm || tm);
    }
  }
}

void ctui_wm_vpnview_rows(CTUI_WM_VPNVIEW *vv) {
  vv->nrows = 0;
  if (!vv->query[0] || has("Any country", vv->query)) {
    push(vv, (CTUI_WM_VPNVIEW_ROW){CTUI_WM_VPNVIEW_ROW_ANY, -1, -1, -1, 0, 0});
  }
  for (int i = 0; i < vv->count; i++) {
    push_country(vv, i);
  }
}

/* a row's level: "Any country" and countries 0, cities 1, servers 2 (a
 * lone city's too) */
static int depth(const CTUI_WM_VPNVIEW_ROW *r) {
  return r->kind == CTUI_WM_VPNVIEW_ROW_RELAY  ? 2
         : r->kind == CTUI_WM_VPNVIEW_ROW_CITY ? 1
                                               : 0;
}

/* the rows of r and what's open under it */
static int subtree(const CTUI_WM_VPNVIEW *vv, int r) {
  int n = 1;
  while (r + n < vv->nrows && depth(&vv->rows[r + n]) > depth(&vv->rows[r])) {
    n++;
  }
  return n;
}

/* --- the state --- */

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

void ctui_wm_vpnview_hit(CTUI_WM_VPNVIEW *vv, int row, int col0, int col1,
                         CTUI_WM_VPNVIEW_WHAT what, int item, int at) {
  if (vv->hit_count < CTUI_WM_VPNVIEW_MAX_HITS && col1 > col0) {
    vv->hits[vv->hit_count++] = (CTUI_WM_VPNVIEW_HIT){.row = row,
                                                      .col0 = col0,
                                                      .col1 = col1,
                                                      .what = what,
                                                      .item = item,
                                                      .at = at};
  }
}

/* --- drawing --- */

/* one row: 🛡 Zurich / 🛡 Zurich + work / 🛡 work / 🛡 disconnected --
 * Mullvad's exit and the WireGuard tunnels up, either lighting the shield */
static void render_bar(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_VPNVIEW *vv) {
  int mullvad = vv->shown[0] && !is(vv, "missing");
  int up = is(vv, "connected");
  int wg_up = ctui_wm_vpnview_wg_count(vv, "connected");
  int wg_busy = ctui_wm_vpnview_wg_count(vv, "connecting") +
                ctui_wm_vpnview_wg_count(vv, "disconnecting");
  /* the shield: filled with any tunnel, greyed with nothing that can be */
  unsigned char fg = up || wg_up ? vv->good_fg
                     : wg_busy   ? vv->warn_fg
                     : mullvad   ? tone(vv)
                                 : vv->dim_fg;
  int greyed = (!mullvad || daemon_down(vv)) && !vv->ntunnels;
  int col =
      ctui_drawn_picto(self, comp, 0, 0, CTUI_LOOK_PICTO_SHIELD, up || wg_up, 1,
                       greyed, GLYPH_SHIELD, self->w, fg, vv->bg) +
      1;
  char what[160] = "";
  if (up) {
    snprintf(what, sizeof what, "%s", vv->city[0] ? vv->city : vv->country);
  }
  for (int i = 0; i < vv->ntunnels; i++) {
    if (strcmp(vv->tunnels[i].state, "connected") == 0) {
      size_t len = strlen(what);
      snprintf(what + len, sizeof what - len, "%s%s", len ? " + " : "",
               vv->tunnels[i].name);
    }
  }
  if (!what[0]) {
    snprintf(what, sizeof what, "%s",
             mullvad && !daemon_down(vv) ? state_word(vv)
             : wg_busy                   ? "connecting\xe2\x80\xa6"
             : mullvad                   ? state_word(vv)
             : vv->ntunnels              ? "disconnected"
                                         : vv->empty);
  }
  ctui_widget_puts_cut(self, comp, 0, col, what, self->w - col,
                       up || wg_up ? vv->fg
                       : mullvad   ? tone(vv)
                                   : vv->dim_fg,
                       vv->bg);
}

/* the cards' edges sit in the outer columns, in a look: the text a column
 * in from each side */
int ctui_wm_vpnview_inset(const CTUI_WIDGET *self) {
  return ctui_drawn_on() && self->w > 2;
}

/* a card over cols x rows cells from (row, 0), in a look: raised, the
 * look's face inside (else nothing) */
void ctui_wm_vpnview_card(CTUI_WIDGET *self, CTUI_WM_VPNVIEW *vv, int row,
                          int rows, int cols) {
  if (!ctui_wm_vpnview_inset(self) || rows <= 0) {
    return;
  }
  const unsigned char *face = ctui_drawn_look()->color[CTUI_LOOK_FACE];
  uint32_t fill = CTUI_LOOK_CTL_TINT | (uint32_t)face[0] << 16 |
                  (uint32_t)face[1] << 8 | face[2];
  CTUI_LOOK_CONTROL box = {.kind = CTUI_LOOK_CTL_BOX,
                           .box = CTUI_LOOK_BOX_OUTSET,
                           .sides = 0xf,
                           .span = cols,
                           .under = fill,
                           .fill = fill,
                           .place = CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_BOTTOM |
                                    CTUI_LOOK_BOX_FLUSH |
                                    CTUI_LOOK_BOX_FLUSH_X};
  /* below what's on it (the button, a chip, the cursor's bar) */
  ctui_drawn_under_z(&vv->under, self, row, 0, &box, cols, rows,
                     CTUI_DRAWN_UNDER_Z - 1);
}

/* the cursor on cols cells of row from col: the look's accent bar (its
 * text colour returned), else the cells filled in sel_bg (NULL) */
const unsigned char *ctui_wm_vpnview_cursor(CTUI_WIDGET *self,
                                            CTUI_COMPOSITOR *comp,
                                            CTUI_WM_VPNVIEW *vv, int row,
                                            int col, int cols) {
  const unsigned char *rgb =
      ctui_wm_look_accent_bar(&vv->under, self, row, col, cols);
  for (int c = col; !rgb && c < col + cols; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', vv->sel_fg, vv->sel_bg);
  }
  return rgb;
}

/* text on the cursor (sel: rgb over the accent bar, else in sel_fg on
 * sel_bg), or as it is */
int ctui_wm_vpnview_put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        const CTUI_WM_VPNVIEW *vv, int row, int col,
                        const char *s, int width, unsigned char fg, int sel,
                        const unsigned char *rgb) {
  if (sel && !rgb) {
    return ctui_widget_puts_cut(self, comp, row, col, s, width, vv->sel_fg,
                                vv->sel_bg);
  }
  return ctui_wm_look_puts_cut(self, comp, row, col, s, width, fg, vv->bg,
                               sel ? rgb : NULL);
}

/* a row's end mark (✕ ↻ ▾) ending at right: a chip in a look (raised
 * under the cursor), else the text in its last column (a hit over both) */
void ctui_wm_vpnview_chip(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          const CTUI_WM_VPNVIEW *vv, int row, int right,
                          CTUI_LOOK_GLYPH g, const char *text, unsigned char fg,
                          int sel) {
  if (!ctui_drawn_chip(self, comp, row, right - CTUI_DRAWN_PICTO_COLS, g,
                       sel ? CTUI_LOOK_CTL_HOVER : 0, NULL,
                       CTUI_DRAWN_PICTO_COLS, fg, vv->bg)) {
    ctui_wm_vpnview_put(self, comp, vv, row, right - 1, text, 1, fg, sel, NULL);
  }
}

/* Mullvad [on]  off disconnects first                 ↻
 * (the switch is the daemon's alone: WireGuard's tunnels don't need it) */
static void render_header(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VPNVIEW *vv, int row, int in) {
  int right = self->w - in;
  int sel = vv->cur == CTUI_WM_VPNVIEW_AT_SWITCH;
  vv->has_switch = 1;
  /* the switch's cursor on its label: a toggle draws none */
  const unsigned char *rgb =
      sel ? ctui_wm_vpnview_cursor(self, comp, vv, row, in,
                                   right - in < 7 ? right - in : 7)
          : NULL;
  int col = in +
            ctui_wm_vpnview_put(self, comp, vv, row, in, "Mullvad", right - in,
                                vv->fg, sel, rgb) +
            1;
  int on = !daemon_down(vv);
  CTUI_LOOK_CONTROL toggle = {.kind = CTUI_LOOK_CTL_TOGGLE,
                              .flags = on ? CTUI_LOOK_CTL_CHECKED : 0};
  int w = ctui_drawn_or_text(
      self, comp, row, col, &toggle, CTUI_DRAWN_TOGGLE_COLS, on ? "on" : "off",
      right - col, on ? vv->good_fg : vv->dim_fg, vv->bg);
  ctui_wm_vpnview_hit(vv, row, in, col + w, CTUI_WM_VPNVIEW_POWER, 0,
                      CTUI_WM_VPNVIEW_AT_SWITCH);
  col += w + 1;
  /* ↻ at the end reconnects, the way network's scans */
  int end = right;
  if (tunnel_up(vv) && right >= col + 3) {
    ctui_wm_vpnview_chip(self, comp, vv, row, right, CTUI_LOOK_GLYPH_REFRESH,
                         GLYPH_RECONNECT, vv->fg,
                         vv->cur == CTUI_WM_VPNVIEW_AT_RECONNECT);
    ctui_wm_vpnview_hit(vv, row, right - 2, right, CTUI_WM_VPNVIEW_RECONNECT, 0,
                        CTUI_WM_VPNVIEW_AT_RECONNECT);
    vv->has_reconnect = 1;
    end -= 3;
  }
  /* what off does from here, said before it's clicked */
  const char *note = vv->locked_down && on ? "lockdown: stays on"
                     : tunnel_up(vv)       ? "off disconnects first"
                                           : "";
  ctui_widget_puts_cut(self, comp, row, col, note, end - col, vv->dim_fg,
                       vv->bg);
}

/* a button ending at end: raised in a look (its dotted focus under the
 * cursor), else in brackets; the columns it took (0: no room) */
int ctui_wm_vpnview_button(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                           CTUI_WM_VPNVIEW *vv, int row, int end,
                           const char *label, int sel) {
  int bw = ctui_utf8_width(label) + 2;
  int at = end - bw;
  if (at < 3 + 8) {
    return 0;
  }
  if (ctui_wm_look_button(&vv->under, self, row, at, bw,
                          sel ? CTUI_LOOK_CTL_FOCUSED : 0)) {
    ctui_widget_puts_cut(self, comp, row, at + 1, label, bw - 2, vv->fg,
                         vv->bg);
  } else {
    char text[64];
    snprintf(text, sizeof text, "[%s]", label);
    ctui_wm_vpnview_put(self, comp, vv, row, at, text, bw, vv->fg, sel, NULL);
  }
  return bw;
}

/* Mullvad's row's one action as a button ending at end */
static int button(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, CTUI_WM_VPNVIEW *vv,
                  int row, int end, const char *label,
                  CTUI_WM_VPNVIEW_WHAT what) {
  int bw = ctui_wm_vpnview_button(self, comp, vv, row, end, label,
                                  vv->cur == CTUI_WM_VPNVIEW_AT_ACTION);
  if (bw) {
    ctui_wm_vpnview_hit(vv, row, end - bw, end, what, 0,
                        CTUI_WM_VPNVIEW_AT_ACTION);
    vv->has_action = 1;
    vv->action = what;
  }
  return bw;
}

/* 🛡  Zurich, Switzerland                ✕   (connected)
 * 🛡  disconnected               [Connect]   (a button connects) */
static int render_state(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        CTUI_WM_VPNVIEW *vv, int row, int in) {
  int right = self->w - in;
  shield(self, comp, row, in, vv);
  int end = right;
  if (tunnel_up(vv)) {
    /* ✕ (… while connecting) drops the tunnel, as network's does */
    int busy = is(vv, "connecting");
    ctui_wm_vpnview_chip(self, comp, vv, row, right,
                         busy ? CTUI_LOOK_GLYPH_BUSY : CTUI_LOOK_GLYPH_CLOSE,
                         busy ? GLYPH_BUSY : GLYPH_DISCONNECT,
                         busy ? vv->warn_fg : vv->fg,
                         vv->cur == CTUI_WM_VPNVIEW_AT_ACTION);
    ctui_wm_vpnview_hit(vv, row, right - 2, right, CTUI_WM_VPNVIEW_DISCONNECT,
                        0, CTUI_WM_VPNVIEW_AT_ACTION);
    vv->has_action = 1;
    vv->action = CTUI_WM_VPNVIEW_DISCONNECT;
    end -= 3;
  } else if (is(vv, "off")) {
    end -= button(self, comp, vv, row, end, "Turn on", CTUI_WM_VPNVIEW_POWER);
  } else if (is(vv, "disconnected") || is(vv, "starting") ||
             is(vv, "waiting")) {
    end -= button(self, comp, vv, row, end, "Connect", CTUI_WM_VPNVIEW_CONNECT);
  }
  char what[160];
  if (is(vv, "connected") && (vv->city[0] || vv->country[0])) {
    snprintf(what, sizeof what, "%s%s%s", vv->city,
             vv->city[0] && vv->country[0] ? ", " : "", vv->country);
  } else if (is(vv, "error") && vv->cause[0]) {
    snprintf(what, sizeof what, "error: %s", vv->cause);
  } else {
    snprintf(what, sizeof what, "%s", state_word(vv));
  }
  ctui_widget_puts_cut(self, comp, row, in + 3, what, end - 1 - (in + 3),
                       tone(vv), vv->bg);
  row++;
  /* the relay under it, dimmed */
  if (vv->hostname[0] && (is(vv, "connected") || is(vv, "connecting")) &&
      row < self->h) {
    ctui_widget_puts_cut(self, comp, row++, in + 3, vv->hostname,
                         right - (in + 3), vv->dim_fg, vv->bg);
  }
  return row;
}

/* the search: a sunken field in a look, ✕ at its end clearing it */
static void render_search(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VPNVIEW *vv, int row, int in) {
  int right = self->w - in;
  vv->search_row = row;
  ctui_wm_look_field(&vv->under, self, row, in, right - in);
  int end = right;
  if (vv->query[0] && right - in > 8) {
    ctui_wm_vpnview_chip(self, comp, vv, row, right, CTUI_LOOK_GLYPH_CLOSE,
                         GLYPH_DISCONNECT, vv->dim_fg, 0);
    ctui_wm_vpnview_hit(vv, row, right - 2, right, CTUI_WM_VPNVIEW_CLEAR, 0,
                        CTUI_WM_VPNVIEW_AT_NONE);
    end -= 3;
  }
  int col = in + 1;
  if (!vv->query[0]) {
    ctui_widget_puts_cut(self, comp, row, col, "Search countries, servers",
                         end - col, vv->dim_fg, vv->bg);
    return;
  }
  col += ctui_widget_puts_cut(self, comp, row, col, vv->query, end - col,
                              vv->fg, vv->bg);
  ctui_widget_puts_cut(self, comp, row, col, GLYPH_CARET, end - col, vv->fg,
                       vv->bg);
}

/* the constraint is the row's place, or below it */
static int on_path(const CTUI_WM_VPNVIEW *vv, const CTUI_WM_VPNVIEW_ROW *r) {
  const char *want = vv->relay_country[0] ? vv->relay_country : "any";
  if (r->kind == CTUI_WM_VPNVIEW_ROW_ANY) {
    return strcmp(want, "any") == 0;
  }
  const CTUI_WM_VPNVIEW_COUNTRY *c = &vv->countries[r->country];
  if (strcmp(want, c->code) != 0) {
    return 0;
  }
  if (r->kind == CTUI_WM_VPNVIEW_ROW_CITY) {
    return strcmp(vv->relay_city, c->cities[r->city].code) == 0;
  }
  if (r->kind == CTUI_WM_VPNVIEW_ROW_RELAY) {
    return strcmp(vv->relay_host,
                  c->cities[r->city].relays[r->relay].hostname) == 0;
  }
  return 1;
}

/* the dot: on the deepest row shown on the constraint's path */
static int dotted(const CTUI_WM_VPNVIEW *vv, int r) {
  if (!on_path(vv, &vv->rows[r])) {
    return 0;
  }
  int n = subtree(vv, r);
  for (int i = r + 1; i < r + n; i++) {
    if (on_path(vv, &vv->rows[i])) {
      return 0;
    }
  }
  return 1;
}

/* ●  Switzerland                       ▾
 *      Zurich                          ▸
 *        ch-zrh-wg-001     Mullvad-owned */
static void render_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_VPNVIEW *vv, int r, int row, int in, int right) {
  const CTUI_WM_VPNVIEW_ROW *R = &vv->rows[r];
  const CTUI_WM_VPNVIEW_COUNTRY *c =
      R->country >= 0 ? &vv->countries[R->country] : NULL;
  int sel = vv->cur == r;
  const unsigned char *rgb =
      sel ? ctui_wm_vpnview_cursor(self, comp, vv, row, in, right - in) : NULL;
  int end = right;
  if (R->openable && right - in > 8) {
    ctui_wm_vpnview_chip(self, comp, vv, row, right,
                         R->open ? CTUI_LOOK_GLYPH_DOWN : CTUI_LOOK_GLYPH_PLAY,
                         R->open ? GLYPH_OPEN : GLYPH_CLOSED, vv->dim_fg, 0);
    ctui_wm_vpnview_hit(vv, row, right - 2, right, CTUI_WM_VPNVIEW_OPEN, r, r);
    end -= 3;
  }
  const char *name;
  int indent = 3;
  unsigned char fg = vv->fg;
  if (!c) {
    name = "Any country";
  } else if (R->kind == CTUI_WM_VPNVIEW_ROW_COUNTRY) {
    name = c->name;
  } else if (R->kind == CTUI_WM_VPNVIEW_ROW_CITY) {
    name = c->cities[R->city].name;
    indent = 5;
  } else {
    const CTUI_WM_VPNVIEW_RELAY *s = &c->cities[R->city].relays[R->relay];
    name = s->hostname;
    indent = c->city_count == 1 ? 5 : 7;
    fg = vv->dim_fg;
    /* who hosts it, at the end where there's room */
    const char *by = s->owned ? "Mullvad-owned" : s->provider;
    int bw = ctui_utf8_width(by);
    if (bw && end - bw - 1 > in + indent + ctui_utf8_width(name)) {
      ctui_wm_vpnview_put(self, comp, vv, row, end - bw, by, bw, vv->dim_fg,
                          sel, rgb);
      end -= bw + 1;
    }
  }
  if (dotted(vv, r)) {
    ctui_drawn_picto(self, comp, row, in, CTUI_LOOK_PICTO_DOT, 1, 1, 0,
                     GLYPH_PICKED, 2, vv->good_fg, vv->bg);
  }
  ctui_wm_vpnview_put(self, comp, vv, row, in + indent, name,
                      end - (in + indent), on_path(vv, R) ? vv->good_fg : fg,
                      sel, rgb);
  ctui_wm_vpnview_hit(vv, row, in, end, CTUI_WM_VPNVIEW_PICK, r, r);
}

/* the rows from r to its card's end: a country (or "Any country") with
 * what's open under it, or the rest of the one r is in */
static int card_rows(const CTUI_WM_VPNVIEW *vv, int r) {
  int n = 1;
  while (r + n < vv->nrows && depth(&vv->rows[r + n]) > 0) {
    n++;
  }
  return n;
}

static void render_cards(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_VPNVIEW *vv, int row, int end, int in) {
  if (row >= end) {
    return;
  }
  if (!vv->nrows) {
    if (vv->query[0]) {
      ctui_widget_puts_cut(self, comp, row, in + 3, "nothing found",
                           self->w - in - 3, vv->dim_fg, vv->bg);
    }
    return;
  }
  vv->list_row = row;
  vv->list_rows = end - row;
  int max_first = vv->nrows > vv->list_rows ? vv->nrows - vv->list_rows : 0;
  vv->first = vv->first < 0 ? 0 : vv->first > max_first ? max_first : vv->first;
  /* the cards a column narrower beside a scrollbar */
  int cols = self->w;
  if (vv->nrows > vv->list_rows && self->w > 12) {
    vv->bar_col = --cols;
  }
  int right = cols - in;
  for (int r = vv->first, card_end = row; r < vv->nrows && row < end;
       r++, row++) {
    /* a card begins on its first row shown */
    if (row >= card_end) {
      int left = card_rows(vv, r);
      card_end = row + left;
      ctui_wm_vpnview_card(self, vv, row, left < end - row ? left : end - row,
                           cols);
    }
    render_row(self, comp, vv, r, row, in, right);
  }
  if (vv->bar_col >= 0) {
    ctui_wm_look_scrollbar(self, comp, vv->list_row, vv->bar_col, vv->list_rows,
                           vv->nrows, vv->first, vv->fg, vv->dim_fg, vv->bg);
  }
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_VPNVIEW *vv) {
  vv->hit_count = 0;
  vv->list_row = vv->bar_col = vv->search_row = -1;
  vv->has_switch = vv->has_reconnect = vv->has_action = vv->has_import = 0;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  int mullvad = vv->shown[0] && !is(vv, "missing");
  if (!mullvad && !vv->wg_loaded) {
    ctui_widget_puts_cut(self, comp, 0, 0, vv->empty, self->w, vv->dim_fg,
                         vv->bg);
    return;
  }
  if (self->h < 2) {
    render_bar(self, comp, vv);
    return;
  }
  int in = ctui_wm_vpnview_inset(self);
  /* the last row is a message's while there is one: WireGuard's (its
   * failure, a full tunnel inside Mullvad's), else Mullvad's */
  char buf[200];
  const char *note =
      ctui_wm_vpnview_wg_note(vv, is(vv, "connected"), buf, sizeof buf);
  const char *message = note[0] ? note : mullvad ? vv->message : "";
  int end = self->h - (message[0] ? 1 : 0);
  int row = 0;
  /* WireGuard's card first: NM's tunnels, whatever Mullvad's state */
  if (vv->wg_loaded) {
    row = ctui_wm_vpnview_wg_render(self, comp, vv, row, in);
    /* a row between it and Mullvad's where there's room */
    row += mullvad && self->h >= 12;
  }
  if (mullvad && row + 1 < end) {
    int top = row;
    render_header(self, comp, vv, row, in);
    row = render_state(self, comp, vv, row + 1, in);
    ctui_wm_vpnview_card(self, vv, top, row - top, self->w);
    /* a row between the state's card and the places' where there's room */
    row += self->h >= 8;
    if (!daemon_down(vv) && row < end) {
      render_search(self, comp, vv, row, in);
      render_cards(self, comp, vv, row + 1, end, in);
    }
  }
  if (message[0]) {
    ctui_widget_puts_cut(self, comp, self->h - 1, 0, message, self->w,
                         vv->warn_fg, vv->bg);
  }
}

void ctui_wm_vpnview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_VPNVIEW *vv = self->widget_data;
  ctui_drawn_under_begin(&vv->under);
  render(self, comp, vv);
  ctui_drawn_under_end(&vv->under);
}

/* --- what clicks and keys do --- */

/* row r shown, scrolled the least it takes; with all, as much of what's
 * open under it as fits too */
static void show(CTUI_WM_VPNVIEW *vv, int r, int all) {
  if (r < 0 || vv->list_rows <= 0) {
    return;
  }
  int n = all ? subtree(vv, r) : 1;
  if (r + n > vv->first + vv->list_rows) {
    vv->first = r + n - vv->list_rows;
  }
  if (vv->first > r) {
    vv->first = r;
  }
}

/* the row of kind at (country, city), -1 if none shows */
static int row_of(const CTUI_WM_VPNVIEW *vv, CTUI_WM_VPNVIEW_ROW_KIND kind,
                  int country, int city) {
  for (int r = 0; r < vv->nrows; r++) {
    const CTUI_WM_VPNVIEW_ROW *R = &vv->rows[r];
    if (R->kind == kind && R->country == country && R->city == city) {
      return r;
    }
  }
  return -1;
}

/* row r opened (its siblings closed: one open at a time) or closed; the
 * cursor and the view follow it */
static void toggle(CTUI_WM_VPNVIEW *vv, int r) {
  CTUI_WM_VPNVIEW_ROW R = vv->rows[r];
  CTUI_WM_VPNVIEW_COUNTRY *c = &vv->countries[R.country];
  if (R.kind == CTUI_WM_VPNVIEW_ROW_COUNTRY) {
    for (int i = 0; !R.open && i < vv->count; i++) {
      if (vv->countries[i].open == 1) {
        vv->countries[i].open = 0;
      }
    }
    c->open = R.open ? -1 : 1;
  } else {
    for (int j = 0; !R.open && j < c->city_count; j++) {
      if (c->cities[j].open == 1) {
        c->cities[j].open = 0;
      }
    }
    c->cities[R.city].open = R.open ? -1 : 1;
  }
  ctui_wm_vpnview_rows(vv);
  int now = row_of(vv, R.kind, R.country, R.city);
  if (vv->cur >= 0) {
    vv->cur = now;
  }
  show(vv, now, !R.open);
}

/* the search changed: the cards from the top, the cursor on the first */
static void searched(CTUI_WM_VPNVIEW *vv) {
  for (int i = 0; i < vv->count; i++) {
    CTUI_WM_VPNVIEW_COUNTRY *c = &vv->countries[i];
    c->open = 0;
    for (int j = 0; j < c->city_count; j++) {
      c->cities[j].open = 0;
    }
  }
  ctui_wm_vpnview_rows(vv);
  vv->first = 0;
  vv->cur = vv->query[0] && vv->nrows ? 0 : CTUI_WM_VPNVIEW_AT_NONE;
}

/* the hub command picking row r's place */
static int pick(const CTUI_WM_VPNVIEW *vv, int r, char *out, size_t cap) {
  const CTUI_WM_VPNVIEW_ROW *R = &vv->rows[r];
  const CTUI_WM_VPNVIEW_COUNTRY *c =
      R->country >= 0 ? &vv->countries[R->country] : NULL;
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"vpn\",\"action\":\"location\",\"country\":");
  ctui_json_quote(&b, c ? c->code : "any");
  if (c && R->city >= 0) {
    ctui_buf_printf(&b, ",\"city\":");
    ctui_json_quote(&b, c->cities[R->city].code);
  }
  if (c && R->kind == CTUI_WM_VPNVIEW_ROW_RELAY) {
    ctui_buf_printf(&b, ",\"hostname\":");
    ctui_json_quote(&b, c->cities[R->city].relays[R->relay].hostname);
  }
  ctui_buf_add(&b, "}", 1);
  return ctui_buf_move(&b, out, cap);
}

/* what (with item) does: 1 and a command in out, 2 the view changed */
static int act(CTUI_WM_VPNVIEW *vv, CTUI_WM_VPNVIEW_WHAT what, int item,
               char *out, size_t cap) {
  const char *action = NULL;
  switch (what) {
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
  case CTUI_WM_VPNVIEW_OPEN:
    toggle(vv, item);
    return 2;
  case CTUI_WM_VPNVIEW_CLEAR:
    vv->query[0] = '\0';
    searched(vv);
    return 2;
  case CTUI_WM_VPNVIEW_PICK:
    return pick(vv, item, out, cap);
  case CTUI_WM_VPNVIEW_WG_UP:
  case CTUI_WM_VPNVIEW_WG_DOWN:
  case CTUI_WM_VPNVIEW_WG_DELETE:
  case CTUI_WM_VPNVIEW_WG_IMPORT:
    return ctui_wm_vpnview_wg_act(vv, what, item, out, cap);
  }
  snprintf(out, cap, "{\"cmd\":\"vpn\",\"action\":\"%s\"}", action);
  return 1;
}

static const CTUI_WM_VPNVIEW_HIT *hit_at(const CTUI_WM_VPNVIEW *vv, int row,
                                         int col) {
  for (int h = 0; h < vv->hit_count; h++) {
    const CTUI_WM_VPNVIEW_HIT *hit = &vv->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1) {
      return hit;
    }
  }
  return NULL;
}

int ctui_wm_vpnview_click(CTUI_WM_VPNVIEW *vv, int row, int col, char *out,
                          size_t cap) {
  const CTUI_WM_VPNVIEW_HIT *hit = hit_at(vv, row, col);
  if (!hit) {
    return 0;
  }
  if (hit->at != CTUI_WM_VPNVIEW_AT_NONE) {
    vv->cur = hit->at;
  }
  return act(vv, hit->what, hit->item, out, cap);
}

int ctui_wm_vpnview_hover(CTUI_WM_VPNVIEW *vv, int row, int col) {
  const CTUI_WM_VPNVIEW_HIT *hit = hit_at(vv, row, col);
  if (hit) {
    ctui_pointer_shape("pointer");
  } else if (row == vv->search_row) {
    ctui_pointer_shape("text"); /* typing goes there */
  }
  if (!hit || hit->at == CTUI_WM_VPNVIEW_AT_NONE || hit->at == vv->cur) {
    return 0;
  }
  vv->cur = hit->at;
  return 1;
}

/* the cursor delta stops on: WireGuard's ＋ and tunnels, the switch, ↻,
 * the state's action (as the last render showed them), then the rows */
static void move(CTUI_WM_VPNVIEW *vv, int delta) {
  int stops[3 + 64], nwg = ctui_wm_vpnview_wg_stops(vv, stops, 64), ns = nwg;
  if (vv->has_switch) {
    stops[ns++] = CTUI_WM_VPNVIEW_AT_SWITCH;
  }
  if (vv->has_reconnect) {
    stops[ns++] = CTUI_WM_VPNVIEW_AT_RECONNECT;
  }
  if (vv->has_action) {
    stops[ns++] = CTUI_WM_VPNVIEW_AT_ACTION;
  }
  int total = ns + vv->nrows, pos = -1;
  for (int i = 0; i < ns; i++) {
    pos = stops[i] == vv->cur ? i : pos;
  }
  if (vv->cur >= 0) {
    pos = ns + vv->cur;
  }
  if (pos < 0) { /* from nowhere: down to WireGuard's first stop or the
                  * rows, up to the last stop above the rows */
    pos = delta > 0 ? (nwg || !vv->nrows ? 0 : ns) : ns - 1;
  } else {
    pos += delta;
    pos = pos < 0 ? 0 : pos >= total ? total - 1 : pos;
  }
  vv->cur = pos < ns ? stops[pos] : pos - ns;
  show(vv, vv->cur, 0);
}

/* the row's parent (a server's city or country, a city's country) */
static int parent(const CTUI_WM_VPNVIEW *vv, int r) {
  int d = depth(&vv->rows[r]);
  for (int p = r - 1; p >= 0; p--) {
    if (depth(&vv->rows[p]) < d) {
      return p;
    }
  }
  return -1;
}

/* the search's last character taken back (a whole UTF-8 sequence) */
static void unsearch(CTUI_WM_VPNVIEW *vv) {
  size_t n = strlen(vv->query);
  while (n > 0 && ((unsigned char)vv->query[n - 1] & 0xc0) == 0x80) {
    n--;
  }
  vv->query[n ? n - 1 : 0] = '\0';
}

static int key_char(CTUI_WM_VPNVIEW *vv, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->ch == 0x7f || kp->ch == 0x08) {
    if (!vv->query[0]) {
      return 0;
    }
    unsearch(vv);
  } else if (kp->ch == 0x15) { /* ctrl+u */
    if (!vv->query[0]) {
      return 0;
    }
    vv->query[0] = '\0';
  } else if (kp->ch >= 0x20 && !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    char u[8];
    int n = ctui_utf8_encode(kp->ch, u);
    size_t len = strlen(vv->query);
    if (n <= 0 || len + (size_t)n >= sizeof vv->query) {
      return 0;
    }
    memcpy(vv->query + len, u, (size_t)n);
    vv->query[len + (size_t)n] = '\0';
  } else {
    return 0;
  }
  searched(vv);
  return 2;
}

/* the cursor to row r (clamped to the rows), shown */
static int go(CTUI_WM_VPNVIEW *vv, int r) {
  if (!vv->nrows) {
    return 0;
  }
  vv->cur = r < 0 ? 0 : r >= vv->nrows ? vv->nrows - 1 : r;
  show(vv, vv->cur, 0);
  return 2;
}

int ctui_wm_vpnview_key(CTUI_WM_VPNVIEW *vv, const CTUI_KEYPRESS_EVENT_DATA *kp,
                        char *out, size_t cap) {
  int wg = ctui_wm_vpnview_wg_key(vv, kp, out, cap);
  if (wg >= 0) {
    return wg;
  }
  int r = vv->cur;
  int on_row = r >= 0 && r < vv->nrows;
  int page = vv->list_rows > 1 ? vv->list_rows - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
  case CTUI_KEY_BACKTAB:
    move(vv, -1);
    return 2;
  case CTUI_KEY_DOWN:
  case CTUI_KEY_TAB:
    move(vv, 1);
    return 2;
  case CTUI_KEY_PGUP:
    return go(vv, (on_row ? r : 0) - page);
  case CTUI_KEY_PGDN:
    return go(vv, (on_row ? r : 0) + page);
  case CTUI_KEY_HOME:
    return go(vv, 0);
  case CTUI_KEY_END:
    return go(vv, vv->nrows - 1);
  case CTUI_KEY_RIGHT:
    if (!on_row || !vv->rows[r].openable) {
      return 0;
    }
    if (!vv->rows[r].open) {
      toggle(vv, r);
      return 2;
    }
    return go(vv, r + 1);
  case CTUI_KEY_LEFT:
    if (!on_row) {
      return 0;
    }
    if (vv->rows[r].open) {
      toggle(vv, r);
      return 2;
    }
    return parent(vv, r) >= 0 ? go(vv, parent(vv, r)) : 0;
  case CTUI_KEY_ENTER:
    if (on_row) {
      return act(vv, CTUI_WM_VPNVIEW_PICK, r, out, cap);
    }
    if (r == CTUI_WM_VPNVIEW_AT_SWITCH && vv->has_switch) {
      return act(vv, CTUI_WM_VPNVIEW_POWER, 0, out, cap);
    }
    if (r == CTUI_WM_VPNVIEW_AT_RECONNECT && vv->has_reconnect) {
      return act(vv, CTUI_WM_VPNVIEW_RECONNECT, 0, out, cap);
    }
    if (r == CTUI_WM_VPNVIEW_AT_ACTION && vv->has_action) {
      return act(vv, vv->action, 0, out, cap);
    }
    return 0;
  case CTUI_KEY_ESC:
    if (!vv->query[0]) {
      return 0;
    }
    vv->query[0] = '\0';
    searched(vv);
    return 2;
  case CTUI_KEY_CHAR:
    return key_char(vv, kp);
  default:
    return 0;
  }
}

/* --- the zone's side --- */

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_VPNVIEW *vv = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (vv->bar_col >= 0 &&
      (ctui_scrollbar_held(m) || ctui_widget_contains(self, m->row, m->col))) {
    /* the scrollbar first: a drag goes on wherever the pointer is */
    int to = ctui_scrollbar_mouse(&vv->bar, self, vv->list_row, vv->bar_col,
                                  vv->list_rows, vv->nrows, vv->list_rows,
                                  vv->first, m);
    if (to >= 0) {
      vv->first = to;
      return 1;
    }
  }
  if (!ctui_widget_contains(self, m->row, m->col) || self->h < 2) {
    return 0;
  }
  int row = m->row - self->y, col = m->col - self->x;
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int max = vv->nrows - vv->list_rows;
    int first = vv->first + (m->action == CTUI_MOUSE_SCROLL_DOWN ? WHEEL_ROWS
                                                                 : -WHEEL_ROWS);
    first = first > max ? max : first;
    first = first < 0 ? 0 : first;
    if (vv->list_row < 0 || first == vv->first) {
      return 0;
    }
    vv->first = first;
    return 1;
  }
  if (m->action == CTUI_MOUSE_MOTION) {
    return ctui_wm_vpnview_hover(vv, row, col);
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  int r = ctui_wm_vpnview_click(vv, row, col, cmd, sizeof cmd);
  if (r == 1) {
    ctui_wm_hubconn_send(&vv->conn, cmd);
  }
  return r != 0;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_VPNVIEW *vv = self->widget_data;
  if (self->h < 2) {
    return 0;
  }
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  int r = ctui_wm_vpnview_key(vv, ev->event_data, cmd, sizeof cmd);
  if (r == 1) {
    ctui_wm_hubconn_send(&vv->conn, cmd);
  }
  return r != 0;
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
  /* the popup's form follows the pointer (hover); a bar's only clicks */
  ctui_mouse_enable(self->h >= 2 ? CTUI_MOUSE_TRACK_ANY
                                 : CTUI_MOUSE_TRACK_CLICKS);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_wm_hubconn_start(&vv->conn);
}
