/* ctui-feeds' fetching (refresh.h) */
/* memmem() */
#define _GNU_SOURCE

#include "refresh.h"

#include "svc.h"

#include "base/charset.h"
#include "web/cache.h"
#include "web/url.h"

#include "ctui.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TIMEOUT_MS 30000

CTUI_WM_FETCH *ctui_wm_feeds_fetcher(const CTUI_WM_NET_OPS *net) {
  char cache[4096];
  CTUI_WM_FETCH *fetch = ctui_wm_fetch_new(
      net, 4, ctui_wm_cache_dir(cache, sizeof cache) == 0 ? cache : NULL);

  if (fetch) {
    ctui_wm_fetch_pace(fetch, NULL, CTUI_WM_FEEDS_GAP_MS);
    ctui_wm_feeds_svc_pace(fetch);
  }

  return fetch;
}

unsigned ctui_wm_feeds_ask(CTUI_WM_FETCH *fetch, const char *url, void *ctx) {
  static const char *const headers[] = {
      "Accept: application/rss+xml, application/atom+xml, "
      "application/feed+json, application/xml;q=0.9, text/html;q=0.5, "
      "*/*;q=0.1",
      NULL};
  CSERVE_HTTP_REQ req = {.url = url,
                         .headers = headers,
                         .timeout_ms = TIMEOUT_MS,
                         .max = 64u << 20};
  return ctui_wm_fetch_get(fetch, &req, 1, ctx);
}

/* `fetched`'s body as a feed, or NULL with why in err */
static CTUI_WM_FEED *parse(const CTUI_WM_FETCHED *fetched, char *err,
                           size_t err_cap) {
  if (fetched->status == 0) {
    snprintf(err, err_cap, "%s", fetched->err[0] ? fetched->err : "failed");
    return NULL;
  }

  if (fetched->status != 200) {
    snprintf(err, err_cap, "HTTP %d", fetched->status);
    return NULL;
  }

  char charset[64] = "";
  ctui_wm_charset_of_type(fetched->type, charset, sizeof charset);
  return ctui_wm_feed_parse_max(fetched->body ? fetched->body : "",
                                fetched->len, charset[0] ? charset : NULL,
                                CTUI_WM_FEEDS_KEEP_MAX, err, err_cap);
}

void ctui_wm_feeds_schedule(CTUI_WM_FEEDS_FEED *feed, int status,
                            long long retry_after, int failed, long long now) {
  long long wait = CTUI_WM_FEEDS_EVERY;
  if (!failed) {
    feed->fails = 0;
  }

  else {
    if (feed->fails < 1000) {
      feed->fails++;
    }

    long long cap = status == 0 ? 2 * 3600 : 24 * 3600;
    for (int k = 1; k < feed->fails && wait < cap; k++) {
      wait *= 2;
    }

    if (wait > cap) {
      wait = cap;
    }
  }

  if (retry_after > wait) {
    wait = retry_after < 7 * 86400 ? retry_after : 7 * 86400;
  }

  feed->next = now + wait;
}

long long ctui_wm_feeds_due_in(const CTUI_WM_FEEDS_FEED *feed, long long now) {
  return (feed->next ? feed->next : feed->checked + CTUI_WM_FEEDS_EVERY) - now;
}

int ctui_wm_feeds_took(const CTUI_WM_FEEDS *feeds,
                       CTUI_WM_FEEDS_FEED *feeds_feed,
                       const CTUI_WM_FETCHED *fetched, long long now) {
  char err[256];
  CTUI_WM_FEED *feed = parse(fetched, err, sizeof err);
  int fresh = ctui_wm_feeds_merge(feeds_feed, feed, err, now);
  int stale = fetched->from == CTUI_WM_FETCH_STALE;

  ctui_wm_feeds_schedule(feeds_feed, stale ? 0 : fetched->status,
                         fetched->retry_after, !feed || stale, now);
  if (feed && stale) {
    /* the cache's copy: the net's failure stays said */
    char end[300];
    snprintf(end, sizeof end, "offline: %s",
             fetched->err[0] ? fetched->err : "failed");
    free(feeds_feed->err);
    feeds_feed->err = strdup(end);
  }

  ctui_wm_feed_free(feed);
  ctui_wm_feeds_save_items(feeds, feeds_feed);
  return feed ? fresh : -1;
}

int ctui_wm_feeds_wait(CTUI_WM_FETCH *fetch, unsigned id, int ms,
                       CTUI_WM_FETCHED *out) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);

  for (;;) {
    while (ctui_wm_fetch_take(fetch, out)) {
      if (out->id == id) {
        return 1;
      }

      ctui_wm_fetched_free(out);
    }

    struct timespec now_ts;
    clock_gettime(CLOCK_MONOTONIC, &now_ts);

    long long gone = (now_ts.tv_sec - now.tv_sec) * 1000LL +
                     (now_ts.tv_nsec - now.tv_nsec) / 1000000;
    if (gone >= ms) {
      memset(out, 0, sizeof *out);
      return 0;
    }

    struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
    poll(&poll_fd, 1, (int)(ms - gone));
  }
}

int ctui_wm_feeds_add_now(CTUI_WM_FEEDS *feeds, CTUI_WM_FETCH *fetch,
                          const char *typed, const char *folder, char *err,
                          size_t err_cap) {
  char url[4096];
  char next[4096];
  char name[256] = "";
  const CTUI_WM_FEEDS_SVC *service = ctui_wm_feeds_svc_match(typed);

  if (service) {
    CTUI_WM_FEEDS_SVC_JOB job;
    int rc =
        ctui_wm_feeds_svc_begin(&job, service, NULL, typed, &feeds->memo) == 0
            ? ctui_wm_feeds_svc_run(&job, fetch)
            : CTUI_WM_FEEDS_SVC_FAIL;

    ctui_wm_feeds_svc_job_free(&job);
    if (rc != CTUI_WM_FEEDS_SVC_DONE) {
      snprintf(err, err_cap, "%s", job.err);
      return -1;
    }

    snprintf(url, sizeof url, "%s", job.feed);
    snprintf(name, sizeof name, "%s", job.title);
  }

  else if (ctui_wm_feeds_typed_url(typed, url, sizeof url) != 0) {
    snprintf(err, err_cap, "nothing to add");
    return -1;
  }

  for (int hop = 0; hop < 3; hop++) {
    if (ctui_wm_feeds_find(feeds, url) >= 0) {
      snprintf(err, err_cap, "already subscribed: %s", url);
      return -1;
    }

    unsigned id = ctui_wm_feeds_ask(fetch, url, NULL);
    CTUI_WM_FETCHED fetched;

    if (!id || !ctui_wm_feeds_wait(fetch, id, TIMEOUT_MS + 5000, &fetched)) {
      snprintf(err, err_cap, "%s: no answer", url);
      return -1;
    }

    if (fetched.status != 200) {
      if (fetched.status) {
        snprintf(err, err_cap, "%s: HTTP %d", url, fetched.status);
      }

      else {
        snprintf(err, err_cap, "%s: %s", url,
                 fetched.err[0] ? fetched.err : "failed");
      }

      ctui_wm_fetched_free(&fetched);
      return -1;
    }

    CTUI_WM_FEED *feed;
    char why[256];
    int added =
        ctui_wm_feeds_add_step(url, fetched.body, fetched.len, fetched.type,
                               &feed, next, sizeof next, why, sizeof why);

    if (added == 1) {
      int i = ctui_wm_feeds_add(feeds, url, folder, name[0] ? name : NULL, err,
                                err_cap);
      if (i >= 0) {
        ctui_wm_feeds_merge(&feeds->feeds[i], feed, NULL,
                            (long long)time(NULL));
        ctui_wm_feeds_save_items(feeds, &feeds->feeds[i]);
      }

      ctui_wm_feed_free(feed);
      ctui_wm_fetched_free(&fetched);
      return i;
    }

    ctui_wm_fetched_free(&fetched);
    if (added == 0) {
      snprintf(err, err_cap, "%s: %s", url, why);
      return -1;
    }

    snprintf(url, sizeof url, "%s", next);
  }

  snprintf(err, err_cap, "%s: pages pointing at pages, no feed", url);
  return -1;
}

/* --- adding --- */

int ctui_wm_feeds_typed_url(const char *typed, char *out, size_t cap) {
  while (*typed == ' ' || *typed == '\t') {
    typed++;
  }

  size_t len = strlen(typed);
  while (len && (typed[len - 1] == ' ' || typed[len - 1] == '\t' ||
                 typed[len - 1] == '\n')) {
    len--;
  }

  if (!len) {
    return -1;
  }

  int w;
  const char *at =
      len > 1 && typed[0] == '@' ? memchr(typed + 1, '@', len - 1) : NULL;

  if (at && at > typed + 1 && (size_t)(at - typed) + 1 < len) {
    /* @user@host: Mastodon's feed of the account */
    w = snprintf(out, cap, "https://%.*s/@%.*s.rss",
                 (int)(len - (size_t)(at - typed) - 1), at + 1,
                 (int)(at - typed - 1), typed + 1);
  }

  else if (len > 5 && !strncmp(typed, "feed:", 5)) {
    /* feed://host/x, feed:https://host/x */
    const char *rest = typed + 5;
    size_t rest_len = len - 5;

    if (rest_len > 2 && !strncmp(rest, "//", 2)) {
      w = snprintf(out, cap, "https:%.*s", (int)rest_len, rest);
    }

    else {
      w = snprintf(out, cap, "%.*s", (int)rest_len, rest);
    }
  }

  else if (memmem(typed, len, "://", 3)) {
    w = snprintf(out, cap, "%.*s", (int)len, typed);
  }

  else {
    w = snprintf(out, cap, "https://%.*s", (int)len, typed);
  }

  return w > 0 && (size_t)w < cap ? 0 : -1;
}

int ctui_wm_feeds_add_step(const char *url, const char *body, size_t len,
                           const char *type, CTUI_WM_FEED **feed, char *next,
                           size_t next_cap, char *err, size_t err_cap) {
  *feed = NULL;
  next[0] = '\0';
  char charset[64] = "";

  if (type) {
    ctui_wm_charset_of_type(type, charset, sizeof charset);
  }

  char perr[128];
  *feed = ctui_wm_feed_parse_max(body, len, charset[0] ? charset : NULL,
                                 CTUI_WM_FEEDS_KEEP_MAX, perr, sizeof perr);

  if (*feed) {
    return 1;
  }

  char *links[4];
  int count = ctui_wm_feed_links(body, len, links, 4);
  int result = 0;

  if (count > 0) {
    result = ctui_wm_url_join(url, links[0], next, next_cap) == 0 ? 2 : 0;
    if (!result) {
      snprintf(err, err_cap, "the page's feed link doesn't read: %s", links[0]);
    }
  }

  else {
    snprintf(err, err_cap, "no feed there (%s)", perr);
  }

  for (int i = 0; i < count; i++) {
    free(links[i]);
  }

  return result;
}
