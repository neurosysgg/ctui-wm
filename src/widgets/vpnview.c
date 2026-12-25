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

void ctui_wm_vpnview_clear(CTUI_WM_VPNVIEW *view) {
  for (int i = 0; i < view->count; i++) {
    CTUI_WM_VPNVIEW_COUNTRY *vpnview_country = &view->countries[i];
    for (int j = 0; j < vpnview_country->city_count; j++) {
      for (int k = 0; k < vpnview_country->cities[j].relay_count; k++) {
        free(vpnview_country->cities[j].relays[k].hostname);
        free(vpnview_country->cities[j].relays[k].provider);
      }

      free(vpnview_country->cities[j].relays);
      free(vpnview_country->cities[j].name);
    }

    free(vpnview_country->cities);
    free(vpnview_country->name);
  }

  free(view->countries);
  ctui_wm_vpnview_wg_clear(view);
  free(view->country);
  free(view->city);
  free(view->hostname);
  free(view->cause);
  free(view->message);
  view->countries = NULL;
  view->country = view->city = view->hostname = view->cause = view->message =
      NULL;
  view->count = 0;
  view->nrows = 0;
  view->loaded = 0;
  view->shown[0] = view->daemon[0] = view->relay_country[0] = '\0';
  view->relay_city[0] = view->relay_host[0] = '\0';
}

void ctui_wm_vpnview_free(CTUI_WM_VPNVIEW *view) {
  ctui_wm_vpnview_clear(view);
  free(view->rows);
  view->rows = NULL;
  view->cap_rows = 0;
  ctui_drawn_under_clear(&view->under);
}

static char *dup_str(const CTUI_JSON *value) {
  return strdup(ctui_json_str(value, ""));
}

/* what the user opened or closed, by its codes: kept over a new snapshot */
typedef struct {
  char country[8], city[8];
  int open;
} KEPT;

static KEPT *kept_of(const CTUI_WM_VPNVIEW *view, int *total) {
  KEPT *kept = NULL;
  *total = 0;

  for (int i = 0; i < view->count; i++) {
    const CTUI_WM_VPNVIEW_COUNTRY *vpnview_country = &view->countries[i];
    for (int j = -1; j < vpnview_country->city_count; j++) {
      int open =
          j < 0 ? vpnview_country->open : vpnview_country->cities[j].open;
      KEPT *grown =
          open ? realloc(kept, (size_t)(*total + 1) * sizeof *kept) : NULL;

      if (!grown) {
        continue;
      }

      kept = grown;
      KEPT *kept_entry = &kept[(*total)++];

      snprintf(kept_entry->country, sizeof kept_entry->country, "%s",
               vpnview_country->code);
      snprintf(kept_entry->city, sizeof kept_entry->city, "%s",
               j < 0 ? "" : vpnview_country->cities[j].code);
      kept_entry->open = open;
    }
  }

  return kept;
}

static void kept_apply(CTUI_WM_VPNVIEW *view, const KEPT *kept, int total) {
  for (int kept_at = 0; view->countries && kept_at < total; kept_at++) {
    for (int i = 0; i < view->count; i++) {
      CTUI_WM_VPNVIEW_COUNTRY *vpnview_country = &view->countries[i];
      if (strcmp(vpnview_country->code, kept[kept_at].country) != 0) {
        continue;
      }

      if (!kept[kept_at].city[0]) {
        vpnview_country->open = kept[kept_at].open;
      }

      for (int j = 0; kept[kept_at].city[0] && j < vpnview_country->city_count;
           j++) {
        if (strcmp(vpnview_country->cities[j].code, kept[kept_at].city) == 0) {
          vpnview_country->cities[j].open = kept[kept_at].open;
        }
      }
    }
  }
}

static void load_relays(CTUI_WM_VPNVIEW_CITY *city,
                        const CTUI_JSON *relays_json) {
  if (!relays_json || relays_json->type != CTUI_JSON_ARRAY ||
      !relays_json->count) {
    return;
  }

  city->relays = calloc((size_t)relays_json->count, sizeof *city->relays);
  for (int k = 0; city->relays && k < relays_json->count; k++) {
    const CTUI_JSON *item = &relays_json->items[k];
    CTUI_WM_VPNVIEW_RELAY *relay = &city->relays[city->relay_count++];

    relay->hostname = dup_str(ctui_json_get(item, "hostname"));
    relay->provider = dup_str(ctui_json_get(item, "provider"));
    relay->owned = ctui_json_bool(ctui_json_get(item, "owned"), 0);
  }
}

static void load_countries(CTUI_WM_VPNVIEW *view,
                           const CTUI_JSON *countries_json) {
  if (!countries_json || countries_json->type != CTUI_JSON_ARRAY ||
      !countries_json->count) {
    return;
  }

  view->countries =
      calloc((size_t)countries_json->count, sizeof *view->countries);
  for (int i = 0; view->countries && i < countries_json->count; i++) {
    const CTUI_JSON *item = &countries_json->items[i];
    CTUI_WM_VPNVIEW_COUNTRY *country = &view->countries[view->count++];

    snprintf(country->code, sizeof country->code, "%s",
             ctui_json_str(ctui_json_get(item, "code"), ""));
    country->name = dup_str(ctui_json_get(item, "name"));
    const CTUI_JSON *cities_json = ctui_json_get(item, "cities");

    if (!cities_json || cities_json->type != CTUI_JSON_ARRAY ||
        !cities_json->count) {
      continue;
    }

    country->cities =
        calloc((size_t)cities_json->count, sizeof *country->cities);
    for (int city_at = 0; country->cities && city_at < cities_json->count;
         city_at++) {
      const CTUI_JSON *city_json = &cities_json->items[city_at];
      CTUI_WM_VPNVIEW_CITY *city = &country->cities[country->city_count++];

      snprintf(city->code, sizeof city->code, "%s",
               ctui_json_str(ctui_json_get(city_json, "code"), ""));
      city->name = dup_str(ctui_json_get(city_json, "name"));
      load_relays(city, ctui_json_get(city_json, "relays"));
    }
  }
}

int ctui_wm_vpnview_load(CTUI_WM_VPNVIEW *view, const CTUI_JSON *msg) {
  const CTUI_JSON *json = ctui_json_get(msg, "vpn");
  if (!json || json->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  int nkept;
  KEPT *kept = kept_of(view, &nkept);
  /* the cursor on a tunnel and a deletion asked about follow it by uuid:
   * the tunnels may come in another order */
  int at = CTUI_WM_VPNVIEW_AT_TUNNEL - view->cur;
  char *cur_uuid = view->cur <= CTUI_WM_VPNVIEW_AT_TUNNEL && at < view->ntunnels
                       ? strdup(view->tunnels[at].uuid)
                       : NULL;
  char *del_uuid = view->deleting >= 0 && view->deleting < view->ntunnels
                       ? strdup(view->tunnels[view->deleting].uuid)
                       : NULL;

  ctui_wm_vpnview_clear(view);
  view->loaded = ctui_json_bool(ctui_json_get(json, "loaded"), 0);
  snprintf(view->shown, sizeof view->shown, "%s",
           ctui_json_str(ctui_json_get(json, "shown"), "missing"));
  snprintf(view->daemon, sizeof view->daemon, "%s",
           ctui_json_str(ctui_json_get(json, "daemon"), ""));
  const CTUI_JSON *loc = ctui_json_get(json, "location");

  view->country = dup_str(ctui_json_get(loc, "country"));
  view->city = dup_str(ctui_json_get(loc, "city"));
  view->hostname = dup_str(ctui_json_get(loc, "hostname"));
  view->cause = dup_str(ctui_json_get(json, "cause"));
  view->message = dup_str(ctui_json_get(json, "message"));
  view->locked_down = ctui_json_bool(ctui_json_get(json, "locked_down"), 0);
  const CTUI_JSON *relay = ctui_json_get(json, "relay");

  snprintf(view->relay_country, sizeof view->relay_country, "%s",
           ctui_json_str(ctui_json_get(relay, "country"), ""));
  snprintf(view->relay_city, sizeof view->relay_city, "%s",
           ctui_json_str(ctui_json_get(relay, "city"), ""));
  snprintf(view->relay_host, sizeof view->relay_host, "%s",
           ctui_json_str(ctui_json_get(relay, "hostname"), ""));
  load_countries(view, ctui_json_get(json, "countries"));
  ctui_wm_vpnview_wg_load(view, ctui_json_get(json, "wireguard"));
  view->deleting = -1;

  if (cur_uuid) {
    view->cur = CTUI_WM_VPNVIEW_AT_NONE;
  }

  for (int i = 0; i < view->ntunnels; i++) {
    if (cur_uuid && strcmp(view->tunnels[i].uuid, cur_uuid) == 0) {
      view->cur = CTUI_WM_VPNVIEW_AT_TUNNEL - i;
    }

    if (del_uuid && strcmp(view->tunnels[i].uuid, del_uuid) == 0) {
      view->deleting = i;
    }
  }

  if (view->cur <= CTUI_WM_VPNVIEW_AT_TUNNEL &&
      CTUI_WM_VPNVIEW_AT_TUNNEL - view->cur >= view->ntunnels) {
    view->cur = CTUI_WM_VPNVIEW_AT_NONE;
  }

  free(cur_uuid);
  free(del_uuid);
  kept_apply(view, kept, nkept);
  free(kept);
  ctui_wm_vpnview_rows(view);

  if (view->cur >= view->nrows) {
    view->cur = view->nrows ? view->nrows - 1 : CTUI_WM_VPNVIEW_AT_NONE;
  }

  return 1;
}

/* --- the cards' rows: what's open, what the search finds --- */

/* `query` in `text`, ignoring ASCII case ("" is in everything) */
static int has(const char *text, const char *query) {
  size_t len = strlen(query);
  for (; *text; text++) {
    size_t i = 0;
    while (i < len && text[i] &&
           (text[i] == query[i] ||
            ((text[i] | 0x20) == (query[i] | 0x20) && (text[i] | 0x20) >= 'a' &&
             (text[i] | 0x20) <= 'z'))) {
      i++;
    }

    if (i == len) {
      return 1;
    }
  }

  return len == 0;
}

static int matches(const CTUI_WM_VPNVIEW *view, const char *name,
                   const char *code) {
  return view->query[0] && (has(name, view->query) || has(code, view->query));
}

static void push(CTUI_WM_VPNVIEW *view, CTUI_WM_VPNVIEW_ROW row) {
  if (view->nrows == view->cap_rows) {
    int cap = view->cap_rows ? view->cap_rows * 2 : 64;
    CTUI_WM_VPNVIEW_ROW *vpnview_row =
        realloc(view->rows, (size_t)cap * sizeof *vpnview_row);

    if (!vpnview_row) {
      return;
    }

    view->rows = vpnview_row;
    view->cap_rows = cap;
  }

  view->rows[view->nrows++] = row;
}

/* a city's servers: all of them, or (all 0) those the search finds */
static void push_relays(CTUI_WM_VPNVIEW *view, int country, int city, int all) {
  const CTUI_WM_VPNVIEW_CITY *vpnview_city =
      &view->countries[country].cities[city];
  for (int k = 0; k < vpnview_city->relay_count; k++) {
    if (all || has(vpnview_city->relays[k].hostname, view->query)) {
      push(view, (CTUI_WM_VPNVIEW_ROW){CTUI_WM_VPNVIEW_ROW_RELAY, country, city,
                                       k, 0, 0});
    }
  }
}

static int relay_hits(const CTUI_WM_VPNVIEW *view,
                      const CTUI_WM_VPNVIEW_CITY *city) {
  for (int k = 0; view->query[0] && k < city->relay_count; k++) {
    if (has(city->relays[k].hostname, view->query)) {
      return 1;
    }
  }

  return 0;
}

/* opened by the user, or (0: as the search says) for a match below it */
static int shown_open(int open, int found_below) {
  return open == 1 || (open == 0 && found_below);
}

static void push_country(CTUI_WM_VPNVIEW *view, int i) {
  const CTUI_WM_VPNVIEW_COUNTRY *country = &view->countries[i];
  int has_query = view->query[0] != '\0';
  int is_match = matches(view, country->name, country->code);
  int lone = country->city_count == 1;
  /* what the search finds below it: cities, servers */
  int below = 0;

  for (int j = 0; has_query && j < country->city_count; j++) {
    below = below ||
            matches(view, country->cities[j].name, country->cities[j].code) ||
            relay_hits(view, &country->cities[j]);
  }

  if (has_query && !is_match && !below) {
    return;
  }

  int openable =
      lone ? country->cities[0].relay_count > 0 : country->city_count > 0;
  int open = openable && shown_open(country->open, !is_match && below);

  push(view, (CTUI_WM_VPNVIEW_ROW){CTUI_WM_VPNVIEW_ROW_COUNTRY, i, -1, -1, open,
                                   openable});
  if (!open) {
    return;
  }

  if (lone) {
    /* one city: its servers under the country, no city row between */
    push_relays(
        view, i, 0,
        !has_query || is_match ||
            matches(view, country->cities[0].name, country->cities[0].code));
    return;
  }

  for (int j = 0; j < country->city_count; j++) {
    const CTUI_WM_VPNVIEW_CITY *city = &country->cities[j];
    int tm = matches(view, city->name, city->code);
    int hit_count = relay_hits(view, city);

    if (has_query && !is_match && !tm && !hit_count) {
      continue;
    }

    int topen = city->relay_count > 0 &&
                shown_open(city->open, !is_match && !tm && hit_count);
    push(view, (CTUI_WM_VPNVIEW_ROW){CTUI_WM_VPNVIEW_ROW_CITY, i, j, -1, topen,
                                     city->relay_count > 0});

    if (topen) {
      push_relays(view, i, j, !has_query || is_match || tm);
    }
  }
}

void ctui_wm_vpnview_rows(CTUI_WM_VPNVIEW *view) {
  view->nrows = 0;
  if (!view->query[0] || has("Any country", view->query)) {
    push(view,
         (CTUI_WM_VPNVIEW_ROW){CTUI_WM_VPNVIEW_ROW_ANY, -1, -1, -1, 0, 0});
  }

  for (int i = 0; i < view->count; i++) {
    push_country(view, i);
  }
}

/* a row's level: "Any country" and countries 0, cities 1, servers 2 (a
 * lone city's too) */
static int depth(const CTUI_WM_VPNVIEW_ROW *row) {
  return row->kind == CTUI_WM_VPNVIEW_ROW_RELAY  ? 2
         : row->kind == CTUI_WM_VPNVIEW_ROW_CITY ? 1
                                                 : 0;
}

/* the rows of `row_at` and what's open under it */
static int subtree(const CTUI_WM_VPNVIEW *view, int row_at) {
  int count = 1;
  while (row_at + count < view->nrows &&
         depth(&view->rows[row_at + count]) > depth(&view->rows[row_at])) {
    count++;
  }

  return count;
}

/* --- the state --- */

static int is(const CTUI_WM_VPNVIEW *view, const char *state) {
  return strcmp(view->shown, state) == 0;
}

/* the daemon is down or going: nothing but on */
static int daemon_down(const CTUI_WM_VPNVIEW *view) {
  return is(view, "missing") || is(view, "off") || is(view, "stopping");
}

/* a tunnel is up or on its way: disconnect and reconnect apply */
static int tunnel_up(const CTUI_WM_VPNVIEW *view) {
  return is(view, "connected") || is(view, "connecting") || is(view, "error");
}

/* the colour of the state */
static unsigned char tone(const CTUI_WM_VPNVIEW *view) {
  if (is(view, "connected")) {
    return view->good_fg;
  }

  if (is(view, "error")) {
    return view->bad_fg;
  }

  if (is(view, "connecting") || is(view, "disconnecting") ||
      is(view, "starting") || is(view, "stopping") || is(view, "waiting")) {
    return view->warn_fg;
  }

  return daemon_down(view) ? view->dim_fg : view->fg;
}

/* the shield: greyed with the daemon down, filled with a tunnel */
static int shield(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                  const CTUI_WM_VPNVIEW *view) {
  return ctui_drawn_picto(self, comp, row, col, CTUI_LOOK_PICTO_SHIELD,
                          is(view, "connected"), 1, daemon_down(view),
                          GLYPH_SHIELD, self->w - col, tone(view), view->bg);
}

/* the state in words, for the bar and the popup's state line */
static const char *state_word(const CTUI_WM_VPNVIEW *view) {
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
    if (is(view, words[i].shown)) {
      return words[i].word;
    }
  }

  return view->shown;
}

void ctui_wm_vpnview_hit(CTUI_WM_VPNVIEW *view, int row, int col0, int col1,
                         CTUI_WM_VPNVIEW_WHAT what, int item, int at) {
  if (view->hit_count < CTUI_WM_VPNVIEW_MAX_HITS && col1 > col0) {
    view->hits[view->hit_count++] = (CTUI_WM_VPNVIEW_HIT){.row = row,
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
                       CTUI_WM_VPNVIEW *view) {
  int mullvad = view->shown[0] && !is(view, "missing");
  int up = is(view, "connected");
  int wg_up = ctui_wm_vpnview_wg_count(view, "connected");
  int wg_busy = ctui_wm_vpnview_wg_count(view, "connecting") +
                ctui_wm_vpnview_wg_count(view, "disconnecting");
  /* the shield: filled with any tunnel, greyed with nothing that can be */
  unsigned char fg = up || wg_up ? view->good_fg
                     : wg_busy   ? view->warn_fg
                     : mullvad   ? tone(view)
                                 : view->dim_fg;
  int greyed = (!mullvad || daemon_down(view)) && !view->ntunnels;
  int col =
      ctui_drawn_picto(self, comp, 0, 0, CTUI_LOOK_PICTO_SHIELD, up || wg_up, 1,
                       greyed, GLYPH_SHIELD, self->w, fg, view->bg) +
      1;
  char what[160] = "";

  if (up) {
    snprintf(what, sizeof what, "%s",
             view->city[0] ? view->city : view->country);
  }

  for (int i = 0; i < view->ntunnels; i++) {
    if (strcmp(view->tunnels[i].state, "connected") == 0) {
      size_t len = strlen(what);
      snprintf(what + len, sizeof what - len, "%s%s", len ? " + " : "",
               view->tunnels[i].name);
    }
  }

  if (!what[0]) {
    snprintf(what, sizeof what, "%s",
             mullvad && !daemon_down(view) ? state_word(view)
             : wg_busy                     ? "connecting\xe2\x80\xa6"
             : mullvad                     ? state_word(view)
             : view->ntunnels              ? "disconnected"
                                           : view->empty);
  }

  ctui_widget_puts_cut(self, comp, 0, col, what, self->w - col,
                       up || wg_up ? view->fg
                       : mullvad   ? tone(view)
                                   : view->dim_fg,
                       view->bg);
}

/* the cards' edges sit in the outer columns, in a look: the text a column
 * in from each side */
int ctui_wm_vpnview_inset(const CTUI_WIDGET *self) {
  return ctui_drawn_on() && self->w > 2;
}

/* a card over cols x rows cells from (row, 0), in a look: raised, the
 * look's face inside (else nothing) */
void ctui_wm_vpnview_card(CTUI_WIDGET *self, CTUI_WM_VPNVIEW *view, int row,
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
  ctui_drawn_under_z(&view->under, self, row, 0, &box, cols, rows,
                     CTUI_DRAWN_UNDER_Z - 1);
}

/* the cursor on cols cells of row from col: the look's accent bar (its
 * text colour returned), else the cells filled in sel_bg (NULL) */
const unsigned char *ctui_wm_vpnview_cursor(CTUI_WIDGET *self,
                                            CTUI_COMPOSITOR *comp,
                                            CTUI_WM_VPNVIEW *view, int row,
                                            int col, int cols) {
  const unsigned char *rgb =
      ctui_wm_look_accent_bar(&view->under, self, row, col, cols);
  for (int c = col; !rgb && c < col + cols; c++) {
    ctui_widget_putc(self, comp, row, c, ' ', view->sel_fg, view->sel_bg);
  }

  return rgb;
}

/* text on the cursor (sel: rgb over the accent bar, else in sel_fg on
 * sel_bg), or as it is */
int ctui_wm_vpnview_put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        const CTUI_WM_VPNVIEW *view, int row, int col,
                        const char *text, int width, unsigned char fg, int sel,
                        const unsigned char *rgb) {
  if (sel && !rgb) {
    return ctui_widget_puts_cut(self, comp, row, col, text, width, view->sel_fg,
                                view->sel_bg);
  }

  return ctui_wm_look_puts_cut(self, comp, row, col, text, width, fg, view->bg,
                               sel ? rgb : NULL);
}

/* a row's end mark (✕ ↻ ▾) ending at right: a chip in a look (raised
 * under the cursor), else the text in its last column (a hit over both) */
void ctui_wm_vpnview_chip(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          const CTUI_WM_VPNVIEW *view, int row, int right,
                          CTUI_LOOK_GLYPH glyph, const char *text,
                          unsigned char fg, int sel) {
  if (!ctui_drawn_chip(self, comp, row, right - CTUI_DRAWN_PICTO_COLS, glyph,
                       sel ? CTUI_LOOK_CTL_HOVER : 0, NULL,
                       CTUI_DRAWN_PICTO_COLS, fg, view->bg)) {
    ctui_wm_vpnview_put(self, comp, view, row, right - 1, text, 1, fg, sel,
                        NULL);
  }
}

/* Mullvad [on]  off disconnects first                 ↻
 * (the switch is the daemon's alone: WireGuard's tunnels don't need it) */
static void render_header(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VPNVIEW *view, int row, int in) {
  int right = self->w - in;
  int sel = view->cur == CTUI_WM_VPNVIEW_AT_SWITCH;
  view->has_switch = 1;
  /* the switch's cursor on its label: a toggle draws none */
  const unsigned char *rgb =
      sel ? ctui_wm_vpnview_cursor(self, comp, view, row, in,
                                   right - in < 7 ? right - in : 7)
          : NULL;
  int col = in +
            ctui_wm_vpnview_put(self, comp, view, row, in, "Mullvad",
                                right - in, view->fg, sel, rgb) +
            1;
  int on = !daemon_down(view);
  CTUI_LOOK_CONTROL toggle = {.kind = CTUI_LOOK_CTL_TOGGLE,
                              .flags = on ? CTUI_LOOK_CTL_CHECKED : 0};
  int w = ctui_drawn_or_text(
      self, comp, row, col, &toggle, CTUI_DRAWN_TOGGLE_COLS, on ? "on" : "off",
      right - col, on ? view->good_fg : view->dim_fg, view->bg);

  ctui_wm_vpnview_hit(view, row, in, col + w, CTUI_WM_VPNVIEW_POWER, 0,
                      CTUI_WM_VPNVIEW_AT_SWITCH);
  col += w + 1;
  /* ↻ at the end reconnects, the way network's scans */
  int end = right;

  if (tunnel_up(view) && right >= col + 3) {
    ctui_wm_vpnview_chip(self, comp, view, row, right, CTUI_LOOK_GLYPH_REFRESH,
                         GLYPH_RECONNECT, view->fg,
                         view->cur == CTUI_WM_VPNVIEW_AT_RECONNECT);
    ctui_wm_vpnview_hit(view, row, right - 2, right, CTUI_WM_VPNVIEW_RECONNECT,
                        0, CTUI_WM_VPNVIEW_AT_RECONNECT);
    view->has_reconnect = 1;
    end -= 3;
  }

  /* what off does from here, said before it's clicked */
  const char *note = view->locked_down && on ? "lockdown: stays on"
                     : tunnel_up(view)       ? "off disconnects first"
                                             : "";
  ctui_widget_puts_cut(self, comp, row, col, note, end - col, view->dim_fg,
                       view->bg);
}

/* a button ending at end: raised in a look (its dotted focus under the
 * cursor), else in brackets; the columns it took (0: no room) */
int ctui_wm_vpnview_button(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                           CTUI_WM_VPNVIEW *view, int row, int end,
                           const char *label, int sel) {
  int box_w = ctui_utf8_width(label) + 2;
  int at = end - box_w;

  if (at < 3 + 8) {
    return 0;
  }

  if (ctui_wm_look_button(&view->under, self, row, at, box_w,
                          sel ? CTUI_LOOK_CTL_FOCUSED : 0)) {
    ctui_widget_puts_cut(self, comp, row, at + 1, label, box_w - 2, view->fg,
                         view->bg);
  }

  else {
    char text[64];
    snprintf(text, sizeof text, "[%s]", label);
    ctui_wm_vpnview_put(self, comp, view, row, at, text, box_w, view->fg, sel,
                        NULL);
  }

  return box_w;
}

/* Mullvad's row's one action as a button ending at end */
static int button(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  CTUI_WM_VPNVIEW *view, int row, int end, const char *label,
                  CTUI_WM_VPNVIEW_WHAT what) {
  int box_w = ctui_wm_vpnview_button(self, comp, view, row, end, label,
                                     view->cur == CTUI_WM_VPNVIEW_AT_ACTION);
  if (box_w) {
    ctui_wm_vpnview_hit(view, row, end - box_w, end, what, 0,
                        CTUI_WM_VPNVIEW_AT_ACTION);
    view->has_action = 1;
    view->action = what;
  }

  return box_w;
}

/* 🛡  Zurich, Switzerland                ✕   (connected)
 * 🛡  disconnected               [Connect]   (a button connects) */
static int render_state(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        CTUI_WM_VPNVIEW *view, int row, int in) {
  int right = self->w - in;
  shield(self, comp, row, in, view);
  int end = right;

  if (tunnel_up(view)) {
    /* ✕ (… while connecting) drops the tunnel, as network's does */
    int busy = is(view, "connecting");
    ctui_wm_vpnview_chip(self, comp, view, row, right,
                         busy ? CTUI_LOOK_GLYPH_BUSY : CTUI_LOOK_GLYPH_CLOSE,
                         busy ? GLYPH_BUSY : GLYPH_DISCONNECT,
                         busy ? view->warn_fg : view->fg,
                         view->cur == CTUI_WM_VPNVIEW_AT_ACTION);
    ctui_wm_vpnview_hit(view, row, right - 2, right, CTUI_WM_VPNVIEW_DISCONNECT,
                        0, CTUI_WM_VPNVIEW_AT_ACTION);
    view->has_action = 1;
    view->action = CTUI_WM_VPNVIEW_DISCONNECT;
    end -= 3;
  }

  else if (is(view, "off")) {
    end -= button(self, comp, view, row, end, "Turn on", CTUI_WM_VPNVIEW_POWER);
  }

  else if (is(view, "disconnected") || is(view, "starting") ||
           is(view, "waiting")) {
    end -=
        button(self, comp, view, row, end, "Connect", CTUI_WM_VPNVIEW_CONNECT);
  }

  char what[160];
  if (is(view, "connected") && (view->city[0] || view->country[0])) {
    snprintf(what, sizeof what, "%s%s%s", view->city,
             view->city[0] && view->country[0] ? ", " : "", view->country);
  }

  else if (is(view, "error") && view->cause[0]) {
    snprintf(what, sizeof what, "error: %s", view->cause);
  }

  else {
    snprintf(what, sizeof what, "%s", state_word(view));
  }

  ctui_widget_puts_cut(self, comp, row, in + 3, what, end - 1 - (in + 3),
                       tone(view), view->bg);
  row++;

  /* the relay under it, dimmed */
  if (view->hostname[0] && (is(view, "connected") || is(view, "connecting")) &&
      row < self->h) {
    ctui_widget_puts_cut(self, comp, row++, in + 3, view->hostname,
                         right - (in + 3), view->dim_fg, view->bg);
  }

  return row;
}

/* the search: a sunken field in a look, ✕ at its end clearing it */
static void render_search(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          CTUI_WM_VPNVIEW *view, int row, int in) {
  int right = self->w - in;
  view->search_row = row;
  ctui_wm_look_field(&view->under, self, row, in, right - in);
  int end = right;

  if (view->query[0] && right - in > 8) {
    ctui_wm_vpnview_chip(self, comp, view, row, right, CTUI_LOOK_GLYPH_CLOSE,
                         GLYPH_DISCONNECT, view->dim_fg, 0);
    ctui_wm_vpnview_hit(view, row, right - 2, right, CTUI_WM_VPNVIEW_CLEAR, 0,
                        CTUI_WM_VPNVIEW_AT_NONE);
    end -= 3;
  }

  int col = in + 1;
  if (!view->query[0]) {
    ctui_widget_puts_cut(self, comp, row, col, "Search countries, servers",
                         end - col, view->dim_fg, view->bg);
    return;
  }

  col += ctui_widget_puts_cut(self, comp, row, col, view->query, end - col,
                              view->fg, view->bg);
  ctui_widget_puts_cut(self, comp, row, col, GLYPH_CARET, end - col, view->fg,
                       view->bg);
}

/* the constraint is the row's place, or below it */
static int on_path(const CTUI_WM_VPNVIEW *view,
                   const CTUI_WM_VPNVIEW_ROW *row) {
  const char *want = view->relay_country[0] ? view->relay_country : "any";
  if (row->kind == CTUI_WM_VPNVIEW_ROW_ANY) {
    return strcmp(want, "any") == 0;
  }

  const CTUI_WM_VPNVIEW_COUNTRY *vpnview_country =
      &view->countries[row->country];
  if (strcmp(want, vpnview_country->code) != 0) {
    return 0;
  }

  if (row->kind == CTUI_WM_VPNVIEW_ROW_CITY) {
    return strcmp(view->relay_city, vpnview_country->cities[row->city].code) ==
           0;
  }

  if (row->kind == CTUI_WM_VPNVIEW_ROW_RELAY) {
    return strcmp(view->relay_host, vpnview_country->cities[row->city]
                                        .relays[row->relay]
                                        .hostname) == 0;
  }

  return 1;
}

/* the dot: on the deepest row shown on the constraint's path */
static int dotted(const CTUI_WM_VPNVIEW *view, int row_at) {
  if (!on_path(view, &view->rows[row_at])) {
    return 0;
  }

  int count = subtree(view, row_at);
  for (int i = row_at + 1; i < row_at + count; i++) {
    if (on_path(view, &view->rows[i])) {
      return 0;
    }
  }

  return 1;
}

/* ●  Switzerland                       ▾
 *      Zurich                          ▸
 *        ch-zrh-wg-001     Mullvad-owned */
static void render_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_WM_VPNVIEW *view, int row_at, int row, int in,
                       int right) {
  const CTUI_WM_VPNVIEW_ROW *vpnview_row = &view->rows[row_at];
  const CTUI_WM_VPNVIEW_COUNTRY *vpnview_country =
      vpnview_row->country >= 0 ? &view->countries[vpnview_row->country] : NULL;
  int sel = view->cur == row_at;
  const unsigned char *rgb =
      sel ? ctui_wm_vpnview_cursor(self, comp, view, row, in, right - in)
          : NULL;
  int end = right;

  if (vpnview_row->openable && right - in > 8) {
    ctui_wm_vpnview_chip(
        self, comp, view, row, right,
        vpnview_row->open ? CTUI_LOOK_GLYPH_DOWN : CTUI_LOOK_GLYPH_PLAY,
        vpnview_row->open ? GLYPH_OPEN : GLYPH_CLOSED, view->dim_fg, 0);
    ctui_wm_vpnview_hit(view, row, right - 2, right, CTUI_WM_VPNVIEW_OPEN,
                        row_at, row_at);
    end -= 3;
  }

  const char *name;
  int indent = 3;
  unsigned char fg = view->fg;

  if (!vpnview_country) {
    name = "Any country";
  }

  else if (vpnview_row->kind == CTUI_WM_VPNVIEW_ROW_COUNTRY) {
    name = vpnview_country->name;
  }

  else if (vpnview_row->kind == CTUI_WM_VPNVIEW_ROW_CITY) {
    name = vpnview_country->cities[vpnview_row->city].name;
    indent = 5;
  }

  else {
    const CTUI_WM_VPNVIEW_RELAY *vpnview_relay =
        &vpnview_country->cities[vpnview_row->city].relays[vpnview_row->relay];
    name = vpnview_relay->hostname;
    indent = vpnview_country->city_count == 1 ? 5 : 7;
    fg = view->dim_fg;
    /* who hosts it, at the end where there's room */
    const char *by =
        vpnview_relay->owned ? "Mullvad-owned" : vpnview_relay->provider;
    int width = ctui_utf8_width(by);

    if (width && end - width - 1 > in + indent + ctui_utf8_width(name)) {
      ctui_wm_vpnview_put(self, comp, view, row, end - width, by, width,
                          view->dim_fg, sel, rgb);
      end -= width + 1;
    }
  }

  if (dotted(view, row_at)) {
    ctui_drawn_picto(self, comp, row, in, CTUI_LOOK_PICTO_DOT, 1, 1, 0,
                     GLYPH_PICKED, 2, view->good_fg, view->bg);
  }

  ctui_wm_vpnview_put(
      self, comp, view, row, in + indent, name, end - (in + indent),
      on_path(view, vpnview_row) ? view->good_fg : fg, sel, rgb);
  ctui_wm_vpnview_hit(view, row, in, end, CTUI_WM_VPNVIEW_PICK, row_at, row_at);
}

/* the rows from `row_at` to its card's end: a country (or "Any country") with
 * what's open under it, or the rest of the one `row_at` is in */
static int card_rows(const CTUI_WM_VPNVIEW *view, int row_at) {
  int count = 1;
  while (row_at + count < view->nrows &&
         depth(&view->rows[row_at + count]) > 0) {
    count++;
  }

  return count;
}

static void render_cards(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                         CTUI_WM_VPNVIEW *view, int row, int end, int in) {
  if (row >= end) {
    return;
  }

  if (!view->nrows) {
    if (view->query[0]) {
      ctui_widget_puts_cut(self, comp, row, in + 3, "nothing found",
                           self->w - in - 3, view->dim_fg, view->bg);
    }

    return;
  }

  view->list_row = row;
  view->list_rows = end - row;
  int max_first =
      view->nrows > view->list_rows ? view->nrows - view->list_rows : 0;
  view->first = view->first < 0           ? 0
                : view->first > max_first ? max_first
                                          : view->first;
  /* the cards a column narrower beside a scrollbar */
  int cols = self->w;

  if (view->nrows > view->list_rows && self->w > 12) {
    view->bar_col = --cols;
  }

  int right = cols - in;
  for (int r = view->first, card_end = row; r < view->nrows && row < end;
       r++, row++) {
    /* a card begins on its first row shown */
    if (row >= card_end) {
      int left = card_rows(view, r);
      card_end = row + left;
      ctui_wm_vpnview_card(self, view, row, left < end - row ? left : end - row,
                           cols);
    }

    render_row(self, comp, view, r, row, in, right);
  }

  if (view->bar_col >= 0) {
    ctui_wm_look_scrollbar(self, comp, view->list_row, view->bar_col,
                           view->list_rows, view->nrows, view->first, view->fg,
                           view->dim_fg, view->bg);
  }
}

static void render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   CTUI_WM_VPNVIEW *view) {
  view->hit_count = 0;
  view->list_row = view->bar_col = view->search_row = -1;
  view->has_switch = view->has_reconnect = view->has_action = view->has_import =
      0;

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  int mullvad = view->shown[0] && !is(view, "missing");
  if (!mullvad && !view->wg_loaded) {
    ctui_widget_puts_cut(self, comp, 0, 0, view->empty, self->w, view->dim_fg,
                         view->bg);
    return;
  }

  if (self->h < 2) {
    render_bar(self, comp, view);
    return;
  }

  int in = ctui_wm_vpnview_inset(self);
  /* the last row is a message's while there is one: WireGuard's (its
   * failure, a full tunnel inside Mullvad's), else Mullvad's */
  char buf[200];
  const char *note =
      ctui_wm_vpnview_wg_note(view, is(view, "connected"), buf, sizeof buf);
  const char *message = note[0] ? note : mullvad ? view->message : "";
  int end = self->h - (message[0] ? 1 : 0);
  int row = 0;

  /* WireGuard's card first: NM's tunnels, whatever Mullvad's state */
  if (view->wg_loaded) {
    row = ctui_wm_vpnview_wg_render(self, comp, view, row, in);
    /* a row between it and Mullvad's where there's room */
    row += mullvad && self->h >= 12;
  }

  if (mullvad && row + 1 < end) {
    int top = row;
    render_header(self, comp, view, row, in);
    row = render_state(self, comp, view, row + 1, in);
    ctui_wm_vpnview_card(self, view, top, row - top, self->w);
    /* a row between the state's card and the places' where there's room */
    row += self->h >= 8;

    if (!daemon_down(view) && row < end) {
      render_search(self, comp, view, row, in);
      render_cards(self, comp, view, row + 1, end, in);
    }
  }

  if (message[0]) {
    ctui_widget_puts_cut(self, comp, self->h - 1, 0, message, self->w,
                         view->warn_fg, view->bg);
  }
}

void ctui_wm_vpnview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_VPNVIEW *view = self->widget_data;
  ctui_drawn_under_begin(&view->under);
  render(self, comp, view);
  ctui_drawn_under_end(&view->under);
}

/* --- what clicks and keys do --- */

/* row `row_at` shown, scrolled the least it takes; with all, as much of what's
 * open under it as fits too */
static void show(CTUI_WM_VPNVIEW *view, int row_at, int all) {
  if (row_at < 0 || view->list_rows <= 0) {
    return;
  }

  int count = all ? subtree(view, row_at) : 1;
  if (row_at + count > view->first + view->list_rows) {
    view->first = row_at + count - view->list_rows;
  }

  if (view->first > row_at) {
    view->first = row_at;
  }
}

/* the row of kind at (country, city), -1 if none shows */
static int row_of(const CTUI_WM_VPNVIEW *view, CTUI_WM_VPNVIEW_ROW_KIND kind,
                  int country, int city) {
  for (int r = 0; r < view->nrows; r++) {
    const CTUI_WM_VPNVIEW_ROW *row = &view->rows[r];
    if (row->kind == kind && row->country == country && row->city == city) {
      return r;
    }
  }

  return -1;
}

/* row `row_at` opened (its siblings closed: one open at a time) or closed; the
 * cursor and the view follow it */
static void toggle(CTUI_WM_VPNVIEW *view, int row_at) {
  CTUI_WM_VPNVIEW_ROW row = view->rows[row_at];
  CTUI_WM_VPNVIEW_COUNTRY *vpnview_country = &view->countries[row.country];

  if (row.kind == CTUI_WM_VPNVIEW_ROW_COUNTRY) {
    for (int i = 0; !row.open && i < view->count; i++) {
      if (view->countries[i].open == 1) {
        view->countries[i].open = 0;
      }
    }

    vpnview_country->open = row.open ? -1 : 1;
  }

  else {
    for (int j = 0; !row.open && j < vpnview_country->city_count; j++) {
      if (vpnview_country->cities[j].open == 1) {
        vpnview_country->cities[j].open = 0;
      }
    }

    vpnview_country->cities[row.city].open = row.open ? -1 : 1;
  }

  ctui_wm_vpnview_rows(view);
  int now = row_of(view, row.kind, row.country, row.city);

  if (view->cur >= 0) {
    view->cur = now;
  }

  show(view, now, !row.open);
}

/* the search changed: the cards from the top, the cursor on the first */
static void searched(CTUI_WM_VPNVIEW *view) {
  for (int i = 0; i < view->count; i++) {
    CTUI_WM_VPNVIEW_COUNTRY *country = &view->countries[i];
    country->open = 0;

    for (int j = 0; j < country->city_count; j++) {
      country->cities[j].open = 0;
    }
  }

  ctui_wm_vpnview_rows(view);
  view->first = 0;
  view->cur = view->query[0] && view->nrows ? 0 : CTUI_WM_VPNVIEW_AT_NONE;
}

/* the hub command picking row `row_at`'s place */
static int pick(const CTUI_WM_VPNVIEW *view, int row_at, char *out,
                size_t cap) {
  const CTUI_WM_VPNVIEW_ROW *row = &view->rows[row_at];
  const CTUI_WM_VPNVIEW_COUNTRY *vpnview_country =
      row->country >= 0 ? &view->countries[row->country] : NULL;
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf,
                  "{\"cmd\":\"vpn\",\"action\":\"location\",\"country\":");
  ctui_json_quote(&buf, vpnview_country ? vpnview_country->code : "any");

  if (vpnview_country && row->city >= 0) {
    ctui_buf_printf(&buf, ",\"city\":");
    ctui_json_quote(&buf, vpnview_country->cities[row->city].code);
  }

  if (vpnview_country && row->kind == CTUI_WM_VPNVIEW_ROW_RELAY) {
    ctui_buf_printf(&buf, ",\"hostname\":");
    ctui_json_quote(
        &buf, vpnview_country->cities[row->city].relays[row->relay].hostname);
  }

  ctui_buf_add(&buf, "}", 1);
  return ctui_buf_move(&buf, out, cap);
}

/* what (with item) does: 1 and a command in out, 2 the view changed */
static int act(CTUI_WM_VPNVIEW *view, CTUI_WM_VPNVIEW_WHAT what, int item,
               char *out, size_t cap) {
  const char *action = NULL;
  switch (what) {
  case CTUI_WM_VPNVIEW_POWER:
    action = daemon_down(view) ? "on" : "off";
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
    toggle(view, item);
    return 2;
  case CTUI_WM_VPNVIEW_CLEAR:
    view->query[0] = '\0';
    searched(view);
    return 2;
  case CTUI_WM_VPNVIEW_PICK:
    return pick(view, item, out, cap);
  case CTUI_WM_VPNVIEW_WG_UP:
  case CTUI_WM_VPNVIEW_WG_DOWN:
  case CTUI_WM_VPNVIEW_WG_DELETE:
  case CTUI_WM_VPNVIEW_WG_IMPORT:
    return ctui_wm_vpnview_wg_act(view, what, item, out, cap);
  }

  snprintf(out, cap, "{\"cmd\":\"vpn\",\"action\":\"%s\"}", action);
  return 1;
}

static const CTUI_WM_VPNVIEW_HIT *hit_at(const CTUI_WM_VPNVIEW *view, int row,
                                         int col) {
  for (int h = 0; h < view->hit_count; h++) {
    const CTUI_WM_VPNVIEW_HIT *hit = &view->hits[h];
    if (row == hit->row && col >= hit->col0 && col < hit->col1) {
      return hit;
    }
  }

  return NULL;
}

int ctui_wm_vpnview_click(CTUI_WM_VPNVIEW *view, int row, int col, char *out,
                          size_t cap) {
  const CTUI_WM_VPNVIEW_HIT *hit = hit_at(view, row, col);
  if (!hit) {
    return 0;
  }

  if (hit->at != CTUI_WM_VPNVIEW_AT_NONE) {
    view->cur = hit->at;
  }

  return act(view, hit->what, hit->item, out, cap);
}

int ctui_wm_vpnview_hover(CTUI_WM_VPNVIEW *view, int row, int col) {
  const CTUI_WM_VPNVIEW_HIT *hit = hit_at(view, row, col);
  if (hit) {
    ctui_pointer_shape("pointer");
  }

  else if (row == view->search_row) {
    ctui_pointer_shape("text"); /* typing goes there */
  }

  if (!hit || hit->at == CTUI_WM_VPNVIEW_AT_NONE || hit->at == view->cur) {
    return 0;
  }

  view->cur = hit->at;
  return 1;
}

/* the cursor delta stops on: WireGuard's ＋ and tunnels, the switch, ↻,
 * the state's action (as the last render showed them), then the rows */
static void move(CTUI_WM_VPNVIEW *view, int delta) {
  int stops[3 + 64];
  int nwg = ctui_wm_vpnview_wg_stops(view, stops, 64);
  int ns = nwg;

  if (view->has_switch) {
    stops[ns++] = CTUI_WM_VPNVIEW_AT_SWITCH;
  }

  if (view->has_reconnect) {
    stops[ns++] = CTUI_WM_VPNVIEW_AT_RECONNECT;
  }

  if (view->has_action) {
    stops[ns++] = CTUI_WM_VPNVIEW_AT_ACTION;
  }

  int total = ns + view->nrows;
  int pos = -1;

  for (int i = 0; i < ns; i++) {
    pos = stops[i] == view->cur ? i : pos;
  }

  if (view->cur >= 0) {
    pos = ns + view->cur;
  }

  if (pos < 0) {
    /* from nowhere: down to WireGuard's first stop or the
     * rows, up to the last stop above the rows */
    pos = delta > 0 ? (nwg || !view->nrows ? 0 : ns) : ns - 1;
  }

  else {
    pos += delta;
    pos = pos < 0 ? 0 : pos >= total ? total - 1 : pos;
  }

  view->cur = pos < ns ? stops[pos] : pos - ns;
  show(view, view->cur, 0);
}

/* the row's parent (a server's city or country, a city's country) */
static int parent(const CTUI_WM_VPNVIEW *view, int row_at) {
  int row_depth = depth(&view->rows[row_at]);
  for (int parent_at = row_at - 1; parent_at >= 0; parent_at--) {
    if (depth(&view->rows[parent_at]) < row_depth) {
      return parent_at;
    }
  }

  return -1;
}

/* the search's last character taken back (a whole UTF-8 sequence) */
static void unsearch(CTUI_WM_VPNVIEW *view) {
  size_t len = strlen(view->query);
  while (len > 0 && ((unsigned char)view->query[len - 1] & 0xc0) == 0x80) {
    len--;
  }

  view->query[len ? len - 1 : 0] = '\0';
}

static int key_char(CTUI_WM_VPNVIEW *view,
                    const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->ch == 0x7f || keypress->ch == 0x08) {
    if (!view->query[0]) {
      return 0;
    }

    unsearch(view);
  }

  else if (keypress->ch == 0x15) {
    /* ctrl+u */
    if (!view->query[0]) {
      return 0;
    }

    view->query[0] = '\0';
  }

  else if (keypress->ch >= 0x20 &&
           !(keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    char url[8];
    int char_len = ctui_utf8_encode(keypress->ch, url);
    size_t len = strlen(view->query);

    if (char_len <= 0 || len + (size_t)char_len >= sizeof view->query) {
      return 0;
    }

    memcpy(view->query + len, url, (size_t)char_len);
    view->query[len + (size_t)char_len] = '\0';
  }

  else {
    return 0;
  }

  searched(view);
  return 2;
}

/* the cursor to row `row_at` (clamped to the rows), shown */
static int go(CTUI_WM_VPNVIEW *view, int row_at) {
  if (!view->nrows) {
    return 0;
  }

  view->cur = row_at < 0 ? 0 : row_at >= view->nrows ? view->nrows - 1 : row_at;
  show(view, view->cur, 0);
  return 2;
}

int ctui_wm_vpnview_key(CTUI_WM_VPNVIEW *view,
                        const CTUI_KEYPRESS_EVENT_DATA *keypress, char *out,
                        size_t cap) {
  int wg_kind = ctui_wm_vpnview_wg_key(view, keypress, out, cap);
  if (wg_kind >= 0) {
    return wg_kind;
  }

  int row_at = view->cur;
  int on_row = row_at >= 0 && row_at < view->nrows;
  int page = view->list_rows > 1 ? view->list_rows - 1 : 1;

  switch (keypress->type) {
  case CTUI_KEY_UP:
  case CTUI_KEY_BACKTAB:
    move(view, -1);
    return 2;
  case CTUI_KEY_DOWN:
  case CTUI_KEY_TAB:
    move(view, 1);
    return 2;
  case CTUI_KEY_PGUP:
    return go(view, (on_row ? row_at : 0) - page);
  case CTUI_KEY_PGDN:
    return go(view, (on_row ? row_at : 0) + page);
  case CTUI_KEY_HOME:
    return go(view, 0);
  case CTUI_KEY_END:
    return go(view, view->nrows - 1);
  case CTUI_KEY_RIGHT:
    if (!on_row || !view->rows[row_at].openable) {
      return 0;
    }

    if (!view->rows[row_at].open) {
      toggle(view, row_at);
      return 2;
    }

    return go(view, row_at + 1);
  case CTUI_KEY_LEFT:
    if (!on_row) {
      return 0;
    }

    if (view->rows[row_at].open) {
      toggle(view, row_at);
      return 2;
    }

    return parent(view, row_at) >= 0 ? go(view, parent(view, row_at)) : 0;
  case CTUI_KEY_ENTER:
    if (on_row) {
      return act(view, CTUI_WM_VPNVIEW_PICK, row_at, out, cap);
    }

    if (row_at == CTUI_WM_VPNVIEW_AT_SWITCH && view->has_switch) {
      return act(view, CTUI_WM_VPNVIEW_POWER, 0, out, cap);
    }

    if (row_at == CTUI_WM_VPNVIEW_AT_RECONNECT && view->has_reconnect) {
      return act(view, CTUI_WM_VPNVIEW_RECONNECT, 0, out, cap);
    }

    if (row_at == CTUI_WM_VPNVIEW_AT_ACTION && view->has_action) {
      return act(view, view->action, 0, out, cap);
    }

    return 0;
  case CTUI_KEY_ESC:
    if (!view->query[0]) {
      return 0;
    }

    view->query[0] = '\0';
    searched(view);
    return 2;
  case CTUI_KEY_CHAR:
    return key_char(view, keypress);
  default:
    return 0;
  }
}

/* --- the zone's side --- */

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_VPNVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (view->bar_col >= 0 &&
      (ctui_scrollbar_held(mouse) ||
       ctui_widget_contains(self, mouse->row, mouse->col))) {
    /* the scrollbar first: a drag goes on wherever the pointer is */
    int to = ctui_scrollbar_mouse(&view->bar, self, view->list_row,
                                  view->bar_col, view->list_rows, view->nrows,
                                  view->list_rows, view->first, mouse);
    if (to >= 0) {
      view->first = to;
      return 1;
    }
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col) || self->h < 2) {
    return 0;
  }

  int row = mouse->row - self->y;
  int col = mouse->col - self->x;

  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    int max = view->nrows - view->list_rows;
    int first =
        view->first +
        (mouse->action == CTUI_MOUSE_SCROLL_DOWN ? WHEEL_ROWS : -WHEEL_ROWS);

    first = first > max ? max : first;
    first = first < 0 ? 0 : first;

    if (view->list_row < 0 || first == view->first) {
      return 0;
    }

    view->first = first;
    return 1;
  }

  if (mouse->action == CTUI_MOUSE_MOTION) {
    return ctui_wm_vpnview_hover(view, row, col);
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 0;
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  int rc = ctui_wm_vpnview_click(view, row, col, cmd, sizeof cmd);

  if (rc == 1) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return rc != 0;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_VPNVIEW *view = self->widget_data;
  if (self->h < 2) {
    return 0;
  }

  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  int rc = ctui_wm_vpnview_key(view, event->event_data, cmd, sizeof cmd);

  if (rc == 1) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  return rc != 0;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  CTUI_WM_VPNVIEW *view = conn->widget->widget_data;
  if (!msg) {
    ctui_wm_vpnview_clear(view);
    return 1;
  }

  return ctui_wm_vpnview_load(view, msg);
}

void ctui_wm_vpnview_setup(CTUI_WIDGET *self) {
  CTUI_WM_VPNVIEW *view = self->widget_data;
  view->conn = (CTUI_WM_HUBCONN){
      .role = "vpn", .widget = self, .on_message = on_message};
  /* the popup's form follows the pointer (hover); a bar's only clicks */
  ctui_mouse_enable(self->h >= 2 ? CTUI_MOUSE_TRACK_ANY
                                 : CTUI_MOUSE_TRACK_CLICKS);
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_wm_hubconn_start(&view->conn);
}
