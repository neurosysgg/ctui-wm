#ifndef CTUI_WM_NOTIFY_H
#define CTUI_WM_NOTIFY_H

#include "base/bus.h"
#include "json/buf.h"

#include <time.h>

/* The notification server (org.freedesktop.Notifications, spec 1.2), run
 * by the supervisor. The store is plain data and works without a bus (the
 * tests drive it directly); ctui_wm_notify_bus() puts it on one. Zones
 * never talk DBus for this: they get the store as JSON from the
 * supervisor's hub (hub.h) and send dismiss/invoke back the same way.
 *
 * Lifecycle, KDE-style: a new notification pops up until its timeout,
 * then stays in the history (still open, its actions still work) until
 * it's dismissed, invoked, closed by the app, or pushed out of the
 * history. Only then does the app get NotificationClosed. Transient
 * notifications skip the history. */

/* NotificationClosed reasons, from the spec */
enum {
  CTUI_WM_CLOSED_EXPIRED = 1,
  CTUI_WM_CLOSED_DISMISSED = 2,
  CTUI_WM_CLOSED_BY_CALL = 3,
};

typedef struct {
  unsigned id;
  char *app, *icon, *summary, *body;
  /* what its icon is made from, best first: pixels (the image-data hint,
   * RGBA, scaled down to at most CTUI_WM_NOTE_ICON_PX), image (image-path,
   * a path or icon name), icon (app_icon), desktop (desktop-entry: the
   * app's own icon). The supervisor turns it into icon_path (a PNG, ""
   * for none, NULL until looked up) and drops the pixels */
  char *image, *desktop, *icon_path;
  unsigned char *pixels;
  int pixels_w, pixels_h;
  char **actions;   /* key, label, key, label, ... */
  int action_count; /* pairs */
  int urgency;      /* 0 low, 1 normal, 2 critical */
  int transient, resident;
  time_t time;      /* when it arrived (wall clock, for display) */
  long popup_until; /* monotonic ms; 0 = not a popup (any more), -1 =
                     * pops up until dismissed */
} CTUI_WM_NOTE;

/* image-data larger than this is scaled down (a note shows it in two
 * cells) */
#define CTUI_WM_NOTE_ICON_PX 64

/* what Notify() hands in; strings are copied */
typedef struct {
  const char *app, *icon, *summary, *body;
  const char *image, *desktop; /* hints image-path, desktop-entry */
  /* hint image-data: w x h, rowstride bytes a row, 3 or 4 channels of 8
   * bits (the spec's iiibiiay); NULL = none */
  const unsigned char *data;
  int data_w, data_h, data_stride, data_channels;
  const char *const *actions; /* NULL-terminated key, label, ... */
  unsigned replaces_id;
  int urgency;
  int transient, resident;
  int timeout_ms; /* the spec's expire_timeout: -1 default, 0 never */
} CTUI_WM_NOTE_SPEC;

/* notes on screen at once: past this the oldest go to the history, so
 * notes that never time out (expire_timeout 0, critical) can't pile up;
 * the store holds at most history + this many */
#define CTUI_WM_NOTIFY_MAX_SHOWN 8

typedef struct CTUI_WM_NOTIFY CTUI_WM_NOTIFY;
struct CTUI_WM_NOTIFY {
  CTUI_WM_NOTE *notes; /* oldest first */
  int count, cap;
  unsigned next_id;
  /* settings, from the config's "notifications" object */
  int timeout_ms; /* popup time when the app says "default" */
  int history;    /* notes kept; the oldest go past this */
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_NOTIFY *notify, void *userdata);
  void *userdata;
  /* set by ctui_wm_notify_bus() */
  sd_bus *bus;
  sd_bus_slot *slot;
};

void ctui_wm_notify_init(CTUI_WM_NOTIFY *notify);
/* releases the bus name/object (if any) and every note, without
 * signalling anyone */
void ctui_wm_notify_free(CTUI_WM_NOTIFY *notify);

/* adds (or, for a live replaces_id, updates in place) a note and pops it
 * up; returns its id */
unsigned ctui_wm_notify_add(CTUI_WM_NOTIFY *notify,
                            const CTUI_WM_NOTE_SPEC *spec, long now_ms);
/* removes a note and tells its app why; -1 if there's no such id */
int ctui_wm_notify_close(CTUI_WM_NOTIFY *notify, unsigned id, int reason);
/* the user picked action key ("default" = clicked the note itself):
 * ActionInvoked, then the note closes unless it's resident. -1 if there's
 * no such note or action */
int ctui_wm_notify_invoke(CTUI_WM_NOTIFY *notify, unsigned id, const char *key);
/* takes a note off screen early, keeping it in the history (a transient
 * one closes); -1 if there's no such id */
int ctui_wm_notify_hide(CTUI_WM_NOTIFY *notify, unsigned id);
/* the note with that id, NULL if it's gone */
const CTUI_WM_NOTE *ctui_wm_notify_get(const CTUI_WM_NOTIFY *notify,
                                       unsigned id);
/* dismisses every note */
void ctui_wm_notify_clear(CTUI_WM_NOTIFY *notify);
/* ends every popup whose time is up (transient ones close for good);
 * returns 1 if anything changed */
int ctui_wm_notify_tick(CTUI_WM_NOTIFY *notify, long now_ms);
/* ms until the next popup times out, or -1 */
long ctui_wm_notify_next_ms(const CTUI_WM_NOTIFY *notify, long now_ms);
/* notes that are popped up right now */
int ctui_wm_notify_popups(const CTUI_WM_NOTIFY *notify);

/* the store as one JSON object for the hub:
 * {"notifications":[{"id","app","summary","body","urgency","time",
 *  "popup","actions":[[key,label],...]}, ...]}, newest first */
void ctui_wm_notify_json(const CTUI_WM_NOTIFY *notify, CTUI_BUF *out);

/* w x h pixels (stride bytes a row, 3 or 4 channels) as RGBA no larger
 * than max px either way (box-averaged, aspect kept); *old_w, *old_h set.
 * NULL on bad input */
unsigned char *ctui_wm_notify_scale_rgba(const unsigned char *px, int w, int h,
                                         int stride, int channels, int max,
                                         int *old_w, int *old_h);

/* exports /org/freedesktop/Notifications on bus and asks for the name,
 * queueing behind a current owner (plasmashell): we take over as soon as
 * it lets go. 0 on success. */
int ctui_wm_notify_bus(CTUI_WM_NOTIFY *notify, sd_bus *bus);

#endif
