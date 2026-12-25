#ifndef CTUI_WM_VPNVIEW_H
#define CTUI_WM_VPNVIEW_H

#include "base/hubconn.h"
#include "look/drawn.h"
#include "json/json.h"

#include "ctui.h"
#include "widgets/scrollbar.h"

/* "widget": "vpn" -- Mullvad as the supervisor follows it (vpn.h), and
 * NetworkManager's WireGuard tunnels (network.h), fed by its hub. The two
 * are independent: a tunnel goes up and down with Mullvad's daemon off or
 * missing. Off (the daemon stopped) and disconnected (the daemon up, the
 * tunnel down) are kept apart (notes/vpn.md).
 *  - 1 row: a shield -- greyed off, outlined without a tunnel, filled
 *    in the accent with one (Mullvad's or a WireGuard one) -- and the exit
 *    city and the tunnels up, else the state in a word (a bar; a click
 *    opens the popup).
 *  - 2+ rows: with NM there, a "WireGuard" card first (vpnview_wg.c): ＋
 *    at its end imports a .conf (a path field: Enter imports, Esc drops
 *    it), then a row per tunnel -- the shield, the name, its address and
 *    endpoint, "Connect" or ✕ (… on the way); Delete on a tunnel asks
 *    to delete it, Enter (or the button) does. Then, with Mullvad there, a
 *    card (in a look: raised, the look's face) holding "Mullvad"
 *    and the daemon's switch (with what off would do), ↻ at the end with
 *    a tunnel, then the shield and the exit (city, country; the relay
 *    under it), ✕ at the end with a tunnel, else the row's one action as
 *    a button ("Connect", "Turn on"). Under it a search field and the
 *    places to exit in, a card each: "Any country", then the countries,
 *    one open at a time (an accordion) to its cities, a city open to its
 *    servers (a country with one city: its servers at once), each server
 *    with who hosts it or "Mullvad-owned"; a scrollbar when they don't
 *    fit; the constraint dotted; the last thing that failed on the last
 *    row.
 * The search filters the cards as it's typed (names, codes, servers'
 * hostnames), opening what has a match below it. One cursor goes over
 * the switch, ↻, the state's action and the rows, the pointer moving it
 * too (hover): ↑/↓ (Tab), PgUp/PgDn, Home/End, → opens (or steps in),
 * ← closes (or steps out), Enter does what a click would, typing goes to
 * the search, Backspace / ctrl+U take it back, Esc clears it.
 * Mouse: the switch turns the daemon on or off (polkit asks the
 * password; with the tunnel up off disconnects first, and the header
 * says so), ↻ reconnects, ✕ disconnects, the button connects (or turns
 * it on), a row picks its place, its ▸/▾ opens or closes it, the wheel
 * and the scrollbar scroll the cards. */

typedef struct {
  char *hostname, *provider;
  int owned; /* Mullvad's own, not rented */
} CTUI_WM_VPNVIEW_RELAY;

typedef struct {
  char code[8];
  char *name;
  CTUI_WM_VPNVIEW_RELAY *relays;
  int relay_count;
  int open; /* 1 opened, -1 closed by the user (a search would open it),
             * 0 as the search says */
} CTUI_WM_VPNVIEW_CITY;

typedef struct {
  char code[8];
  char *name;
  CTUI_WM_VPNVIEW_CITY *cities;
  int city_count;
  int open; /* as a city's */
} CTUI_WM_VPNVIEW_COUNTRY;

typedef enum {
  CTUI_WM_VPNVIEW_ROW_ANY,
  CTUI_WM_VPNVIEW_ROW_COUNTRY,
  CTUI_WM_VPNVIEW_ROW_CITY,
  CTUI_WM_VPNVIEW_ROW_RELAY,
} CTUI_WM_VPNVIEW_ROW_KIND;

/* a row of the places' cards, as the search and what's open leave them */
typedef struct {
  CTUI_WM_VPNVIEW_ROW_KIND kind;
  int country, city, relay; /* -1 where the kind has none */
  int open;                 /* a country or city shown open */
  int openable;             /* it has something to open to */
} CTUI_WM_VPNVIEW_ROW;

/* a WireGuard tunnel, as NM has it */
typedef struct {
  char *name, *uuid, *endpoint, *address;
  char state[16]; /* "connected", "connecting", "disconnecting" or "" */
  int full;       /* the default route: everything goes through it */
} CTUI_WM_VPNVIEW_TUNNEL;

typedef enum {
  CTUI_WM_VPNVIEW_POWER, /* on, or off */
  CTUI_WM_VPNVIEW_CONNECT,
  CTUI_WM_VPNVIEW_DISCONNECT,
  CTUI_WM_VPNVIEW_RECONNECT,
  CTUI_WM_VPNVIEW_PICK,      /* item: a row, its place made the exit */
  CTUI_WM_VPNVIEW_OPEN,      /* item: a row, opened or closed */
  CTUI_WM_VPNVIEW_CLEAR,     /* the search's ✕ */
  CTUI_WM_VPNVIEW_WG_UP,     /* item: a tunnel */
  CTUI_WM_VPNVIEW_WG_DOWN,   /* item: a tunnel */
  CTUI_WM_VPNVIEW_WG_DELETE, /* item: a tunnel, its deletion confirmed */
  CTUI_WM_VPNVIEW_WG_IMPORT, /* the path field opened, or (in it) sent */
} CTUI_WM_VPNVIEW_WHAT;

/* the cursor (cur): a row's index, or one of these */
enum {
  CTUI_WM_VPNVIEW_AT_TUNNEL = -100, /* tunnel i: AT_TUNNEL - i */
  CTUI_WM_VPNVIEW_AT_NONE = -9,
  CTUI_WM_VPNVIEW_AT_IMPORT = -4, /* WireGuard's ＋ (or its path field) */
  CTUI_WM_VPNVIEW_AT_SWITCH = -3,
  CTUI_WM_VPNVIEW_AT_RECONNECT = -2,
  CTUI_WM_VPNVIEW_AT_ACTION = -1, /* the state's button or ✕ */
};

/* a clickable span (widget-relative, col1 exclusive) */
typedef struct {
  int row, col0, col1;
  CTUI_WM_VPNVIEW_WHAT what;
  int item;
  int at; /* the cursor's place for it (hover) */
} CTUI_WM_VPNVIEW_HIT;

#define CTUI_WM_VPNVIEW_MAX_HITS 96
#define CTUI_WM_VPNVIEW_QUERY 64
#define CTUI_WM_VPNVIEW_PATH 256

typedef struct {
  unsigned char fg, bg, dim_fg, good_fg, warn_fg, bad_fg;
  unsigned char sel_fg, sel_bg; /* the cursor without a look */
  const char *empty;            /* shown without Mullvad ("" = nothing) */

  int loaded;
  char shown[16];  /* the one state shown (vpn.h's "shown") */
  char daemon[16]; /* the unit's ActiveState */
  char *country, *city, *hostname, *cause, *message;
  int locked_down;
  /* the constraint: a country code, "any" or ""; a city; a server */
  char relay_country[8], relay_city[8], relay_host[32];
  CTUI_WM_VPNVIEW_COUNTRY *countries;
  int count;

  /* WireGuard (NM's, apart from Mullvad) */
  int wg_loaded; /* NM is followed and there */
  CTUI_WM_VPNVIEW_TUNNEL *tunnels;
  int ntunnels;
  char *wg_message;
  int importing;                   /* the path field is open */
  char path[CTUI_WM_VPNVIEW_PATH]; /* what's typed in it */
  int deleting;                    /* the tunnel asked about, -1 none */

  char query[CTUI_WM_VPNVIEW_QUERY]; /* the search ("" none) */
  CTUI_WM_VPNVIEW_ROW *rows; /* the cards' rows (ctui_wm_vpnview_rows) */
  int nrows, cap_rows;
  int first; /* the first row shown (the wheel scrolls) */
  int cur;   /* the cursor: CTUI_WM_VPNVIEW_AT_* or a row */

  CTUI_WM_VPNVIEW_HIT hits[CTUI_WM_VPNVIEW_MAX_HITS];
  int hit_count;
  int list_row;   /* the cards' first row (-1: none shown) */
  int list_rows;  /* and how many rows they had */
  int bar_col;    /* the scrollbar's column (-1: none) */
  int search_row; /* the search field's row (-1: none shown) */
  CTUI_SCROLLBAR bar;
  int has_switch, has_reconnect, has_action; /* shown last render: the
                                              * cursor's stops */
  int has_import;                            /* WireGuard's card shown */
  CTUI_WM_VPNVIEW_WHAT action;               /* what the state's action does */
  CTUI_DRAWN_UNDER under; /* the cards, the button, the cursor's bar */
  CTUI_WM_HUBCONN conn;
} CTUI_WM_VPNVIEW;

CTUI_WM_VPNVIEW ctui_wm_vpnview_make(void);

/* replaces the state with a {"vpn": {...}} snapshot; 1 if it was one */
int ctui_wm_vpnview_load(CTUI_WM_VPNVIEW *view, const CTUI_JSON *msg);
void ctui_wm_vpnview_clear(CTUI_WM_VPNVIEW *view);
/* everything freed (the widget's teardown) */
void ctui_wm_vpnview_free(CTUI_WM_VPNVIEW *view);

void ctui_wm_vpnview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the cards' rows again, from the countries, what's open and the search */
void ctui_wm_vpnview_rows(CTUI_WM_VPNVIEW *view);

/* a click at widget-relative (row, col): 1 and the hub command it asks
 * for written into out; 2 if it changed the view alone (a card opened or
 * closed); 0 for nothing. Uses the last render's layout. */
int ctui_wm_vpnview_click(CTUI_WM_VPNVIEW *view, int row, int col, char *out,
                          size_t cap);
/* the pointer over widget-relative (row, col): the cursor to what's
 * there; 1 if it moved */
int ctui_wm_vpnview_hover(CTUI_WM_VPNVIEW *view, int row, int col);
/* a key, as ctui_wm_vpnview_click() answers */
int ctui_wm_vpnview_key(CTUI_WM_VPNVIEW *view,
                        const CTUI_KEYPRESS_EVENT_DATA *keypress, char *out,
                        size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_vpnview_setup(CTUI_WIDGET *self);

#endif
