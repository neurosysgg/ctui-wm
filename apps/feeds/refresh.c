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
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(
      net, 4, ctui_wm_cache_dir(cache, sizeof cache) == 0 ? cache : NULL);
  if (fx) {
    ctui_wm_fetch_pace(fx, NULL, CTUI_WM_FEEDS_GAP_MS);
    ctui_wm_feeds_svc_pace(fx);
  }
  return fx;
}

unsigned ctui_wm_feeds_ask(CTUI_WM_FETCH *fx, const char *url, void *ctx) {
  static const char *const hs[] = {
      "Accept: application/rss+xml, application/atom+xml, "
      "application/feed+json, application/xml;q=0.9, text/html;q=0.5, "
      "*/*;q=0.1",
      NULL};
  CTUI_WM_HTTP_REQ req = {
      .url = url, .headers = hs, .timeout_ms = TIMEOUT_MS, .max = 64u << 20};
  return ctui_wm_fetch_get(fx, &req, 1, ctx);
}

/* r's body as a feed, or NULL with why in err */
static CTUI_WM_FEED *parse(const CTUI_WM_FETCHED *r, char *err,
                           size_t err_cap) {
  if (r->status == 0) {
    snprintf(err, err_cap, "%s", r->err[0] ? r->err : "failed");
    return NULL;
  }
  if (r->status != 200) {
    snprintf(err, err_cap, "HTTP %d", r->status);
    return NULL;
  }
  char cs[64] = "";
  ctui_wm_charset_of_type(r->type, cs, sizeof cs);
  return ctui_wm_feed_parse_max(r->body ? r->body : "", r->len,
                                cs[0] ? cs : NULL, CTUI_WM_FEEDS_KEEP_MAX, err,
                                err_cap);
}

void ctui_wm_feeds_schedule(CTUI_WM_FEEDS_FEED *f, int status,
                            long long retry_after, int failed, long long now) {
  long long wait = CTUI_WM_FEEDS_EVERY;
  if (!failed) {
    f->fails = 0;
  } else {
    if (f->fails < 1000) {
      f->fails++;
    }
    long long cap = status == 0 ? 2 * 3600 : 24 * 3600;
    for (int k = 1; k < f->fails && wait < cap; k++) {
      wait *= 2;
    }
    if (wait > cap) {
      wait = cap;
    }
  }
  if (retry_after > wait) {
    wait = retry_after < 7 * 86400 ? retry_after : 7 * 86400;
  }
  f->next = now + wait;
}

long long ctui_wm_feeds_due_in(const CTUI_WM_FEEDS_FEED *f, long long now) {
  return (f->next ? f->next : f->checked + CTUI_WM_FEEDS_EVERY) - now;
}

int ctui_wm_feeds_took(const CTUI_WM_FEEDS *s, CTUI_WM_FEEDS_FEED *f,
                       const CTUI_WM_FETCHED *r, long long now) {
  char err[256];
  CTUI_WM_FEED *feed = parse(r, err, sizeof err);
  int fresh = ctui_wm_feeds_merge(f, feed, err, now);
  int stale = r->from == CTUI_WM_FETCH_STALE;
  ctui_wm_feeds_schedule(f, stale ? 0 : r->status, r->retry_after,
                         !feed || stale, now);
  if (feed && stale) {
    /* the cache's copy: the net's failure stays said */
    char e[300];
    snprintf(e, sizeof e, "offline: %s", r->err[0] ? r->err : "failed");
    free(f->err);
    f->err = strdup(e);
  }
  ctui_wm_feed_free(feed);
  ctui_wm_feeds_save_items(s, f);
  return feed ? fresh : -1;
}

int ctui_wm_feeds_wait(CTUI_WM_FETCH *fx, unsigned id, int ms,
                       CTUI_WM_FETCHED *out) {
  struct timespec t0;
  clock_gettime(CLOCK_MONOTONIC, &t0);
  for (;;) {
    while (ctui_wm_fetch_take(fx, out)) {
      if (out->id == id) {
        return 1;
      }
      ctui_wm_fetched_free(out);
    }
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    long long gone =
        (t.tv_sec - t0.tv_sec) * 1000LL + (t.tv_nsec - t0.tv_nsec) / 1000000;
    if (gone >= ms) {
      memset(out, 0, sizeof *out);
      return 0;
    }
    struct pollfd p = {.fd = ctui_wm_fetch_fd(fx), .events = POLLIN};
    poll(&p, 1, (int)(ms - gone));
  }
}

int ctui_wm_feeds_add_now(CTUI_WM_FEEDS *s, CTUI_WM_FETCH *fx,
                          const char *typed, const char *folder, char *err,
                          size_t err_cap) {
  char url[4096], next[4096], name[256] = "";
  const CTUI_WM_FEEDS_SVC *svc = ctui_wm_feeds_svc_match(typed);
  if (svc) {
    CTUI_WM_FEEDS_SVC_JOB j;
    int rc = ctui_wm_feeds_svc_begin(&j, svc, NULL, typed, &s->memo) == 0
                 ? ctui_wm_feeds_svc_run(&j, fx)
                 : CTUI_WM_FEEDS_SVC_FAIL;
    ctui_wm_feeds_svc_job_free(&j);
    if (rc != CTUI_WM_FEEDS_SVC_DONE) {
      snprintf(err, err_cap, "%s", j.err);
      return -1;
    }
    snprintf(url, sizeof url, "%s", j.feed);
    snprintf(name, sizeof name, "%s", j.title);
  } else if (ctui_wm_feeds_typed_url(typed, url, sizeof url) != 0) {
    snprintf(err, err_cap, "nothing to add");
    return -1;
  }
  for (int hop = 0; hop < 3; hop++) {
    if (ctui_wm_feeds_find(s, url) >= 0) {
      snprintf(err, err_cap, "already subscribed: %s", url);
      return -1;
    }
    unsigned id = ctui_wm_feeds_ask(fx, url, NULL);
    CTUI_WM_FETCHED r;
    if (!id || !ctui_wm_feeds_wait(fx, id, TIMEOUT_MS + 5000, &r)) {
      snprintf(err, err_cap, "%s: no answer", url);
      return -1;
    }
    if (r.status != 200) {
      if (r.status) {
        snprintf(err, err_cap, "%s: HTTP %d", url, r.status);
      } else {
        snprintf(err, err_cap, "%s: %s", url, r.err[0] ? r.err : "failed");
      }
      ctui_wm_fetched_free(&r);
      return -1;
    }
    CTUI_WM_FEED *feed;
    char why[256];
    int k = ctui_wm_feeds_add_step(url, r.body, r.len, r.type, &feed, next,
                                   sizeof next, why, sizeof why);
    if (k == 1) {
      int i = ctui_wm_feeds_add(s, url, folder, name[0] ? name : NULL, err,
                                err_cap);
      if (i >= 0) {
        ctui_wm_feeds_merge(&s->feeds[i], feed, NULL, (long long)time(NULL));
        ctui_wm_feeds_save_items(s, &s->feeds[i]);
      }
      ctui_wm_feed_free(feed);
      ctui_wm_fetched_free(&r);
      return i;
    }
    ctui_wm_fetched_free(&r);
    if (k == 0) {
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
  size_t n = strlen(typed);
  while (n && (typed[n - 1] == ' ' || typed[n - 1] == '\t' ||
               typed[n - 1] == '\n')) {
    n--;
  }
  if (!n) {
    return -1;
  }
  int w;
  const char *at =
      n > 1 && typed[0] == '@' ? memchr(typed + 1, '@', n - 1) : NULL;
  if (at && at > typed + 1 && (size_t)(at - typed) + 1 < n) {
    /* @user@host: Mastodon's feed of the account */
    w = snprintf(out, cap, "https://%.*s/@%.*s.rss",
                 (int)(n - (size_t)(at - typed) - 1), at + 1,
                 (int)(at - typed - 1), typed + 1);
  } else if (n > 5 && !strncmp(typed, "feed:", 5)) {
    /* feed://host/x, feed:https://host/x */
    const char *r = typed + 5;
    size_t rn = n - 5;
    if (rn > 2 && !strncmp(r, "//", 2)) {
      w = snprintf(out, cap, "https:%.*s", (int)rn, r);
    } else {
      w = snprintf(out, cap, "%.*s", (int)rn, r);
    }
  } else if (memmem(typed, n, "://", 3)) {
    w = snprintf(out, cap, "%.*s", (int)n, typed);
  } else {
    w = snprintf(out, cap, "https://%.*s", (int)n, typed);
  }
  return w > 0 && (size_t)w < cap ? 0 : -1;
}

int ctui_wm_feeds_add_step(const char *url, const char *body, size_t len,
                           const char *type, CTUI_WM_FEED **feed, char *next,
                           size_t next_cap, char *err, size_t err_cap) {
  *feed = NULL;
  next[0] = '\0';
  char cs[64] = "";
  if (type) {
    ctui_wm_charset_of_type(type, cs, sizeof cs);
  }
  char perr[128];
  *feed = ctui_wm_feed_parse_max(body, len, cs[0] ? cs : NULL,
                                 CTUI_WM_FEEDS_KEEP_MAX, perr, sizeof perr);
  if (*feed) {
    return 1;
  }
  char *links[4];
  int n = ctui_wm_feed_links(body, len, links, 4);
  int r = 0;
  if (n > 0) {
    r = ctui_wm_url_join(url, links[0], next, next_cap) == 0 ? 2 : 0;
    if (!r) {
      snprintf(err, err_cap, "the page's feed link doesn't read: %s", links[0]);
    }
  } else {
    snprintf(err, err_cap, "no feed there (%s)", perr);
  }
  for (int i = 0; i < n; i++) {
    free(links[i]);
  }
  return r;
}
