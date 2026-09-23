#ifndef CTUI_WM_WINLIST_H
#define CTUI_WM_WINLIST_H

#include "hubconn.h"
#include "json.h"

#include "ctui.h"

/* "widget": "windowlist" -- the taskbar windows KWin reports (kwin.h), one
 * caption per row, fed by the supervisor's hub. A title row on top ("title",
 * "" drops it) counts them. The active window is highlighted, minimized
 * ones are dimmed. "screen": "all" (default), "this" (the zone's own
 * output) or an output name; "desktop": "current" (default) or "all".
 * Mouse: left = activate (minimize if it's the active one), middle =
 * close, right = minimize, wheel = scroll. */

typedef struct {
  char *id, *caption;
  int minimized;
} CTUI_WM_WINLIST_ITEM;

typedef struct {
  const char *screen; /* only windows on this output; NULL = all */
  int all_desktops;
  const char *title;  /* NULL or "" = no title row */
  unsigned char fg, bg, active_fg, active_bg, dim_fg, title_fg;

  CTUI_WM_WINLIST_ITEM *items; /* the snapshot, filtered */
  int count;
  char *active;
  int first; /* index of the topmost item shown */
  int top;   /* widget row items[first] was drawn at (last render) */
  int rows;  /* item rows that fit (last render) */

  CTUI_WM_HUBCONN conn;
} CTUI_WM_WINLIST;

CTUI_WM_WINLIST ctui_wm_winlist_make(void);

/* replaces the items with a {"windows": [...]} snapshot, keeping those
 * that pass the filters; returns 1 if it was one */
int ctui_wm_winlist_load(CTUI_WM_WINLIST *wl, const CTUI_WM_JSON *msg);
void ctui_wm_winlist_clear(CTUI_WM_WINLIST *wl);

void ctui_wm_winlist_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a press of button (0 left, 1 middle, 2 right) at
 * widget-relative row asks for, written into out; 0 if it hit nothing.
 * Uses the layout of the last render. */
int ctui_wm_winlist_click(const CTUI_WM_WINLIST *wl, int row, int button,
                          char *out, size_t cap);

/* scrolls by delta items, clamped; returns 1 if that moved anything */
int ctui_wm_winlist_scroll(CTUI_WM_WINLIST *wl, int delta);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_winlist_setup(CTUI_WIDGET *self);

#endif
