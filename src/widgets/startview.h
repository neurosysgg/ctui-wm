#ifndef CTUI_WM_STARTVIEW_H
#define CTUI_WM_STARTVIEW_H

#include "base/hubconn.h"
#include "base/json.h"

#include "ctui.h"

/* "widget": "start" -- the start button (PLAN.md "Start button"): drawn
 * from the look as a button with ctui-wm's logo (widgets/drawn.h), pressed
 * while its menu is open; "Start" in text without a look or kitty. A left
 * click asks the supervisor for the start menu (super_start.c) at the
 * button; a click while it's open closes it. The supervisor's
 * {"start":{"open":bool}} (role "start") says when it's open. */

/* the button's cells in a look */
#define CTUI_WM_STARTVIEW_COLS 3

typedef struct {
  unsigned char fg, bg, open_fg, open_bg;
  const char *label; /* the text form ("Start") */
  int open;          /* the menu is open: pressed */
  int w;             /* the columns the last render took (a click there) */
  /* "<screen>/<zone>" we run in, where the widget sits and our cell grid
   * (TIOCGWINSZ): sent with the click, so the menu opens there */
  const char *zone;
  int x, y, cols, rows, xpixel, ypixel;
  CTUI_WM_HUBCONN conn;
} CTUI_WM_STARTVIEW;

CTUI_WM_STARTVIEW ctui_wm_startview_make(void);

/* takes a {"start": {...}} message; 1 if it was one */
int ctui_wm_startview_load(CTUI_WM_STARTVIEW *sv, const CTUI_WM_JSON *msg);

void ctui_wm_startview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a left click at widget-relative col asks for, into out;
 * 0 if none (past the button). Uses the last render's width. */
int ctui_wm_startview_click(const CTUI_WM_STARTVIEW *sv, int col, char *out,
                            size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_startview_setup(CTUI_WIDGET *self);

#endif
