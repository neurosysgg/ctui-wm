#ifndef CTUI_WM_WEB_MENUS_H
#define CTUI_WM_WEB_MENUS_H

#include "bookmarks.h"

#include "ctui.h"

/* ctui-web's menu bar (n6): File, Edit, View, Go, Bookmarks, Help, as
 * Netscape 3's, each a drop-down of items made from the browser's state
 * when it opens -- Go lists the pages back and forward, Bookmarks the
 * user's file (bookmarks.h). The model only: what's in each, where the
 * titles are, keys and clicks; the screen draws it (ui/browser.c).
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
  CTUI_WM_WEB_ACT_FOLDER,   /* a bookmarks folder shown (arg; -1 the top) */
  CTUI_WM_WEB_ACT_KEYS,
  CTUI_WM_WEB_ACT_ABOUT,
  CTUI_WM_WEB_ACT_PAGE_ITEM, /* arg the page's menu's item */
  CTUI_WM_WEB_ACT_COOKIES,   /* the shown page's site's cookies decided */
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
  /* Go's pages: titles (or URLs), back ones oldest first, then the one
   * shown, then forward ones nearest first: nback + 1 + nfwd of them */
  const char *const *pages;
  int npages, here;                  /* here: the shown one's index in pages */
  const CTUI_WM_BOOKMARK *bookmarks; /* links and folders */
  int nbookmarks;
} CTUI_WM_WEB_STATE;

#define CTUI_WM_WEB_ITEMS 64

typedef struct {
  int open; /* the menu open, -1 none */
  int sel;  /* its item the cursor is on, -1 none */
  /* the bookmarks folder Bookmarks shows (an index), -1 the top: Right
   * or Enter on a folder goes in, Left (or "Back") out */
  int folder;
  CTUI_WM_WEB_ITEM items[CTUI_WM_WEB_ITEMS];
  int n;
} CTUI_WM_WEB_MENUBAR;

/* a menu's title ("&File") */
const char *ctui_wm_web_menu_title(int menu);
/* where a menu's title is on the bar (its first column, from 0) and how
 * wide (a column either side of it) */
int ctui_wm_web_menu_col(int menu);
int ctui_wm_web_menu_width(int menu);
/* the menu whose title is at the bar's column col, -1 none */
int ctui_wm_web_menu_at(int col);

/* mb closed */
void ctui_wm_web_menus_init(CTUI_WM_WEB_MENUBAR *mb);
/* menu opened, its items made from st, the cursor on its first that can
 * be chosen */
void ctui_wm_web_menus_open(CTUI_WM_WEB_MENUBAR *mb, int menu,
                            const CTUI_WM_WEB_STATE *st);
void ctui_wm_web_menus_close(CTUI_WM_WEB_MENUBAR *mb);
/* Bookmarks showing folder (an index into st's bookmarks; -1 the top) */
void ctui_wm_web_menus_folder(CTUI_WM_WEB_MENUBAR *mb, int folder,
                              const CTUI_WM_WEB_STATE *st);
/* a page's own menu opened (CTUI_WM_WEB_MENU_PAGE): n labels as they are
 * (no letters; NULL a line between items), each chosen as
 * CTUI_WM_WEB_ACT_PAGE_ITEM with its index; Left / Right close it */
void ctui_wm_web_menus_open_page(CTUI_WM_WEB_MENUBAR *mb,
                                 const char *const *labels, int n);

/* a key, the menus open or not: 0 not theirs, 1 taken, 2 an item chosen
 * (*act, *arg filled; the menus closed) */
int ctui_wm_web_menus_key(CTUI_WM_WEB_MENUBAR *mb,
                          const CTUI_KEYPRESS_EVENT_DATA *kp,
                          const CTUI_WM_WEB_STATE *st, int *act, int *arg);

/* the open menu's widest item in columns (a check's room, the label, its
 * keys), its box's columns with its edges */
int ctui_wm_web_menus_cols(const CTUI_WM_WEB_MENUBAR *mb);
/* the open menu's item at row (from the drop-down's first item row, 0),
 * -1 none / a separator */
int ctui_wm_web_menus_item_at(const CTUI_WM_WEB_MENUBAR *mb, int row);
/* a label without its '&'s into out; *letter the column of its letter
 * (-1 none) */
void ctui_wm_web_menus_label(const char *label, char *out, size_t cap,
                             int *letter);

#endif
