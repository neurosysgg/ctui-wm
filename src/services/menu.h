#ifndef CTUI_WM_MENU_H
#define CTUI_WM_MENU_H

#include "base/bus.h"
#include "json/buf.h"

/* A tray item's menu (com.canonical.dbusmenu), read by the supervisor and
 * shown by a `ctui-wm menu` popup. At most one menu is open at a time,
 * like any desktop's. Opening it tells the app ("opened", AboutToShow) and
 * fetches the whole tree (GetLayout(0, -1)); LayoutUpdated and
 * ItemsPropertiesUpdated from the app fetch it again. The popup gets the
 * tree as JSON from the hub and sends back clicks; a click or a close
 * tells the app and closes the menu.
 *
 * The tree itself is plain data (the tests build and print it); the rest
 * needs a bus. */

typedef enum {
  CTUI_WM_MENU_TOGGLE_NONE,
  CTUI_WM_MENU_TOGGLE_CHECK,
  CTUI_WM_MENU_TOGGLE_RADIO,
} CTUI_WM_MENU_TOGGLE;

typedef struct CTUI_WM_MENU_NODE CTUI_WM_MENU_NODE;
struct CTUI_WM_MENU_NODE {
  int id;
  char *label; /* mnemonics already taken out ("_Quit" -> "Quit") */
  int enabled, visible, separator;
  CTUI_WM_MENU_TOGGLE toggle;
  int state;   /* toggle-state: 1 on, 0 off, -1 neither */
  int submenu; /* children-display "submenu", or it has children */
  /* its icon: icon-data (PNG bytes) or icon-name; the supervisor turns it
   * into icon_path (a PNG, "" = none, NULL = not looked up yet) */
  char *icon_name, *icon_path;
  unsigned char *icon_data;
  size_t icon_len;
  CTUI_WM_MENU_NODE *children;
  int count, cap;
};

typedef struct CTUI_WM_MENU CTUI_WM_MENU;
struct CTUI_WM_MENU {
  int open;
  unsigned gen; /* bumped by every open: a popup follows one menu only */
  char *key;    /* the tray item's key */
  char *title;  /* the item's title, for the popup */
  char *service, *path;
  CTUI_WM_MENU_NODE root; /* its children are the top-level items */
  int loaded;             /* the first layout has arrived */
  /* where the popup goes, filled in by whoever opens the menu: up = the
   * menu grows upwards from anchor_y (a bar at the bottom), else it hangs
   * down from anchor_y. Logical px on the output. */
  int up, anchor_y;
  int cell_h; /* logical px per line, so the popup can re-anchor itself */

  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_MENU *menu, void *userdata);
  /* a local menu's item was clicked (before the menu closes) */
  void (*clicked)(CTUI_WM_MENU *menu, int id, void *userdata);
  void *userdata;

  /* internal */
  sd_bus *bus;
  sd_bus_slot *slots[2];
  sd_bus_slot *fetching; /* a GetLayout in flight */
  int refetch;           /* something changed while it was */
};

/* --- the tree --- */

/* "_File" -> "File", "Save __as" -> "Save _as"; freshly allocated */
char *ctui_wm_menu_label(const char *mnemonic);

/* a child appended to parent, with dbusmenu's defaults (enabled, visible,
 * no toggle) */
CTUI_WM_MENU_NODE *ctui_wm_menu_node_add(CTUI_WM_MENU_NODE *parent, int id);
/* frees parent's label and whole subtree, leaving it empty */
void ctui_wm_menu_node_clear(CTUI_WM_MENU_NODE *node);
/* the node with id under (and including) node, or NULL */
CTUI_WM_MENU_NODE *ctui_wm_menu_node_find(CTUI_WM_MENU_NODE *node, int id);

/* a visible node under node has an icon (or one still to look up) */
int ctui_wm_menu_has_icons(const CTUI_WM_MENU_NODE *node);

/* how big the popup starts: as wide as the widest visible label in the
 * whole tree (plus room for a toggle and a submenu arrow), so it keeps its
 * width in a submenu, and as tall as the top level (a submenu resizes it) */
void ctui_wm_menu_size(const CTUI_WM_MENU *menu, int *cols, int *lines);

/* the state for the hub: {"menu": {"open", "gen", "key", "title", "up",
 * "anchor_y", "cell_h", "items": [{"id", "label", "enabled", "separator",
 * "toggle": ""|"check"|"radio", "state", "icon"?, "items"?: [...]}]}};
 * "icon" is icon_path when there is one; hidden items
 * are left out, a submenu has "items" */
void ctui_wm_menu_json(const CTUI_WM_MENU *menu, CTUI_BUF *out);

/* --- on a bus --- */

/* reads one GetLayout (ia{sv}av) struct into node (its old contents
 * replaced); <0 on a malformed one */
int ctui_wm_menu_read_layout(sd_bus_message *msg, CTUI_WM_MENU_NODE *node);

/* opens key's menu (the item's service and dbusmenu path) after closing
 * any open one; the tree arrives async. 0 on success. */
int ctui_wm_menu_open(CTUI_WM_MENU *menu, sd_bus *bus, const char *key,
                      const char *title, const char *service, const char *path);
/* a local menu: one of ours, no app or bus behind it (the tasks row's
 * app menu). Closes any open menu and returns the root to fill in with
 * ctui_wm_menu_node_add(); ctui_wm_menu_loaded() then shows it. A click
 * goes to menu->clicked. */
CTUI_WM_MENU_NODE *ctui_wm_menu_open_local(CTUI_WM_MENU *menu, const char *key,
                                           const char *title);
void ctui_wm_menu_loaded(CTUI_WM_MENU *menu);

/* closes it, telling the app; no-op if it's not open */
void ctui_wm_menu_close(CTUI_WM_MENU *menu);
/* the user clicked item id: tells the app and closes the menu. -1 if
 * there's no such (enabled) item. */
int ctui_wm_menu_click(CTUI_WM_MENU *menu, int id);
/* the popup is showing submenu id: tells the app (which may update it) */
int ctui_wm_menu_show(CTUI_WM_MENU *menu, int id);
/* drops everything without telling anyone (shutdown, bus gone) */
void ctui_wm_menu_free(CTUI_WM_MENU *menu);

#endif
