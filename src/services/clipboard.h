#ifndef CTUI_WM_CLIPBOARD_H
#define CTUI_WM_CLIPBOARD_H

#include "base/bus.h"
#include "json/buf.h"

#include <stddef.h>

/* Clipboard history, klipper's job in Plasma 6: every text that becomes
 * the clipboard's content, newest first, deduplicated (copying something
 * already in the history moves it to the top), at most `history` entries.
 * Zones get it as JSON from the hub (every "clipboard" widget and the
 * Meta+V popup) and pick an entry back, which makes it the clipboard's
 * content again.
 *
 * The store is plain data (tests/clipboard_test.c); the Wayland side that
 * watches and sets the clipboard is wlclip.h, wired up by the supervisor.
 * Text only: images and other data are left alone. The history is saved
 * to a file (mode 0600, it holds whatever was copied) and read back on
 * start. ctui_wm_clipboard_bus() adds klipper's DBus interface
 * (org.kde.klipper /klipper), queued behind plasmashell like the
 * notification server, for scripts that talk to klipper. */

/* entries bigger than this aren't kept (a copied log file, a whole
 * document); the clipboard itself still works */
#define CTUI_WM_CLIPBOARD_MAX_TEXT (1 << 20)
/* how much of each entry the hub JSON carries */
#define CTUI_WM_CLIPBOARD_PREVIEW 240

typedef struct {
  unsigned id; /* stable while the entry exists; never reused */
  char *text;  /* NUL-terminated (a text with NULs ends at the first) */
  size_t len;
} CTUI_WM_CLIP;

typedef struct CTUI_WM_CLIPBOARD CTUI_WM_CLIPBOARD;
struct CTUI_WM_CLIPBOARD {
  CTUI_WM_CLIP *items; /* newest first */
  int count;
  int history;      /* entries kept, 50 */
  unsigned next_id; /* the last id handed out */
  unsigned current; /* the entry that is the clipboard's content; 0 =
                       none or something that isn't text */
  /* called after every change of items/current */
  void (*changed)(CTUI_WM_CLIPBOARD *clipboard, void *userdata);
  /* called to make text the clipboard's content (select, the DBus
   * setClipboardContents); NULL = nobody to tell */
  void (*own)(CTUI_WM_CLIPBOARD *clipboard, const char *text, size_t len,
              void *userdata);
  /* the DBus showKlipperPopupMenu() */
  void (*popup)(CTUI_WM_CLIPBOARD *clipboard, void *userdata);
  void *userdata;

  /* the save file; NULL = don't save. dirty: a save is owed */
  char *path;
  int dirty;

  sd_bus *bus;
  sd_bus_slot *slot;
};

void ctui_wm_clipboard_init(CTUI_WM_CLIPBOARD *clipboard);
/* drops everything (and the DBus object), silently -- no save */
void ctui_wm_clipboard_free(CTUI_WM_CLIPBOARD *clipboard);

/* text (len bytes) just became the clipboard's content: it goes on top
 * (an equal entry moves there) and becomes current. Empty text and text
 * over CTUI_WM_CLIPBOARD_MAX_TEXT aren't kept (current becomes 0).
 * Returns the entry's id, 0 if not kept. */
unsigned ctui_wm_clipboard_add(CTUI_WM_CLIPBOARD *clipboard, const char *text,
                               size_t len);
/* the clipboard now holds something that isn't text (current = 0) */
void ctui_wm_clipboard_foreign(CTUI_WM_CLIPBOARD *clipboard);

CTUI_WM_CLIP *ctui_wm_clipboard_find(CTUI_WM_CLIPBOARD *clipboard, unsigned id);

/* the user picked entry id: it moves to the top, becomes current and is
 * handed to own(). -1 if there's no such entry. */
int ctui_wm_clipboard_select(CTUI_WM_CLIPBOARD *clipboard, unsigned id);
/* drops entry id (-1 if none) / every entry */
int ctui_wm_clipboard_remove(CTUI_WM_CLIPBOARD *clipboard, unsigned id);
void ctui_wm_clipboard_clear(CTUI_WM_CLIPBOARD *clipboard);
/* applies a new history size, dropping the oldest entries over it */
void ctui_wm_clipboard_set_history(CTUI_WM_CLIPBOARD *clipboard, int history);

/* the store as one JSON object for the hub: {"clipboard":{"current",
 * "items":[{"id","text","lines","size"}]}} -- text is the first
 * CTUI_WM_CLIPBOARD_PREVIEW bytes (cut on a UTF-8 boundary), lines how
 * many lines the whole entry has, size its length in bytes */
void ctui_wm_clipboard_json(const CTUI_WM_CLIPBOARD *clipboard, CTUI_BUF *out);

/* the save file: {"items": ["newest", ...]}. save() writes it (to a temp
 * file renamed over it, 0600) and clears dirty; load() replaces the
 * store's items with its entries (a missing file is an empty history).
 * Both -1 (logged) on failure. */
int ctui_wm_clipboard_save(CTUI_WM_CLIPBOARD *clipboard);
int ctui_wm_clipboard_load(CTUI_WM_CLIPBOARD *clipboard);

/* exports /klipper (org.kde.klipper.klipper: getClipboardContents,
 * setClipboardContents, getClipboardHistoryMenu, getClipboardHistoryItem,
 * clearClipboardHistory, clearClipboardContents, showKlipperPopupMenu,
 * the clipboardHistoryUpdated signal) and queues for org.kde.klipper.
 * 0 on success. */
int ctui_wm_clipboard_bus(CTUI_WM_CLIPBOARD *clipboard, sd_bus *bus);

#endif
