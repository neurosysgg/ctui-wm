#ifndef CTUI_WM_VPNVIEW_H
#define CTUI_WM_VPNVIEW_H

#include "base/hubconn.h"
#include "look/drawn.h"
#include "json/json.h"

#include "ctui.h"

/* "widget": "vpn" -- Mullvad as the supervisor follows it (vpn.h), fed
 * by its hub. Off (the daemon stopped) and disconnected (the daemon up,
 * the tunnel down) are kept apart (notes/vpn.md).
 *  - 1 row: a shield -- greyed off, outlined without a tunnel, filled
 *    in the accent with one -- and the exit city while connected, else
 *    the state in a word (a bar; a click opens the popup).
 *  - 2+ rows, like network's and bluetooth's: "VPN" and the daemon's
 *    switch (with what off would do), ↻ at the end with a tunnel; the
 *    shield and the exit (city, country; the relay under it), ✕ at the
 *    end with a tunnel, else the row's one action as a word ("connect",
 *    "turn on"); then the countries to exit in, "Any country" first, the
 *    chosen one dotted; the last thing that failed on the last row.
 * Mouse: the switch turns the daemon on or off (polkit asks the
 * password; with the tunnel up off disconnects first, and the header
 * says so), ↻ reconnects, ✕ disconnects, the state row connects (or
 * turns it on), a country picks it, the wheel scrolls the countries. */

typedef struct {
  char code[8];
  char *name;
} CTUI_WM_VPNVIEW_COUNTRY;

typedef enum {
  CTUI_WM_VPNVIEW_POWER, /* on, or off */
  CTUI_WM_VPNVIEW_CONNECT,
  CTUI_WM_VPNVIEW_DISCONNECT,
  CTUI_WM_VPNVIEW_RECONNECT,
  CTUI_WM_VPNVIEW_COUNTRY_PICK, /* item: a country, -1 any */
} CTUI_WM_VPNVIEW_WHAT;

/* a clickable span (widget-relative, col1 exclusive) */
typedef struct {
  int row, col0, col1;
  CTUI_WM_VPNVIEW_WHAT what;
  int item;
} CTUI_WM_VPNVIEW_HIT;

#define CTUI_WM_VPNVIEW_MAX_HITS 96

typedef struct {
  unsigned char fg, bg, dim_fg, good_fg, warn_fg, bad_fg;
  const char *empty; /* shown without Mullvad ("" = nothing) */

  int loaded;
  char shown[16];  /* the one state shown (vpn.h's "shown") */
  char daemon[16]; /* the unit's ActiveState */
  char *country, *city, *hostname, *cause, *message;
  int locked_down;
  char relay_country[8]; /* the constraint: a code, "any" or "" */
  CTUI_WM_VPNVIEW_COUNTRY *countries;
  int count;
  int first; /* the first entry shown, 0 "Any country" (the wheel scrolls) */

  CTUI_WM_VPNVIEW_HIT hits[CTUI_WM_VPNVIEW_MAX_HITS];
  int hit_count;
  int list_row; /* the list's first row (-1: no list shown) */
  CTUI_WM_HUBCONN conn;
} CTUI_WM_VPNVIEW;

CTUI_WM_VPNVIEW ctui_wm_vpnview_make(void);

/* replaces the state with a {"vpn": {...}} snapshot; 1 if it was one */
int ctui_wm_vpnview_load(CTUI_WM_VPNVIEW *vv, const CTUI_JSON *msg);
void ctui_wm_vpnview_clear(CTUI_WM_VPNVIEW *vv);
/* everything freed (the widget's teardown) */
void ctui_wm_vpnview_free(CTUI_WM_VPNVIEW *vv);

void ctui_wm_vpnview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a click at widget-relative (row, col) asks for, written
 * into out; 0 if it asks for none. Uses the last render's layout. */
int ctui_wm_vpnview_click(const CTUI_WM_VPNVIEW *vv, int row, int col,
                          char *out, size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_vpnview_setup(CTUI_WIDGET *self);

#endif
