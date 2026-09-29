/* strdup, strncasecmp, pthread_sigmask are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/fetch.h"

#include "web/cache.h"
#include "web/feed.h"

#include "ctui.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

typedef struct JOB JOB;
struct JOB {
  JOB *next;
  unsigned id;
  void *ctx;
  int cache, canceled;
  /* the request, copied */
  char *method, *url, *content_type, *body;
  size_t body_len;
  char **headers; /* NULL-ended */
  int timeout_ms;
  size_t max;
  CTUI_WM_FETCHED res;
};

struct CTUI_WM_FETCH {
  pthread_mutex_t mu;
  pthread_cond_t cv;
  JOB *queue, *running, *done; /* queue and done oldest first */
  int refs;                    /* the owner's and each worker's */
  int quit, pending;
  int rfd, wfd;
  unsigned next_id;
  const CTUI_WM_NET_OPS *net;
  char *cache_dir;
};

static void job_free(JOB *j) {
  free(j->method);
  free(j->url);
  free(j->content_type);
  free(j->body);
  for (char **h = j->headers; h && *h; h++) {
    free(*h);
  }
  free(j->headers);
  ctui_wm_fetched_free(&j->res);
  free(j);
}

static void push(JOB **list, JOB *j) {
  j->next = NULL;
  while (*list) {
    list = &(*list)->next;
  }
  *list = j;
}

/* j out of list: 1 if it was in it */
static int unlink_job(JOB **list, JOB *j) {
  for (; *list; list = &(*list)->next) {
    if (*list == j) {
      *list = j->next;
      return 1;
    }
  }
  return 0;
}

static JOB *by_id(JOB *list, unsigned id) {
  while (list && list->id != id) {
    list = list->next;
  }
  return list;
}

static void destroy(CTUI_WM_FETCH *f) {
  close(f->rfd);
  close(f->wfd);
  pthread_mutex_destroy(&f->mu);
  pthread_cond_destroy(&f->cv);
  free(f->cache_dir);
  free(f);
}

/* --- a worker's request --- */

static int header(CTUI_WM_FETCH *f, const CTUI_WM_HTTP_REPLY *rep,
                  const char *name, char *val, size_t cap) {
  val[0] = '\0';
  return f->net->header && f->net->header(rep, name, val, cap);
}

/* Cache-Control: -1 if it says nothing, 0 for no-cache, max-age's seconds;
 * *store = 0 for no-store */
static long long max_age(const char *cc, int *store) {
  *store = !strstr(cc, "no-store");
  if (strstr(cc, "no-cache")) {
    return 0;
  }
  const char *m = strstr(cc, "max-age=");
  return m ? strtoll(m + 8, NULL, 10) : -1;
}

static void answer_cached(CTUI_WM_FETCHED *r, CTUI_WM_CACHED *c, int from) {
  r->status = 200;
  r->body = c->body;
  r->len = c->len;
  c->body = NULL;
  snprintf(r->type, sizeof r->type, "%s", c->type);
  r->from = from;
}

static void run(CTUI_WM_FETCH *f, JOB *j) {
  CTUI_WM_FETCHED *r = &j->res;
  CTUI_WM_CACHED c = {0};
  long long now = (long long)time(NULL);
  int cache = j->cache && f->cache_dir;
  int have = cache && ctui_wm_cache_get(f->cache_dir, j->url, &c);
  if (have && ctui_wm_cache_fresh(&c, now)) {
    answer_cached(r, &c, CTUI_WM_FETCH_CACHED);
    ctui_wm_cache_cached_free(&c);
    return;
  }
  /* the caller's headers, then the validators */
  size_t nh = 0;
  while (j->headers && j->headers[nh]) {
    nh++;
  }
  const char **hs = calloc(nh + 3, sizeof *hs);
  char inm[160], ims[96];
  if (!hs) {
    snprintf(r->err, sizeof r->err, "out of memory");
    ctui_wm_cache_cached_free(&c);
    return;
  }
  if (nh) {
    memcpy(hs, j->headers, nh * sizeof *hs);
  }
  if (have && c.etag[0]) {
    snprintf(inm, sizeof inm, "If-None-Match: %s", c.etag);
    hs[nh++] = inm;
  }
  if (have && c.modified[0]) {
    snprintf(ims, sizeof ims, "If-Modified-Since: %s", c.modified);
    hs[nh++] = ims;
  }
  CTUI_WM_HTTP_REQ req = {.method = j->method,
                          .url = j->url,
                          .content_type = j->content_type,
                          .body = j->body,
                          .body_len = j->body_len,
                          .headers = hs,
                          .timeout_ms = j->timeout_ms,
                          .max = j->max};
  CTUI_WM_HTTP_REPLY rep;
  int rc = f->net->http(&req, &rep, r->err, sizeof r->err);
  free(hs);
  if (rc != 0) {
    ctui_logf(E_INF, "[CTUI_WM:WEB] - %s: %s\n", j->url, r->err);
    if (have) {
      answer_cached(r, &c, CTUI_WM_FETCH_STALE);
    }
    ctui_wm_cache_cached_free(&c);
    return;
  }
  char cc[256], ra[64];
  int store = 1;
  header(f, &rep, "Cache-Control", cc, sizeof cc);
  long long age = max_age(cc, &store);
  if (header(f, &rep, "Retry-After", ra, sizeof ra)) {
    long long t = isdigit((unsigned char)ra[0]) ? strtoll(ra, NULL, 10)
                                                : ctui_wm_feed_date(ra) - now;
    r->retry_after = t > 0 ? t : 0;
  }
  if (rep.status == 304 && have) {
    /* still good: kept for as long as the server says now */
    c.fetched = now;
    c.max_age = age;
    char etag[sizeof c.etag];
    if (header(f, &rep, "ETag", etag, sizeof etag)) {
      memcpy(c.etag, etag, sizeof c.etag);
    }
    ctui_wm_cache_put(f->cache_dir, j->url, &c);
    answer_cached(r, &c, CTUI_WM_FETCH_CACHED);
    free(rep.body);
    ctui_wm_cache_cached_free(&c);
    return;
  }
  ctui_wm_cache_cached_free(&c);
  r->status = rep.status;
  r->body = rep.body;
  r->len = rep.len;
  header(f, &rep, "Content-Type", r->type, sizeof r->type);
  if (cache && store && rep.status == 200) {
    CTUI_WM_CACHED n = {
        .body = rep.body, .len = rep.len, .fetched = now, .max_age = age};
    header(f, &rep, "ETag", n.etag, sizeof n.etag);
    header(f, &rep, "Last-Modified", n.modified, sizeof n.modified);
    snprintf(n.type, sizeof n.type, "%s", r->type);
    ctui_wm_cache_put(f->cache_dir, j->url, &n);
  }
}

static void *worker(void *arg) {
  CTUI_WM_FETCH *f = arg;
  pthread_mutex_lock(&f->mu);
  for (;;) {
    while (!f->queue && !f->quit) {
      pthread_cond_wait(&f->cv, &f->mu);
    }
    if (f->quit) {
      break;
    }
    JOB *j = f->queue;
    f->queue = j->next;
    push(&f->running, j);
    pthread_mutex_unlock(&f->mu);
    run(f, j);
    pthread_mutex_lock(&f->mu);
    unlink_job(&f->running, j);
    if (j->canceled || f->quit) {
      job_free(j);
      continue;
    }
    push(&f->done, j);
    /* a byte per result: the owner's fd is readable while any wait */
    ssize_t w;
    do {
      w = write(f->wfd, "r", 1);
    } while (w < 0 && errno == EINTR);
  }
  int last = --f->refs == 0;
  pthread_mutex_unlock(&f->mu);
  if (last) {
    destroy(f);
  }
  return NULL;
}

/* --- the owner's side --- */

CTUI_WM_FETCH *ctui_wm_fetch_new(const CTUI_WM_NET_OPS *net, int workers,
                                 const char *cache_dir) {
  CTUI_WM_FETCH *f = calloc(1, sizeof *f);
  int p[2];
  if (!f || pipe(p) != 0) {
    free(f);
    ctui_logf(E_ERR, "[CTUI_WM:WEB] - fetch: no pipe: %s\n", strerror(errno));
    return NULL;
  }
  for (int i = 0; i < 2; i++) {
    fcntl(p[i], F_SETFD, FD_CLOEXEC);
    fcntl(p[i], F_SETFL, O_NONBLOCK);
  }
  f->rfd = p[0];
  f->wfd = p[1];
  f->net = net;
  f->refs = 1;
  f->cache_dir = cache_dir ? strdup(cache_dir) : NULL;
  pthread_mutex_init(&f->mu, NULL);
  pthread_cond_init(&f->cv, NULL);
  /* signals stay the owner's (the supervisor's signalfd, ctui's SIGWINCH) */
  sigset_t all, old;
  sigfillset(&all);
  pthread_sigmask(SIG_SETMASK, &all, &old);
  for (int i = 0; i < (workers > 0 ? workers : 1); i++) {
    pthread_t t;
    pthread_mutex_lock(&f->mu);
    int rc = pthread_create(&t, NULL, worker, f);
    if (rc == 0) {
      f->refs++;
      pthread_detach(t);
    }
    pthread_mutex_unlock(&f->mu);
    if (rc != 0) {
      ctui_logf(E_ERR, "[CTUI_WM:WEB] - fetch: no thread: %s\n", strerror(rc));
      break;
    }
  }
  pthread_sigmask(SIG_SETMASK, &old, NULL);
  if (f->refs == 1) {
    destroy(f);
    return NULL;
  }
  return f;
}

void ctui_wm_fetch_free(CTUI_WM_FETCH *f) {
  if (!f) {
    return;
  }
  pthread_mutex_lock(&f->mu);
  f->quit = 1;
  for (JOB *j = f->queue, *next; j; j = next) {
    next = j->next;
    job_free(j);
  }
  for (JOB *j = f->done, *next; j; j = next) {
    next = j->next;
    job_free(j);
  }
  f->queue = f->done = NULL;
  pthread_cond_broadcast(&f->cv);
  int last = --f->refs == 0;
  pthread_mutex_unlock(&f->mu);
  if (last) {
    destroy(f);
  }
}

static char *dup_or_null(const char *s) { return s ? strdup(s) : NULL; }

unsigned ctui_wm_fetch_get(CTUI_WM_FETCH *f, const CTUI_WM_HTTP_REQ *req,
                           int cache, void *ctx) {
  JOB *j = calloc(1, sizeof *j);
  if (!j) {
    return 0;
  }
  size_t nh = 0;
  while (req->headers && req->headers[nh]) {
    nh++;
  }
  j->ctx = ctx;
  j->cache = cache;
  j->method = dup_or_null(req->method);
  j->url = dup_or_null(req->url);
  j->content_type = dup_or_null(req->content_type);
  j->headers = calloc(nh + 1, sizeof *j->headers);
  j->timeout_ms = req->timeout_ms;
  j->max = req->max;
  int oom = !j->url || !j->headers || (req->method && !j->method) ||
            (req->content_type && !j->content_type);
  for (size_t i = 0; !oom && i < nh; i++) {
    oom = !(j->headers[i] = strdup(req->headers[i]));
  }
  if (!oom && req->body) {
    j->body = malloc(req->body_len ? req->body_len : 1);
    oom = !j->body;
    if (j->body && req->body_len) {
      memcpy(j->body, req->body, req->body_len);
    }
    j->body_len = req->body_len;
  }
  if (oom) {
    job_free(j);
    return 0;
  }
  pthread_mutex_lock(&f->mu);
  if (++f->next_id == 0) {
    f->next_id = 1;
  }
  j->id = j->res.id = f->next_id;
  j->res.ctx = ctx;
  push(&f->queue, j);
  f->pending++;
  pthread_cond_signal(&f->cv);
  pthread_mutex_unlock(&f->mu);
  return j->id;
}

void ctui_wm_fetch_cancel(CTUI_WM_FETCH *f, unsigned id) {
  pthread_mutex_lock(&f->mu);
  JOB **list = &f->queue, *j = by_id(f->queue, id);
  if (!j) {
    list = &f->done;
    j = by_id(f->done, id);
  }
  if (j) {
    unlink_job(list, j);
    job_free(j);
    f->pending--;
  } else if ((j = by_id(f->running, id)) && !j->canceled) {
    j->canceled = 1;
    f->pending--;
  }
  pthread_mutex_unlock(&f->mu);
}

int ctui_wm_fetch_pending(const CTUI_WM_FETCH *f) {
  CTUI_WM_FETCH *m = (CTUI_WM_FETCH *)f;
  pthread_mutex_lock(&m->mu);
  int n = m->pending;
  pthread_mutex_unlock(&m->mu);
  return n;
}

int ctui_wm_fetch_fd(const CTUI_WM_FETCH *f) { return f->rfd; }

int ctui_wm_fetch_take(CTUI_WM_FETCH *f, CTUI_WM_FETCHED *out) {
  pthread_mutex_lock(&f->mu);
  JOB *j = f->done;
  if (j) {
    f->done = j->next;
    f->pending--;
  }
  if (!f->done) {
    /* nothing more waits: the fd quiet again (a result pushed after this
     * writes its byte after) */
    char drain[64];
    while (read(f->rfd, drain, sizeof drain) > 0) {
    }
  }
  pthread_mutex_unlock(&f->mu);
  if (!j) {
    return 0;
  }
  *out = j->res;
  j->res.body = NULL;
  job_free(j);
  return 1;
}

void ctui_wm_fetched_free(CTUI_WM_FETCHED *r) {
  free(r->body);
  r->body = NULL;
}
