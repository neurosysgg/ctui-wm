#ifndef CTUI_WM_OSDVIEW_H
#define CTUI_WM_OSDVIEW_H

#include "base/hubconn.h"
#include "base/json.h"

#include "ctui.h"

/* The on-screen display's popup (osd.h): runs alone in the overlay
 * os-panel the supervisor launches it in ("ctui-wm osd"), shows the
 * supervisor's {"osd": {...}} state -- a labelled bar with the value
 * ("Volume  ██████░░░░  60%") or a line of text -- and exits (closing the
 * panel) once the state goes invisible or the supervisor goes away. */

typedef struct {
  int visible;
  char label[64], text[256];
  int value, max;
  unsigned seq;
} CTUI_WM_OSD_STATE;

typedef struct {
  unsigned char fg, bg, bar_fg, dim_fg;
  CTUI_WM_OSD_STATE state;
  int have_state;
  CTUI_WM_HUBCONN conn;
} CTUI_WM_OSDVIEW;

CTUI_WM_OSDVIEW ctui_wm_osdview_make(void);

/* takes an {"osd": {...}} message; returns 1 if it was one */
int ctui_wm_osdview_load(CTUI_WM_OSDVIEW *ov, const CTUI_WM_JSON *msg);

void ctui_wm_osdview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* registers the hub connection; run after ctui_app_init()
 * (ctui_wm_after_init()) */
void ctui_wm_osdview_setup(CTUI_WIDGET *self);

#endif
