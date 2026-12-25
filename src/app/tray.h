#ifndef CTUI_WM_TRAY_H
#define CTUI_WM_TRAY_H

#include "app/appshell.h"
#include "base/bus.h"

#include <poll.h>
#include <stdint.h>

/* A background app's face on the desktop (`ctui-mail watch`, `ctui-feeds
 * watch`): a tray item (org.kde.StatusNotifierItem) with its menu
 * (com.canonical.dbusmenu), notifications with an "Open" action, the
 * machine waking up (logind's PrepareForSleep) -- on the session and
 * system buses, driven from the caller's own poll() loop. One instance
 * per user: open() takes the name, a second one is refused.
 *
 * What it shows is the caller's: fill status/icon/tip/entries, then
 * ctui_wm_tray_update() tells the tray. The tray asks back for
 * properties and the menu whenever it likes; they're read from here.
 *
 * Only the apps linking sd-bus link this (the Makefile's APP_EXTRA_*). */

typedef struct {
  int id; /* 1..0x3fffffff (0 is the root); CTUI_WM_TRAY_SEP = a separator */
  char label[256];
  char icon[64]; /* an icon name, "" = none */
  int disabled;
} CTUI_WM_TRAY_ENTRY;

#define CTUI_WM_TRAY_SEP (-1)
#define CTUI_WM_TRAY_NOTES 8 /* notifications whose "Open" is still ours */

typedef struct CTUI_WM_TRAY CTUI_WM_TRAY;
struct CTUI_WM_TRAY {
  /* set before open() */
  const char *name;     /* the single-instance bus name */
  const char *id;       /* the item's Id and the notifications' app name */
  const char *title;    /* the item's Title */
  const char *category; /* ApplicationStatus, Communications, ... */
  const char *desktop;  /* notifications' desktop-entry */
  /* a size x size ARGB32 icon, network byte order (NULL: the icon's name
   * only) */
  void (*pixmap)(CTUI_WM_TRAY *tray, unsigned char *argb, int size);
  void (*activate)(CTUI_WM_TRAY *tray);  /* the item clicked */
  void (*secondary)(CTUI_WM_TRAY *tray); /* its middle click */
  void (*menu)(CTUI_WM_TRAY *tray, int id);
  /* one of our notifications' default action ("Open"): its tag */
  void (*opened)(CTUI_WM_TRAY *tray, const char *tag);
  void (*resumed)(CTUI_WM_TRAY *tray); /* after a suspend */
  void *ud;

  /* what it shows: the caller's, told with update() */
  char status[16];             /* Passive, Active, NeedsAttention */
  char icon[64];               /* IconName */
  char attention[64];          /* AttentionIconName */
  char tip_title[128];         /* the tooltip's */
  char tip[2048];              /* its text, lines */
  CTUI_WM_TRAY_ENTRY *entries; /* the menu, in order */
  int nentries;

  /* its own */
  sd_bus *bus, *sys;
  char item_name[128];
  char told_status[16];
  unsigned revision;
  uint32_t notes[CTUI_WM_TRAY_NOTES];
  char note_tags[CTUI_WM_TRAY_NOTES][512];
  int nnotes;
};

/* on the buses: the name taken, the item and its menu exported and
 * registered with the tray (again whenever a tray starts). 0, or -1 with
 * why on stderr (no session bus, the name taken: already running) */
int ctui_wm_tray_open(CTUI_WM_TRAY *tray);
void ctui_wm_tray_close(CTUI_WM_TRAY *tray);

/* the fields above changed: the tray told (status, icon, tooltip, menu) */
void ctui_wm_tray_update(CTUI_WM_TRAY *tray);

/* a notification: icon name, summary, body (plain text: escaped here),
 * category (NULL none); tag comes back through opened() when its "Open"
 * is clicked. Sent without waiting. */
void ctui_wm_tray_notify(CTUI_WM_TRAY *tray, const char *icon,
                         const char *summary, const char *body,
                         const char *category, const char *tag);

/* for poll(): fills up to 2 entries of `poll_fd` (the buses), lowers
 * *timeout_ms (-1 = none) to what sd-bus wants; how many it filled */
int ctui_wm_tray_prepare(CTUI_WM_TRAY *tray, struct pollfd *poll_fd,
                         long *timeout_ms);
/* after poll(): what came on the buses handled (the callbacks run) */
void ctui_wm_tray_dispatch(CTUI_WM_TRAY *tray);

/* argv (argv[0] a program name or path) run as an app of the desktop's:
 * in a tab of the terminal zone through the hub, else in the first
 * terminal found (xdg-terminal-exec, kitty, foot, xterm). 0, or -1 */
int ctui_wm_tray_launch(const CTUI_WM_APPSHELL *shell, char *const argv[]);

/* this program's own path (/proc/self/exe), else fallback */
const char *ctui_wm_tray_self(char *buf, size_t cap, const char *fallback);

#endif
