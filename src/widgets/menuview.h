#ifndef CTUI_WM_MENUVIEW_H
#define CTUI_WM_MENUVIEW_H

#include "base/hubconn.h"
#include "base/kittyctl.h"
#include "look/drawn.h"
#include "json/json.h"

#include "ctui.h"

/* The tray menu's popup (menu.h): runs alone in the overlay os-panel the
 * supervisor launches it in ("ctui-wm menu"), shows the supervisor's
 * {"menu": {...}} tree one level at a time -- a submenu replaces the list,
 * with a "< Parent" row on top to go back -- and resizes its panel to the
 * level it shows. It focuses itself on start, and closes the menu when it
 * loses focus (a click anywhere else), on Esc at the top level, or when
 * the menu closes or changes under it.
 *
 * Mouse: hover selects, left/right click activates, wheel moves.
 * Keys: up/down/home/end, enter/space/right activate, left/backspace/esc
 * go back. */

typedef struct CTUI_WM_MENUVIEW_ITEM CTUI_WM_MENUVIEW_ITEM;
struct CTUI_WM_MENUVIEW_ITEM {
  int id;
  char *label;
  char *icon; /* its PNG, "" = none */
  int enabled, separator, submenu;
  int toggle; /* 0 none, 1 check, 2 radio */
  int state;
  CTUI_WM_MENUVIEW_ITEM *items;
  int count;
};

#define CTUI_WM_MENUVIEW_DEPTH 8

typedef struct {
  unsigned char fg, bg, sel_fg, sel_bg;
  unsigned char dim_fg; /* separators and disabled items */

  /* the menu as the hub last sent it */
  int open;
  unsigned gen;
  int have_gen;
  int up, anchor_y, cell_h;
  CTUI_WM_MENUVIEW_ITEM root;

  /* where we are: the ids of the submenus opened, and the selected row
   * (0 is the "< Parent" row inside a submenu); -1 = none */
  int path[CTUI_WM_MENUVIEW_DEPTH];
  int depth;
  int sel;

  int panel_lines; /* what we last resized the panel to */
  int frame_lines; /* rows the popup's frame adds (widgets/frame.h) */
  CTUI_WM_KITTY kitty;
  CTUI_WM_HUBCONN conn;
  /* in a look: the selected row's accent bar, the separators' grooves */
  CTUI_DRAWN_UNDER under;
  /* while drawn: the selected row's text on the look's accent bar
   * (NULL: none) */
  const unsigned char *sel_rgb;
} CTUI_WM_MENUVIEW;

CTUI_WM_MENUVIEW ctui_wm_menuview_make(void);

/* takes a {"menu": {...}} message; returns 1 if it was one. A different
 * gen than the first one seen means another menu replaced ours. */
int ctui_wm_menuview_load(CTUI_WM_MENUVIEW *view, const CTUI_JSON *msg);
void ctui_wm_menuview_clear(CTUI_WM_MENUVIEW *view);

/* the level shown (the root, or the open submenu) and how many rows it
 * takes, "< Parent" included */
const CTUI_WM_MENUVIEW_ITEM *
ctui_wm_menuview_level(const CTUI_WM_MENUVIEW *view);
int ctui_wm_menuview_rows(const CTUI_WM_MENUVIEW *view);

/* what activating row does: writes the hub command into out (a "click" or
 * a "show" for a submenu it enters) and returns 1; returns 0 if there's
 * nothing to send (a separator, a disabled item, the back row -- which it
 * handles itself) */
int ctui_wm_menuview_activate(CTUI_WM_MENUVIEW *view, int row, char *out,
                              size_t cap);
/* one level up; 0 if already at the top */
int ctui_wm_menuview_back(CTUI_WM_MENUVIEW *view);
/* moves the selection by delta rows, skipping what can't be selected */
void ctui_wm_menuview_move(CTUI_WM_MENUVIEW *view, int delta);

void ctui_wm_menuview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* registers the hub connection, mouse, keys and focus; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_menuview_setup(CTUI_WIDGET *self);

#endif
