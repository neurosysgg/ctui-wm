#ifndef CTUI_WM_BTVIEW_H
#define CTUI_WM_BTVIEW_H

#include "base/hubconn.h"
#include "widgets/hover.h"
#include "widgets/scrollbar.h"
#include "json/json.h"

#include "ctui.h"

/* "widget": "bluetooth" -- the Bluetooth adapter and devices the
 * supervisor follows through bluez (bluetooth.h), fed by its hub.
 *  - 1 row: "ᛒ AirPods 80%" for what's connected (names joined), else
 *    "ᛒ on" / "ᛒ off" (a top bar).
 *  - 2+ rows: a header ("Bluetooth on", ↻ to scan, … while scanning), then
 *    the devices: connected first (green), then paired, then -- while
 *    scanning -- new ones in range (dimmed), each with its battery if
 *    known.
 * Mouse: a click on "Bluetooth on/off" switches the adapter, ↻ scans for
 * 30 s (… stops it), a click on a paired device connects it, on a new one
 * pairs, trusts and connects it (bluedevil's agent asks for any code), ✕
 * (or … while connecting) disconnects, and the wheel scrolls. */

typedef struct {
  char *address, *name;
  char kind[16];
  int connected, connecting, paired;
  int battery; /* -1: unknown */
} CTUI_WM_BTVIEW_DEV;

typedef enum {
  CTUI_WM_BTVIEW_POWER,
  CTUI_WM_BTVIEW_SCAN,    /* starts or stops a scan */
  CTUI_WM_BTVIEW_CONNECT, /* pairs a new device */
  CTUI_WM_BTVIEW_DISCONNECT,
} CTUI_WM_BTVIEW_WHAT;

/* a clickable span (widget-relative, col1 exclusive) */
typedef struct {
  int row, col0, col1;
  CTUI_WM_BTVIEW_WHAT what;
  int item;
} CTUI_WM_BTVIEW_HIT;

#define CTUI_WM_BTVIEW_MAX_HITS 96

typedef struct {
  unsigned char fg, bg, dim_fg, good_fg, warn_fg;
  const char *empty; /* shown without bluez or an adapter */

  int loaded, has_adapter;
  int powered, blocked, discovering;
  CTUI_WM_BTVIEW_DEV *devices;
  int count;
  int first; /* the first device shown (the wheel scrolls) */

  CTUI_WM_BTVIEW_HIT hits[CTUI_WM_BTVIEW_MAX_HITS];
  int hit_count;
  CTUI_WM_HOVER hover; /* what the pointer is on (hover.h) */
  /* the list's scrollbar when it doesn't fit: its rows from bar_row (0:
   * none shown), in the last column */
  CTUI_SCROLLBAR bar;
  int bar_row, bar_rows;
  CTUI_WM_HUBCONN conn;
} CTUI_WM_BTVIEW;

CTUI_WM_BTVIEW ctui_wm_btview_make(void);

/* replaces the state with a {"bluetooth": {...}} snapshot; 1 if it was
 * one */
int ctui_wm_btview_load(CTUI_WM_BTVIEW *view, const CTUI_JSON *msg);
void ctui_wm_btview_clear(CTUI_WM_BTVIEW *view);

void ctui_wm_btview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a click at widget-relative (row, col) asks for, written
 * into out; 0 if it asks for none. Uses the last render's layout. */
int ctui_wm_btview_click(const CTUI_WM_BTVIEW *view, int row, int col,
                         char *out, size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_btview_setup(CTUI_WIDGET *self);

#endif
