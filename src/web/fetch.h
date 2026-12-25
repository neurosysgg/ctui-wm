#ifndef CTUI_WM_WEB_FETCH_H
#define CTUI_WM_WEB_FETCH_H

#include "base/plugin.h"
#include "web/cookies.h"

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
 * Hosts are paced (ctui_wm_fetch_pace()): a request to a host starts no
 * sooner than its gap after the last one to it began, the others' go
 * meanwhile. A host answering 429 (or 503 with a Retry-After) is left
 * alone until then: requests for it meanwhile answer at once with status
 * 429 and what's left of the wait in retry_after (the cache's copy, if
 * any, marked stale) -- one feed's back-off becomes its whole host's.
 *
 * A `file:///PATH` URL is the local file read (200, or 404 if it isn't
 * there; never cached, never paced): what ctui-feeds' lists kept from a
 * file (YouTube's Takeout) sync from. Only the URL asked for: redirects
 * are the net client's and stay on http(s).
 *
 * Work (ctui_wm_fetch_work()): a job of the caller's own run on a thread
 * of its own (started with the first), its result coming back the same
 * way -- what's too slow for the caller's loop (a picture decoded) off
 * it, with no other fd to watch.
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
  char type[128]; /* Content-Type, "" if none */
  char *url;      /* malloc'd: where redirects led (the cache's copy remembers
                   * it too), NULL = the URL asked for */
  long long retry_after; /* a 429/503's Retry-After in seconds, 0 */
  int from;              /* CTUI_WM_FETCH_* */
  char err[192];
  /* the reply's header lines as they came ("Name: value" each ending in
   * CRLF or LF; malloc'd), NULL: not from the net (the cache's, a file's,
   * a failure) */
  char *headers;
  /* a work job's (ctui_wm_fetch_work()): its arg, run; NULL otherwise.
   * Taken by setting it NULL, else fetched_free() hands it to drop */
  void *work;
  void (*drop)(void *work);
  /* a judged request (fetch_judged()) stopped at a redirect the lists
   * block: that hop's address (malloc'd) and the rule; NULL: none */
  char *blocked;
  char blocked_why[256];
} CTUI_WM_FETCHED;

/* a fetcher on net (the net plugin's slot, or the client linked in) with
 * workers threads (at least 1), caching in cache_dir (NULL: no cache):
 * NULL (logged) if threads or the pipe can't be had */
CTUI_WM_FETCH *ctui_wm_fetch_new(const CTUI_WM_NET_OPS *net, int workers,
                                 const char *cache_dir);
void ctui_wm_fetch_free(CTUI_WM_FETCH *fetch);

/* the gap between requests' starts to host ("example.org", "host:port";
 * NULL: every host without a gap of its own), in ms; 0 = none (the
 * default) */
void ctui_wm_fetch_pace(CTUI_WM_FETCH *fetch, const char *host, int gap_ms);
/* url's host (lower case, with a port if it names one) into out: 0, or
 * -1 if url has none */
int ctui_wm_fetch_host(const char *url, char *out, size_t cap);

/* req queued (copied: nothing of it needs to outlive the call); cache =
 * whether this one goes through the cache (a GET's). Its id (never 0),
 * or 0 without memory */
unsigned ctui_wm_fetch_get(CTUI_WM_FETCH *fetch, const CSERVE_HTTP_REQ *req,
                           int cache, void *ctx);
/* the same, made for party, with cookies (cookies.h, the jar set with
 * ctui_wm_fetch_cookies()): a site (the page's own, for its sheets and
 * pictures), "" (a page: each hop's own site), NULL (none: fetch_get()).
 * One carrying a cookie, or taking one, isn't answered from the cache nor
 * kept in it. Said as a browser (CTUI_WM_HTTP_BROWSER, Accept-Language),
 * party NULL too: a page's requests; fetch_get()'s say "ctui-wm". */
unsigned ctui_wm_fetch_as(CTUI_WM_FETCH *fetch, const CSERVE_HTTP_REQ *req,
                          int cache, const char *party, void *ctx);
/* a page's request's redirects judged by its ad lists (filter.h) */
typedef struct CTUI_WM_FILTER CTUI_WM_FILTER;
typedef struct {
  const CTUI_WM_FILTER *filter; /* held while the request lasts; NULL:
                                 * nothing judged */
  const char *page;             /* the page it's for; NULL: a document, each hop
                                 * judged as a page of its own */
  int type;                     /* CTUI_WM_FILTER_* */
} CTUI_WM_FETCH_JUDGE;
/* fetch_as(), each redirect asked of judge's lists before it's followed:
 * one they block ends the request there (CTUI_WM_FETCHED.blocked), one
 * they clean ($removeparam) is asked for cleaned. judge NULL: fetch_as() */
unsigned ctui_wm_fetch_judged(CTUI_WM_FETCH *fetch, const CSERVE_HTTP_REQ *req,
                              int cache, const char *party,
                              const CTUI_WM_FETCH_JUDGE *judge, void *ctx);
/* the cookie jar the requests made with fetch_as() use (taken over: freed,
 * saved, with the fetcher once its last request has finished); set it
 * before the first request */
void ctui_wm_fetch_cookies(CTUI_WM_FETCH *fetch, CTUI_WM_COOKIES *jar);
/* that jar (NULL: none set): a page's scripts' document.cookie */
CTUI_WM_COOKIES *ctui_wm_fetch_jar(const CTUI_WM_FETCH *fetch);
/* req's body downloaded into the file path (a GET, never cached, paced
 * like the rest): grown in "PATH.part" and renamed to path once whole; a
 * .part left from before (a failure, a cancel) is resumed with a Range
 * when the server allows, else started over. Its result: status 200
 * with len = the file's size once it's there (body NULL), the server's
 * status if it answered something else (nothing written), 0 with err
 * (the .part kept: the net failed, "stopped" by a cancel or the fetcher's
 * end, cut short). Its id, or 0 (file:// URLs aren't downloaded) */
unsigned ctui_wm_fetch_download(CTUI_WM_FETCH *fetch,
                                const CSERVE_HTTP_REQ *req, const char *path,
                                void *ctx);
/* a request's bytes of its body so far and its whole size (0 = not known
 * yet: no Content-Length, or not begun) while it's queued or running: 1,
 * else 0. A download counts what a resumed one had already. */
int ctui_wm_fetch_progress(CTUI_WM_FETCH *fetch, unsigned id, long long *got,
                           long long *total);

/* run(arg) on the fetcher's work thread (one, in order; started now if
 * not yet), its result then taken like a request's: status 200, work =
 * arg, ctx. arg is the job's own until then: run() must reach nothing
 * the caller may change or free meanwhile. A result never taken
 * (cancelled, the fetcher freed, fetched_free()) has drop(arg) called
 * (NULL: free()), on whichever thread lets it go. Its id, or 0 (no
 * memory, no thread: arg not taken) */
unsigned ctui_wm_fetch_work(CTUI_WM_FETCH *fetch, void (*run)(void *arg),
                            void (*drop)(void *arg), void *arg, void *ctx);

/* the request's result never comes back (a running one still runs out;
 * a running download stops at its next piece, its .part kept) */
void ctui_wm_fetch_cancel(CTUI_WM_FETCH *fetch, unsigned id);
/* requests queued or running, not yet taken */
int ctui_wm_fetch_pending(const CTUI_WM_FETCH *fetch);

/* readable while results wait */
int ctui_wm_fetch_fd(const CTUI_WM_FETCH *fetch);
/* the next result into out: 1, or 0 if none waits */
int ctui_wm_fetch_take(CTUI_WM_FETCH *fetch, CTUI_WM_FETCHED *out);
/* request id's result waited for, at most ms (a synchronous
 * XMLHttpRequest's): 1 with it in out (taken: take() won't see it), 0
 * if it didn't come in time (still running), -1 if there's no such
 * request (cancelled, taken). Others that come meanwhile stay for take() */
int ctui_wm_fetch_wait(CTUI_WM_FETCH *fetch, unsigned id, int ms,
                       CTUI_WM_FETCHED *out);
void ctui_wm_fetched_free(CTUI_WM_FETCHED *fetched);

#endif
