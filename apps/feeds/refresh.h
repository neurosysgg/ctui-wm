#ifndef CTUI_WM_FEEDS_REFRESH_H
#define CTUI_WM_FEEDS_REFRESH_H

#include "store.h"

#include "web/fetch.h"

/* Fetching feeds through src/web's fetcher (the cache in front: a fresh
 * copy answers without the net, a stale one is revalidated), for the
 * reader, `ctui-feeds refresh` / `add` and later the watcher (i3). */

/* every host is paced this far apart (fetch.h), the services' APIs as
 * they say */
#define CTUI_WM_FEEDS_GAP_MS 250

/* ctui-feeds' fetcher on net: 4 workers, the cache, the pacing. NULL
 * (logged) if it can't be had */
CTUI_WM_FETCH *ctui_wm_feeds_fetcher(const CTUI_WM_NET_OPS *net);

/* url's request queued on `fetch` with ctx (the caller's: feeds move when
 * the subscriptions change, so keep ids, not pointers): its id, 0
 * without memory */
unsigned ctui_wm_feeds_ask(CTUI_WM_FETCH *fetch, const char *url, void *ctx);

/* a result for feed `feeds_feed` (its url) merged in at now, its next fetch
 * scheduled (below), saved: how many items were new, or -1 if it failed
 * (feeds_feed->err says why; saved too). A stale copy (the net failed, the
 * cache answered) merges, and keeps the failure in err. */
int ctui_wm_feeds_took(const CTUI_WM_FEEDS *feeds,
                       CTUI_WM_FEEDS_FEED *feeds_feed,
                       const CTUI_WM_FETCHED *fetched, long long now);

/* How often a feed is fetched: every CTUI_WM_FEEDS_EVERY seconds while it
 * works (a server's max-age longer than that is the cache's to honour: a
 * fresh copy answers without the net). A failure backs off: the interval
 * doubles with each one in a row, up to 2 h when the net failed (offline
 * is no reason to give a feed up) and a day when the server answered
 * with an error or no feed (a dead one). A Retry-After (429/503) is waited
 * out, a week at most. */
#define CTUI_WM_FEEDS_EVERY (30 * 60)

/* feed->fails and feed->next after a fetch at now: status the HTTP one (0: the
 * net failed), failed whether it brought no feed */
void ctui_wm_feeds_schedule(CTUI_WM_FEEDS_FEED *feed, int status,
                            long long retry_after, int failed, long long now);
/* seconds until `feed` is due (<= 0: it is) */
long long ctui_wm_feeds_due_in(const CTUI_WM_FEEDS_FEED *feed, long long now);

/* the result of request id waited for up to ms (others that come
 * meanwhile are dropped): 1 with out filled, 0 timed out */
int ctui_wm_feeds_wait(CTUI_WM_FETCH *fetch, unsigned id, int ms,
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

/* adding what the user typed: a service's URL resolved (svc.h), else the
 * URL fetched, a page's feed link followed (twice at most); subscribed in
 * folder (NULL none), merged and saved -- blocking, for the command line.
 * The feed's index, or -1 with why in err. */
int ctui_wm_feeds_add_now(CTUI_WM_FEEDS *feeds, CTUI_WM_FETCH *fetch,
                          const char *typed, const char *folder, char *err,
                          size_t err_cap);

#endif
