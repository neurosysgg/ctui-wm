/* strdup, strncasecmp, pthread_sigmask are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/fetch.h"

#include "web/cache.h"
#include "web/cookies.h"
#include "web/feed.h"
#include "web/filter.h"

#include "json/buf.h"

#include "ctui.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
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
  /* the cache looked at (a fresh copy would have answered): what it had,
   * for revalidating and for a failure; then it waits for its host */
  int looked, have;
  CTUI_WM_CACHED c;
  char host[256]; /* "" = none to pace */
  /* a download's file (ctui_wm_fetch_download()); how far any request's
   * body got (under the lock) */
  char *path;
  long long got, total;
  /* the site it's made for, for cookies ("" each hop's own; NULL: none),
   * and whether one went or came (then it isn't cached) */
  char *party;
  int cookied;
  int browser; /* a page's or its parts' (fetch_as()): said as a browser */
  /* fetch_judged()'s: the lists held, the page (NULL: each hop its own),
   * the type */
  CTUI_WM_FILTER *judge;
  char *judge_page;
  int judge_type;
  /* a work job's (ctui_wm_fetch_work()): its arg is res.work */
  void (*run)(void *arg);
};

/* a host's pacing */
typedef struct HOST HOST;
struct HOST {
  HOST *next;
  char name[256];
  int gap_ms, own;   /* own: its gap set by name, not the default */
  long long next_ms; /* monotonic: the next request's start, not before */
  long long until;   /* Unix seconds: left alone until (a 429) */
};

struct CTUI_WM_FETCH {
  pthread_mutex_t mu;
  pthread_cond_t cv;
  JOB *queue, *running, *done; /* queue and done oldest first */
  JOB *works;                  /* work jobs queued, oldest first */
  int worker;                  /* the work thread started */
  int refs;                    /* the owner's and each worker's */
  int quit, pending;
  int rfd, wfd;
  unsigned next_id;
  const CTUI_WM_NET_OPS *net;
  char *cache_dir;
  HOST *hosts;
  int gap_ms;           /* every host's without its own */
  CTUI_WM_COOKIES *jar; /* NULL: no cookies */
};

static void job_free(JOB *j) {
  free(j->method);
  free(j->url);
  free(j->content_type);
  free(j->body);
  free(j->path);
  free(j->party);
  free(j->judge_page);
  ctui_wm_filter_free(j->judge);
  for (char **h = j->headers; h && *h; h++) {
    free(*h);
  }
  free(j->headers);
  ctui_wm_fetched_free(&j->res);
  ctui_wm_cache_cached_free(&j->c);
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
  ctui_wm_cookies_free(f->jar);
  for (HOST *h = f->hosts, *next; h; h = next) {
    next = h->next;
    free(h);
  }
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
  free(r->url);
  r->url = c->where;
  c->where = NULL;
  r->from = from;
}

static long long mono_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

/* the cache looked at: 1 if a fresh copy answered (j->c and j->have keep
 * what it had otherwise) */
static int look(CTUI_WM_FETCH *f, JOB *j) {
  /* a request carrying cookies is someone's own: not from the cache (nor
   * into it) */
  char ck[64];
  if (j->cache && j->party && f->jar &&
      ctui_wm_cookies_header(f->jar, j->url, j->party[0] ? j->party : NULL,
                             (long long)time(NULL), ck, sizeof ck)) {
    j->cache = 0;
  }
  j->have = j->cache && f->cache_dir &&
            ctui_wm_cache_get(f->cache_dir, j->url, &j->c);
  if (j->have && ctui_wm_cache_fresh(&j->c, (long long)time(NULL))) {
    answer_cached(&j->res, &j->c, CTUI_WM_FETCH_CACHED);
    return 1;
  }
  return 0;
}

/* j's host left alone for now: refused at once (the cache's copy, stale) */
static void refuse(JOB *j, long long left) {
  CTUI_WM_FETCHED *r = &j->res;
  snprintf(r->err, sizeof r->err, "%s asked to wait (%lld s left)", j->host,
           left);
  r->retry_after = left;
  if (j->have) {
    answer_cached(r, &j->c, CTUI_WM_FETCH_STALE);
  } else {
    r->status = 429;
  }
}

/* a file:// URL's path, %XX decoded, into out (no query, no fragment):
 * 0, or -1 (too long, a NUL in it) */
static int file_path(const char *url, char *out, size_t cap) {
  const char *s = url + 7;
  size_t n = strcspn(s, "?#"), o = 0;
  for (size_t i = 0; i < n; i++) {
    int c = (unsigned char)s[i];
    if (c == '%' && i + 2 < n && isxdigit((unsigned char)s[i + 1]) &&
        isxdigit((unsigned char)s[i + 2])) {
      char hex[3] = {s[i + 1], s[i + 2], '\0'};
      c = (int)strtol(hex, NULL, 16);
      i += 2;
    }
    if (c == 0 || o + 1 >= cap) {
      return -1;
    }
    out[o++] = (char)c;
  }
  out[o] = '\0';
  return 0;
}

/* a local file's type by its name's extension ("" for HTML's, which is
 * what a page with no type is taken as); text that isn't HTML is plain */
static const char *file_type(const char *path, const char *body, size_t n) {
  static const char *const types[][2] = {{"html", ""},
                                         {"htm", ""},
                                         {"xhtml", ""},
                                         {"shtml", ""},
                                         {"css", "text/css"},
                                         {"md", "text/markdown"},
                                         {"markdown", "text/markdown"},
                                         {"png", "image/png"},
                                         {"jpg", "image/jpeg"},
                                         {"jpeg", "image/jpeg"},
                                         {"gif", "image/gif"},
                                         {"webp", "image/webp"},
                                         {"svg", "image/svg+xml"},
                                         {"ico", "image/x-icon"},
                                         {"bmp", "image/bmp"},
                                         {"pdf", "application/pdf"}};
  const char *slash = strrchr(path, '/');
  const char *dot = strrchr(slash ? slash : path, '.');
  for (size_t i = 0; dot && i < sizeof types / sizeof *types; i++) {
    if (!strcasecmp(dot + 1, types[i][0])) {
      return types[i][1];
    }
  }
  /* no telling name: a NUL early on is a binary's */
  return memchr(body, '\0', n < 4096 ? n : 4096) ? "application/octet-stream"
                                                 : "text/plain";
}

/* s into b, escaped for HTML text and attributes */
static void html_esc(CTUI_BUF *b, const char *s) {
  for (; *s; s++) {
    const char *e = *s == '&'   ? "&amp;"
                    : *s == '<' ? "&lt;"
                    : *s == '>' ? "&gt;"
                    : *s == '"' ? "&quot;"
                                : NULL;
    ctui_buf_add(b, e ? e : s, e ? strlen(e) : 1);
  }
}

static int name_cmp(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

/* a folder as a page, the old browsers' "Index of": its parent, then the
 * folders, then the files, by name (dot files left out, as ls does); 0,
 * or -1 (can't be read) */
static int folder_page(const char *path, CTUI_BUF *b) {
  DIR *d = opendir(path);
  if (!d) {
    return -1;
  }
  char **names = NULL;
  size_t n = 0, cap = 0;
  for (struct dirent *de; (de = readdir(d));) {
    if (de->d_name[0] == '.') {
      continue;
    }
    if (n == cap) {
      cap = cap ? cap * 2 : 64;
      char **g = realloc(names, cap * sizeof *g);
      if (!g) {
        break;
      }
      names = g;
    }
    /* a folder's name ends in '/': they sort apart below */
    char full[4096];
    struct stat st;
    int dir = snprintf(full, sizeof full, "%s/%s", path, de->d_name) <
                  (int)sizeof full &&
              stat(full, &st) == 0 && S_ISDIR(st.st_mode);
    size_t l = strlen(de->d_name);
    char *nm = malloc(l + 2);
    if (!nm) {
      break;
    }
    memcpy(nm, de->d_name, l);
    nm[l] = dir ? '/' : '\0';
    nm[l + dir] = '\0';
    names[n++] = nm;
  }
  closedir(d);
  if (names) {
    qsort(names, n, sizeof *names, name_cmp);
  }
  ctui_buf_printf(b, "<!doctype html><title>Index of ");
  html_esc(b, path);
  ctui_buf_printf(b, "</title><h1>Index of ");
  html_esc(b, path);
  ctui_buf_printf(b, "</h1><hr><ul>");
  if (strcmp(path, "/")) {
    ctui_buf_printf(b, "<li><a href=\"../\">Parent folder</a></li>");
  }
  for (int pass = 0; pass < 2; pass++) {
    for (size_t i = 0; i < n; i++) {
      size_t l = strlen(names[i]);
      if ((names[i][l - 1] == '/') != (pass == 0)) {
        continue;
      }
      ctui_buf_printf(b, "<li><a href=\"./");
      for (const char *c = names[i]; *c; c++) {
        unsigned char u = (unsigned char)*c;
        if (isalnum(u) || strchr("-._~/", u)) {
          ctui_buf_add(b, c, 1);
        } else {
          ctui_buf_printf(b, "%%%02X", u);
        }
      }
      ctui_buf_printf(b, "\">");
      html_esc(b, names[i]);
      ctui_buf_printf(b, "</a></li>");
    }
  }
  ctui_buf_printf(b, "</ul><hr>\n");
  for (size_t i = 0; i < n; i++) {
    free(names[i]);
  }
  free(names);
  return b->s ? 0 : -1;
}

/* a file:// URL's file read: 200 with its bytes (a folder: its index),
 * 404 if it isn't there, 0 (err) if it can't be read */
static void local(JOB *j) {
  CTUI_WM_FETCHED *r = &j->res;
  char path[4096];
  size_t max = j->max ? j->max : 8u << 20;
  if (file_path(j->url, path, sizeof path) != 0) {
    snprintf(r->err, sizeof r->err, "not a file's name: %.200s", j->url);
    return;
  }
  struct stat st;
  if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
    CTUI_BUF b = {0};
    if (folder_page(path, &b) != 0) {
      free(b.s);
      snprintf(r->err, sizeof r->err, "%s: %s", path, strerror(errno));
      return;
    }
    r->status = 200;
    r->body = b.s;
    r->len = b.len;
    /* its names are relative to the folder: the URL ends in '/', as a
     * server's redirect to it would */
    size_t ul = strcspn(j->url, "?#");
    if (ul && j->url[ul - 1] != '/' && (r->url = malloc(ul + 2))) {
      memcpy(r->url, j->url, ul);
      memcpy(r->url + ul, "/", 2);
    }
    return;
  }
  FILE *fp = fopen(path, "rb");
  if (!fp) {
    if (errno == ENOENT || errno == ENOTDIR) {
      r->status = 404;
    }
    snprintf(r->err, sizeof r->err, "%s: %s", path, strerror(errno));
    return;
  }
  char *buf = malloc(max + 1);
  size_t n = buf ? fread(buf, 1, max + 1, fp) : 0;
  int bad = !buf || ferror(fp);
  fclose(fp);
  if (bad || n > max) {
    free(buf);
    snprintf(r->err, sizeof r->err, "%s: %s", path,
             bad ? "can't be read" : "too big");
    return;
  }
  buf[n] = '\0';
  r->status = 200;
  r->body = buf;
  r->len = n;
  snprintf(r->type, sizeof r->type, "%s", file_type(path, buf, n));
}

/* --- a download: the body into a file as it arrives --- */

typedef struct {
  CTUI_WM_FETCH *f;
  JOB *j;
  const CTUI_WM_NET_OPS *net;
  FILE *fp;
  const char *part;
  long long from; /* the .part's size when asked: a Range from there */
  int status, stopped, failed;
} DOWN;

static int down_head(void *ctx, const CTUI_WM_HTTP_REPLY *rep) {
  DOWN *d = ctx;
  d->status = rep->status;
  char v[128];
  long long at = 0;
  if (rep->status == 206 && d->from > 0) {
    /* "bytes FROM-LAST/TOTAL": only a piece starting where ours ends */
    if (!d->net->header(rep, "Content-Range", v, sizeof v) ||
        sscanf(v, "bytes %lld-", &at) != 1 || at != d->from) {
      d->status = 0;
      snprintf(d->j->res.err, sizeof d->j->res.err,
               "the server resumed elsewhere (%s)", v);
      return 1;
    }
  } else if (rep->status != 200) {
    return 1; /* nothing written: the status says why */
  }
  d->fp = fopen(d->part, at ? "ab" : "wb");
  if (!d->fp) {
    d->failed = 1;
    snprintf(d->j->res.err, sizeof d->j->res.err, "%s: %s", d->part,
             strerror(errno));
    return 1;
  }
  long long len = d->net->header(rep, "Content-Length", v, sizeof v)
                      ? strtoll(v, NULL, 10)
                      : 0;
  d->net->header(rep, "Content-Type", d->j->res.type, sizeof d->j->res.type);
  pthread_mutex_lock(&d->f->mu);
  d->j->got = at;
  d->j->total = len > 0 ? at + len : 0;
  pthread_mutex_unlock(&d->f->mu);
  return 0;
}

static int down_body(void *ctx, const char *buf, size_t n) {
  DOWN *d = ctx;
  if (fwrite(buf, 1, n, d->fp) != n) {
    d->failed = 1;
    snprintf(d->j->res.err, sizeof d->j->res.err, "%s: %s", d->part,
             strerror(errno));
    return 1;
  }
  pthread_mutex_lock(&d->f->mu);
  d->j->got += (long long)n;
  int stop = d->j->canceled || d->f->quit;
  pthread_mutex_unlock(&d->f->mu);
  if (stop) {
    d->stopped = 1;
  }
  return stop;
}

/* j's body into j->path: grown in PATH.part (resumed from there with a
 * Range if one is left), renamed in once whole */
static void download(CTUI_WM_FETCH *f, JOB *j) {
  CTUI_WM_FETCHED *r = &j->res;
  size_t pl = strlen(j->path) + 6;
  char *part = malloc(pl);
  if (!part || !f->net->http_stream || !f->net->header) {
    free(part);
    snprintf(r->err, sizeof r->err,
             part ? "no streaming client" : "out of memory");
    return;
  }
  snprintf(part, pl, "%s.part", j->path);
  struct stat st;
  DOWN d = {.f = f, .j = j, .net = f->net, .part = part};
  if (stat(part, &st) == 0 && S_ISREG(st.st_mode)) {
    d.from = (long long)st.st_size;
  }
  size_t nh = 0;
  while (j->headers && j->headers[nh]) {
    nh++;
  }
  const char **hs = calloc(nh + 2, sizeof *hs);
  char range[64];
  if (!hs) {
    free(part);
    snprintf(r->err, sizeof r->err, "out of memory");
    return;
  }
  if (nh) {
    memcpy(hs, j->headers, nh * sizeof *hs);
  }
  if (d.from > 0) {
    snprintf(range, sizeof range, "Range: bytes=%lld-", d.from);
    hs[nh++] = range;
  }
  CTUI_WM_HTTP_REQ req = {
      .url = j->url, .headers = hs, .timeout_ms = j->timeout_ms};
  CTUI_WM_HTTP_SINK sink = {.head = down_head, .body = down_body, .ctx = &d};
  CTUI_WM_HTTP_REPLY rep = {0};
  char err[sizeof r->err] = "";
  int rc = f->net->http_stream(&req, &sink, &rep, err, sizeof err);
  free(hs);
  free(rep.body);
  int wrote = d.fp != NULL;
  if (d.fp && fclose(d.fp) != 0 && !d.failed) {
    d.failed = 1;
    snprintf(r->err, sizeof r->err, "%s: %s", part, strerror(errno));
  }
  pthread_mutex_lock(&f->mu);
  long long got = j->got, total = j->total;
  pthread_mutex_unlock(&f->mu);
  if (rc != 0 && !d.failed && !r->err[0]) {
    snprintf(r->err, sizeof r->err, "%s", err);
  }
  if (d.status == 416 && d.from > 0 && !wrote) {
    /* the .part is all there is (or more): start over next time */
    unlink(part);
    snprintf(r->err, sizeof r->err, "the server has no more of it");
  } else if (d.stopped) {
    snprintf(r->err, sizeof r->err, "stopped");
  } else if (rc == 0 && wrote && !d.failed) {
    if (total > 0 && got != total) {
      snprintf(r->err, sizeof r->err, "%lld of %lld bytes came", got, total);
    } else if (rename(part, j->path) != 0) {
      snprintf(r->err, sizeof r->err, "%s: %s", j->path, strerror(errno));
    } else {
      r->status = 200;
      r->len = (size_t)got;
    }
  } else if (!wrote && !d.failed && d.status) {
    r->status = d.status; /* a 404, ...: nothing kept */
  }
  if (r->err[0]) {
    ctui_logf(E_INF, "[CTUI_WM:WEB] - download %s: %s\n", j->url, r->err);
  }
  free(part);
}

/* a GET's body as it comes: how far, for ctui_wm_fetch_progress() */
typedef struct {
  CTUI_WM_FETCH *f;
  JOB *j;
} GOT;

/* the jar's, for a job made for a party */
static size_t job_cookie(void *ctx, const char *url, char *out, size_t cap) {
  GOT *g = ctx;
  size_t n = ctui_wm_cookies_header(g->f->jar, url,
                                    g->j->party[0] ? g->j->party : NULL,
                                    (long long)time(NULL), out, cap);
  g->j->cookied |= n > 0;
  return n;
}

static void job_replied(void *ctx, const char *url, const char *h, size_t n) {
  GOT *g = ctx;
  g->j->cookied |=
      ctui_wm_cookies_take(g->f->jar, url, g->j->party[0] ? g->j->party : NULL,
                           h, n, (long long)time(NULL)) > 0;
}

/* a judged job's redirect: the lists' word on url (a document's own
 * page, else the job's), then its tracking parameters taken off */
static int job_hop(void *ctx, const char *url, char *out, size_t cap, char *why,
                   size_t why_cap) {
  JOB *j = ((GOT *)ctx)->j;
  const char *page = j->judge_page ? j->judge_page : url;
  char rule[sizeof j->res.blocked_why];
  if (ctui_wm_filter_match(j->judge, url, page, j->judge_type, rule,
                           sizeof rule)) {
    free(j->res.blocked);
    j->res.blocked = strdup(url);
    memcpy(j->res.blocked_why, rule, sizeof rule);
    snprintf(why, why_cap, "redirected to %.120s: blocked (filter %.60s)", url,
             rule);
    return -1;
  }
  if (ctui_wm_filter_clean(j->judge, url, page, j->judge_type, out, cap, NULL,
                           0) <= 0) {
    out[0] = '\0';
  }
  return 0;
}

static void got_more(void *ctx, size_t got, size_t total) {
  GOT *g = ctx;
  pthread_mutex_lock(&g->f->mu);
  g->j->got = (long long)got;
  g->j->total = (long long)total;
  pthread_mutex_unlock(&g->f->mu);
}

/* j's request over the net, the cache revalidated or filled */
static void net(CTUI_WM_FETCH *f, JOB *j) {
  CTUI_WM_FETCHED *r = &j->res;
  if (j->path) {
    download(f, j);
    return;
  }
  if (!strncmp(j->url, "file:///", 8)) {
    local(j);
    return;
  }
  CTUI_WM_CACHED *c = &j->c;
  long long now = (long long)time(NULL);
  int cache = j->cache && f->cache_dir, have = j->have;
  /* the caller's headers, then the validators */
  size_t nh = 0;
  while (j->headers && j->headers[nh]) {
    nh++;
  }
  const char **hs = calloc(nh + 4, sizeof *hs);
  char inm[160], ims[96];
  if (!hs) {
    snprintf(r->err, sizeof r->err, "out of memory");
    return;
  }
  if (nh) {
    memcpy(hs, j->headers, nh * sizeof *hs);
  }
  if (j->browser) {
    hs[nh++] = "Accept-Language: " CTUI_WM_HTTP_LANGUAGE;
  }
  if (have && c->etag[0]) {
    snprintf(inm, sizeof inm, "If-None-Match: %s", c->etag);
    hs[nh++] = inm;
  }
  if (have && c->modified[0]) {
    snprintf(ims, sizeof ims, "If-Modified-Since: %s", c->modified);
    hs[nh++] = ims;
  }
  CTUI_WM_HTTP_REQ req = {.method = j->method,
                          .url = j->url,
                          .content_type = j->content_type,
                          .body = j->body,
                          .body_len = j->body_len,
                          .headers = hs,
                          .timeout_ms = j->timeout_ms,
                          .max = j->max,
                          .agent = j->browser ? CTUI_WM_HTTP_BROWSER : NULL};
  GOT g = {f, j};
  req.progress = got_more;
  req.progress_ctx = &g;
  if (f->jar && j->party) {
    req.cookie = job_cookie;
    req.replied = job_replied;
    req.cookie_ctx = &g;
  }
  if (j->judge) {
    req.hop = job_hop;
    req.hop_ctx = &g;
  }
  CTUI_WM_HTTP_REPLY rep;
  int rc = f->net->http(&req, &rep, r->err, sizeof r->err);
  free(hs);
  if (rc != 0) {
    ctui_logf(E_INF, "[CTUI_WM:WEB] - %s: %s\n", j->url, r->err);
    if (have && !r->blocked) {
      answer_cached(r, c, CTUI_WM_FETCH_STALE);
    }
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
    c->fetched = now;
    c->max_age = age;
    char etag[sizeof c->etag];
    if (header(f, &rep, "ETag", etag, sizeof etag)) {
      memcpy(c->etag, etag, sizeof c->etag);
    }
    ctui_wm_cache_put(f->cache_dir, j->url, c);
    answer_cached(r, c, CTUI_WM_FETCH_CACHED);
    free(rep.body);
    return;
  }
  r->status = rep.status;
  r->body = rep.body;
  r->len = rep.len;
  if (rep.url && strcmp(rep.url, j->url) != 0) {
    r->url = strdup(rep.url);
  }
  header(f, &rep, "Content-Type", r->type, sizeof r->type);
  if (rep.headers) {
    r->headers = strndup(rep.headers, rep.headers_len);
  }
  if (cache && store && rep.status == 200 && !j->cookied) {
    CTUI_WM_CACHED n = {.body = rep.body,
                        .len = rep.len,
                        .fetched = now,
                        .max_age = age,
                        .where = r->url};
    header(f, &rep, "ETag", n.etag, sizeof n.etag);
    header(f, &rep, "Last-Modified", n.modified, sizeof n.modified);
    snprintf(n.type, sizeof n.type, "%s", r->type);
    ctui_wm_cache_put(f->cache_dir, j->url, &n);
  }
}

/* --- pacing (under the lock) --- */

static HOST *host_get(CTUI_WM_FETCH *f, const char *name) {
  for (HOST *h = f->hosts; h; h = h->next) {
    if (!strcmp(h->name, name)) {
      return h;
    }
  }
  HOST *h = calloc(1, sizeof *h);
  if (h) {
    snprintf(h->name, sizeof h->name, "%s", name);
    h->gap_ms = f->gap_ms;
    h->next = f->hosts;
    f->hosts = h;
  }
  return h;
}

enum { GO, REFUSED, WAIT, ANSWERED };

/* whether j's request may start now, its host's slot taken if so; WAIT
 * brings *wake (monotonic ms, -1 none) down to when it may */
static int claim(CTUI_WM_FETCH *f, JOB *j, long long *wake, long long *left) {
  HOST *h = j->host[0] ? host_get(f, j->host) : NULL;
  if (!h) {
    return GO;
  }
  long long now_s = (long long)time(NULL);
  if (h->until > now_s) {
    *left = h->until - now_s;
    return REFUSED;
  }
  long long now = mono_ms();
  if (h->next_ms > now) {
    if (*wake < 0 || h->next_ms < *wake) {
      *wake = h->next_ms;
    }
    return WAIT;
  }
  if (h->gap_ms > 0) {
    h->next_ms = now + h->gap_ms;
  }
  return GO;
}

/* the first queued job that can go, out of the queue: a new one (its cache
 * looked at first), or one whose host is ready or refusing */
static JOB *pick(CTUI_WM_FETCH *f, long long *wake, int *verdict,
                 long long *left) {
  *wake = -1;
  for (JOB **p = &f->queue; *p; p = &(*p)->next) {
    JOB *j = *p;
    int v = j->looked ? claim(f, j, wake, left) : GO;
    if (v != WAIT) {
      *p = j->next;
      *verdict = v;
      return j;
    }
  }
  return NULL;
}

/* a reply asking to be left alone: its host is, until then */
static void heed(CTUI_WM_FETCH *f, const JOB *j) {
  const CTUI_WM_FETCHED *r = &j->res;
  long long wait = r->retry_after;
  if (!j->host[0] || r->from != CTUI_WM_FETCH_NET ||
      !(r->status == 429 || (r->status == 503 && wait > 0))) {
    return;
  }
  if (wait <= 0) {
    wait = 60;
  }
  HOST *h = host_get(f, j->host);
  if (h) {
    h->until = (long long)time(NULL) + (wait < 86400 ? wait : 86400);
    ctui_logf(E_INF, "[CTUI_WM:WEB] - %s: left alone for %lld s\n", h->name,
              wait);
  }
}

static void wait_work(CTUI_WM_FETCH *f, long long wake) {
  if (wake < 0) {
    pthread_cond_wait(&f->cv, &f->mu);
    return;
  }
  struct timespec ts = {.tv_sec = wake / 1000,
                        .tv_nsec = (wake % 1000) * 1000000};
  pthread_cond_timedwait(&f->cv, &f->mu, &ts);
}

/* a result in: anyone waiting for it hears so, the owner's fd is readable
 * (a byte per result). Under the lock */
static void done(CTUI_WM_FETCH *f, JOB *j) {
  push(&f->done, j);
  /* one waiting for it (ctui_wm_fetch_wait()) hears so */
  pthread_cond_broadcast(&f->cv);
  ssize_t w;
  do {
    w = write(f->wfd, "r", 1);
  } while (w < 0 && errno == EINTR);
}

static void *worker(void *arg) {
  CTUI_WM_FETCH *f = arg;
  pthread_mutex_lock(&f->mu);
  for (;;) {
    JOB *j = NULL;
    long long wake = -1, left = 0;
    int v = GO;
    while (!f->quit && !(j = pick(f, &wake, &v, &left))) {
      wait_work(f, wake);
    }
    if (f->quit) {
      break;
    }
    push(&f->running, j);
    if (!j->looked) {
      pthread_mutex_unlock(&f->mu);
      int answered = look(f, j);
      pthread_mutex_lock(&f->mu);
      j->looked = 1;
      v = answered ? ANSWERED : claim(f, j, &wake, &left);
      if (v == WAIT) {
        /* back to the queue's front: its turn comes with its host's */
        unlink_job(&f->running, j);
        if (j->canceled || f->quit) {
          job_free(j);
        } else {
          j->next = f->queue;
          f->queue = j;
          pthread_cond_broadcast(&f->cv);
        }
        continue;
      }
    }
    pthread_mutex_unlock(&f->mu);
    if (v == GO) {
      net(f, j);
    } else if (v == REFUSED) {
      refuse(j, left);
    }
    pthread_mutex_lock(&f->mu);
    unlink_job(&f->running, j);
    if (v == GO) {
      heed(f, j);
    }
    if (j->canceled || f->quit) {
      job_free(j);
      continue;
    }
    done(f, j);
  }
  int last = --f->refs == 0;
  pthread_mutex_unlock(&f->mu);
  if (last) {
    destroy(f);
  }
  return NULL;
}

/* the work thread: the work jobs one by one, oldest first */
static void *work_thread(void *arg) {
  CTUI_WM_FETCH *f = arg;
  pthread_mutex_lock(&f->mu);
  for (;;) {
    while (!f->quit && !f->works) {
      pthread_cond_wait(&f->cv, &f->mu);
    }
    if (f->quit) {
      break;
    }
    JOB *j = f->works;
    f->works = j->next;
    push(&f->running, j);
    pthread_mutex_unlock(&f->mu);
    j->run(j->res.work);
    pthread_mutex_lock(&f->mu);
    unlink_job(&f->running, j);
    if (j->canceled || f->quit) {
      job_free(j); /* its drop() under the lock: a free, an unlink */
      continue;
    }
    done(f, j);
  }
  int last = --f->refs == 0;
  pthread_mutex_unlock(&f->mu);
  if (last) {
    destroy(f);
  }
  return NULL;
}

int ctui_wm_fetch_host(const char *url, char *out, size_t cap) {
  const char *p = strstr(url, "://");
  if (!p || cap == 0) {
    return -1;
  }
  p += 3;
  size_t n = strcspn(p, "/?#");
  /* userinfo@ dropped */
  for (size_t i = n; i > 0; i--) {
    if (p[i - 1] == '@') {
      p += i;
      n -= i;
      break;
    }
  }
  if (n == 0 || n >= cap) {
    return -1;
  }
  for (size_t i = 0; i < n; i++) {
    out[i] = (char)tolower((unsigned char)p[i]);
  }
  out[n] = '\0';
  return 0;
}

void ctui_wm_fetch_pace(CTUI_WM_FETCH *f, const char *host, int gap_ms) {
  pthread_mutex_lock(&f->mu);
  if (!host) {
    f->gap_ms = gap_ms;
    for (HOST *h = f->hosts; h; h = h->next) {
      if (!h->own) {
        h->gap_ms = gap_ms;
      }
    }
  } else {
    char name[256];
    snprintf(name, sizeof name, "%s", host);
    for (char *c = name; *c; c++) {
      *c = (char)tolower((unsigned char)*c);
    }
    HOST *h = host_get(f, name);
    if (h) {
      h->gap_ms = gap_ms;
      h->own = 1;
    }
  }
  pthread_mutex_unlock(&f->mu);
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
  pthread_condattr_t ca;
  pthread_condattr_init(&ca);
  pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
  pthread_cond_init(&f->cv, &ca);
  pthread_condattr_destroy(&ca);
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
  for (JOB *j = f->works, *next; j; j = next) {
    next = j->next;
    job_free(j);
  }
  f->queue = f->done = f->works = NULL;
  pthread_cond_broadcast(&f->cv);
  int last = --f->refs == 0;
  pthread_mutex_unlock(&f->mu);
  if (last) {
    destroy(f);
  }
}

static char *dup_or_null(const char *s) { return s ? strdup(s) : NULL; }

/* req queued as a job (path: a download's file, taken over; party and
 * browser as ctui_wm_fetch_as()) */
static unsigned queue(CTUI_WM_FETCH *f, const CTUI_WM_HTTP_REQ *req, int cache,
                      void *ctx, char *path, const char *party, int browser,
                      const CTUI_WM_FETCH_JUDGE *judge) {
  JOB *j = calloc(1, sizeof *j);
  if (!j) {
    return 0;
  }
  size_t nh = 0;
  while (req->headers && req->headers[nh]) {
    nh++;
  }
  j->ctx = ctx;
  /* a file:// URL: read as it is, never kept, never paced */
  int file = req->url && !strncmp(req->url, "file:///", 8);
  j->cache = cache && !file;
  j->method = dup_or_null(req->method);
  j->url = dup_or_null(req->url);
  j->content_type = dup_or_null(req->content_type);
  j->headers = calloc(nh + 1, sizeof *j->headers);
  j->timeout_ms = req->timeout_ms;
  j->max = req->max;
  if (!req->url || file ||
      ctui_wm_fetch_host(req->url, j->host, sizeof j->host) != 0) {
    j->host[0] = '\0';
  }
  j->party = dup_or_null(party);
  j->browser = browser;
  if (judge && judge->filter) {
    j->judge = ctui_wm_filter_ref(judge->filter);
    j->judge_page = dup_or_null(judge->page);
    j->judge_type = judge->type;
  }
  int oom = !j->url || !j->headers || (req->method && !j->method) ||
            (req->content_type && !j->content_type) || (party && !j->party) ||
            (j->judge && judge && judge->page && !j->judge_page);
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
  j->path = path;
  pthread_mutex_lock(&f->mu);
  if (++f->next_id == 0) {
    f->next_id = 1;
  }
  j->id = j->res.id = f->next_id;
  j->res.ctx = ctx;
  push(&f->queue, j);
  f->pending++;
  /* every idle worker looks again: one of them may be waiting on a
   * host's gap, which this one doesn't share */
  pthread_cond_broadcast(&f->cv);
  pthread_mutex_unlock(&f->mu);
  return j->id;
}

unsigned ctui_wm_fetch_get(CTUI_WM_FETCH *f, const CTUI_WM_HTTP_REQ *req,
                           int cache, void *ctx) {
  return queue(f, req, cache, ctx, NULL, NULL, 0, NULL);
}

unsigned ctui_wm_fetch_as(CTUI_WM_FETCH *f, const CTUI_WM_HTTP_REQ *req,
                          int cache, const char *party, void *ctx) {
  return queue(f, req, cache, ctx, NULL, party, 1, NULL);
}

unsigned ctui_wm_fetch_judged(CTUI_WM_FETCH *f, const CTUI_WM_HTTP_REQ *req,
                              int cache, const char *party,
                              const CTUI_WM_FETCH_JUDGE *judge, void *ctx) {
  return queue(f, req, cache, ctx, NULL, party, 1, judge);
}

CTUI_WM_COOKIES *ctui_wm_fetch_jar(const CTUI_WM_FETCH *f) {
  return f ? f->jar : NULL;
}

void ctui_wm_fetch_cookies(CTUI_WM_FETCH *f, CTUI_WM_COOKIES *jar) {
  pthread_mutex_lock(&f->mu);
  CTUI_WM_COOKIES *old = f->jar;
  f->jar = jar;
  pthread_mutex_unlock(&f->mu);
  ctui_wm_cookies_free(old);
}

unsigned ctui_wm_fetch_download(CTUI_WM_FETCH *f, const CTUI_WM_HTTP_REQ *req,
                                const char *path, void *ctx) {
  if (!req->url || !path || !strncmp(req->url, "file:///", 8)) {
    return 0;
  }
  char *p = strdup(path);
  if (!p) {
    return 0;
  }
  /* a GET, never through the cache */
  CTUI_WM_HTTP_REQ get = *req;
  get.method = NULL;
  get.body = NULL;
  get.body_len = 0;
  get.max = 0;
  unsigned id = queue(f, &get, 0, ctx, p, NULL, 0, NULL);
  if (!id) {
    free(p);
  }
  return id;
}

unsigned ctui_wm_fetch_work(CTUI_WM_FETCH *f, void (*run)(void *arg),
                            void (*drop)(void *arg), void *arg, void *ctx) {
  JOB *j = calloc(1, sizeof *j);
  if (!j) {
    return 0;
  }
  j->run = run;
  j->ctx = j->res.ctx = ctx;
  j->res.status = 200;
  pthread_mutex_lock(&f->mu);
  if (!f->worker) {
    /* signals stay the owner's, as the workers' */
    sigset_t all, old;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    pthread_t t;
    int rc = pthread_create(&t, NULL, work_thread, f);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (rc != 0) {
      pthread_mutex_unlock(&f->mu);
      ctui_logf(E_ERR, "[CTUI_WM:WEB] - fetch: no work thread: %s\n",
                strerror(rc));
      free(j);
      return 0;
    }
    pthread_detach(t);
    f->refs++;
    f->worker = 1;
  }
  /* taken now that it can't fail */
  j->res.work = arg;
  j->res.drop = drop;
  if (++f->next_id == 0) {
    f->next_id = 1;
  }
  j->id = j->res.id = f->next_id;
  push(&f->works, j);
  f->pending++;
  pthread_cond_broadcast(&f->cv);
  unsigned id = j->id;
  pthread_mutex_unlock(&f->mu);
  return id;
}

int ctui_wm_fetch_progress(CTUI_WM_FETCH *f, unsigned id, long long *got,
                           long long *total) {
  pthread_mutex_lock(&f->mu);
  JOB *j = by_id(f->running, id);
  int queued = !j && (by_id(f->queue, id) || by_id(f->works, id));
  if (j) {
    *got = j->got;
    *total = j->total;
  } else if (queued) {
    *got = *total = 0;
  }
  pthread_mutex_unlock(&f->mu);
  return j || queued;
}

void ctui_wm_fetch_cancel(CTUI_WM_FETCH *f, unsigned id) {
  pthread_mutex_lock(&f->mu);
  JOB **list = &f->queue, *j = by_id(f->queue, id);
  if (!j) {
    list = &f->works;
    j = by_id(f->works, id);
  }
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
  j->res.url = NULL;
  j->res.headers = NULL;
  j->res.work = NULL;
  j->res.blocked = NULL;
  job_free(j);
  return 1;
}

int ctui_wm_fetch_wait(CTUI_WM_FETCH *f, unsigned id, int ms,
                       CTUI_WM_FETCHED *out) {
  long long until = mono_ms() + (ms > 0 ? ms : 0);
  pthread_mutex_lock(&f->mu);
  JOB *j;
  for (;;) {
    if ((j = by_id(f->done, id))) {
      unlink_job(&f->done, j);
      f->pending--;
      break;
    }
    JOB *r = by_id(f->running, id);
    int there =
        by_id(f->queue, id) || by_id(f->works, id) || (r && !r->canceled);
    if (!there || mono_ms() >= until) {
      pthread_mutex_unlock(&f->mu);
      return there ? 0 : -1;
    }
    wait_work(f, until);
  }
  pthread_mutex_unlock(&f->mu);
  /* its byte stays in the pipe: take() finds nothing for it and drains */
  *out = j->res;
  j->res.body = NULL;
  j->res.url = NULL;
  j->res.headers = NULL;
  j->res.work = NULL;
  j->res.blocked = NULL;
  job_free(j);
  return 1;
}

void ctui_wm_fetched_free(CTUI_WM_FETCHED *r) {
  free(r->blocked);
  r->blocked = NULL;
  free(r->body);
  free(r->url);
  free(r->headers);
  if (r->work) {
    (r->drop ? r->drop : free)(r->work);
  }
  r->body = NULL;
  r->url = NULL;
  r->headers = NULL;
  r->work = NULL;
}
