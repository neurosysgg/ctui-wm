#ifndef CTUI_WM_LAYOUTVIEW_H
#define CTUI_WM_LAYOUTVIEW_H

#include "base/hubconn.h"
#include "layout.h"
#include "widgets/backdrop.h"

#include "ctui.h"

/* The zone layout editor's overlay (`ctui-wm layout`): one per screen, a
 * see-through panel over the whole output. It shows every handle
 * (layout.h: a zone edge, or edges facing each other across a gap) as a
 * pixel-exact line, the zones' names and sizes, and a line of help.
 *
 * Drag a line to move it; Tab picks the next one, the arrow keys move the
 * picked one by 1 px (shift: 10). Each finished move goes to the
 * supervisor ({"cmd": "layout", "action": "set"}), which moves the zones
 * in place and sends the layout back; nothing is written to the config
 * until Enter (save). Esc drops the changes, q leaves them running
 * unsaved. The hub role is "layout:SCREEN". */

#define CTUI_WM_LAYOUTVIEW_MAX_HANDLES 64

typedef struct {
  char screen[64];
  CTUI_WM_LAYOUT_STATE st;       /* as the supervisor last sent it */
  CTUI_WM_LAYOUT_STATE incoming; /* a message read into (big: not stacked) */
  int have_state;
  /* what's shown: st's zones plus the moves not sent yet */
  CTUI_WM_LZONE zones[CTUI_WM_LAYOUT_MAX_ZONES];
  int count;
  CTUI_WM_LHANDLE handles[CTUI_WM_LAYOUTVIEW_MAX_HANDLES];
  int handle_count;
  int gap; /* sides this close face each other (the backdrop's "gap") */
  /* the picked handle, by its first member (handles are recomputed) */
  int sel_zone;
  CTUI_WM_LSIDE sel_side;
  /* a drag: where it started and the layout then */
  int dragging, drag_col, drag_row;
  CTUI_WM_LZONE drag_base[CTUI_WM_LAYOUT_MAX_ZONES];
  CTUI_WM_LHANDLE drag_handle;
  int changed;      /* moves the supervisor hasn't been sent */
  CTUI_TIMER *send; /* sends them after a pause in the key presses */
  CTUI_WM_BACKDROP lines;
  CTUI_WM_HUBCONN conn;
  char role[80];
} CTUI_WM_LAYOUTVIEW;

/* the index of the handle that has zone's side, -1 if none */
int ctui_wm_layoutview_handle_of(const CTUI_WM_LAYOUTVIEW *view, int zone,
                                 CTUI_WM_LSIDE side);

/* the handle nearest logical px (x, y) within tol px, -1 if none */
int ctui_wm_layoutview_hit(const CTUI_WM_LAYOUTVIEW *view, double x, double y,
                           double tol);

/* recomputes the handles (and the lines drawn for them) from zones */
void ctui_wm_layoutview_update(CTUI_WM_LAYOUTVIEW *view);

/* a heap widget filling the overlay; connects to the hub once the app
 * runs (ctui_wm_after_init) */
CTUI_WIDGET *ctui_wm_layoutview_new(const CTUI_WM_CONFIG *config,
                                    const char *screen);

#endif
