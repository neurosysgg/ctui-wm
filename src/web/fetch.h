#ifndef CTUI_WM_WEB_FETCH_H
#define CTUI_WM_WEB_FETCH_H

#include "base/plugin.h"

#include <stddef.h>

/* Fetching in the background: requests queued to a few worker threads
 * running the net plugin's blocking client, their results read back on
 * the caller's own loop -- one fd to watch (ctui's io watch, a bus loop's
 * poll), readable while results wait. With a cache folder (cache.h), a
 * fresh entry answers without the net, a stale one is revalidated
 * (If-None-Match / If-Modified-Since: a 304 brings no body back), and one
 * the net can't reach still answers, marked stale. For ctui-feeds,
 * ctui-web and ctui-mail's workers alike.
 *
 * Freeing the fetcher doesn't wait: requests still running finish on
 * their own (up to their timeout) and are dropped. */

typedef struct CTUI_WM_FETCH CTUI_WM_FETCH;

enum {
  CTUI_WM_FETCH_NET = 0, /* from the net */
  CTUI_WM_FETCH_CACHED,  /* from the cache: fresh, or a 304 said it is */
  CTUI_WM_FETCH_STALE,   /* from the cache: the net failed (err says why) */
};

typedef struct {
  unsigned id;
  void *ctx;  /* the request's */
  int status; /* HTTP's (200 for a cache answer); 0 = failed, see err */
  char *body; /* malloc'd, NUL-terminated; free with fetched_free() */
  size_t len;
  char type[128];        /* Content-Type, "" if none */
  long long retry_after; /* a 429/503's Retry-After in seconds, 0 */
  int from;              /* CTUI_WM_FETCH_* */
  char err[192];
} CTUI_WM_FETCHED;

/* a fetcher on net (the net plugin's slot, or the client linked in) with
 * workers threads (at least 1), caching in cache_dir (NULL: no cache):
 * NULL (logged) if threads or the pipe can't be had */
CTUI_WM_FETCH *ctui_wm_fetch_new(const CTUI_WM_NET_OPS *net, int workers,
                                 const char *cache_dir);
void ctui_wm_fetch_free(CTUI_WM_FETCH *f);

/* req queued (copied: nothing of it needs to outlive the call); cache =
 * whether this one goes through the cache (a GET's). Its id (never 0),
 * or 0 without memory */
unsigned ctui_wm_fetch_get(CTUI_WM_FETCH *f, const CTUI_WM_HTTP_REQ *req,
                           int cache, void *ctx);
/* the request's result never comes back (a running one still runs out) */
void ctui_wm_fetch_cancel(CTUI_WM_FETCH *f, unsigned id);
/* requests queued or running, not yet taken */
int ctui_wm_fetch_pending(const CTUI_WM_FETCH *f);

/* readable while results wait */
int ctui_wm_fetch_fd(const CTUI_WM_FETCH *f);
/* the next result into out: 1, or 0 if none waits */
int ctui_wm_fetch_take(CTUI_WM_FETCH *f, CTUI_WM_FETCHED *out);
void ctui_wm_fetched_free(CTUI_WM_FETCHED *r);

#endif
