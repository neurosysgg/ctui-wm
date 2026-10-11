#ifndef CTUI_WM_NOTELIST_H
#define CTUI_WM_NOTELIST_H

#include "base/hubconn.h"
#include "base/kittyctl.h"
#include "look/drawn.h"
#include "widgets/hover.h"
#include "widgets/scrollbar.h"
#include "json/json.h"

#include "ctui.h"

/* "widget": "notifications" -- the notification store (notify.h) as
 * cards, fed by the supervisor's hub. Two modes:
 *  - history (a zone's widget): every note, newest first, scrollable,
 *    with a "clear" button.
 *  - popup: only popped-up notes; runs alone in an overlay os-panel the
 *    supervisor launches, sizes that panel to its cards and exits (which
 *    closes the panel) once nothing is popped up.
 * Mouse: left = the note's default action (popup without one: hide it),
 * left on a button = that action, middle/right = dismiss for good. */

typedef struct {
  unsigned id;
  char *app, *summary, *body;
  char *icon; /* its PNG, "" = none */
  int urgency;
  long long time;
  int popup;
  char **actions; /* key, label, ... */
  int action_count;
} CTUI_WM_NOTELIST_NOTE;

/* one clickable box: a card (action == -1) or one of its buttons */
typedef struct {
  int row, col0, col1; /* widget-relative; col1 exclusive */
  unsigned id;
  int action;
  int note;
} CTUI_WM_NOTELIST_HIT;

#define CTUI_WM_NOTELIST_MAX_HITS 256

typedef struct {
  int popup_mode;
  int body_lines; /* max body rows per card */
  int max_lines;  /* popup: cap on the panel's height */
  unsigned char fg, bg, meta_fg, button_fg, button_bg, critical_fg;

  CTUI_WM_NOTELIST_NOTE *notes; /* as the hub sent them: newest first */
  int count;
  int have_snapshot;
  int first; /* history: index of the topmost card shown */

  CTUI_WM_HOVER hover; /* what the pointer is on (hover.h) */
  /* history: the scrollbar when the cards don't fit -- its rows (0: none,
   * from row 2, the last column) and how many cards it says show */
  CTUI_SCROLLBAR bar;
  int bar_rows, bar_span;
  CTUI_WM_HUBCONN conn;
  CTUI_WM_KITTY kitty; /* popup: the kitty hosting our os-panel */
  int panel_lines;     /* popup: the height last asked for */
  int frame_lines;     /* popup: rows its frame adds (widgets/frame.h) */

  CTUI_WM_NOTELIST_HIT hits[CTUI_WM_NOTELIST_MAX_HITS];
  int hit_count;
  int clear_col0, clear_col1; /* history: the "clear" button, -1 = none */
  /* in a look: the buttons raised, the separators etched, a popup's
   * title rows the accent's bar (95's title bar) */
  CTUI_DRAWN_UNDER under;
  /* while drawn: a popup card's title on the look's title bar (NULL:
   * none) */
  const unsigned char *bar_rgb;
} CTUI_WM_NOTELIST;

CTUI_WM_NOTELIST ctui_wm_notelist_make(int popup_mode);

/* replaces the notes with a {"notifications": [...]} snapshot; returns 1
 * if it was one */
int ctui_wm_notelist_load(CTUI_WM_NOTELIST *nl, const CTUI_JSON *msg);
void ctui_wm_notelist_clear(CTUI_WM_NOTELIST *nl);

/* rows the shown cards need at width -- the popup panel's height */
int ctui_wm_notelist_height(const CTUI_WM_NOTELIST *nl, int width);

void ctui_wm_notelist_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* what a click at widget-relative (row, col) with button (0 left, 1
 * middle, 2 right) asks the supervisor for, as a hub command written into
 * out; 0 if the click hit nothing. Uses the hit boxes of the last
 * render. */
int ctui_wm_notelist_click(const CTUI_WM_NOTELIST *nl, int row, int col,
                           int button, char *out, size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_notelist_setup(CTUI_WIDGET *self);

#endif
