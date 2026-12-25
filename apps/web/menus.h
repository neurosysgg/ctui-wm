#ifndef CTUI_WM_WEB_MENUS_H
#define CTUI_WM_WEB_MENUS_H

#include "bookmarks.h"

#include "ctui.h"

/* ctui-web's menu bar (n6): File, Edit, View, Go, Bookmarks, Window, Help,
 * as Netscape 3's, each a drop-down of items made from the browser's
 * state when it opens -- Go lists the pages back and forward, Bookmarks
 * the user's file (bookmarks.h), Window the tabs. The model only: what's in
 * each, where the titles are, keys and clicks; the screen draws it
 * (ui/browser.c).
 *
 * Keys: F10 opens File, Alt + a title's letter its menu; open, Left and
 * Right go to the next menu, Up and Down to the next item that can be
 * chosen, an item's letter or Enter chooses it, Esc closes. */

enum {
  CTUI_WM_WEB_MENU_FILE,
  CTUI_WM_WEB_MENU_EDIT,
  CTUI_WM_WEB_MENU_VIEW,
  CTUI_WM_WEB_MENU_GO,
  CTUI_WM_WEB_MENU_BOOKMARKS,
  CTUI_WM_WEB_MENU_WINDOW,
  CTUI_WM_WEB_MENU_HELP,
  CTUI_WM_WEB_MENUS
};
/* what's open when it's a page's own menu (a CSS-only one, dropped down
 * from a link: ctui_wm_web_menus_open_page()) */
#define CTUI_WM_WEB_MENU_PAGE CTUI_WM_WEB_MENUS

/* what an item does (its arg: Go's a step, Bookmarks' an index) */
enum {
  CTUI_WM_WEB_ACT_NONE = 0,
  CTUI_WM_WEB_ACT_OPEN,      /* Open Location... (the address bar) */
  CTUI_WM_WEB_ACT_OPEN_FILE, /* Open File...: a folder's index */
  CTUI_WM_WEB_ACT_OUTSIDE,   /* the link (else the page) in your browser */
  CTUI_WM_WEB_ACT_QUIT,
  CTUI_WM_WEB_ACT_COPY, /* the link's (else the page's) address */
  CTUI_WM_WEB_ACT_RELOAD,
  CTUI_WM_WEB_ACT_STOP,
  CTUI_WM_WEB_ACT_READER,
  CTUI_WM_WEB_ACT_SOURCE,
  CTUI_WM_WEB_ACT_TREE,
  CTUI_WM_WEB_ACT_BACK,
  CTUI_WM_WEB_ACT_FORWARD,
  CTUI_WM_WEB_ACT_HOME,
  CTUI_WM_WEB_ACT_HISTORY, /* arg pages back (< 0) or forward */
  CTUI_WM_WEB_ACT_ADD_BOOKMARK,
  CTUI_WM_WEB_ACT_BOOKMARK, /* arg its index */
  CTUI_WM_WEB_ACT_FOLDER,   /* a bookmarks folder (arg): its submenu */
  CTUI_WM_WEB_ACT_KEYS,
  CTUI_WM_WEB_ACT_ABOUT,
  CTUI_WM_WEB_ACT_PAGE_ITEM,  /* arg the page's menu's item */
  CTUI_WM_WEB_ACT_COOKIES,    /* the shown page's site's cookies decided */
  CTUI_WM_WEB_ACT_LOGINS,     /* a saved login filled into the page's form */
  CTUI_WM_WEB_ACT_TRUST,      /* the filter lists off / on for the site */
  CTUI_WM_WEB_ACT_SITES,      /* the Sites window */
  CTUI_WM_WEB_ACT_EDIT_STYLE, /* the shown site's style file in $EDITOR */
  CTUI_WM_WEB_ACT_STYLES,     /* the user's own styles off / on */
  CTUI_WM_WEB_ACT_NEW_TAB,
  CTUI_WM_WEB_ACT_CLOSE_TAB,
  CTUI_WM_WEB_ACT_NEXT_TAB, /* arg 1 the next, -1 the previous */
  CTUI_WM_WEB_ACT_TAB,      /* arg its index: shown */
  /* the link menu's (the page's selected link): followed here, in a new
   * tab (arg 1 shown, 0 behind), bookmarked */
  CTUI_WM_WEB_ACT_LINK_OPEN,
  CTUI_WM_WEB_ACT_LINK_TAB,
  CTUI_WM_WEB_ACT_LINK_BOOKMARK,
};

/* an item's flags */
enum {
  CTUI_WM_WEB_ITEM_SEP = 1,     /* a line between groups, no item */
  CTUI_WM_WEB_ITEM_OFF = 2,     /* greyed: can't be chosen now */
  CTUI_WM_WEB_ITEM_CHECK = 4,   /* a mark's room before it */
  CTUI_WM_WEB_ITEM_CHECKED = 8, /* the mark: on (a radio's dot for Go's
                                 * page shown) */
};

typedef struct {
  /* its label with '&' before its letter ("&Back"; "&&" an '&') */
  char label[160];
  char keys[24]; /* the keys that do it too ("Alt+Left"), "" none */
  int act, arg, flags;
} CTUI_WM_WEB_ITEM;

/* what the menus are made from */
typedef struct {
  int back, fwd;      /* pages that way */
  int loading, shown; /* a page coming, one shown */
  int reader, source, tree;
  int logins;  /* saved logins the page's login form may take */
  int trusted; /* the filter lists off on the shown page's site */
  int styles;  /* the user's own styles on */
  /* Go's pages: titles (or URLs), back ones oldest first, then the one
   * shown, then forward ones nearest first: nback + 1 + nfwd of them */
  const char *const *pages;
  int npages, here;                  /* here: the shown one's index in pages */
  const CTUI_WM_BOOKMARK *bookmarks; /* links and folders */
  int nbookmarks;
  /* Window's tabs: their titles, the shown one's index */
  const char *const *tabs;
  int ntabs, tab;
} CTUI_WM_WEB_STATE;

#define CTUI_WM_WEB_ITEMS 64
/* submenus open at once at most: folders in folders */
#define CTUI_WM_WEB_SUBMENUS 4

/* a submenu (a bookmarks folder's), cascaded beside its item */
typedef struct {
  int folder; /* the folder it lists (an index into the bookmarks) */
  int row;    /* its item's row in the menu it came from */
  int sel;    /* its item the cursor is on, -1 none */
  CTUI_WM_WEB_ITEM items[CTUI_WM_WEB_ITEMS];
  int n;
} CTUI_WM_WEB_SUBMENU;

typedef struct {
  int open; /* the menu open, -1 none */
  int sel;  /* its item the cursor is on, -1 none */
  CTUI_WM_WEB_ITEM items[CTUI_WM_WEB_ITEMS];
  int n;
  /* Bookmarks' folders open beside it, each beside the last: the keys
   * go to the last one (Right / Enter on a folder opens it, Left or Esc
   * closes it) */
  CTUI_WM_WEB_SUBMENU sub[CTUI_WM_WEB_SUBMENUS];
  int nsub;
} CTUI_WM_WEB_MENUBAR;

/* a menu's title ("&File") */
const char *ctui_wm_web_menu_title(int menu);
/* where a menu's title is on the bar (its first column, from 0) and how
 * wide (a column either side of it) */
int ctui_wm_web_menu_col(int menu);
int ctui_wm_web_menu_width(int menu);
/* the menu whose title is at the bar's column col, -1 none */
int ctui_wm_web_menu_at(int col);

/* `menubar` closed */
void ctui_wm_web_menus_init(CTUI_WM_WEB_MENUBAR *menubar);
/* menu opened, its items made from st, the cursor on its first that can
 * be chosen */
void ctui_wm_web_menus_open(CTUI_WM_WEB_MENUBAR *menubar, int menu,
                            const CTUI_WM_WEB_STATE *st);
void ctui_wm_web_menus_close(CTUI_WM_WEB_MENUBAR *menubar);
/* the bookmarks folder (an index into st's) opened as a submenu beside
 * item row of the menu at level (0 the drop-down, k the k-th submenu),
 * those deeper closed, the cursor on its first item: 0, or -1 (not a
 * folder, too deep) */
int ctui_wm_web_menus_sub(CTUI_WM_WEB_MENUBAR *menubar, int level, int row,
                          int folder, const CTUI_WM_WEB_STATE *st);
/* the submenus deeper than level closed (0: all of them) */
void ctui_wm_web_menus_sub_close(CTUI_WM_WEB_MENUBAR *menubar, int level);
/* the items, their count and the cursor of the menu at level (as above);
 * NULL past the last open */
CTUI_WM_WEB_ITEM *ctui_wm_web_menus_level(CTUI_WM_WEB_MENUBAR *menubar,
                                          int level, int *count, int **sel);
/* a page's own menu opened (CTUI_WM_WEB_MENU_PAGE): `count` labels as they are
 * (no letters; NULL a line between items), each chosen as
 * CTUI_WM_WEB_ACT_PAGE_ITEM with its index; Left / Right close it */
void ctui_wm_web_menus_open_page(CTUI_WM_WEB_MENUBAR *menubar,
                                 const char *const *labels, int count);

/* the menu a right click opens where it was (as CTUI_WM_WEB_MENU_PAGE: Left
 * / Right close it): a link's (link 1: open it here or in a tab, copy its
 * address, bookmark it -- the acts on the page's selected link), else
 * the page's (back, forward, reload, its source) */
void ctui_wm_web_menus_open_context(CTUI_WM_WEB_MENUBAR *menubar, int link,
                                    const CTUI_WM_WEB_STATE *st);

/* a key, the menus open or not: 0 not theirs, 1 taken, 2 an item chosen
 * (*act, *arg filled; the menus closed) */
int ctui_wm_web_menus_key(CTUI_WM_WEB_MENUBAR *menubar,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress,
                          const CTUI_WM_WEB_STATE *st, int *act, int *arg);

/* the widest of `count` items in columns (a check's room, the label, its keys),
 * their box's columns with its edges */
int ctui_wm_web_menus_cols(const CTUI_WM_WEB_ITEM *items, int count);
/* of `count` items the one at row (from the first item's row, 0), -1 none / a
 * separator */
int ctui_wm_web_menus_item_at(const CTUI_WM_WEB_ITEM *items, int count,
                              int row);
/* a label without its '&'s into out; *letter the column of its letter
 * (-1 none) */
void ctui_wm_web_menus_label(const char *label, char *out, size_t cap,
                             int *letter);

#endif
