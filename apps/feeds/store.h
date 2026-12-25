#ifndef CTUI_WM_FEEDS_STORE_H
#define CTUI_WM_FEEDS_STORE_H

#include "web/feed.h"

#include <stddef.h>

/* ctui-feeds' state (PLAN.md "Integrations", i2), in a folder
 * ($XDG_STATE_HOME/ctui-feeds):
 * - feeds.json: the subscriptions, what the user said -- per feed its URL,
 *   a title of the user's ("" = the feed's own) and a folder ("" = none),
 *   in the order added
 * - items/HASH.json (HASH: the URL's): what fetching it brought -- the
 *   feed's own title and site, when it was checked last and how that
 *   went, and its items with read/starred.
 * - lists.json: the services' lists kept subscribed (lists.h).
 * Every write is to a temporary file renamed in, under an flock on the
 * folder's "lock": the reader and the watcher (i3) share the files. A
 * feed's items are saved by merging (store_save_items()): what another
 * process changed since the load stays unless we changed the same item.
 *
 * Kept per feed: every item still in the feed (it would come back as new
 * otherwise), starred ones always, and of the rest the ones seen in the
 * last 90 days, the newest 500 at most. */

/* the most items kept per feed besides starred and still-listed ones;
 * a fetch reads no more than this many of a feed (the newest) */
#define CTUI_WM_FEEDS_KEEP_MAX 500

enum {
  CTUI_WM_FEEDS_READ = 1,
  CTUI_WM_FEEDS_STAR = 2,
};

typedef struct {
  char *id; /* never NULL */
  char *title, *link, *author;
  long long date;           /* the feed's, else when first seen */
  long long seen;           /* when it first came */
  char *summary, *content;  /* HTML */
  char *enc_url, *enc_type; /* the first enclosure's */
  long long enc_len;
  unsigned flags;   /* CTUI_WM_FEEDS_* */
  unsigned changed; /* flags changed here since the load: saved over the
                     * file's */
  int in_feed;      /* in the last fetch's document */
} CTUI_WM_FEEDS_ITEM;

typedef struct {
  char *url;
  char *name;   /* the user's title, "" = none */
  char *folder; /* "" = none */
  /* from items/HASH.json: */
  char *title, *site;        /* the feed's own */
  long long checked;         /* Unix seconds of the last fetch, 0 = never */
  long long ok;              /* of the last one that worked */
  char *err;                 /* the last fetch's failure, "" = it worked */
  int fails;                 /* failures in a row */
  long long next;            /* when it's due again (0: checked + 30 min) */
  CTUI_WM_FEEDS_ITEM *items; /* newest first */
  int nitems, capitems;
  int unread;
  /* the file's checked as last read or written: an item there that isn't
   * here and was seen after it came from another process (else we
   * trimmed it) */
  long long synced;
  unsigned long long ino; /* its file as last read or written here */
  int gone; /* a list no longer has it: that list's index + 1, else 0 */
} CTUI_WM_FEEDS_FEED;

/* a feed a service lists (svc.h), with its name there */
typedef struct {
  char *url, *title;
} CTUI_WM_FEEDS_FOLLOW;

/* a list's member's state (lists.h) */
enum {
  CTUI_WM_FEEDS_FOLLOWED = 0, /* in the list */
  CTUI_WM_FEEDS_GONE,         /* was, isn't: its feed marked, not removed */
  CTUI_WM_FEEDS_DISMISSED,    /* unticked or its feed removed: never again */
};

typedef struct {
  char *url, *title;
  int state;
} CTUI_WM_FEEDS_MEMBER;

typedef struct {
  char *service, *kind, *account; /* the list: svc.h's names */
  char *folder;                   /* its feeds are subscribed into */
  long long synced;               /* the last sync that worked, 0 never */
  long long next;                 /* when it's due again */
  int fails;                      /* failures in a row */
  char *err;                      /* the last sync's failure, "" */
  CTUI_WM_FEEDS_MEMBER *m;        /* every feed it has had */
  int nm, capm;
} CTUI_WM_FEEDS_LIST;

/* what the services learned and keep between runs (svc.h's memo):
 * services.json in the state folder once a path is set */
#define CTUI_WM_FEEDS_MEMOS 16
typedef struct {
  struct {
    char key[64], val[512];
  } e[CTUI_WM_FEEDS_MEMOS];
  char path[4096]; /* "" = in memory only */
} CTUI_WM_FEEDS_MEMO;

typedef struct {
  char dir[4096];
  CTUI_WM_FEEDS_MEMO memo; /* read with the rest by load() */
  CTUI_WM_FEEDS_FEED *feeds;
  int n, cap;
  unsigned long long subs_ino; /* feeds.json as last read or written */
  CTUI_WM_FEEDS_LIST *lists;
  int nlists;
  unsigned long long lists_ino; /* lists.json's */
} CTUI_WM_FEEDS;

/* $XDG_STATE_HOME/ctui-feeds (~/.local/state/... without it) into out:
 * 0, or -1 */
int ctui_wm_feeds_dir(char *out, size_t cap);

/* the state in dir (made if missing) into `feeds`: the subscriptions, every
 * feed's items and the lists. 0, or -1 with why in err (a feeds.json that
 * doesn't parse is an error, not an empty list: saving over it would lose it)
 */
int ctui_wm_feeds_load(CTUI_WM_FEEDS *feeds, const char *dir, char *err,
                       size_t err_cap);
void ctui_wm_feeds_free(CTUI_WM_FEEDS *feeds);

/* the feed with url, or -1 */
int ctui_wm_feeds_find(const CTUI_WM_FEEDS *feeds, const char *url);
/* the title to show: the user's, the feed's, else the URL */
const char *ctui_wm_feeds_label(const CTUI_WM_FEEDS_FEED *feed);

/* subscriptions changed and saved (feeds.json reread under the lock, the
 * change made to it, written; `feeds` follows). add: url subscribed in folder
 * (NULL = none) with name (NULL = the feed's): its index, or -1 (already
 * there: err says so). add_many: each of follow[0..count) not there yet,
 * named by its title: how many, or -1. remove: its items' file goes too, and
 * a list that has it won't subscribe it again (dismissed). set: name / folder
 * (NULL = unchanged). 0, or -1 with why in err. */
int ctui_wm_feeds_add(CTUI_WM_FEEDS *feeds, const char *url, const char *folder,
                      const char *name, char *err, size_t err_cap);
int ctui_wm_feeds_add_many(CTUI_WM_FEEDS *feeds,
                           const CTUI_WM_FEEDS_FOLLOW *follow, int count,
                           const char *folder, char *err, size_t err_cap);
int ctui_wm_feeds_remove(CTUI_WM_FEEDS *feeds, int i, char *err,
                         size_t err_cap);
int ctui_wm_feeds_set(CTUI_WM_FEEDS *feeds, int i, const char *name,
                      const char *folder, char *err, size_t err_cap);

/* a fetch of feed i came: parsed (NULL: it failed, why in fail) at now.
 * New items come unread, known ones keep their flags and take the feed's
 * newer text; then trimmed as above. How many were new. Not saved. */
int ctui_wm_feeds_merge(CTUI_WM_FEEDS_FEED *feed, const CTUI_WM_FEED *parsed,
                        const char *fail, long long now);

/* item `slot` of `feed`: flags set (on = 1) or cleared */
void ctui_wm_feeds_flag(CTUI_WM_FEEDS_FEED *feed, int slot, unsigned flag,
                        int on);

/* feed f's items saved: under the lock, the file's current items merged
 * in first (items another process added, flags it changed on items we
 * didn't touch; if its checked is newer, its title/site/err), then
 * written. 0, or -1 (logged). */
int ctui_wm_feeds_save_items(const CTUI_WM_FEEDS *feeds,
                             CTUI_WM_FEEDS_FEED *feed);

/* feed f's items read again from its file (another process wrote it):
 * our unsaved flag changes stay */
int ctui_wm_feeds_reload_items(const CTUI_WM_FEEDS *feeds,
                               CTUI_WM_FEEDS_FEED *feed);

/* a file of the state folder changed (a name inotify gave: in_items =
 * it's in items/): the feed whose items it holds (its index),
 * CTUI_WM_FEEDS_SUBS for feeds.json, CTUI_WM_FEEDS_LISTS for lists.json
 * (lists.h reloads it), or -1 -- neither, or the file as we last read or
 * wrote it (our own write) */
#define CTUI_WM_FEEDS_SUBS (-2)
#define CTUI_WM_FEEDS_LISTS (-3)
int ctui_wm_feeds_changed(const CTUI_WM_FEEDS *feeds, const char *name,
                          int in_items);

/* the subscriptions read again (another process changed them): feeds
 * kept keep their items, new ones' are read. 0, or -1 with why in err */
int ctui_wm_feeds_reload_subs(CTUI_WM_FEEDS *feeds, char *err, size_t err_cap);

/* feed f's items let go, its unread count kept (the watcher between
 * rounds: reload_items() brings them back) */
void ctui_wm_feeds_shed(CTUI_WM_FEEDS_FEED *feed);

/* OPML: every outline with an xmlUrl subscribed (an outline around them
 * with a text/title: their folder; deeper ones join the outermost), ones
 * already there skipped. How many were added, or -1 with why in err. */
int ctui_wm_feeds_opml_import(CTUI_WM_FEEDS *feeds, const char *doc, size_t len,
                              char *err, size_t err_cap);
/* s's subscriptions as OPML 2.0 into *out (malloc'd): 0, or -1 */
int ctui_wm_feeds_opml_export(const CTUI_WM_FEEDS *feeds, char **out);

#endif
