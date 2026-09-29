#ifndef CTUI_WM_FEEDS_REFRESH_H
#define CTUI_WM_FEEDS_REFRESH_H

#include "store.h"

#include "web/fetch.h"

/* Fetching feeds through src/web's fetcher (the cache in front: a fresh
 * copy answers without the net, a stale one is revalidated), for the
 * reader, `ctui-feeds refresh` / `add` and later the watcher (i3). */

/* url's request queued on fx with ctx (the caller's: feeds move when
 * the subscriptions change, so keep ids, not pointers): its id, 0
 * without memory */
unsigned ctui_wm_feeds_ask(CTUI_WM_FETCH *fx, const char *url, void *ctx);

/* a result for feed f (its url) merged in at now and saved: how many
 * items were new, or -1 if it failed (f->err says why; saved too). A
 * stale copy (the net failed, the cache answered) merges, and keeps the
 * failure in err. */
int ctui_wm_feeds_took(const CTUI_WM_FEEDS *s, CTUI_WM_FEEDS_FEED *f,
                       const CTUI_WM_FETCHED *r, long long now);

/* the result of request id waited for up to ms (others that come
 * meanwhile are dropped): 1 with out filled, 0 timed out */
int ctui_wm_feeds_wait(CTUI_WM_FETCH *fx, unsigned id, int ms,
                       CTUI_WM_FETCHED *out);

/* what the user typed to add a feed, as a URL to fetch: "@user@host"
 * -> https://host/@user.rss (Mastodon), no scheme -> https://. 0, or -1
 * if it's empty or doesn't fit */
int ctui_wm_feeds_typed_url(const char *typed, char *out, size_t cap);

/* a fetched body for an add: 1 = a feed (*feed parsed), 2 = a page
 * naming one (its first, resolved against url, into next), 0 = neither
 * (why in err) */
int ctui_wm_feeds_add_step(const char *url, const char *body, size_t len,
                           const char *type, CTUI_WM_FEED **feed, char *next,
                           size_t next_cap, char *err, size_t err_cap);

/* adding what the user typed: the URL fetched, a page's feed link
 * followed (twice at most), subscribed in folder (NULL none), merged
 * and saved -- blocking, for the command line. The feed's index, or -1
 * with why in err. */
int ctui_wm_feeds_add_now(CTUI_WM_FEEDS *s, CTUI_WM_FETCH *fx,
                          const char *typed, const char *folder, char *err,
                          size_t err_cap);

#endif
