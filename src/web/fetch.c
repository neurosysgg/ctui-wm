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

static void job_free(JOB *job) {
  free(job->method);
  free(job->url);
  free(job->content_type);
  free(job->body);
  free(job->path);
  free(job->party);
  free(job->judge_page);
  ctui_wm_filter_free(job->judge);

  for (char **h = job->headers; h && *h; h++) {
    free(*h);
  }

  free(job->headers);
  ctui_wm_fetched_free(&job->res);
  ctui_wm_cache_cached_free(&job->c);
  free(job);
}

static void push(JOB **list, JOB *job) {
  job->next = NULL;
  while (*list) {
    list = &(*list)->next;
  }

  *list = job;
}

/* `job` out of list: 1 if it was in it */
static int unlink_job(JOB **list, JOB *job) {
  for (; *list; list = &(*list)->next) {
    if (*list == job) {
      *list = job->next;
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

static void destroy(CTUI_WM_FETCH *fetch) {
  close(fetch->rfd);
  close(fetch->wfd);
  pthread_mutex_destroy(&fetch->mu);
  pthread_cond_destroy(&fetch->cv);
  free(fetch->cache_dir);
  ctui_wm_cookies_free(fetch->jar);

  for (HOST *host = fetch->hosts, *next; host; host = next) {
    next = host->next;
    free(host);
  }

  free(fetch);
}

/* --- a worker's request --- */

static int header(CTUI_WM_FETCH *fetch, const CSERVE_HTTP_REPLY *reply,
                  const char *name, char *val, size_t cap) {
  val[0] = '\0';
  return fetch->net->header && fetch->net->header(reply, name, val, cap);
}

/* Cache-Control: -1 if it says nothing, 0 for no-cache, max-age's seconds;
 * *store = 0 for no-store */
static long long max_age(const char *cc, int *store) {
  *store = !strstr(cc, "no-store");
  if (strstr(cc, "no-cache")) {
    return 0;
  }

  const char *found = strstr(cc, "max-age=");
  return found ? strtoll(found + 8, NULL, 10) : -1;
}

static void answer_cached(CTUI_WM_FETCHED *fetched, CTUI_WM_CACHED *cached,
                          int from) {
  fetched->status = 200;
  fetched->body = cached->body;
  fetched->len = cached->len;
  cached->body = NULL;
  snprintf(fetched->type, sizeof fetched->type, "%s", cached->type);
  free(fetched->url);
  fetched->url = cached->where;
  cached->where = NULL;
  fetched->from = from;
}

static long long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000LL + now.tv_nsec / 1000000;
}

/* the cache looked at: 1 if a fresh copy answered (job->c and job->have keep
 * what it had otherwise) */
static int look(CTUI_WM_FETCH *fetch, JOB *job) {
  /* a request carrying cookies is someone's own: not from the cache (nor
   * into it) */
  char cookie_key[64];
  if (job->cache && job->party && fetch->jar &&
      ctui_wm_cookies_header(
          fetch->jar, job->url, job->party[0] ? job->party : NULL,
          (long long)time(NULL), cookie_key, sizeof cookie_key)) {
    job->cache = 0;
  }

  job->have = job->cache && fetch->cache_dir &&
              ctui_wm_cache_get(fetch->cache_dir, job->url, &job->c);
  if (job->have && ctui_wm_cache_fresh(&job->c, (long long)time(NULL))) {
    answer_cached(&job->res, &job->c, CTUI_WM_FETCH_CACHED);
    return 1;
  }

  return 0;
}

/* `job`'s host left alone for now: refused at once (the cache's copy, stale) */
static void refuse(JOB *job, long long left) {
  CTUI_WM_FETCHED *fetched = &job->res;
  snprintf(fetched->err, sizeof fetched->err, "%s asked to wait (%lld s left)",
           job->host, left);
  fetched->retry_after = left;

  if (job->have) {
    answer_cached(fetched, &job->c, CTUI_WM_FETCH_STALE);
  }

  else {
    fetched->status = 429;
  }
}

/* a file:// URL's path, %XX decoded, into out (no query, no fragment):
 * 0, or -1 (too long, a NUL in it) */
static int file_path(const char *url, char *out, size_t cap) {
  const char *text = url + 7;
  size_t len = strcspn(text, "?#");
  size_t off = 0;

  for (size_t i = 0; i < len; i++) {
    int ch = (unsigned char)text[i];
    if (ch == '%' && i + 2 < len && isxdigit((unsigned char)text[i + 1]) &&
        isxdigit((unsigned char)text[i + 2])) {
      char hex[3] = {text[i + 1], text[i + 2], '\0'};
      ch = (int)strtol(hex, NULL, 16);
      i += 2;
    }

    if (ch == 0 || off + 1 >= cap) {
      return -1;
    }

    out[off++] = (char)ch;
  }

  out[off] = '\0';
  return 0;
}

/* a local file's type by its name's extension ("" for HTML's, which is
 * what a page with no type is taken as); text that isn't HTML is plain */
static const char *file_type(const char *path, const char *body, size_t len) {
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
  return memchr(body, '\0', len < 4096 ? len : 4096)
             ? "application/octet-stream"
             : "text/plain";
}

/* `text` into b, escaped for HTML text and attributes */
static void html_esc(CTUI_BUF *buf, const char *text) {
  for (; *text; text++) {
    const char *end = *text == '&'   ? "&amp;"
                      : *text == '<' ? "&lt;"
                      : *text == '>' ? "&gt;"
                      : *text == '"' ? "&quot;"
                                     : NULL;
    ctui_buf_add(buf, end ? end : text, end ? strlen(end) : 1);
  }
}

static int name_cmp(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

/* a folder as a page, the old browsers' "Index of": its parent, then the
 * folders, then the files, by name (dot files left out, as ls does); 0,
 * or -1 (can't be read) */
static int folder_page(const char *path, CTUI_BUF *buf) {
  DIR *folder = opendir(path);
  if (!folder) {
    return -1;
  }

  char **names = NULL;
  size_t len = 0;
  size_t cap = 0;

  for (struct dirent *entry; (entry = readdir(folder));) {
    if (entry->d_name[0] == '.') {
      continue;
    }

    if (len == cap) {
      cap = cap ? cap * 2 : 64;
      char **groups = realloc(names, cap * sizeof *groups);

      if (!groups) {
        break;
      }

      names = groups;
    }

    /* a folder's name ends in '/': they sort apart below */
    char full[4096];
    struct stat file_info;
    int dir = snprintf(full, sizeof full, "%s/%s", path, entry->d_name) <
                  (int)sizeof full &&
              stat(full, &file_info) == 0 && S_ISDIR(file_info.st_mode);
    size_t text_len = strlen(entry->d_name);
    char *bytes = malloc(text_len + 2);

    if (!bytes) {
      break;
    }

    memcpy(bytes, entry->d_name, text_len);
    bytes[text_len] = dir ? '/' : '\0';
    bytes[text_len + dir] = '\0';
    names[len++] = bytes;
  }

  closedir(folder);
  if (names) {
    qsort(names, len, sizeof *names, name_cmp);
  }

  ctui_buf_printf(buf, "<!doctype html><title>Index of ");
  html_esc(buf, path);
  ctui_buf_printf(buf, "</title><h1>Index of ");
  html_esc(buf, path);
  ctui_buf_printf(buf, "</h1><hr><ul>");

  if (strcmp(path, "/")) {
    ctui_buf_printf(buf, "<li><a href=\"../\">Parent folder</a></li>");
  }

  for (int pass = 0; pass < 2; pass++) {
    for (size_t i = 0; i < len; i++) {
      size_t name_len = strlen(names[i]);
      if ((names[i][name_len - 1] == '/') != (pass == 0)) {
        continue;
      }

      ctui_buf_printf(buf, "<li><a href=\"./");
      for (const char *c = names[i]; *c; c++) {
        unsigned char byte = (unsigned char)*c;
        if (isalnum(byte) || strchr("-._~/", byte)) {
          ctui_buf_add(buf, c, 1);
        }

        else {
          ctui_buf_printf(buf, "%%%02X", byte);
        }
      }

      ctui_buf_printf(buf, "\">");
      html_esc(buf, names[i]);
      ctui_buf_printf(buf, "</a></li>");
    }
  }

  ctui_buf_printf(buf, "</ul><hr>\n");
  for (size_t i = 0; i < len; i++) {
    free(names[i]);
  }

  free(names);
  return buf->s ? 0 : -1;
}

/* a file:// URL's file read: 200 with its bytes (a folder: its index),
 * 404 if it isn't there, 0 (err) if it can't be read */
static void local(JOB *job) {
  CTUI_WM_FETCHED *fetched = &job->res;
  char path[4096];
  size_t max = job->max ? job->max : 8u << 20;

  if (file_path(job->url, path, sizeof path) != 0) {
    snprintf(fetched->err, sizeof fetched->err, "not a file's name: %.200s",
             job->url);
    return;
  }

  struct stat file_info;
  if (stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode)) {
    CTUI_BUF buf = {0};
    if (folder_page(path, &buf) != 0) {
      free(buf.s);
      snprintf(fetched->err, sizeof fetched->err, "%s: %s", path,
               strerror(errno));
      return;
    }

    fetched->status = 200;
    fetched->body = buf.s;
    fetched->len = buf.len;
    /* its names are relative to the folder: the URL ends in '/', as a
     * server's redirect to it would */
    size_t text_len = strcspn(job->url, "?#");

    if (text_len && job->url[text_len - 1] != '/' &&
        (fetched->url = malloc(text_len + 2))) {
      memcpy(fetched->url, job->url, text_len);
      memcpy(fetched->url + text_len, "/", 2);
    }

    return;
  }

  FILE *file = fopen(path, "rb");
  if (!file) {
    if (errno == ENOENT || errno == ENOTDIR) {
      fetched->status = 404;
    }

    snprintf(fetched->err, sizeof fetched->err, "%s: %s", path,
             strerror(errno));
    return;
  }

  char *buf = malloc(max + 1);
  size_t got = buf ? fread(buf, 1, max + 1, file) : 0;
  int bad = !buf || ferror(file);

  fclose(file);
  if (bad || got > max) {
    free(buf);
    snprintf(fetched->err, sizeof fetched->err, "%s: %s", path,
             bad ? "can't be read" : "too big");
    return;
  }

  buf[got] = '\0';
  fetched->status = 200;
  fetched->body = buf;
  fetched->len = got;
  snprintf(fetched->type, sizeof fetched->type, "%s",
           file_type(path, buf, got));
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

static int down_head(void *ctx, const CSERVE_HTTP_REPLY *reply) {
  DOWN *down = ctx;
  down->status = reply->status;
  char value[128];
  long long at = 0;

  if (reply->status == 206 && down->from > 0) {
    /* "bytes FROM-LAST/TOTAL": only a piece starting where ours ends */
    if (!down->net->header(reply, "Content-Range", value, sizeof value) ||
        sscanf(value, "bytes %lld-", &at) != 1 || at != down->from) {
      down->status = 0;
      snprintf(down->j->res.err, sizeof down->j->res.err,
               "the server resumed elsewhere (%s)", value);
      return 1;
    }
  }

  else if (reply->status != 200) {
    return 1; /* nothing written: the status says why */
  }

  down->fp = fopen(down->part, at ? "ab" : "wb");
  if (!down->fp) {
    down->failed = 1;
    snprintf(down->j->res.err, sizeof down->j->res.err, "%s: %s", down->part,
             strerror(errno));
    return 1;
  }

  long long len =
      down->net->header(reply, "Content-Length", value, sizeof value)
          ? strtoll(value, NULL, 10)
          : 0;
  down->net->header(reply, "Content-Type", down->j->res.type,
                    sizeof down->j->res.type);
  pthread_mutex_lock(&down->f->mu);
  down->j->got = at;
  down->j->total = len > 0 ? at + len : 0;
  pthread_mutex_unlock(&down->f->mu);

  return 0;
}

static int down_body(void *ctx, const char *buf, size_t len) {
  DOWN *down = ctx;
  if (fwrite(buf, 1, len, down->fp) != len) {
    down->failed = 1;
    snprintf(down->j->res.err, sizeof down->j->res.err, "%s: %s", down->part,
             strerror(errno));
    return 1;
  }

  pthread_mutex_lock(&down->f->mu);
  down->j->got += (long long)len;
  int stop = down->j->canceled || down->f->quit;

  pthread_mutex_unlock(&down->f->mu);
  if (stop) {
    down->stopped = 1;
  }

  return stop;
}

/* `job`'s body into job->path: grown in PATH.part (resumed from there with a
 * Range if one is left), renamed in once whole */
static void download(CTUI_WM_FETCH *fetch, JOB *job) {
  CTUI_WM_FETCHED *fetched = &job->res;
  size_t prefix_len = strlen(job->path) + 6;
  char *part = malloc(prefix_len);

  if (!part || !fetch->net->http_stream || !fetch->net->header) {
    free(part);
    snprintf(fetched->err, sizeof fetched->err,
             part ? "no streaming client" : "out of memory");
    return;
  }

  snprintf(part, prefix_len, "%s.part", job->path);
  struct stat file_info;
  DOWN down = {.f = fetch, .j = job, .net = fetch->net, .part = part};

  if (stat(part, &file_info) == 0 && S_ISREG(file_info.st_mode)) {
    down.from = (long long)file_info.st_size;
  }

  size_t new_h = 0;
  while (job->headers && job->headers[new_h]) {
    new_h++;
  }

  const char **headers = calloc(new_h + 2, sizeof *headers);
  char range[64];

  if (!headers) {
    free(part);
    snprintf(fetched->err, sizeof fetched->err, "out of memory");
    return;
  }

  if (new_h) {
    memcpy(headers, job->headers, new_h * sizeof *headers);
  }

  if (down.from > 0) {
    snprintf(range, sizeof range, "Range: bytes=%lld-", down.from);
    headers[new_h++] = range;
  }

  CSERVE_HTTP_REQ req = {
      .url = job->url, .headers = headers, .timeout_ms = job->timeout_ms};
  CSERVE_HTTP_SINK sink = {.head = down_head, .body = down_body, .ctx = &down};
  CSERVE_HTTP_REPLY reply = {0};
  char err[sizeof fetched->err] = "";
  int rc = fetch->net->http_stream(&req, &sink, &reply, err, sizeof err);

  free(headers);
  free(reply.body);
  int wrote = down.fp != NULL;

  if (down.fp && fclose(down.fp) != 0 && !down.failed) {
    down.failed = 1;
    snprintf(fetched->err, sizeof fetched->err, "%s: %s", part,
             strerror(errno));
  }

  pthread_mutex_lock(&fetch->mu);
  long long got = job->got;
  long long total = job->total;

  pthread_mutex_unlock(&fetch->mu);
  if (rc != 0 && !down.failed && !fetched->err[0]) {
    snprintf(fetched->err, sizeof fetched->err, "%s", err);
  }

  if (down.status == 416 && down.from > 0 && !wrote) {
    /* the .part is all there is (or more): start over next time */
    unlink(part);
    snprintf(fetched->err, sizeof fetched->err, "the server has no more of it");
  }

  else if (down.stopped) {
    snprintf(fetched->err, sizeof fetched->err, "stopped");
  }

  else if (rc == 0 && wrote && !down.failed) {
    if (total > 0 && got != total) {
      snprintf(fetched->err, sizeof fetched->err, "%lld of %lld bytes came",
               got, total);
    }

    else if (rename(part, job->path) != 0) {
      snprintf(fetched->err, sizeof fetched->err, "%s: %s", job->path,
               strerror(errno));
    }

    else {
      fetched->status = 200;
      fetched->len = (size_t)got;
    }
  }

  else if (!wrote && !down.failed && down.status) {
    fetched->status = down.status; /* a 404, ...: nothing kept */
  }

  if (fetched->err[0]) {
    ctui_logf(E_INF, "[CTUI_WM:WEB] - download %s: %s\n", job->url,
              fetched->err);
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
  GOT *reply = ctx;
  size_t len = ctui_wm_cookies_header(
      reply->f->jar, url, reply->j->party[0] ? reply->j->party : NULL,
      (long long)time(NULL), out, cap);

  reply->j->cookied |= len > 0;
  return len;
}

static void job_replied(void *ctx, const char *url, const char *h, size_t len) {
  GOT *reply = ctx;
  reply->j->cookied |=
      ctui_wm_cookies_take(reply->f->jar, url,
                           reply->j->party[0] ? reply->j->party : NULL, h, len,
                           (long long)time(NULL)) > 0;
}

/* a judged job's redirect: the lists' word on url (a document's own
 * page, else the job's), then its tracking parameters taken off */
static int job_hop(void *ctx, const char *url, char *out, size_t cap, char *why,
                   size_t why_cap) {
  JOB *job = ((GOT *)ctx)->j;
  const char *page = job->judge_page ? job->judge_page : url;
  char rule[sizeof job->res.blocked_why];

  if (ctui_wm_filter_match(job->judge, url, page, job->judge_type, rule,
                           sizeof rule)) {
    free(job->res.blocked);
    job->res.blocked = strdup(url);
    memcpy(job->res.blocked_why, rule, sizeof rule);
    snprintf(why, why_cap, "redirected to %.120s: blocked (filter %.60s)", url,
             rule);

    return -1;
  }

  if (ctui_wm_filter_clean(job->judge, url, page, job->judge_type, out, cap,
                           NULL, 0) <= 0) {
    out[0] = '\0';
  }

  return 0;
}

static void got_more(void *ctx, size_t got, size_t total) {
  GOT *reply = ctx;
  pthread_mutex_lock(&reply->f->mu);
  reply->j->got = (long long)got;
  reply->j->total = (long long)total;
  pthread_mutex_unlock(&reply->f->mu);
}

/* `job`'s request over the net, the cache revalidated or filled */
static void net(CTUI_WM_FETCH *fetch, JOB *job) {
  CTUI_WM_FETCHED *fetched = &job->res;
  if (job->path) {
    download(fetch, job);
    return;
  }

  if (!strncmp(job->url, "file:///", 8)) {
    local(job);
    return;
  }

  CTUI_WM_CACHED *cached = &job->c;
  long long now = (long long)time(NULL);
  int cache = job->cache && fetch->cache_dir;
  int have = job->have;
  /* the caller's headers, then the validators */
  size_t new_h = 0;

  while (job->headers && job->headers[new_h]) {
    new_h++;
  }

  const char **headers = calloc(new_h + 4, sizeof *headers);
  char inm[160];
  char ims[96];

  if (!headers) {
    snprintf(fetched->err, sizeof fetched->err, "out of memory");
    return;
  }

  if (new_h) {
    memcpy(headers, job->headers, new_h * sizeof *headers);
  }

  if (job->browser) {
    headers[new_h++] = "Accept-Language: " CTUI_WM_HTTP_LANGUAGE;
  }

  if (have && cached->etag[0]) {
    snprintf(inm, sizeof inm, "If-None-Match: %s", cached->etag);
    headers[new_h++] = inm;
  }

  if (have && cached->modified[0]) {
    snprintf(ims, sizeof ims, "If-Modified-Since: %s", cached->modified);
    headers[new_h++] = ims;
  }

  CSERVE_HTTP_REQ req = {.method = job->method,
                         .url = job->url,
                         .content_type = job->content_type,
                         .body = job->body,
                         .body_len = job->body_len,
                         .headers = headers,
                         .timeout_ms = job->timeout_ms,
                         .max = job->max,
                         .agent = job->browser ? CTUI_WM_HTTP_BROWSER : NULL};
  GOT reply = {fetch, job};

  req.progress = got_more;
  req.progress_ctx = &reply;

  if (fetch->jar && job->party) {
    req.cookie = job_cookie;
    req.replied = job_replied;
    req.cookie_ctx = &reply;
  }

  if (job->judge) {
    req.hop = job_hop;
    req.hop_ctx = &reply;
  }

  CSERVE_HTTP_REPLY http_reply;
  int rc =
      fetch->net->http(&req, &http_reply, fetched->err, sizeof fetched->err);

  free(headers);
  if (rc != 0) {
    ctui_logf(E_INF, "[CTUI_WM:WEB] - %s: %s\n", job->url, fetched->err);
    if (have && !fetched->blocked) {
      answer_cached(fetched, cached, CTUI_WM_FETCH_STALE);
    }

    return;
  }

  char cc[256];
  char retry_after[64];
  int store = 1;
  header(fetch, &http_reply, "Cache-Control", cc, sizeof cc);
  long long age = max_age(cc, &store);

  if (header(fetch, &http_reply, "Retry-After", retry_after,
             sizeof retry_after)) {
    long long number = isdigit((unsigned char)retry_after[0])
                           ? strtoll(retry_after, NULL, 10)
                           : ctui_wm_feed_date(retry_after) - now;
    fetched->retry_after = number > 0 ? number : 0;
  }

  if (http_reply.status == 304 && have) {
    /* still good: kept for as long as the server says now */
    cached->fetched = now;
    cached->max_age = age;
    char etag[sizeof cached->etag];

    if (header(fetch, &http_reply, "ETag", etag, sizeof etag)) {
      memcpy(cached->etag, etag, sizeof cached->etag);
    }

    ctui_wm_cache_put(fetch->cache_dir, job->url, cached);
    answer_cached(fetched, cached, CTUI_WM_FETCH_CACHED);
    free(http_reply.body);

    return;
  }

  fetched->status = http_reply.status;
  fetched->body = http_reply.body;
  fetched->len = http_reply.len;

  if (http_reply.url && strcmp(http_reply.url, job->url) != 0) {
    fetched->url = strdup(http_reply.url);
  }

  header(fetch, &http_reply, "Content-Type", fetched->type,
         sizeof fetched->type);
  if (http_reply.headers) {
    fetched->headers = strndup(http_reply.headers, http_reply.headers_len);
  }

  if (cache && store && http_reply.status == 200 && !job->cookied) {
    CTUI_WM_CACHED new_cached = {.body = http_reply.body,
                                 .len = http_reply.len,
                                 .fetched = now,
                                 .max_age = age,
                                 .where = fetched->url};
    header(fetch, &http_reply, "ETag", new_cached.etag, sizeof new_cached.etag);
    header(fetch, &http_reply, "Last-Modified", new_cached.modified,
           sizeof new_cached.modified);
    snprintf(new_cached.type, sizeof new_cached.type, "%s", fetched->type);
    ctui_wm_cache_put(fetch->cache_dir, job->url, &new_cached);
  }
}

/* --- pacing (under the lock) --- */

static HOST *host_get(CTUI_WM_FETCH *fetch, const char *name) {
  for (HOST *host = fetch->hosts; host; host = host->next) {
    if (!strcmp(host->name, name)) {
      return host;
    }
  }

  HOST *host = calloc(1, sizeof *host);
  if (host) {
    snprintf(host->name, sizeof host->name, "%s", name);
    host->gap_ms = fetch->gap_ms;
    host->next = fetch->hosts;
    fetch->hosts = host;
  }

  return host;
}

enum { GO, REFUSED, WAIT, ANSWERED };

/* whether `job`'s request may start now, its host's slot taken if so; WAIT
 * brings *wake (monotonic ms, -1 none) down to when it may */
static int claim(CTUI_WM_FETCH *fetch, JOB *job, long long *wake,
                 long long *left) {
  HOST *host = job->host[0] ? host_get(fetch, job->host) : NULL;
  if (!host) {
    return GO;
  }

  long long now_s = (long long)time(NULL);
  if (host->until > now_s) {
    *left = host->until - now_s;
    return REFUSED;
  }

  long long now = mono_ms();
  if (host->next_ms > now) {
    if (*wake < 0 || host->next_ms < *wake) {
      *wake = host->next_ms;
    }

    return WAIT;
  }

  if (host->gap_ms > 0) {
    host->next_ms = now + host->gap_ms;
  }

  return GO;
}

/* the first queued job that can go, out of the queue: a new one (its cache
 * looked at first), or one whose host is ready or refusing */
static JOB *pick(CTUI_WM_FETCH *fetch, long long *wake, int *verdict,
                 long long *left) {
  *wake = -1;
  for (JOB **link = &fetch->queue; *link; link = &(*link)->next) {
    JOB *job = *link;
    int value = job->looked ? claim(fetch, job, wake, left) : GO;

    if (value != WAIT) {
      *link = job->next;
      *verdict = value;
      return job;
    }
  }

  return NULL;
}

/* a reply asking to be left alone: its host is, until then */
static void heed(CTUI_WM_FETCH *fetch, const JOB *job) {
  const CTUI_WM_FETCHED *fetched = &job->res;
  long long wait = fetched->retry_after;

  if (!job->host[0] || fetched->from != CTUI_WM_FETCH_NET ||
      !(fetched->status == 429 || (fetched->status == 503 && wait > 0))) {
    return;
  }

  if (wait <= 0) {
    wait = 60;
  }

  HOST *host = host_get(fetch, job->host);
  if (host) {
    host->until = (long long)time(NULL) + (wait < 86400 ? wait : 86400);
    ctui_logf(E_INF, "[CTUI_WM:WEB] - %s: left alone for %lld s\n", host->name,
              wait);
  }
}

static void wait_work(CTUI_WM_FETCH *fetch, long long wake) {
  if (wake < 0) {
    pthread_cond_wait(&fetch->cv, &fetch->mu);
    return;
  }

  struct timespec now = {.tv_sec = wake / 1000,
                         .tv_nsec = (wake % 1000) * 1000000};
  pthread_cond_timedwait(&fetch->cv, &fetch->mu, &now);
}

/* a result in: anyone waiting for it hears so, the owner's fd is readable
 * (a byte per result). Under the lock */
static void done(CTUI_WM_FETCH *fetch, JOB *job) {
  push(&fetch->done, job);
  /* one waiting for it (ctui_wm_fetch_wait()) hears so */
  pthread_cond_broadcast(&fetch->cv);
  ssize_t w;

  do {
    w = write(fetch->wfd, "r", 1);
  } while (w < 0 && errno == EINTR);
}

static void *worker(void *arg) {
  CTUI_WM_FETCH *fetch = arg;
  pthread_mutex_lock(&fetch->mu);

  for (;;) {
    JOB *job = NULL;
    long long wake = -1;
    long long left = 0;
    int value = GO;

    while (!fetch->quit && !(job = pick(fetch, &wake, &value, &left))) {
      wait_work(fetch, wake);
    }

    if (fetch->quit) {
      break;
    }

    push(&fetch->running, job);
    if (!job->looked) {
      pthread_mutex_unlock(&fetch->mu);
      int answered = look(fetch, job);

      pthread_mutex_lock(&fetch->mu);
      job->looked = 1;
      value = answered ? ANSWERED : claim(fetch, job, &wake, &left);

      if (value == WAIT) {
        /* back to the queue's front: its turn comes with its host's */
        unlink_job(&fetch->running, job);
        if (job->canceled || fetch->quit) {
          job_free(job);
        }

        else {
          job->next = fetch->queue;
          fetch->queue = job;
          pthread_cond_broadcast(&fetch->cv);
        }

        continue;
      }
    }

    pthread_mutex_unlock(&fetch->mu);
    if (value == GO) {
      net(fetch, job);
    }

    else if (value == REFUSED) {
      refuse(job, left);
    }

    pthread_mutex_lock(&fetch->mu);
    unlink_job(&fetch->running, job);

    if (value == GO) {
      heed(fetch, job);
    }

    if (job->canceled || fetch->quit) {
      job_free(job);
      continue;
    }

    done(fetch, job);
  }

  int last = --fetch->refs == 0;
  pthread_mutex_unlock(&fetch->mu);

  if (last) {
    destroy(fetch);
  }

  return NULL;
}

/* the work thread: the work jobs one by one, oldest first */
static void *work_thread(void *arg) {
  CTUI_WM_FETCH *fetch = arg;
  pthread_mutex_lock(&fetch->mu);

  for (;;) {
    while (!fetch->quit && !fetch->works) {
      pthread_cond_wait(&fetch->cv, &fetch->mu);
    }

    if (fetch->quit) {
      break;
    }

    JOB *job = fetch->works;
    fetch->works = job->next;
    push(&fetch->running, job);
    pthread_mutex_unlock(&fetch->mu);
    job->run(job->res.work);
    pthread_mutex_lock(&fetch->mu);
    unlink_job(&fetch->running, job);

    if (job->canceled || fetch->quit) {
      job_free(job); /* its drop() under the lock: a free, an unlink */
      continue;
    }

    done(fetch, job);
  }

  int last = --fetch->refs == 0;
  pthread_mutex_unlock(&fetch->mu);

  if (last) {
    destroy(fetch);
  }

  return NULL;
}

int ctui_wm_fetch_host(const char *url, char *out, size_t cap) {
  const char *found = strstr(url, "://");
  if (!found || cap == 0) {
    return -1;
  }

  found += 3;
  size_t len = strcspn(found, "/?#");

  /* userinfo@ dropped */
  for (size_t i = len; i > 0; i--) {
    if (found[i - 1] == '@') {
      found += i;
      len -= i;
      break;
    }
  }

  if (len == 0 || len >= cap) {
    return -1;
  }

  for (size_t i = 0; i < len; i++) {
    out[i] = (char)tolower((unsigned char)found[i]);
  }

  out[len] = '\0';
  return 0;
}

void ctui_wm_fetch_pace(CTUI_WM_FETCH *fetch, const char *host, int gap_ms) {
  pthread_mutex_lock(&fetch->mu);
  if (!host) {
    fetch->gap_ms = gap_ms;
    for (HOST *paced = fetch->hosts; paced; paced = paced->next) {
      if (!paced->own) {
        paced->gap_ms = gap_ms;
      }
    }
  }

  else {
    char name[256];
    snprintf(name, sizeof name, "%s", host);

    for (char *c = name; *c; c++) {
      *c = (char)tolower((unsigned char)*c);
    }

    HOST *paced = host_get(fetch, name);
    if (paced) {
      paced->gap_ms = gap_ms;
      paced->own = 1;
    }
  }

  pthread_mutex_unlock(&fetch->mu);
}

/* --- the owner's side --- */

CTUI_WM_FETCH *ctui_wm_fetch_new(const CTUI_WM_NET_OPS *net, int workers,
                                 const char *cache_dir) {
  CTUI_WM_FETCH *fetch = calloc(1, sizeof *fetch);
  int pipe_fds[2];

  if (!fetch || pipe(pipe_fds) != 0) {
    free(fetch);
    ctui_logf(E_ERR, "[CTUI_WM:WEB] - fetch: no pipe: %s\n", strerror(errno));
    return NULL;
  }

  for (int i = 0; i < 2; i++) {
    fcntl(pipe_fds[i], F_SETFD, FD_CLOEXEC);
    fcntl(pipe_fds[i], F_SETFL, O_NONBLOCK);
  }

  fetch->rfd = pipe_fds[0];
  fetch->wfd = pipe_fds[1];
  fetch->net = net;
  fetch->refs = 1;
  fetch->cache_dir = cache_dir ? strdup(cache_dir) : NULL;
  pthread_mutex_init(&fetch->mu, NULL);
  pthread_condattr_t cond_attr;
  pthread_condattr_init(&cond_attr);
  pthread_condattr_setclock(&cond_attr, CLOCK_MONOTONIC);
  pthread_cond_init(&fetch->cv, &cond_attr);
  pthread_condattr_destroy(&cond_attr);
  /* signals stay the owner's (the supervisor's signalfd, ctui's SIGWINCH) */
  sigset_t all;
  sigset_t old;

  sigfillset(&all);
  pthread_sigmask(SIG_SETMASK, &all, &old);

  for (int i = 0; i < (workers > 0 ? workers : 1); i++) {
    pthread_t thread;
    pthread_mutex_lock(&fetch->mu);
    int rc = pthread_create(&thread, NULL, worker, fetch);

    if (rc == 0) {
      fetch->refs++;
      pthread_detach(thread);
    }

    pthread_mutex_unlock(&fetch->mu);
    if (rc != 0) {
      ctui_logf(E_ERR, "[CTUI_WM:WEB] - fetch: no thread: %s\n", strerror(rc));
      break;
    }
  }

  pthread_sigmask(SIG_SETMASK, &old, NULL);
  if (fetch->refs == 1) {
    destroy(fetch);
    return NULL;
  }

  return fetch;
}

void ctui_wm_fetch_free(CTUI_WM_FETCH *fetch) {
  if (!fetch) {
    return;
  }

  pthread_mutex_lock(&fetch->mu);
  fetch->quit = 1;

  for (JOB *job = fetch->queue, *next; job; job = next) {
    next = job->next;
    job_free(job);
  }

  for (JOB *job = fetch->done, *next; job; job = next) {
    next = job->next;
    job_free(job);
  }

  for (JOB *job = fetch->works, *next; job; job = next) {
    next = job->next;
    job_free(job);
  }

  fetch->queue = fetch->done = fetch->works = NULL;
  pthread_cond_broadcast(&fetch->cv);
  int last = --fetch->refs == 0;

  pthread_mutex_unlock(&fetch->mu);
  if (last) {
    destroy(fetch);
  }
}

static char *dup_or_null(const char *text) {
  return text ? strdup(text) : NULL;
}

/* req queued as a job (path: a download's file, taken over; party and
 * browser as ctui_wm_fetch_as()) */
static unsigned queue(CTUI_WM_FETCH *fetch, const CSERVE_HTTP_REQ *req,
                      int cache, void *ctx, char *path, const char *party,
                      int browser, const CTUI_WM_FETCH_JUDGE *judge) {
  JOB *job = calloc(1, sizeof *job);
  if (!job) {
    return 0;
  }

  size_t new_h = 0;
  while (req->headers && req->headers[new_h]) {
    new_h++;
  }

  job->ctx = ctx;
  /* a file:// URL: read as it is, never kept, never paced */
  int file = req->url && !strncmp(req->url, "file:///", 8);

  job->cache = cache && !file;
  job->method = dup_or_null(req->method);
  job->url = dup_or_null(req->url);
  job->content_type = dup_or_null(req->content_type);
  job->headers = calloc(new_h + 1, sizeof *job->headers);
  job->timeout_ms = req->timeout_ms;
  job->max = req->max;

  if (!req->url || file ||
      ctui_wm_fetch_host(req->url, job->host, sizeof job->host) != 0) {
    job->host[0] = '\0';
  }

  job->party = dup_or_null(party);
  job->browser = browser;

  if (judge && judge->filter) {
    job->judge = ctui_wm_filter_ref(judge->filter);
    job->judge_page = dup_or_null(judge->page);
    job->judge_type = judge->type;
  }

  int oom = !job->url || !job->headers || (req->method && !job->method) ||
            (req->content_type && !job->content_type) ||
            (party && !job->party) ||
            (job->judge && judge && judge->page && !job->judge_page);
  for (size_t i = 0; !oom && i < new_h; i++) {
    oom = !(job->headers[i] = strdup(req->headers[i]));
  }

  if (!oom && req->body) {
    job->body = malloc(req->body_len ? req->body_len : 1);
    oom = !job->body;

    if (job->body && req->body_len) {
      memcpy(job->body, req->body, req->body_len);
    }

    job->body_len = req->body_len;
  }

  if (oom) {
    job_free(job);
    return 0;
  }

  job->path = path;
  pthread_mutex_lock(&fetch->mu);

  if (++fetch->next_id == 0) {
    fetch->next_id = 1;
  }

  job->id = job->res.id = fetch->next_id;
  job->res.ctx = ctx;
  push(&fetch->queue, job);
  fetch->pending++;
  /* every idle worker looks again: one of them may be waiting on a
   * host's gap, which this one doesn't share */
  pthread_cond_broadcast(&fetch->cv);
  pthread_mutex_unlock(&fetch->mu);

  return job->id;
}

unsigned ctui_wm_fetch_get(CTUI_WM_FETCH *fetch, const CSERVE_HTTP_REQ *req,
                           int cache, void *ctx) {
  return queue(fetch, req, cache, ctx, NULL, NULL, 0, NULL);
}

unsigned ctui_wm_fetch_as(CTUI_WM_FETCH *fetch, const CSERVE_HTTP_REQ *req,
                          int cache, const char *party, void *ctx) {
  return queue(fetch, req, cache, ctx, NULL, party, 1, NULL);
}

unsigned ctui_wm_fetch_judged(CTUI_WM_FETCH *fetch, const CSERVE_HTTP_REQ *req,
                              int cache, const char *party,
                              const CTUI_WM_FETCH_JUDGE *judge, void *ctx) {
  return queue(fetch, req, cache, ctx, NULL, party, 1, judge);
}

CTUI_WM_COOKIES *ctui_wm_fetch_jar(const CTUI_WM_FETCH *fetch) {
  return fetch ? fetch->jar : NULL;
}

void ctui_wm_fetch_cookies(CTUI_WM_FETCH *fetch, CTUI_WM_COOKIES *jar) {
  pthread_mutex_lock(&fetch->mu);
  CTUI_WM_COOKIES *old = fetch->jar;

  fetch->jar = jar;
  pthread_mutex_unlock(&fetch->mu);
  ctui_wm_cookies_free(old);
}

unsigned ctui_wm_fetch_download(CTUI_WM_FETCH *fetch,
                                const CSERVE_HTTP_REQ *req, const char *path,
                                void *ctx) {
  if (!req->url || !path || !strncmp(req->url, "file:///", 8)) {
    return 0;
  }

  char *copy = strdup(path);
  if (!copy) {
    return 0;
  }

  /* a GET, never through the cache */
  CSERVE_HTTP_REQ get = *req;
  get.method = NULL;
  get.body = NULL;
  get.body_len = 0;
  get.max = 0;
  unsigned id = queue(fetch, &get, 0, ctx, copy, NULL, 0, NULL);

  if (!id) {
    free(copy);
  }

  return id;
}

unsigned ctui_wm_fetch_work(CTUI_WM_FETCH *fetch, void (*run)(void *arg),
                            void (*drop)(void *arg), void *arg, void *ctx) {
  JOB *job = calloc(1, sizeof *job);
  if (!job) {
    return 0;
  }

  job->run = run;
  job->ctx = job->res.ctx = ctx;
  job->res.status = 200;
  pthread_mutex_lock(&fetch->mu);

  if (!fetch->worker) {
    /* signals stay the owner's, as the workers' */
    sigset_t all;
    sigset_t old;

    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    pthread_t thread;
    int rc = pthread_create(&thread, NULL, work_thread, fetch);

    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (rc != 0) {
      pthread_mutex_unlock(&fetch->mu);
      ctui_logf(E_ERR, "[CTUI_WM:WEB] - fetch: no work thread: %s\n",
                strerror(rc));
      free(job);

      return 0;
    }

    pthread_detach(thread);
    fetch->refs++;
    fetch->worker = 1;
  }

  /* taken now that it can't fail */
  job->res.work = arg;
  job->res.drop = drop;

  if (++fetch->next_id == 0) {
    fetch->next_id = 1;
  }

  job->id = job->res.id = fetch->next_id;
  push(&fetch->works, job);
  fetch->pending++;
  pthread_cond_broadcast(&fetch->cv);
  unsigned id = job->id;

  pthread_mutex_unlock(&fetch->mu);
  return id;
}

int ctui_wm_fetch_progress(CTUI_WM_FETCH *fetch, unsigned id, long long *got,
                           long long *total) {
  pthread_mutex_lock(&fetch->mu);
  JOB *job = by_id(fetch->running, id);
  int queued = !job && (by_id(fetch->queue, id) || by_id(fetch->works, id));

  if (job) {
    *got = job->got;
    *total = job->total;
  }

  else if (queued) {
    *got = *total = 0;
  }

  pthread_mutex_unlock(&fetch->mu);
  return job || queued;
}

void ctui_wm_fetch_cancel(CTUI_WM_FETCH *fetch, unsigned id) {
  pthread_mutex_lock(&fetch->mu);
  JOB **list = &fetch->queue;
  JOB *job = by_id(fetch->queue, id);

  if (!job) {
    list = &fetch->works;
    job = by_id(fetch->works, id);
  }

  if (!job) {
    list = &fetch->done;
    job = by_id(fetch->done, id);
  }

  if (job) {
    unlink_job(list, job);
    job_free(job);
    fetch->pending--;
  }

  else if ((job = by_id(fetch->running, id)) && !job->canceled) {
    job->canceled = 1;
    fetch->pending--;
  }

  pthread_mutex_unlock(&fetch->mu);
}

int ctui_wm_fetch_pending(const CTUI_WM_FETCH *fetch) {
  CTUI_WM_FETCH *mutable_fetch = (CTUI_WM_FETCH *)fetch;
  pthread_mutex_lock(&mutable_fetch->mu);
  int count = mutable_fetch->pending;

  pthread_mutex_unlock(&mutable_fetch->mu);
  return count;
}

int ctui_wm_fetch_fd(const CTUI_WM_FETCH *fetch) { return fetch->rfd; }

int ctui_wm_fetch_take(CTUI_WM_FETCH *fetch, CTUI_WM_FETCHED *out) {
  pthread_mutex_lock(&fetch->mu);
  JOB *job = fetch->done;

  if (job) {
    fetch->done = job->next;
    fetch->pending--;
  }

  if (!fetch->done) {
    /* nothing more waits: the fd quiet again (a result pushed after this
     * writes its byte after) */
    char drain[64];
    while (read(fetch->rfd, drain, sizeof drain) > 0) {
    }
  }

  pthread_mutex_unlock(&fetch->mu);
  if (!job) {
    return 0;
  }

  *out = job->res;
  job->res.body = NULL;
  job->res.url = NULL;
  job->res.headers = NULL;
  job->res.work = NULL;
  job->res.blocked = NULL;
  job_free(job);

  return 1;
}

int ctui_wm_fetch_wait(CTUI_WM_FETCH *fetch, unsigned id, int ms,
                       CTUI_WM_FETCHED *out) {
  long long until = mono_ms() + (ms > 0 ? ms : 0);
  pthread_mutex_lock(&fetch->mu);
  JOB *job;

  for (;;) {
    if ((job = by_id(fetch->done, id))) {
      unlink_job(&fetch->done, job);
      fetch->pending--;
      break;
    }

    JOB *running_job = by_id(fetch->running, id);
    int there = by_id(fetch->queue, id) || by_id(fetch->works, id) ||
                (running_job && !running_job->canceled);

    if (!there || mono_ms() >= until) {
      pthread_mutex_unlock(&fetch->mu);
      return there ? 0 : -1;
    }

    wait_work(fetch, until);
  }

  pthread_mutex_unlock(&fetch->mu);
  /* its byte stays in the pipe: take() finds nothing for it and drains */
  *out = job->res;
  job->res.body = NULL;
  job->res.url = NULL;
  job->res.headers = NULL;
  job->res.work = NULL;
  job->res.blocked = NULL;
  job_free(job);

  return 1;
}

void ctui_wm_fetched_free(CTUI_WM_FETCHED *fetched) {
  free(fetched->blocked);
  fetched->blocked = NULL;
  free(fetched->body);
  free(fetched->url);
  free(fetched->headers);

  if (fetched->work) {
    (fetched->drop ? fetched->drop : free)(fetched->work);
  }

  fetched->body = NULL;
  fetched->url = NULL;
  fetched->headers = NULL;
  fetched->work = NULL;
}
