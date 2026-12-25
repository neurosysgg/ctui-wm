#ifndef CTUI_WM_TRAYBAR_H
#define CTUI_WM_TRAYBAR_H

#include "base/hubconn.h"
#include "look/drawn.h"
#include "json/json.h"

#include "ctui.h"

/* "widget": "tray" -- the system tray (tray.h) as one row of items, fed by
 * the supervisor's hub. An item shows its icon (widgets/icon.h: in kitty,
 * when the supervisor found one, unless "icons" is false), else its title
 * (else its id) cut to max_width columns, unless "labels" ({"<item Id>":
 * "text"}) names it ("" hides it either way); a label asking for
 * attention is drawn in attention_fg, passive items are hidden unless
 * "passive" is set.
 * In a look (look/drawn.h) the items sit in a sunken well with a column
 * of room each side ("well": false: bare); none shown, no well.
 * Mouse: left = Activate, middle = SecondaryActivate, right = the item's
 * menu (the supervisor's popup, menu.h, or ContextMenu), wheel = Scroll. */

typedef struct {
  char *key, *label;
  char *icon; /* the PNG's path, "" = none */
  int attention, passive;
} CTUI_WM_TRAYBAR_ITEM;

typedef struct {
  int col0, col1; /* widget-relative; col1 exclusive */
  int item;
} CTUI_WM_TRAYBAR_HIT;

#define CTUI_WM_TRAYBAR_MAX_HITS 64

typedef struct {
  int max_width; /* per label */
  int show_passive;
  int align_right;
  int icons;               /* show icons where there are some (default 1) */
  int well;                /* in a look: the items in a sunken well, 95's
                            * tray (default 1) */
  const CTUI_JSON *labels; /* {"<Id>": "label"}, or NULL */
  unsigned char fg, bg, attention_fg;
  /* "<screen>/<zone>" we run in, and our cell grid (TIOCGWINSZ): sent with
   * every click, so a menu can open right next to it */
  const char *zone;
  int x, cols, rows, xpixel, ypixel;

  CTUI_WM_TRAYBAR_ITEM *items; /* as the hub sent them */
  int count;

  CTUI_WM_HUBCONN conn;
  CTUI_WM_TRAYBAR_HIT hits[CTUI_WM_TRAYBAR_MAX_HITS];
  int hit_count;
  CTUI_DRAWN_UNDER under; /* the well, under the items */
} CTUI_WM_TRAYBAR;

CTUI_WM_TRAYBAR ctui_wm_traybar_make(void);

/* replaces the items with a {"tray": [...]} snapshot; returns 1 if it was
 * one */
int ctui_wm_traybar_load(CTUI_WM_TRAYBAR *traybar, const CTUI_JSON *msg);
void ctui_wm_traybar_clear(CTUI_WM_TRAYBAR *traybar);

void ctui_wm_traybar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a mouse action at widget-relative col asks for (action
 * and button as in CTUI_MOUSE_EVENT_DATA), written into out; 0 if it hit
 * nothing. Uses the hit boxes of the last render; "col" in the command is
 * the zone column the item starts at. */
int ctui_wm_traybar_click(const CTUI_WM_TRAYBAR *traybar, int col,
                          CTUI_MOUSE_ACTION action, int button, char *out,
                          size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_traybar_setup(CTUI_WIDGET *self);

#endif
