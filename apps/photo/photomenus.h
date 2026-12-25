#ifndef CTUI_WM_PHOTO_MENUS_H
#define CTUI_WM_PHOTO_MENUS_H

#include "photocatalog.h"

#include "ctui.h"

/* ctui-photo's menu bar, Photoshop's: File, Edit, Image, Select, Filter,
 * View, Window, Help; Image > Adjustments and Filter's submenus are the
 * engine's catalog. The model only (what's in each, keys, where the
 * cursor is); the screen draws it.
 *
 * Keys: F10 or Alt opens File, Alt + a title's letter its menu; open,
 * Left / Right go to the next menu (or into / out of a submenu), Up / Down
 * to the next item that can be chosen, Enter chooses, Esc closes a level. */

enum {
  CTUI_WM_PHOTO_ACT_NONE,
  CTUI_WM_PHOTO_ACT_NEW,
  CTUI_WM_PHOTO_ACT_OPEN,
  CTUI_WM_PHOTO_ACT_REVERT,
  CTUI_WM_PHOTO_ACT_SAVE,
  CTUI_WM_PHOTO_ACT_SAVE_AS,
  CTUI_WM_PHOTO_ACT_QUIT,
  CTUI_WM_PHOTO_ACT_UNDO, /* Photoshop's Ctrl+Z: undo, or redo just that */
  CTUI_WM_PHOTO_ACT_STEP_FWD,
  CTUI_WM_PHOTO_ACT_STEP_BACK,
  CTUI_WM_PHOTO_ACT_FILL,
  CTUI_WM_PHOTO_ACT_FILL_AWARE,
  CTUI_WM_PHOTO_ACT_CLEAR, /* Delete: the selection to the background */
  CTUI_WM_PHOTO_ACT_ITEM,  /* a catalog item: arg its index in items */
  CTUI_WM_PHOTO_ACT_CAMERA_RAW,
  CTUI_WM_PHOTO_ACT_IMAGE_SIZE,
  CTUI_WM_PHOTO_ACT_CANVAS_SIZE,
  CTUI_WM_PHOTO_ACT_ROTATE, /* arg: 0 180°, 1 90° CW, 2 90° CCW, 3 flip h,
                             * 4 flip v */
  CTUI_WM_PHOTO_ACT_CROP,
  CTUI_WM_PHOTO_ACT_SELECT_ALL,
  CTUI_WM_PHOTO_ACT_DESELECT,
  CTUI_WM_PHOTO_ACT_RESELECT,
  CTUI_WM_PHOTO_ACT_INVERSE,
  CTUI_WM_PHOTO_ACT_SUBJECT,
  CTUI_WM_PHOTO_ACT_SKY,
  CTUI_WM_PHOTO_ACT_MODIFY, /* arg: 0 border, 1 smooth, 2 expand, 3 contract,
                             * 4 feather */
  CTUI_WM_PHOTO_ACT_LAST_FILTER,
  CTUI_WM_PHOTO_ACT_ZOOM_IN,
  CTUI_WM_PHOTO_ACT_ZOOM_OUT,
  CTUI_WM_PHOTO_ACT_FIT,
  CTUI_WM_PHOTO_ACT_ACTUAL,
  CTUI_WM_PHOTO_ACT_EDGES,
  CTUI_WM_PHOTO_ACT_PALETTE, /* arg: CTUI_WM_PHOTO_PAL_* */
  CTUI_WM_PHOTO_ACT_KEYS,
  CTUI_WM_PHOTO_ACT_ABOUT,
  CTUI_WM_PHOTO_ACT_CUT,     /* the selection as PNG on the clipboard, then
                              * the background colour there */
  CTUI_WM_PHOTO_ACT_COPY,    /* the selection (else all) as PNG */
  CTUI_WM_PHOTO_ACT_PASTE,   /* the clipboard's picture as a new picture */
  CTUI_WM_PHOTO_ACT_SUBMENU, /* opens sub (no action of its own) */
};

/* the palettes Window shows and hides */
enum {
  CTUI_WM_PHOTO_PAL_NAVIGATOR,
  CTUI_WM_PHOTO_PAL_INFO,
  CTUI_WM_PHOTO_PAL_COLOR,
  CTUI_WM_PHOTO_PAL_HISTORY,
  CTUI_WM_PHOTO_PALS,
};

enum {
  CTUI_WM_PHOTO_ITEM_SEP = 1,
  CTUI_WM_PHOTO_ITEM_OFF = 2,
  CTUI_WM_PHOTO_ITEM_CHECKED = 4,
};

typedef struct CTUI_WM_PHOTO_MLIST CTUI_WM_PHOTO_MLIST;

typedef struct {
  char label[72]; /* '&' before its letter; "&&" an '&' */
  char keys[24];  /* "Ctrl+Shift+Z", "" none */
  int act, arg, flags;
  CTUI_WM_PHOTO_MLIST *sub; /* ACT_SUBMENU's */
} CTUI_WM_PHOTO_MITEM;

struct CTUI_WM_PHOTO_MLIST {
  CTUI_WM_PHOTO_MITEM *items;
  int n, cap;
};

#define CTUI_WM_PHOTO_MENUS 8
#define CTUI_WM_PHOTO_DEPTH 3

typedef struct {
  CTUI_WM_PHOTO_MLIST bar[CTUI_WM_PHOTO_MENUS];
  /* catalog items by ACT_ITEM's arg (pointers into the catalog) */
  CTUI_WM_PHOTO_ITEM **items;
  int nitems;
  /* what's open: open the title (-1 none), depth levels shown (1: the
   * drop-down), cur[k] the cursor at level k (-1 none) */
  int open, depth;
  int cur[CTUI_WM_PHOTO_DEPTH];
} CTUI_WM_PHOTO_MENUBAR;

/* the bar's menus, Filter's and Adjustments' from `catalog` (kept: items point
 * into it). 0, or -1 (out of memory) */
int ctui_wm_photo_menus_build(CTUI_WM_PHOTO_MENUBAR *menubar,
                              CTUI_WM_PHOTO_CATALOG *catalog);
void ctui_wm_photo_menus_free(CTUI_WM_PHOTO_MENUBAR *menubar);

/* a title ("&File") */
const char *ctui_wm_photo_menu_title(int i);
/* the list at `level` of what's open (NULL past it) */
CTUI_WM_PHOTO_MLIST *ctui_wm_photo_menus_level(CTUI_WM_PHOTO_MENUBAR *menubar,
                                               int level);

/* opens title i (its first item under the cursor) / closes everything */
void ctui_wm_photo_menus_open(CTUI_WM_PHOTO_MENUBAR *menubar, int i);
void ctui_wm_photo_menus_close(CTUI_WM_PHOTO_MENUBAR *menubar);

/* what a key did while a menu is open (or Alt / F10 to open one) */
enum {
  CTUI_WM_PHOTO_MENU_NONE, /* not the menus' key */
  CTUI_WM_PHOTO_MENU_MOVED,
  CTUI_WM_PHOTO_MENU_CHOSEN, /* *act / *arg; the menus closed */
  CTUI_WM_PHOTO_MENU_CLOSED,
};
int ctui_wm_photo_menus_key(CTUI_WM_PHOTO_MENUBAR *menubar,
                            const CTUI_KEYPRESS_EVENT_DATA *keypress, int *act,
                            int *arg);
/* the cursor on item i of level `slot` (a hover): its submenu opened */
void ctui_wm_photo_menus_hover(CTUI_WM_PHOTO_MENUBAR *menubar, int slot, int i);
/* item i of `level` chosen (a click): CHOSEN with *act / *arg, MOVED for a
 * submenu (opened), NONE for a separator or an item that's off */
int ctui_wm_photo_menus_pick(CTUI_WM_PHOTO_MENUBAR *menubar, int level, int i,
                             int *act, int *arg);

/* the label without its '&' into out, the letter's column in *letter
 * (-1 none) */
void ctui_wm_photo_menus_label(const char *label, char *out, size_t cap,
                               int *letter);
/* a list's width in columns: its labels, its keys, the margins */
int ctui_wm_photo_menus_cols(const CTUI_WM_PHOTO_MLIST *masks);

/* an item found by its action (to grey it, check it, name it) */
CTUI_WM_PHOTO_MITEM *ctui_wm_photo_menus_find(CTUI_WM_PHOTO_MENUBAR *menubar,
                                              int act, int arg);

#endif
