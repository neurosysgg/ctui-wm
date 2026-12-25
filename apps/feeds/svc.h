#ifndef CTUI_WM_FEEDS_SVC_H
#define CTUI_WM_FEEDS_SVC_H

#include "store.h"

#include "web/fetch.h"

/* Services (PLAN.md "Feed sources"): feeds that take an id to find (a
 * SoundCloud user's number, ...), found from what the user has -- a URL,
 * a handle -- and an account's follows (starred repositories, people
 * followed, ...) listed as feeds, for lists.h to keep subscribed. A
 * service is a table entry (svc_NAME.c each) whose step() is driven by
 * fetches: pure given the replies, so the tests and the fuzzer hand it
 * recorded ones. */

enum {
  CTUI_WM_FEEDS_SVC_FAIL = -1,
  CTUI_WM_FEEDS_SVC_DONE = 0,
  CTUI_WM_FEEDS_SVC_FETCH = 1, /* j->url wants fetching, then step again */
};

/* a kind of list a service has, or of single feed it makes */
typedef struct {
  const char *name;  /* lists.json's: "starred"; a single's: "commits" */
  const char *title; /* "Starred repositories: their releases" */
  const char *ask;   /* a single's input, for the dialog: "repository:
                      * owner/repo, or its URL" (a list's is the service's
                      * account) */
} CTUI_WM_FEEDS_SVC_KIND;

typedef struct CTUI_WM_FEEDS_SVC CTUI_WM_FEEDS_SVC;

typedef struct {
  const CTUI_WM_FEEDS_SVC *svc;
  const char *kind;   /* listing: its kind's name; NULL: resolving */
  const char *single; /* resolving in as this single's (NULL: in is a
                       * URL or handle, the service's match() said so) */
  char in[1024];      /* what was typed (resolving), the account (listing) */
  char account[256];  /* listing: the account as the service names it (its
                       * first step sets it; lists.json keys by it) */
  /* the service's own, between steps */
  int stage;
  long long n;
  char scratch[1024];
  /* the next fetch (FETCH) */
  char url[4096];
  const char *accept; /* its Accept header's value, NULL: anything */
  const char *header; /* one more header line ("Cookie: ..."), NULL */
  int fetches;
  /* resolving's result (DONE): the feed and its name */
  char feed[4096], title[256];
  /* listing's, as far as it got */
  CTUI_WM_FEEDS_FOLLOW *follows;
  int nfollows, capfollows;
  char err[256]; /* FAIL's why */
  /* what the services keep between runs (the store's; NULL: nothing
   * remembered) */
  CTUI_WM_FEEDS_MEMO *memo;
} CTUI_WM_FEEDS_SVC_JOB;

struct CTUI_WM_FEEDS_SVC {
  const char *name, *title; /* "github", "GitHub" */
  const char *account;      /* what a list's account is, for the dialog */
  const CTUI_WM_FEEDS_SVC_KIND *kinds;
  int nkinds;
  /* the single feeds it makes from a name ("a repository's commits"),
   * for the reader's Services page */
  const CTUI_WM_FEEDS_SVC_KIND *singles;
  int nsingles;
  const char *site; /* the host its feeds are on ("github.com") */
  const char *host; /* its API's host, paced gap_ms apart (NULL: none) */
  int gap_ms;
  /* typed (trimmed) is this service's to resolve: 1 */
  int (*match)(const char *typed);
  /* one step: fetched = the last fetch's result (NULL at the start) */
  int (*step)(CTUI_WM_FEEDS_SVC_JOB *job, const CTUI_WM_FETCHED *fetched);
};

/* the services, *count of them */
const CTUI_WM_FEEDS_SVC *const *ctui_wm_feeds_svcs(int *count);
/* by name ("github"), NULL */
const CTUI_WM_FEEDS_SVC *ctui_wm_feeds_svc_find(const char *name);
/* svc's kind by name, NULL */
const CTUI_WM_FEEDS_SVC_KIND *
ctui_wm_feeds_svc_kind(const CTUI_WM_FEEDS_SVC *service, const char *kind);
/* the service typed is for, NULL: none (a plain feed or page) */
const CTUI_WM_FEEDS_SVC *ctui_wm_feeds_svc_match(const char *typed);

/* `job` set up to resolve in (kind NULL, or one of `service`'s singles: in is
 * what that one asks for) or to list account in's kind (a kind `service` has),
 * with memo (the store's, NULL none). 0, or -1 with why in job->err */
int ctui_wm_feeds_svc_begin(CTUI_WM_FEEDS_SVC_JOB *job,
                            const CTUI_WM_FEEDS_SVC *service, const char *kind,
                            const char *in, CTUI_WM_FEEDS_MEMO *memo);
/* the next step: `fetched` the last fetch's result (NULL the first time). A job
 * past 60 fetches fails. */
int ctui_wm_feeds_svc_step(CTUI_WM_FEEDS_SVC_JOB *job,
                           const CTUI_WM_FETCHED *fetched);
/* j's next fetch queued on `fetch` (through the cache) with ctx: its id, 0 */
unsigned ctui_wm_feeds_svc_ask(CTUI_WM_FETCH *fetch,
                               const CTUI_WM_FEEDS_SVC_JOB *job, void *ctx);
/* `job` stepped to its end on `fetch`, blocking (the command line): DONE or
 * FAIL */
int ctui_wm_feeds_svc_run(CTUI_WM_FEEDS_SVC_JOB *job, CTUI_WM_FETCH *fetch);
/* every service's API pacing set on `fetch` */
void ctui_wm_feeds_svc_pace(CTUI_WM_FETCH *fetch);
void ctui_wm_feeds_svc_job_free(CTUI_WM_FEEDS_SVC_JOB *job);

/* for the services: a follow appended (copied; one already there is
 * skipped). 0, or -1 without memory (err set) */
int ctui_wm_feeds_svc_follow(CTUI_WM_FEEDS_SVC_JOB *job, const char *url,
                             const char *title);
/* r's failure (the net's why, "HTTP 404") into err: FAIL */
int ctui_wm_feeds_svc_failed(CTUI_WM_FEEDS_SVC_JOB *job,
                             const CTUI_WM_FETCHED *fetched);

/* for the services: a page's first <tag> (meta, link: anywhere in it)
 * whose attribute key is val (any case) -- its attribute want's value,
 * entities decoded, into out: 1, or 0 */
int ctui_wm_feeds_svc_tag(const char *html, size_t text_len, const char *tag,
                          const char *key, const char *val, const char *want,
                          char *out, size_t cap);

/* What a service learned and keeps between runs (SoundCloud's client id)
 * in `memo`: services.json in the state folder, once memo_at() named it (the
 * store's load does), else in memory only. The value of key
 * ("soundcloud.id"), or NULL (`memo` NULL: always) */
const char *ctui_wm_feeds_svc_memo(const CTUI_WM_FEEDS_MEMO *memo,
                                   const char *key);
/* key set to val (NULL: forgotten), written through if there's a file */
void ctui_wm_feeds_svc_memo_set(CTUI_WM_FEEDS_MEMO *memo, const char *key,
                                const char *val);
/* `memo` emptied, the state folder dir's services.json read into it, and
 * written from now on */
void ctui_wm_feeds_svc_memo_at(CTUI_WM_FEEDS_MEMO *memo, const char *dir);

/* svc_NAME.c */
extern const CTUI_WM_FEEDS_SVC ctui_wm_feeds_svc_github;
extern const CTUI_WM_FEEDS_SVC ctui_wm_feeds_svc_youtube;
extern const CTUI_WM_FEEDS_SVC ctui_wm_feeds_svc_soundcloud;

#endif
