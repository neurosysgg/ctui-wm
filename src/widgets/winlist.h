#ifndef CTUI_WM_WINLIST_H
#define CTUI_WM_WINLIST_H

#include "base/hubconn.h"
#include "look/drawn.h"
#include "widgets/hover.h"
#include "widgets/scrollbar.h"
#include "json/json.h"

#include "ctui.h"

/* The taskbar windows KWin reports (kwin.h), fed by the supervisor's hub.
 * Two layouts of the same data:
 *  - "widget": "windowlist": one label per row, under a title row
 *    ("title", "" drops it) that counts them. Wheel = scroll.
 *  - "widget": "tasks" (row_mode): a dock row of labels, with "+N" at the end
 *    for whatever doesn't fit. Wheel = activate the next/previous window,
 *    like Plasma's task manager.
 * Both label windows by "label": "caption", "class" or "icon" (the icon
 * alone, the class where there's none), each cut to max_width columns
 * (0 = the whole row), and put the app's icon (widgets/icon.h: kitty only,
 * "icons": false turns it off) in front of the text. The row also shows the
 * launcher's pinned apps ("launcher": {"pinned"}, config.h; "pinned": false
 * hides them), first and in their order: a running one as its windows, one that
 * isn't as a dimmed entry that starts it on a click. The active window is
 * highlighted, minimized ones are dimmed. "screen": "all" (default), "this"
 * (the zone's own output) or an output name; "desktop": "current" (default) or
 * "all". Mouse: left = activate (minimize if it's the active one), middle =
 * close, right = the app menu (the supervisor's: New window, the app's desktop
 * actions, Minimize, Close).
 * The list also shows the terminal zone ("kitties": false hides it): a
 * "kitties" title row, then its tabs as the strip has them: a group or a
 * split tab is a header with its tabs or panes indented below (folded:
 * closed). While the terminal has the
 * keyboard no window is active and its tab is highlighted; with the
 * keyboard elsewhere that tab is in the idle colours. A click goes there
 * (on that tab).
 * In a look (look/drawn.h) the row's windows are 95's taskbar buttons
 * (drawn under their text: leave "bg" unset), all as wide as the
 * longest label would make one (icon, max_width) or narrower to fit, the
 * active one latched down; a pinned app that isn't running is its icon
 * alone. "buttons": false keeps the labels. */

/* a line of the terminal zone's part */
typedef struct {
  int tab;    /* a tab's id (a split tab's pane: its tab's); 0 = the part's
               * title or a group's header */
  int window; /* a split tab's pane: its window id */
  int header; /* a group's or a split tab's: ▾/▸, the members below */
  int group;  /* a group header's id */
  int depth;
  int active; /* the tab on screen in the zone */
  char *text;
} CTUI_WM_WINLIST_KITTY;

typedef struct {
  char *id; /* the window's; for a launcher entry the app id */
  char *caption, *cls;
  char *icon; /* the PNG's path, "" = none */
  int minimized;
  int launcher; /* a pinned app that isn't running: a click starts it */
} CTUI_WM_WINLIST_ITEM;

/* row mode: where an item was drawn (widget-relative, col1 exclusive) */
typedef struct {
  int col0, col1;
  int item;
} CTUI_WM_WINLIST_HIT;

#define CTUI_WM_WINLIST_MAX_HITS 128

typedef struct {
  int row_mode;
  int use_class;      /* label by class instead of caption */
  int icon_only;      /* the icon without a label */
  int icons;          /* show icons (default 1) */
  int pinned;         /* row mode: the pinned apps (default 1) */
  int buttons;        /* row mode: buttons in a look (default 1); column
                       * mode: the look's list box and accent bar */
  int list_box;       /* column mode: the list box (0: it sits in a well
                       * already, the bar alone; default 1) */
  int max_width;      /* per label; 0 = no limit (list mode's default) */
  const char *screen; /* only windows on this output; NULL = all */
  int all_desktops;
  const char *title; /* NULL or "" = no title row */
  int kitties;       /* list mode: the terminal zone's part (default 1) */
  unsigned char fg, bg, active_fg, active_bg, dim_fg, title_fg;
  unsigned char idle_fg, idle_bg; /* the terminal's tab, keyboard elsewhere */

  CTUI_WM_WINLIST_ITEM *items; /* the snapshot, filtered */
  int count;
  char *active;
  /* the terminal zone's part: its lines (the first is its title), and
   * whether it has the keyboard */
  CTUI_WM_WINLIST_KITTY *kitty;
  int kitty_count;
  int term_focused;
  int first;  /* index of the topmost line shown (items, then kitty) */
  int follow; /* list mode: scroll so the active window stays in view */
  int top;    /* widget row items[first] was drawn at (last render) */
  int rows;   /* item rows that fit (last render) */
  CTUI_WM_WINLIST_HIT hits[CTUI_WM_WINLIST_MAX_HITS]; /* row mode */
  CTUI_DRAWN_UNDER under; /* row mode: the buttons under the labels */
  int hit_count;
  /* "<screen>/<zone>" we run in, where the widget sits and our cell grid
   * (TIOCGWINSZ): sent with a right click, so the menu opens there */
  const char *zone;
  int x, y, cols, lines, xpixel, ypixel;

  CTUI_WM_HOVER hover; /* what the pointer is on (hover.h) */
  /* column mode: the scrollbar's column when the lines don't fit (-1:
   * none), down the list's rows */
  CTUI_SCROLLBAR bar;
  int bar_col;
  CTUI_WM_HUBCONN conn;
} CTUI_WM_WINLIST;

CTUI_WM_WINLIST ctui_wm_winlist_make(int row_mode);

/* replaces the items with a {"windows": [...], "pinned": [...]}
 * snapshot, keeping the windows that pass the filters (row mode: pinned
 * apps first); returns 1 if it was one */
int ctui_wm_winlist_load(CTUI_WM_WINLIST *winlist, const CTUI_JSON *msg);
void ctui_wm_winlist_clear(CTUI_WM_WINLIST *winlist);

void ctui_wm_winlist_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a press of button (0 left, 1 middle, 2 right) at
 * widget-relative (row, col) asks for, written into out; 0 if it hit
 * nothing. Uses the layout of the last render. */
int ctui_wm_winlist_click(const CTUI_WM_WINLIST *winlist, int row, int col,
                          int button, char *out, size_t cap);

/* list: scrolls by delta items, clamped; returns 1 if that moved anything */
int ctui_wm_winlist_scroll(CTUI_WM_WINLIST *winlist, int delta);

/* row mode: the command activating the window delta places after the
 * active one (wrapping; the first/last one if none of ours is active),
 * written into out; 0 if there are no windows */
int ctui_wm_winlist_cycle(const CTUI_WM_WINLIST *winlist, int delta, char *out,
                          size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_winlist_setup(CTUI_WIDGET *self);

#endif
