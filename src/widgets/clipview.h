#ifndef CTUI_WM_CLIPVIEW_H
#define CTUI_WM_CLIPVIEW_H

#include "base/hubconn.h"
#include "json/json.h"

#include "look/drawn.h"
#include "widgets/scrollbar.h"

#include "ctui.h"

/* "widget": "clipboard" -- the clipboard history the supervisor keeps
 * (clipboard.h), fed by its hub: one row per entry, newest first, showing
 * its first line (and "+N" more lines, dimmed); the entry that is the
 * clipboard's content now is marked with a dot. A header row (with 3+
 * rows and a "title") shows the count and a "clear" button.
 * Mouse: a click makes the entry the clipboard's content again, a middle
 * click drops it, the wheel scrolls.
 *
 * Popup mode (`ctui-wm clip-popup`, which the supervisor launches for
 * `ctui-wm clipboard` -- bind that to Meta+V): the top row is a filter
 * (just type; case-insensitive), below it the matching entries with a
 * selection. Enter or a click picks the selected entry and closes, Delete
 * drops it, Esc (or a click elsewhere, i.e. focus loss) closes. Keys:
 * up/down/pgup/pgdn/home/end/tab, backspace, ctrl+u clears the filter. */

typedef struct {
  unsigned id;
  char *text; /* the preview the hub sends */
  int lines;
} CTUI_WM_CLIPVIEW_ITEM;

/* what a key/mouse action asks the popup to do */
enum {
  CTUI_WM_CLIPVIEW_SEND = 1,  /* send the command written to out */
  CTUI_WM_CLIPVIEW_CLOSE = 2, /* close the popup (after sending, if both) */
  CTUI_WM_CLIPVIEW_REDRAW = 4,
};

typedef struct {
  unsigned char fg, bg, dim_fg, cur_fg, sel_fg, sel_bg;
  const char *title; /* the header's ("" = no header) */
  const char *empty; /* shown with no entries */
  int popup;

  int loaded;
  unsigned current;
  CTUI_WM_CLIPVIEW_ITEM *items;
  int count;

  /* what's shown: indices into items matching the filter */
  int *shown;
  int nshown;
  char filter[256];
  int top; /* the first shown entry on screen */
  int sel; /* popup: the selected shown entry, -1 none */

  /* the last render's layout */
  int list_row; /* the first entry's row */
  int list_rows;
  int bar; /* the last render showed a scrollbar (the last column) */
  CTUI_SCROLLBAR scroll;
  int clear_col; /* the header's "clear": cols [clear_col, clear_end) */
  int clear_end;

  CTUI_WM_HUBCONN conn;
  /* in a look: the filter a sunken field, the selection the accent bar */
  CTUI_DRAWN_UNDER under;
  /* while drawn: the selected entry's text on the look's accent bar
   * (NULL: none) */
  const unsigned char *sel_rgb;
} CTUI_WM_CLIPVIEW;

CTUI_WM_CLIPVIEW ctui_wm_clipview_make(void);

/* replaces the entries with a {"clipboard": {...}} snapshot; 1 if it was
 * one */
int ctui_wm_clipview_load(CTUI_WM_CLIPVIEW *view, const CTUI_JSON *msg);
void ctui_wm_clipview_clear(CTUI_WM_CLIPVIEW *view);

void ctui_wm_clipview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* a mouse action at widget-relative (row, col) (button: 0 left, 1 middle;
 * wheel: +1 up, -1 down, 0 for a click; motion: a hover), against the last
 * render's layout. Returns CTUI_WM_CLIPVIEW_* bits; a command goes into
 * out. */
int ctui_wm_clipview_mouse(CTUI_WM_CLIPVIEW *view, int row, int col, int button,
                           int wheel, int motion, char *out, size_t cap);
/* a key in popup mode; same return and out */
int ctui_wm_clipview_key(CTUI_WM_CLIPVIEW *view,
                         const CTUI_KEYPRESS_EVENT_DATA *keypress, char *out,
                         size_t cap);

/* registers the hub connection and input; run after ctui_app_init()
 * (ctui_wm_after_init()) */
void ctui_wm_clipview_setup(CTUI_WIDGET *self);

#endif
