/* Filter lists (filter.h): the subscribed ones -- which (the lists file,
 * else uBlock Origin's defaults), their kept copies (lists.d/, each with
 * its !#include files put in), when each is due, and fetching those due
 * on the caller's fetcher. */
#define _POSIX_C_SOURCE 200809L

#include "web/filter_internal.h"

#include "json/buf.h"

#include "ctui.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

const char *const CTUI_WM_FILTER_LISTS_DEFAULT[] = {
    "https://ublockorigin.github.io/uAssets/filters/filters.txt",
    "https://ublockorigin.github.io/uAssets/filters/privacy.txt",
    "https://easylist.to/easylist/easylist.txt",
    "https://easylist.to/easylist/easyprivacy.txt",
    "https://pgl.yoyo.org/adservers/serverlist.php?hostformat=hosts&"
    "showintro=1&mimetype=plaintext",
    NULL};

/* a kept copy waits this long when it doesn't say (! Expires:), and
 * at least / at most this long whatever it says */
#define EXPIRES_DEFAULT (4 * 86400LL)
#define EXPIRES_MIN 3600LL
#define EXPIRES_MAX (14 * 86400LL)
/* a list (with its includes) at most */
#define LIST_MAX (32u << 20)
#define LIST_TIMEOUT_MS 60000
#define INCLUDES_MAX 32

/* path's bytes (malloc'd, NUL-ended), NULL none */
static char *slurp(const char *path, size_t *n) {
  FILE *fp = fopen(path, "rb");
  if (!fp) {
    return NULL;
  }
  CTUI_BUF b = {0};
  char chunk[65536];
  for (;;) {
    size_t got = fread(chunk, 1, sizeof chunk, fp);
    ctui_buf_add(&b, chunk, got);
    if (got < sizeof chunk || b.len >= LIST_MAX) {
      break; /* its end (or an error: what came is kept) */
    }
  }
  fclose(fp);
  if (!b.s) {
    b.s = strdup("");
  }
  *n = b.len;
  return b.s;
}

void ctui_wm_filter_list_path(const char *dir, const char *url, char *out,
                              size_t cap) {
  snprintf(out, cap, "%s/lists.d/%016llx.txt", dir,
           (unsigned long long)ctui_wm_filter_hash(url, strlen(url)));
}

/* "! Name: value" in a list's head (its first 64 lines) into out */
static int header(const char *text, size_t n, const char *name, char *out,
                  size_t cap) {
  size_t nl = strlen(name);
  for (size_t i = 0, line = 0; i < n && line < 64; line++) {
    size_t e = i;
    while (e < n && text[e] != '\n') {
      e++;
    }
    const char *s = text + i;
    size_t len = e - i;
    i = e + 1;
    while (len && (*s == '!' || *s == '#' || *s == ' ')) {
      s++;
      len--;
    }
    if (len > nl && !strncasecmp(s, name, nl) && s[nl] == ':') {
      s += nl + 1;
      len -= nl + 1;
      while (len && isspace((unsigned char)*s)) {
        s++;
        len--;
      }
      while (len && isspace((unsigned char)s[len - 1])) {
        len--;
      }
      snprintf(out, cap, "%.*s", (int)len, s);
      return 1;
    }
  }
  return 0;
}

long long ctui_wm_filter_list_expires(const char *text, size_t n) {
  char v[64];
  long long s = EXPIRES_DEFAULT;
  if (header(text, n, "Expires", v, sizeof v)) {
    char unit[16] = "";
    long long k = 0;
    if (sscanf(v, "%lld %15s", &k, unit) >= 1 && k > 0) {
      s = !strncasecmp(unit, "hour", 4) ? k * 3600 : k * 86400;
    }
  }
  return s < EXPIRES_MIN ? EXPIRES_MIN : s > EXPIRES_MAX ? EXPIRES_MAX : s;
}

/* the list at url's name: its kept copy's title, else its address's last
 * part */
static void title_of(const char *url, const char *text, size_t n, char *out,
                     size_t cap) {
  if (text && header(text, n, "Title", out, cap) && out[0]) {
    return;
  }
  if (strstr(url, "pgl.yoyo.org/adservers/")) {
    snprintf(out, cap, "Peter Lowe's Ad and tracking server list");
    return;
  }
  const char *q = strchr(url, '?');
  size_t un = q ? (size_t)(q - url) : strlen(url);
  const char *s = url;
  for (size_t i = 0; i < un; i++) {
    if (url[i] == '/' && i + 1 < un) {
      s = url + i + 1;
    }
  }
  snprintf(out, cap, "%.*s", (int)(url + un - s), s);
}

/* the lists file's addresses (NULL-terminated, malloc'd), or the
 * defaults' when there's none: their count, -1 without memory */
static int urls(const char *dir, char ***out) {
  char path[4096];
  snprintf(path, sizeof path, "%s/lists", dir);
  size_t n = 0;
  char *text = slurp(path, &n);
  char **v = NULL;
  int k = 0;
  for (size_t i = 0; text ? i < n : CTUI_WM_FILTER_LISTS_DEFAULT[k] != NULL;) {
    const char *u;
    size_t len;
    if (text) {
      size_t e = i;
      while (e < n && text[e] != '\n') {
        e++;
      }
      u = text + i;
      len = e - i;
      i = e + 1;
      while (len && isspace((unsigned char)*u)) {
        u++;
        len--;
      }
      while (len && isspace((unsigned char)u[len - 1])) {
        len--;
      }
      if (!len || *u == '!' || *u == '#') {
        continue;
      }
    } else {
      u = CTUI_WM_FILTER_LISTS_DEFAULT[k];
      len = strlen(u);
    }
    char **x = realloc(v, sizeof *x * (size_t)(k + 2));
    if (!x || !(x[k] = strndup(u, len))) {
      free(x ? x : v);
      free(text);
      return -1;
    }
    v = x;
    v[++k] = NULL;
  }
  free(text);
  *out = v;
  return k;
}

static void urls_free(char **v) {
  for (int i = 0; v && v[i]; i++) {
    free(v[i]);
  }
  free(v);
}

int ctui_wm_filter_lists_read(const char *dir, CTUI_WM_FILTER_LIST **out) {
  char **v = NULL;
  int n = urls(dir, &v);
  *out = NULL;
  if (n <= 0) {
    return n;
  }
  CTUI_WM_FILTER_LIST *l = calloc((size_t)n, sizeof *l);
  if (!l) {
    urls_free(v);
    return -1;
  }
  for (int i = 0; i < n; i++) {
    l[i].url = v[i];
    char path[4096];
    ctui_wm_filter_list_path(dir, v[i], path, sizeof path);
    struct stat st;
    size_t len = 0;
    char *text = stat(path, &st) == 0 ? slurp(path, &len) : NULL;
    l[i].fetched = text ? (long long)st.st_mtime : 0;
    l[i].bytes = text ? (long long)len : 0;
    l[i].expires =
        text ? ctui_wm_filter_list_expires(text, len) : EXPIRES_DEFAULT;
    title_of(v[i], text, len, l[i].title, sizeof l[i].title);
    free(text);
  }
  free(v); /* the strings are the lists' now */
  *out = l;
  return n;
}

void ctui_wm_filter_lists_free(CTUI_WM_FILTER_LIST *l, int n) {
  for (int i = 0; l && i < n; i++) {
    free(l[i].url);
  }
  free(l);
}

int ctui_wm_filter_list_due(const CTUI_WM_FILTER_LIST *l, long long now) {
  return !l->fetched || now - l->fetched >= l->expires || now < l->fetched;
}

/* path's folder made */
static int folder(const char *path) {
  return mkdir(path, 0700) == 0 || errno == EEXIST ? 0 : -1;
}

/* text (n bytes) written to path whole, or not at all: 0, or -1 */
static int write_whole(const char *path, const char *text, size_t n) {
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *fp = fopen(tmp, "w");
  if (!fp) {
    return -1;
  }
  int bad = fwrite(text, 1, n, fp) != n;
  bad |= fclose(fp) != 0;
  if (bad || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_filter_lists_set(const char *dir, const char *url, int on) {
  char **v = NULL;
  int n = urls(dir, &v);
  if (n < 0) {
    return -1;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "%s",
                  "! ctui-web's subscribed filter lists, one address a line "
                  "(`ctui-web filters\n! subscribe URL` / `unsubscribe "
                  "URL`); without this file, uBlock Origin's\n! defaults\n");
  int had = 0;
  for (int i = 0; i < n; i++) {
    if (!strcmp(v[i], url)) {
      had = 1;
      if (!on) {
        continue;
      }
    }
    ctui_buf_printf(&b, "%s\n", v[i]);
  }
  if (on && !had) {
    ctui_buf_printf(&b, "%s\n", url);
  }
  urls_free(v);
  char path[4096];
  snprintf(path, sizeof path, "%s/lists", dir);
  int rc = !on && !had               ? 1
           : folder(dir) == 0 && b.s ? write_whole(path, b.s, b.len)
                                     : -1;
  free(b.s);
  return rc;
}

/* --- the !#include lines --- */

/* name (n bytes) one a list may include: a file beside it (uBlock
 * Origin's rule: no other folder, no other site) */
static int includable(const char *name, size_t n) {
  if (!n || n >= 128 || name[0] == '.') {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    if (!isalnum((unsigned char)name[i]) && !strchr("-_.", name[i])) {
      return 0;
    }
  }
  return 1;
}

/* each !#include line of text (outside a false !#if) to fn: its name, n
 * bytes; the line's start and end in text */
static void each_include(const char *text, size_t n,
                         void (*fn)(void *ctx, const char *name, size_t nn,
                                    size_t a, size_t e),
                         void *ctx) {
  FILTER_IFS ifs = {0};
  for (size_t i = 0; i < n;) {
    size_t e = i;
    while (e < n && text[e] != '\n') {
      e++;
    }
    size_t a = i, b = e;
    while (a < b && isspace((unsigned char)text[a])) {
      a++;
    }
    while (b > a && isspace((unsigned char)text[b - 1])) {
      b--;
    }
    if (b - a > 11 && !strncmp(text + a, "!#include ", 10)) {
      const char *nm = text + a + 10;
      while (nm < text + b && *nm == ' ') {
        nm++;
      }
      if (ctui_wm_filter_ifs_on(&ifs) &&
          includable(nm, (size_t)(text + b - nm))) {
        fn(ctx, nm, (size_t)(text + b - nm), i, e);
      }
    } else {
      ctui_wm_filter_ifs_line(&ifs, text + a, b - a);
    }
    i = e + 1;
  }
}

/* --- fetching those due --- */

typedef struct {
  char name[128];
  unsigned job;
  char *body; /* what came (NULL: failed, or still coming) */
  size_t len;
  int came;
} INCLUDE;

typedef struct {
  char *url;
  unsigned job; /* the list's, while it comes */
  char *body;
  size_t len;
  INCLUDE inc[INCLUDES_MAX];
  int ninc;
  int state; /* 0 coming, 1 its includes coming, 2 kept, 3 failed */
  char said[256];
} ONE;

struct CTUI_WM_FILTER_UPDATE {
  CTUI_WM_FETCH *fx;
  char dir[4096];
  ONE *lists;
  int n;
};

static unsigned ask(CTUI_WM_FILTER_UPDATE *u, const char *url) {
  CTUI_WM_HTTP_REQ req = {
      .url = url, .timeout_ms = LIST_TIMEOUT_MS, .max = LIST_MAX};
  return ctui_wm_fetch_get(u->fx, &req, 0, u);
}

CTUI_WM_FILTER_UPDATE *ctui_wm_filter_update_start(CTUI_WM_FETCH *fx,
                                                   const char *dir, int force,
                                                   long long now) {
  CTUI_WM_FILTER_LIST *l;
  int n = ctui_wm_filter_lists_read(dir, &l);
  CTUI_WM_FILTER_UPDATE *u = n > 0 ? calloc(1, sizeof *u) : NULL;
  if (u) {
    u->lists = calloc((size_t)n, sizeof *u->lists);
  }
  if (!u || !u->lists) {
    free(u);
    ctui_wm_filter_lists_free(l, n);
    return NULL;
  }
  u->fx = fx;
  snprintf(u->dir, sizeof u->dir, "%s", dir);
  for (int i = 0; i < n; i++) {
    if (!force && !ctui_wm_filter_list_due(&l[i], now)) {
      continue;
    }
    ONE *o = &u->lists[u->n];
    o->url = l[i].url;
    l[i].url = NULL;
    if (!(o->job = ask(u, o->url))) {
      free(o->url);
      continue;
    }
    u->n++;
  }
  ctui_wm_filter_lists_free(l, n);
  if (!u->n) {
    ctui_wm_filter_update_free(u);
    return NULL;
  }
  ctui_logf(E_INF, "[CTUI_WM:FILTER] - %d filter list(s) due: fetching\n",
            u->n);
  return u;
}

/* the address of name beside the list at url into out: 0, or -1 */
static int beside(const char *url, const char *name, size_t nn, char *out,
                  size_t cap) {
  const char *q = strchr(url, '?');
  size_t un = q ? (size_t)(q - url) : strlen(url);
  while (un && url[un - 1] != '/') {
    un--;
  }
  return un && snprintf(out, cap, "%.*s%.*s", (int)un, url, (int)nn, name) <
                     (int)cap
             ? 0
             : -1;
}

static void add_include(void *ctx, const char *name, size_t nn, size_t a,
                        size_t e) {
  (void)a;
  (void)e;
  ONE *o = ctx;
  if (o->ninc < INCLUDES_MAX) {
    snprintf(o->inc[o->ninc++].name, sizeof o->inc->name, "%.*s", (int)nn,
             name);
  }
}

typedef struct {
  ONE *o;
  CTUI_BUF *b;
  size_t at; /* text kept up to here */
  const char *text;
  size_t n;
} ASSEMBLY;

static void put_include(void *ctx, const char *name, size_t nn, size_t a,
                        size_t e) {
  ASSEMBLY *x = ctx;
  ctui_buf_add(x->b, x->text + x->at, a - x->at);
  x->at = e < x->n ? e + 1 : e;
  for (int i = 0; i < x->o->ninc; i++) {
    INCLUDE *in = &x->o->inc[i];
    if (strlen(in->name) == nn && !strncmp(in->name, name, nn)) {
      ctui_buf_printf(x->b, "! included: %s%s\n", in->name,
                      in->body ? "" : " (it couldn't be fetched)");
      if (in->body) {
        ctui_buf_add(x->b, in->body, in->len);
        ctui_buf_add(x->b, "\n", 1);
      }
      return;
    }
  }
}

/* o's list with its includes put in, kept */
static void keep(CTUI_WM_FILTER_UPDATE *u, ONE *o) {
  CTUI_BUF b = {0};
  ASSEMBLY x = {.o = o, .b = &b, .text = o->body, .n = o->len};
  each_include(o->body, o->len, put_include, &x);
  ctui_buf_add(&b, o->body + x.at, o->len - x.at);
  char path[4096], d[4096];
  snprintf(d, sizeof d, "%s/lists.d", u->dir);
  ctui_wm_filter_list_path(u->dir, o->url, path, sizeof path);
  char title[96];
  title_of(o->url, b.s, b.len, title, sizeof title);
  if (b.s && folder(u->dir) == 0 && folder(d) == 0 &&
      write_whole(path, b.s, b.len) == 0) {
    o->state = 2;
    snprintf(o->said, sizeof o->said, "%s: kept (%zu KB%s)", title, b.len >> 10,
             o->ninc ? ", its includes in" : "");
  } else {
    o->state = 3;
    snprintf(o->said, sizeof o->said, "%s: can't be written to %s", title,
             path);
  }
  ctui_logf(E_INF, "[CTUI_WM:FILTER] - %s\n", o->said);
  free(b.s);
}

/* a list's text, not a web page or an error's: its first line isn't
 * markup */
static int list_like(const char *s, size_t n) {
  size_t i = 0;
  while (i < n && isspace((unsigned char)s[i])) {
    i++;
  }
  return i < n && s[i] != '<';
}

int ctui_wm_filter_update_take(CTUI_WM_FILTER_UPDATE *u, CTUI_WM_FETCHED *r) {
  if (!u || r->ctx != u) {
    return 0;
  }
  for (int i = 0; i < u->n; i++) {
    ONE *o = &u->lists[i];
    if (o->state == 0 && o->job == r->id) {
      o->job = 0;
      if (r->status != 200 || !r->body || !list_like(r->body, r->len)) {
        o->state = 3;
        if (r->status && r->status != 200) {
          snprintf(o->said, sizeof o->said, "%s: HTTP %d", o->url, r->status);
        } else {
          snprintf(o->said, sizeof o->said, "%s: %s", o->url,
                   r->err[0] ? r->err : "not a filter list");
        }
        ctui_logf(E_WRN, "[CTUI_WM:FILTER] - %s\n", o->said);
        break;
      }
      o->body = r->body;
      o->len = r->len;
      r->body = NULL;
      each_include(o->body, o->len, add_include, o);
      o->state = 1;
      for (int k = 0; k < o->ninc; k++) {
        char url[4096];
        if (beside(o->url, o->inc[k].name, strlen(o->inc[k].name), url,
                   sizeof url) != 0 ||
            !(o->inc[k].job = ask(u, url))) {
          o->inc[k].came = 1;
        }
      }
    } else if (o->state == 1) {
      for (int k = 0; k < o->ninc; k++) {
        INCLUDE *in = &o->inc[k];
        if (!in->came && in->job == r->id) {
          in->came = 1;
          in->job = 0;
          if (r->status == 200 && r->body && list_like(r->body, r->len)) {
            in->body = r->body;
            in->len = r->len;
            r->body = NULL;
          }
        }
      }
    } else {
      continue;
    }
    if (o->state == 1) {
      int all = 1;
      for (int k = 0; k < o->ninc; k++) {
        all &= o->inc[k].came;
      }
      if (all) {
        keep(u, o);
      }
    }
  }
  ctui_wm_fetched_free(r);
  return 1;
}

int ctui_wm_filter_update_done(const CTUI_WM_FILTER_UPDATE *u, int *kept,
                               int *failed) {
  int k = 0, f = 0, left = 0;
  for (int i = 0; u && i < u->n; i++) {
    k += u->lists[i].state == 2;
    f += u->lists[i].state == 3;
    left += u->lists[i].state < 2;
  }
  if (kept) {
    *kept = k;
  }
  if (failed) {
    *failed = f;
  }
  return !left;
}

const char *ctui_wm_filter_update_said(const CTUI_WM_FILTER_UPDATE *u, int i) {
  return u && i >= 0 && i < u->n ? u->lists[i].said : NULL;
}

void ctui_wm_filter_update_free(CTUI_WM_FILTER_UPDATE *u) {
  if (!u) {
    return;
  }
  for (int i = 0; i < u->n; i++) {
    ONE *o = &u->lists[i];
    if (o->job) {
      ctui_wm_fetch_cancel(u->fx, o->job);
    }
    for (int k = 0; k < o->ninc; k++) {
      if (o->inc[k].job) {
        ctui_wm_fetch_cancel(u->fx, o->inc[k].job);
      }
      free(o->inc[k].body);
    }
    free(o->url);
    free(o->body);
  }
  free(u->lists);
  free(u);
}
