#ifndef CTUI_WM_NETVIEW_H
#define CTUI_WM_NETVIEW_H

#include "base/hubconn.h"
#include "widgets/hover.h"
#include "widgets/scrollbar.h"
#include "json/json.h"

#include "ctui.h"

/* "widget": "network" -- the network the supervisor follows through
 * NetworkManager (network.h), fed by its hub.
 *  - 1 row: the connection in use, as "▂▄▆_ HomeWLAN" (Wi-Fi signal
 *    bars) or "🖧 Wired connection 1", with "(limited)"/"(portal)"/
 *    "(no internet)" when NM finds no full connectivity; "offline" or
 *    "wifi off" without one (a top bar).
 *  - 2+ rows: a header ("Wi-Fi on", the connectivity, ↻), the wired
 *    devices with a cable in, then the Wi-Fi networks in sight: the one in
 *    use first, then the saved ones, then by signal. 🔒 marks a secured
 *    one; unsaved ones are dimmed.
 * Mouse: a click on "Wi-Fi on/off" switches Wi-Fi, ↻ scans, a click on a
 * network or wired device connects it, ✕ (or … while connecting)
 * disconnects it, and the wheel scrolls the networks. Connecting to a new
 * secured network leaves NM to ask for the password through its secret
 * agent (Plasma's, in kded6). */

typedef struct {
  char *ssid;
  int strength, secure, known;
  int active, connecting;
} CTUI_WM_NETVIEW_NET;

typedef struct {
  char *device, *connection;
  int connected, connecting;
} CTUI_WM_NETVIEW_WIRED;

/* what a hit does */
typedef enum {
  CTUI_WM_NETVIEW_WIFI, /* switch Wi-Fi on/off */
  CTUI_WM_NETVIEW_SCAN,
  CTUI_WM_NETVIEW_CONNECT,
  CTUI_WM_NETVIEW_DISCONNECT,
} CTUI_WM_NETVIEW_WHAT;

/* a clickable span (widget-relative, col1 exclusive) */
typedef struct {
  int row, col0, col1;
  CTUI_WM_NETVIEW_WHAT what;
  int wired; /* item is a wired device, else a network */
  int item;
} CTUI_WM_NETVIEW_HIT;

#define CTUI_WM_NETVIEW_MAX_HITS 96

typedef struct {
  unsigned char fg, bg, dim_fg, good_fg, warn_fg, bad_fg;
  const char *empty; /* shown without NetworkManager ("" = nothing) */

  int loaded;
  char state[16], connectivity[16];
  int wifi_enabled, wifi_hardware, wifi_device;
  int has_primary;
  char *primary_name;
  char primary_type[24];
  int primary_strength; /* -1: not Wi-Fi */
  CTUI_WM_NETVIEW_WIRED *wired;
  int wired_count;
  CTUI_WM_NETVIEW_NET *nets;
  int net_count;
  int first; /* the first network shown (the wheel scrolls) */

  CTUI_WM_NETVIEW_HIT hits[CTUI_WM_NETVIEW_MAX_HITS];
  int hit_count;
  CTUI_WM_HOVER hover; /* what the pointer is on (hover.h) */
  /* the list's scrollbar when it doesn't fit: its rows from bar_row (0:
   * none shown), in the last column */
  CTUI_SCROLLBAR bar;
  int bar_row, bar_rows;
  CTUI_WM_HUBCONN conn;
} CTUI_WM_NETVIEW;

CTUI_WM_NETVIEW ctui_wm_netview_make(void);

/* replaces the state with a {"network": {...}} snapshot; 1 if it was one */
int ctui_wm_netview_load(CTUI_WM_NETVIEW *view, const CTUI_JSON *msg);
void ctui_wm_netview_clear(CTUI_WM_NETVIEW *view);

void ctui_wm_netview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a click at widget-relative (row, col) asks for, written
 * into out; 0 if it asks for none. Uses the last render's layout. */
int ctui_wm_netview_click(const CTUI_WM_NETVIEW *view, int row, int col,
                          char *out, size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_netview_setup(CTUI_WIDGET *self);

#endif
