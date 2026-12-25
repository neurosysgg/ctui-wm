#ifndef CTUI_WM_TRAY_H
#define CTUI_WM_TRAY_H

#include "base/bus.h"
#include "json/buf.h"

/* The system tray (StatusNotifierItem), run by the supervisor. ctui-wm is
 * a *host*: it registers org.kde.StatusNotifierHost-<pid> with the
 * watcher (kded6's, on Plasma), follows the watcher's item list, and
 * reads each item's properties. Zones get the items as JSON from the hub
 * (hub.h) and send clicks back the same way.
 *
 * It also carries a fallback watcher: org.kde.StatusNotifierWatcher is
 * requested queued (like the notification name), so it only serves when
 * nobody else does -- a private test bus, kded6 restarting, a session
 * without kded6. The host side doesn't care who the watcher is.
 *
 * Like notify.h, the store is plain data (the tests drive it directly);
 * ctui_wm_tray_bus() puts it on a bus. */

typedef struct {
  char *key; /* "<service>/<path>", as the watcher lists it */
  char *service, *path;
  /* service's unique name (":1.x") when service is a well-known one
   * (kded6 registers "org.kde.StatusNotifierItem-PID-N"): the sender of
   * its signals. From its last GetAll reply; NULL until then. */
  char *owner;
  char *id, *title, *icon, *status, *category, *tooltip, *menu;
  char *icon_theme_path; /* IconThemePath: the app's own icon dir */
  /* IconPixmap's pick (the biggest up to 64 px, else the smallest), as
   * RGBA; NULL if it sent none */
  unsigned char *pixmap;
  int pixmap_w, pixmap_h;
  /* the PNG to show (icons.h), set by the supervisor; NULL = none yet */
  char *icon_path;
  int item_is_menu;
  int loaded; /* its properties have arrived at least once */
} CTUI_WM_TRAY_ITEM;

/* a plain list of strings (the fallback watcher's registrations) */
typedef struct {
  char **items;
  int count, cap;
} CTUI_WM_STRLIST;

#define CTUI_WM_TRAY_SLOTS 8

typedef struct CTUI_WM_TRAY CTUI_WM_TRAY;
struct CTUI_WM_TRAY {
  CTUI_WM_TRAY_ITEM *items; /* registration order */
  int count, cap;
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_TRAY *tray, void *userdata);
  /* the item's own dbusmenu should be shown (menu.h): a right-click, a
   * click on an ItemIsMenu item, or an Activate the item doesn't have */
  void (*menu)(CTUI_WM_TRAY *tray, CTUI_WM_TRAY_ITEM *item, void *userdata);
  void *userdata;

  /* set by ctui_wm_tray_bus() */
  sd_bus *bus;
  sd_bus_slot *slots[CTUI_WM_TRAY_SLOTS];
  char host_name[64];
  /* the fallback watcher, while we own its name */
  int watching;
  CTUI_WM_STRLIST watched, hosts;
};

void ctui_wm_tray_init(CTUI_WM_TRAY *tray);
/* drops the bus names/matches (if any) and every item, silently */
void ctui_wm_tray_free(CTUI_WM_TRAY *tray);

/* "<service>/<path>" or a bare "<service>" (path /StatusNotifierItem) ->
 * its parts, in freshly allocated strings */
void ctui_wm_tray_split_key(const char *key, char **service, char **path);

/* the item with key, or NULL */
CTUI_WM_TRAY_ITEM *ctui_wm_tray_find(CTUI_WM_TRAY *tray, const char *key);
/* whether a signal from sender (always a unique name) on path is item's */
int ctui_wm_tray_item_sent(const CTUI_WM_TRAY_ITEM *item, const char *sender,
                           const char *path);
/* adds an item (no-op returning the existing one if it's there); it
 * stays hidden from the JSON until its properties are loaded */
CTUI_WM_TRAY_ITEM *ctui_wm_tray_add(CTUI_WM_TRAY *tray, const char *key);
/* -1 if there's no such item */
int ctui_wm_tray_remove(CTUI_WM_TRAY *tray, const char *key);
/* drops every item */
void ctui_wm_tray_clear(CTUI_WM_TRAY *tray);
/* sets one string property by its SNI name ("Title", "IconName", ...;
 * others are ignored) -- what a GetAll reply feeds in */
void ctui_wm_tray_set(CTUI_WM_TRAY_ITEM *item, const char *prop,
                      const char *value);

/* the item exports a dbusmenu (its Menu is a real path) */
int ctui_wm_tray_has_menu(const CTUI_WM_TRAY_ITEM *item);

/* the loaded items as one JSON object for the hub:
 * {"tray":[{"key","id","title","icon","status","category","tooltip",
 *  "menu"},...]} in registration order; "menu" is true if the item has a
 * dbusmenu */
void ctui_wm_tray_json(const CTUI_WM_TRAY *tray, CTUI_BUF *out);

/* joins the bus: host name, watcher (queued), item signals. 0 on
 * success. */
int ctui_wm_tray_bus(CTUI_WM_TRAY *tray, sd_bus *bus);

/* the user clicked an item: action is "activate", "secondary",
 * "context" or "scroll" (delta = wheel steps, 120 per notch like Qt, +
 * = up). Async; -1 if there's no such item/action or no bus. "context" on
 * an item with a dbusmenu goes to tray->menu instead of ContextMenu (which
 * would let the app pop a menu of its own wherever it likes), and so does
 * "activate" on an ItemIsMenu item or one that turns out to have no
 * Activate (libayatana: Steam). */
int ctui_wm_tray_action(CTUI_WM_TRAY *tray, const char *key, const char *action,
                        int delta);

#endif
