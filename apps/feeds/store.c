/* ctui-feeds' state (store.h): subscriptions, each feed's items, their
 * merging and trimming (OPML is opml.c's) */
/* mkstemp, fchmod, strdup, flock's <sys/file.h> */
#define _GNU_SOURCE

#include "store_internal.h"

#include "svc.h"

#include "base/json.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define KEEP_DAYS 90

int ctui_wm_feeds_dir(char *out, size_t cap) {
  const char *xdg = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-feeds", xdg)
          : home && home[0]
              ? snprintf(out, cap, "%s/.local/state/ctui-feeds", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

static char *dup0(const char *s) { return strdup(s ? s : ""); }

static void set_str(char **dst, const char *v) {
  char *d = dup0(v);
  if (d) {
    free(*dst);
    *dst = d;
  }
}

/* --- files --- */

static int mkdirs(const char *dir) {
  char p[4200];
  if (snprintf(p, sizeof p, "%s/items", dir) >= (int)sizeof p) {
    return -1;
  }
  for (char *c = p + 1; *c; c++) {
    if (*c == '/') {
      *c = '\0';
      if (mkdir(p, 0700) != 0 && errno != EEXIST) {
        return -1;
      }
      *c = '/';
    }
  }
  return mkdir(p, 0700) == 0 || errno == EEXIST ? 0 : -1;
}

/* the folder's lock taken (flock, exclusive): its fd, or -1 */
static int lock(const char *dir) {
  char p[4200];
  snprintf(p, sizeof p, "%s/lock", dir);
  int fd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) {
    return -1;
  }
  while (flock(fd, LOCK_EX) != 0) {
    if (errno != EINTR) {
      close(fd);
      return -1;
    }
  }
  return fd;
}

static void unlock(int fd) {
  if (fd >= 0) {
    close(fd);
  }
}

/* path's contents, malloc'd and NUL-terminated: NULL if it can't be read
 * (errno ENOENT: there is none) */
static char *slurp(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    return NULL;
  }
  char *b = NULL;
  size_t n = 0, cap = 0;
  for (;;) {
    if (cap - n < 65536) {
      cap = cap ? cap * 2 : 65536 + 1;
      char *nb = realloc(b, cap);
      if (!nb) {
        free(b);
        fclose(f);
        errno = ENOMEM;
        return NULL;
      }
      b = nb;
    }
    size_t want = cap - n - 1;
    size_t got = fread(b + n, 1, want, f);
    n += got;
    if (got < want) {
      break; /* the end, or an error: what came is what there is */
    }
  }
  fclose(f);
  b[n] = '\0';
  if (len) {
    *len = n;
  }
  return b;
}

/* s[0..n) as path: a temporary file beside it renamed in (its inode into
 * *ino). 0, or -1 */
static int write_file(const char *path, const char *s, size_t n,
                      unsigned long long *ino) {
  char tmp[4300];
  snprintf(tmp, sizeof tmp, "%s.XXXXXX", path);
  int fd = mkstemp(tmp);
  if (fd < 0) {
    return -1;
  }
  fchmod(fd, 0600);
  size_t done = 0;
  while (done < n) {
    ssize_t w = write(fd, s + done, n - done);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      break;
    }
    done += (size_t)w;
  }
  int ok = done == n;
  struct stat st;
  if (ok && fstat(fd, &st) == 0) {
    *ino = (unsigned long long)st.st_ino;
  }
  if (close(fd) != 0) {
    ok = 0;
  }
  if (!ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_feeds_lock(const char *dir) { return lock(dir); }
void ctui_wm_feeds_unlock(int fd) { unlock(fd); }
char *ctui_wm_feeds_slurp(const char *path, size_t *len) {
  return slurp(path, len);
}
int ctui_wm_feeds_write_file(const char *path, const char *s, size_t n,
                             unsigned long long *ino) {
  return write_file(path, s, n, ino);
}

/* url's items file: FNV-1a 64 of the URL */
static void items_path(const char *dir, const char *url, char *out,
                       size_t cap) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (const unsigned char *p = (const unsigned char *)url; *p; p++) {
    h = (h ^ *p) * 0x100000001b3ULL;
  }
  snprintf(out, cap, "%s/items/%016llx.json", dir, (unsigned long long)h);
}

/* --- items --- */

static void item_free(CTUI_WM_FEEDS_ITEM *it) {
  free(it->id);
  free(it->title);
  free(it->link);
  free(it->author);
  free(it->summary);
  free(it->content);
  free(it->enc_url);
  free(it->enc_type);
}

static void items_free(CTUI_WM_FEEDS_FEED *f) {
  for (int k = 0; k < f->nitems; k++) {
    item_free(&f->items[k]);
  }
  free(f->items);
  f->items = NULL;
  f->nitems = f->capitems = 0;
}

static void feed_free(CTUI_WM_FEEDS_FEED *f) {
  free(f->url);
  free(f->name);
  free(f->folder);
  free(f->title);
  free(f->site);
  free(f->err);
  items_free(f);
}

static CTUI_WM_FEEDS_ITEM *item_add(CTUI_WM_FEEDS_FEED *f) {
  if (f->nitems == f->capitems) {
    int cap = f->capitems ? f->capitems * 2 : 32;
    CTUI_WM_FEEDS_ITEM *n = realloc(f->items, (size_t)cap * sizeof *n);
    if (!n) {
      return NULL;
    }
    f->items = n;
    f->capitems = cap;
  }
  CTUI_WM_FEEDS_ITEM *it = &f->items[f->nitems];
  memset(it, 0, sizeof *it);
  return it;
}

static int item_find(const CTUI_WM_FEEDS_FEED *f, const char *id) {
  for (int k = 0; k < f->nitems; k++) {
    if (!strcmp(f->items[k].id, id)) {
      return k;
    }
  }
  return -1;
}

static int newest_first(const void *a, const void *b) {
  const CTUI_WM_FEEDS_ITEM *x = a, *y = b;
  if (x->date != y->date) {
    return x->date < y->date ? 1 : -1;
  }
  if (x->seen != y->seen) {
    return x->seen < y->seen ? 1 : -1;
  }
  return strcmp(x->id, y->id);
}

static void recount(CTUI_WM_FEEDS_FEED *f) {
  if (f->nitems > 1) {
    qsort(f->items, (size_t)f->nitems, sizeof *f->items, newest_first);
  }
  f->unread = 0;
  for (int k = 0; k < f->nitems; k++) {
    f->unread += !(f->items[k].flags & CTUI_WM_FEEDS_READ);
  }
}

static const char *jstr(const CTUI_WM_JSON *o, const char *key) {
  return ctui_wm_json_str(ctui_wm_json_get(o, key), NULL);
}

/* an item file's JSON into d (d->url etc. left alone): 0, or -1 */
static int items_from_json(CTUI_WM_FEEDS_FEED *d, const CTUI_WM_JSON *v) {
  set_str(&d->title, jstr(v, "title"));
  set_str(&d->site, jstr(v, "site"));
  set_str(&d->err, jstr(v, "err"));
  d->checked = ctui_wm_json_llong(ctui_wm_json_get(v, "checked"), 0);
  d->ok = ctui_wm_json_llong(ctui_wm_json_get(v, "ok"), 0);
  d->fails = ctui_wm_json_int(ctui_wm_json_get(v, "fails"), 0);
  d->next = ctui_wm_json_llong(ctui_wm_json_get(v, "next"), 0);
  const CTUI_WM_JSON *a = ctui_wm_json_get(v, "items");
  if (!a || a->type != CTUI_WM_JSON_ARRAY) {
    return 0;
  }
  for (int i = 0; i < a->count; i++) {
    const CTUI_WM_JSON *o = &a->items[i];
    const char *id = jstr(o, "id");
    if (o->type != CTUI_WM_JSON_OBJECT || !id || item_find(d, id) >= 0) {
      continue;
    }
    CTUI_WM_FEEDS_ITEM *it = item_add(d);
    if (!it) {
      return -1;
    }
    it->id = strdup(id);
    if (!it->id) {
      return -1;
    }
    d->nitems++;
    const char *t;
    it->title = (t = jstr(o, "title")) ? strdup(t) : NULL;
    it->link = (t = jstr(o, "link")) ? strdup(t) : NULL;
    it->author = (t = jstr(o, "author")) ? strdup(t) : NULL;
    it->summary = (t = jstr(o, "summary")) ? strdup(t) : NULL;
    it->content = (t = jstr(o, "content")) ? strdup(t) : NULL;
    it->enc_url = (t = jstr(o, "enc")) ? strdup(t) : NULL;
    it->enc_type = (t = jstr(o, "enc_type")) ? strdup(t) : NULL;
    it->enc_len = ctui_wm_json_llong(ctui_wm_json_get(o, "enc_len"), 0);
    it->date = ctui_wm_json_llong(ctui_wm_json_get(o, "date"), 0);
    it->seen = ctui_wm_json_llong(ctui_wm_json_get(o, "seen"), 0);
    it->in_feed = ctui_wm_json_bool(ctui_wm_json_get(o, "in"), 0);
    it->flags =
        (ctui_wm_json_bool(ctui_wm_json_get(o, "read"), 0) ? CTUI_WM_FEEDS_READ
                                                           : 0) |
        (ctui_wm_json_bool(ctui_wm_json_get(o, "star"), 0) ? CTUI_WM_FEEDS_STAR
                                                           : 0);
  }
  return 0;
}

/* url's items file into d (fields zeroed first; url/name/folder not
 * touched): 0 (no file is 0 too, nothing in it), -1 unreadable */
static int items_read(const char *dir, const char *url, CTUI_WM_FEEDS_FEED *d) {
  char path[4300];
  items_path(dir, url, path, sizeof path);
  struct stat st;
  d->ino = stat(path, &st) == 0 ? (unsigned long long)st.st_ino : 0;
  char *s = slurp(path, NULL);
  if (!s) {
    return errno == ENOENT ? 0 : -1;
  }
  char err[128];
  CTUI_WM_JSON *v = ctui_wm_json_parse(s, err, sizeof err);
  free(s);
  if (!v) {
    ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - %s: %s (left as it is)\n", path, err);
    return -1;
  }
  int r = items_from_json(d, v);
  ctui_wm_json_free(v);
  return r;
}

void ctui_wm_feeds_put(CTUI_WM_BUF *b, const char *s) {
  ctui_wm_buf_add(b, s, strlen(s));
}

static void add_field(CTUI_WM_BUF *b, const char *key, const char *v) {
  if (v && v[0]) {
    ctui_wm_buf_printf(b, ",\"%s\":", key);
    ctui_wm_json_quote(b, v);
  }
}

static int items_write(const char *dir, CTUI_WM_FEEDS_FEED *f) {
  CTUI_WM_BUF b = {0};
  ctui_wm_feeds_put(&b, "{\"url\":");
  ctui_wm_json_quote(&b, f->url);
  add_field(&b, "title", f->title);
  add_field(&b, "site", f->site);
  add_field(&b, "err", f->err);
  ctui_wm_buf_printf(&b, ",\"checked\":%lld,\"ok\":%lld", f->checked, f->ok);
  if (f->fails) {
    ctui_wm_buf_printf(&b, ",\"fails\":%d", f->fails);
  }
  if (f->next) {
    ctui_wm_buf_printf(&b, ",\"next\":%lld", f->next);
  }
  ctui_wm_feeds_put(&b, ",\"items\":[\n");
  for (int k = 0; k < f->nitems; k++) {
    const CTUI_WM_FEEDS_ITEM *it = &f->items[k];
    ctui_wm_feeds_put(&b, k ? ",\n{\"id\":" : "{\"id\":");
    ctui_wm_json_quote(&b, it->id);
    ctui_wm_buf_printf(&b, ",\"date\":%lld,\"seen\":%lld", it->date, it->seen);
    if (it->flags & CTUI_WM_FEEDS_READ) {
      ctui_wm_feeds_put(&b, ",\"read\":true");
    }
    if (it->flags & CTUI_WM_FEEDS_STAR) {
      ctui_wm_feeds_put(&b, ",\"star\":true");
    }
    if (it->in_feed) {
      ctui_wm_feeds_put(&b, ",\"in\":true");
    }
    add_field(&b, "title", it->title);
    add_field(&b, "link", it->link);
    add_field(&b, "author", it->author);
    add_field(&b, "enc", it->enc_url);
    add_field(&b, "enc_type", it->enc_type);
    if (it->enc_len > 0) {
      ctui_wm_buf_printf(&b, ",\"enc_len\":%lld", it->enc_len);
    }
    add_field(&b, "summary", it->summary);
    add_field(&b, "content", it->content);
    ctui_wm_feeds_put(&b, "}");
  }
  ctui_wm_feeds_put(&b, "\n]}\n");
  if (!b.s) {
    return -1;
  }
  char path[4300];
  items_path(dir, f->url, path, sizeof path);
  int r = write_file(path, b.s, b.len, &f->ino);
  free(b.s);
  if (r != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FEEDS] - can't write %s: %s\n", path,
              strerror(errno));
  }
  return r;
}

/* --- subscriptions --- */

void ctui_wm_feeds_subs_free(SUBS *l) {
  for (int i = 0; i < l->n; i++) {
    free(l->v[i].url);
    free(l->v[i].name);
    free(l->v[i].folder);
  }
  free(l->v);
  memset(l, 0, sizeof *l);
}

int ctui_wm_feeds_subs_find(const SUBS *l, const char *url) {
  for (int i = 0; i < l->n; i++) {
    if (!strcmp(l->v[i].url, url)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_feeds_subs_add(SUBS *l, const char *url, const char *name,
                           const char *folder) {
  if (l->n == l->cap) {
    int cap = l->cap ? l->cap * 2 : 16;
    SUB *n = realloc(l->v, (size_t)cap * sizeof *n);
    if (!n) {
      return -1;
    }
    l->v = n;
    l->cap = cap;
  }
  SUB *s = &l->v[l->n];
  s->url = dup0(url);
  s->name = dup0(name);
  s->folder = dup0(folder);
  if (!s->url || !s->name || !s->folder) {
    free(s->url);
    free(s->name);
    free(s->folder);
    return -1;
  }
  l->n++;
  return 0;
}

static int subs_read(const char *dir, SUBS *l, unsigned long long *ino,
                     char *err, size_t err_cap) {
  memset(l, 0, sizeof *l);
  char path[4200];
  snprintf(path, sizeof path, "%s/feeds.json", dir);
  struct stat st;
  *ino = stat(path, &st) == 0 ? (unsigned long long)st.st_ino : 0;
  char *s = slurp(path, NULL);
  if (!s) {
    if (errno == ENOENT) {
      return 0;
    }
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return -1;
  }
  char perr[128];
  CTUI_WM_JSON *v = ctui_wm_json_parse(s, perr, sizeof perr);
  free(s);
  if (!v) {
    snprintf(err, err_cap, "%s: %s", path, perr);
    return -1;
  }
  const CTUI_WM_JSON *a = ctui_wm_json_get(v, "feeds");
  for (int i = 0; a && a->type == CTUI_WM_JSON_ARRAY && i < a->count; i++) {
    const CTUI_WM_JSON *o = &a->items[i];
    const char *url = jstr(o, "url");
    if (!url || !url[0] || ctui_wm_feeds_subs_find(l, url) >= 0) {
      continue;
    }
    if (ctui_wm_feeds_subs_add(l, url, jstr(o, "name"), jstr(o, "folder")) !=
        0) {
      ctui_wm_json_free(v);
      ctui_wm_feeds_subs_free(l);
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
  }
  ctui_wm_json_free(v);
  return 0;
}

static int subs_write(const char *dir, const SUBS *l, unsigned long long *ino) {
  CTUI_WM_BUF b = {0};
  ctui_wm_feeds_put(&b, "{\"feeds\": [\n");
  for (int i = 0; i < l->n; i++) {
    ctui_wm_feeds_put(&b, "  {\"url\": ");
    ctui_wm_json_quote(&b, l->v[i].url);
    if (l->v[i].name[0]) {
      ctui_wm_feeds_put(&b, ", \"name\": ");
      ctui_wm_json_quote(&b, l->v[i].name);
    }
    if (l->v[i].folder[0]) {
      ctui_wm_feeds_put(&b, ", \"folder\": ");
      ctui_wm_json_quote(&b, l->v[i].folder);
    }
    ctui_wm_feeds_put(&b, i + 1 < l->n ? "},\n" : "}\n");
  }
  ctui_wm_feeds_put(&b, "]}\n");
  if (!b.s) {
    return -1;
  }
  char path[4200];
  snprintf(path, sizeof path, "%s/feeds.json", dir);
  int r = write_file(path, b.s, b.len, ino);
  free(b.s);
  return r;
}

/* s's feeds made l's, in l's order: a feed s had keeps its items, a new
 * one's are read. 0, or -1 without memory (s as it was) */
static int subs_apply(CTUI_WM_FEEDS *s, const SUBS *l) {
  CTUI_WM_FEEDS_FEED *nf = calloc((size_t)(l->n ? l->n : 1), sizeof *nf);
  unsigned char *used = calloc((size_t)(s->n ? s->n : 1), 1);
  if (!nf || !used) {
    free(nf);
    free(used);
    return -1;
  }
  for (int i = 0; i < l->n; i++) {
    CTUI_WM_FEEDS_FEED *f = &nf[i];
    int old = ctui_wm_feeds_find(s, l->v[i].url);
    if (old >= 0 && !used[old]) {
      *f = s->feeds[old];
      used[old] = 1;
    } else {
      f->url = dup0(l->v[i].url);
      f->title = dup0(NULL);
      f->site = dup0(NULL);
      f->err = dup0(NULL);
      items_read(s->dir, f->url, f);
      f->synced = f->checked;
      recount(f);
    }
    free(f->name);
    free(f->folder);
    f->name = dup0(l->v[i].name);
    f->folder = dup0(l->v[i].folder);
  }
  for (int i = 0; i < s->n; i++) {
    if (!used[i]) {
      feed_free(&s->feeds[i]);
    }
  }
  free(used);
  free(s->feeds);
  s->feeds = nf;
  s->n = s->cap = l->n;
  ctui_wm_feeds_lists_mark(s);
  return 0;
}

int ctui_wm_feeds_load(CTUI_WM_FEEDS *s, const char *dir, char *err,
                       size_t err_cap) {
  memset(s, 0, sizeof *s);
  if (snprintf(s->dir, sizeof s->dir, "%s", dir) >= (int)sizeof s->dir ||
      mkdirs(dir) != 0) {
    snprintf(err, err_cap, "can't make %s", dir);
    return -1;
  }
  ctui_wm_feeds_svc_memo_at(dir);
  SUBS l;
  if (subs_read(dir, &l, &s->subs_ino, err, err_cap) != 0) {
    return -1;
  }
  int fd = lock(dir);
  int r = ctui_wm_feeds_lists_read(s, err, err_cap);
  unlock(fd);
  if (r != 0) {
    ctui_wm_feeds_subs_free(&l);
    return -1;
  }
  r = subs_apply(s, &l);
  ctui_wm_feeds_subs_free(&l);
  if (r != 0) {
    snprintf(err, err_cap, "out of memory");
  }
  return r;
}

void ctui_wm_feeds_free(CTUI_WM_FEEDS *s) {
  for (int i = 0; i < s->n; i++) {
    feed_free(&s->feeds[i]);
  }
  free(s->feeds);
  s->feeds = NULL;
  s->n = s->cap = 0;
  ctui_wm_feeds_lists_free(s);
}

int ctui_wm_feeds_find(const CTUI_WM_FEEDS *s, const char *url) {
  for (int i = 0; i < s->n; i++) {
    if (!strcmp(s->feeds[i].url, url)) {
      return i;
    }
  }
  return -1;
}

const char *ctui_wm_feeds_label(const CTUI_WM_FEEDS_FEED *f) {
  return f->name && f->name[0]     ? f->name
         : f->title && f->title[0] ? f->title
                                   : f->url;
}

int ctui_wm_feeds_subs_edit(CTUI_WM_FEEDS *s, EDIT edit, void *ctx, char *err,
                            size_t err_cap) {
  int fd = lock(s->dir);
  if (fd < 0) {
    snprintf(err, err_cap, "can't lock %s: %s", s->dir, strerror(errno));
    return -1;
  }
  SUBS l;
  int r = subs_read(s->dir, &l, &s->subs_ino, err, err_cap);
  if (r == 0) {
    r = edit(&l, ctx, err, err_cap);
  }
  if (r == 0 && subs_write(s->dir, &l, &s->subs_ino) != 0) {
    snprintf(err, err_cap, "can't write %s/feeds.json: %s", s->dir,
             strerror(errno));
    r = -1;
  }
  if (r == 0 && subs_apply(s, &l) != 0) {
    snprintf(err, err_cap, "out of memory");
    r = -1;
  }
  ctui_wm_feeds_subs_free(&l);
  unlock(fd);
  return r;
}

typedef struct {
  const char *url, *folder, *name;
  int remove; /* the file's items too */
} ONE;

static int edit_add(SUBS *l, void *ctx, char *err, size_t err_cap) {
  ONE *o = ctx;
  if (ctui_wm_feeds_subs_find(l, o->url) >= 0) {
    snprintf(err, err_cap, "already subscribed: %s", o->url);
    return -1;
  }
  if (ctui_wm_feeds_subs_add(l, o->url, o->name, o->folder) != 0) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  return 0;
}

int ctui_wm_feeds_add(CTUI_WM_FEEDS *s, const char *url, const char *folder,
                      const char *name, char *err, size_t err_cap) {
  ONE o = {url, folder, name, 0};
  if (ctui_wm_feeds_subs_edit(s, edit_add, &o, err, err_cap) != 0) {
    return -1;
  }
  return ctui_wm_feeds_find(s, url);
}

typedef struct {
  const CTUI_WM_FEEDS_FOLLOW *f;
  int n, added;
  const char *folder;
} MANY;

static int edit_many(SUBS *l, void *ctx, char *err, size_t err_cap) {
  MANY *m = ctx;
  for (int i = 0; i < m->n; i++) {
    if (ctui_wm_feeds_subs_find(l, m->f[i].url) >= 0) {
      continue;
    }
    if (ctui_wm_feeds_subs_add(l, m->f[i].url, m->f[i].title, m->folder) != 0) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
    m->added++;
  }
  return 0;
}

int ctui_wm_feeds_add_many(CTUI_WM_FEEDS *s, const CTUI_WM_FEEDS_FOLLOW *f,
                           int n, const char *folder, char *err,
                           size_t err_cap) {
  MANY m = {f, n, 0, folder};
  if (n <= 0) {
    return 0;
  }
  return ctui_wm_feeds_subs_edit(s, edit_many, &m, err, err_cap) == 0 ? m.added
                                                                      : -1;
}

static int edit_remove(SUBS *l, void *ctx, char *err, size_t err_cap) {
  ONE *o = ctx;
  int i = ctui_wm_feeds_subs_find(l, o->url);
  if (i < 0) {
    snprintf(err, err_cap, "not subscribed: %s", o->url);
    return -1;
  }
  free(l->v[i].url);
  free(l->v[i].name);
  free(l->v[i].folder);
  memmove(&l->v[i], &l->v[i + 1], (size_t)(l->n - i - 1) * sizeof *l->v);
  l->n--;
  return 0;
}

int ctui_wm_feeds_remove(CTUI_WM_FEEDS *s, int i, char *err, size_t err_cap) {
  if (i < 0 || i >= s->n) {
    snprintf(err, err_cap, "no such feed");
    return -1;
  }
  char url[4096], path[4300];
  snprintf(url, sizeof url, "%s", s->feeds[i].url);
  ONE o = {url, NULL, NULL, 1};
  if (ctui_wm_feeds_subs_edit(s, edit_remove, &o, err, err_cap) != 0) {
    return -1;
  }
  items_path(s->dir, url, path, sizeof path);
  unlink(path);
  ctui_wm_feeds_lists_dismiss(s, url);
  return 0;
}

static int edit_set(SUBS *l, void *ctx, char *err, size_t err_cap) {
  ONE *o = ctx;
  int i = ctui_wm_feeds_subs_find(l, o->url);
  if (i < 0) {
    snprintf(err, err_cap, "not subscribed: %s", o->url);
    return -1;
  }
  if (o->name) {
    char *d = dup0(o->name);
    if (!d) {
      return -1;
    }
    free(l->v[i].name);
    l->v[i].name = d;
  }
  if (o->folder) {
    char *d = dup0(o->folder);
    if (!d) {
      return -1;
    }
    free(l->v[i].folder);
    l->v[i].folder = d;
  }
  return 0;
}

int ctui_wm_feeds_set(CTUI_WM_FEEDS *s, int i, const char *name,
                      const char *folder, char *err, size_t err_cap) {
  if (i < 0 || i >= s->n) {
    snprintf(err, err_cap, "no such feed");
    return -1;
  }
  char url[4096];
  snprintf(url, sizeof url, "%s", s->feeds[i].url);
  ONE o = {url, folder, name, 0};
  return ctui_wm_feeds_subs_edit(s, edit_set, &o, err, err_cap);
}

/* --- a fetch merged in --- */

/* it's text fields made the parsed item's (a NULL leaves one as it is:
 * the feed stopped carrying it, what we had is still true) */
static void take_text(CTUI_WM_FEEDS_ITEM *it, const CTUI_WM_FEED_ITEM *p) {
  if (p->title) {
    set_str(&it->title, p->title);
  }
  if (p->link) {
    set_str(&it->link, p->link);
  }
  if (p->author) {
    set_str(&it->author, p->author);
  }
  if (p->summary) {
    set_str(&it->summary, p->summary);
  }
  if (p->content) {
    set_str(&it->content, p->content);
  }
  if (p->nenc > 0) {
    set_str(&it->enc_url, p->enc[0].url);
    if (p->enc[0].type) {
      set_str(&it->enc_type, p->enc[0].type);
    }
    it->enc_len = p->enc[0].length;
  }
}

static void trim(CTUI_WM_FEEDS_FEED *f, long long now) {
  int kept = 0, rest = 0;
  for (int k = 0; k < f->nitems; k++) {
    CTUI_WM_FEEDS_ITEM *it = &f->items[k];
    int keep = it->in_feed || (it->flags & CTUI_WM_FEEDS_STAR);
    if (!keep && it->seen >= now - KEEP_DAYS * 86400LL &&
        rest < CTUI_WM_FEEDS_KEEP_MAX) {
      keep = 1;
      rest++;
    }
    if (keep) {
      f->items[kept++] = *it;
    } else {
      item_free(it);
    }
  }
  f->nitems = kept;
}

int ctui_wm_feeds_merge(CTUI_WM_FEEDS_FEED *f, const CTUI_WM_FEED *parsed,
                        const char *fail, long long now) {
  f->checked = now;
  if (!parsed) {
    set_str(&f->err, fail && fail[0] ? fail : "failed");
    return 0;
  }
  f->ok = now;
  set_str(&f->err, "");
  if (parsed->title) {
    set_str(&f->title, parsed->title);
  }
  if (parsed->link) {
    set_str(&f->site, parsed->link);
  }
  for (int k = 0; k < f->nitems; k++) {
    f->items[k].in_feed = 0;
  }
  int fresh = 0;
  for (int j = 0; j < parsed->nitems; j++) {
    const CTUI_WM_FEED_ITEM *p = &parsed->items[j];
    int k = item_find(f, p->id);
    CTUI_WM_FEEDS_ITEM *it;
    if (k >= 0) {
      it = &f->items[k];
      if (it->in_feed) {
        continue; /* the same id twice in one document */
      }
    } else {
      it = item_add(f);
      if (!it || !(it->id = strdup(p->id))) {
        break;
      }
      f->nitems++;
      it->seen = now;
      fresh++;
    }
    it->in_feed = 1;
    take_text(it, p);
    if (p->date) {
      it->date = p->date;
    } else if (!it->date) {
      it->date = it->seen;
    }
  }
  /* newest first before trimming: it keeps the newest of the rest */
  recount(f);
  trim(f, now);
  recount(f);
  return fresh;
}

void ctui_wm_feeds_flag(CTUI_WM_FEEDS_FEED *f, int k, unsigned flag, int on) {
  if (k < 0 || k >= f->nitems) {
    return;
  }
  CTUI_WM_FEEDS_ITEM *it = &f->items[k];
  unsigned was = it->flags;
  it->flags = on ? it->flags | flag : it->flags & ~flag;
  if (it->flags != was) {
    it->changed |= flag;
    if (flag & CTUI_WM_FEEDS_READ) {
      f->unread += on ? -1 : 1;
    }
  }
}

/* d (the file as it is now) merged into f: see save_items() */
static void merge_file(CTUI_WM_FEEDS_FEED *f, CTUI_WM_FEEDS_FEED *d) {
  int theirs = d->checked > f->checked;
  if (theirs) {
    set_str(&f->title, d->title);
    set_str(&f->site, d->site);
    set_str(&f->err, d->err);
    f->checked = d->checked;
    f->ok = d->ok > f->ok ? d->ok : f->ok;
    f->fails = d->fails;
    f->next = d->next;
  }
  for (int j = 0; j < d->nitems; j++) {
    CTUI_WM_FEEDS_ITEM *di = &d->items[j];
    int k = item_find(f, di->id);
    if (k >= 0) {
      CTUI_WM_FEEDS_ITEM *it = &f->items[k];
      it->flags = (it->flags & it->changed) | (di->flags & ~it->changed);
      if (theirs) {
        it->in_feed = di->in_feed;
      }
    } else if (di->seen > f->synced) {
      /* came from another process: moved over */
      CTUI_WM_FEEDS_ITEM *it = item_add(f);
      if (!it) {
        break;
      }
      *it = *di;
      memset(di, 0, sizeof *di);
      f->nitems++;
    }
  }
  recount(f);
}

int ctui_wm_feeds_save_items(const CTUI_WM_FEEDS *s, CTUI_WM_FEEDS_FEED *f) {
  int fd = lock(s->dir);
  if (fd < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FEEDS] - can't lock %s: %s\n", s->dir,
              strerror(errno));
    return -1;
  }
  CTUI_WM_FEEDS_FEED d = {0};
  if (items_read(s->dir, f->url, &d) == 0) {
    merge_file(f, &d);
  }
  feed_free(&d);
  int r = items_write(s->dir, f);
  if (r == 0) {
    for (int k = 0; k < f->nitems; k++) {
      f->items[k].changed = 0;
    }
    f->synced = f->checked;
  }
  unlock(fd);
  return r;
}

int ctui_wm_feeds_reload_items(const CTUI_WM_FEEDS *s, CTUI_WM_FEEDS_FEED *f) {
  int fd = lock(s->dir);
  CTUI_WM_FEEDS_FEED d = {0};
  int r = items_read(s->dir, f->url, &d);
  unlock(fd);
  if (r != 0) {
    feed_free(&d);
    return -1;
  }
  /* the file's items, with our unsaved flag changes over them */
  for (int k = 0; k < f->nitems; k++) {
    const CTUI_WM_FEEDS_ITEM *it = &f->items[k];
    int j = it->changed ? item_find(&d, it->id) : -1;
    if (j >= 0 && d.items) {
      d.items[j].flags =
          (d.items[j].flags & ~it->changed) | (it->flags & it->changed);
      d.items[j].changed = it->changed;
    }
  }
  items_free(f);
  f->items = d.items;
  f->nitems = d.nitems;
  f->capitems = d.capitems;
  d.items = NULL;
  d.nitems = d.capitems = 0;
  set_str(&f->title, d.title);
  set_str(&f->site, d.site);
  set_str(&f->err, d.err);
  f->checked = d.checked;
  f->ok = d.ok;
  f->fails = d.fails;
  f->next = d.next;
  f->synced = d.checked;
  f->ino = d.ino;
  feed_free(&d);
  recount(f);
  return 0;
}

int ctui_wm_feeds_changed(const CTUI_WM_FEEDS *s, const char *name,
                          int in_items) {
  char path[4300];
  struct stat st;
  if (!in_items && !strcmp(name, "lists.json")) {
    snprintf(path, sizeof path, "%s/lists.json", s->dir);
    return stat(path, &st) == 0 && (unsigned long long)st.st_ino == s->lists_ino
               ? -1
               : CTUI_WM_FEEDS_LISTS;
  }
  if (!in_items) {
    if (strcmp(name, "feeds.json") != 0) {
      return -1;
    }
    snprintf(path, sizeof path, "%s/feeds.json", s->dir);
    return stat(path, &st) == 0 && (unsigned long long)st.st_ino == s->subs_ino
               ? -1
               : CTUI_WM_FEEDS_SUBS;
  }
  for (int i = 0; i < s->n; i++) {
    items_path(s->dir, s->feeds[i].url, path, sizeof path);
    const char *base = strrchr(path, '/') + 1;
    if (strcmp(base, name) != 0) {
      continue;
    }
    if (stat(path, &st) == 0 &&
        (unsigned long long)st.st_ino == s->feeds[i].ino) {
      return -1;
    }
    return i;
  }
  return -1;
}

int ctui_wm_feeds_reload_subs(CTUI_WM_FEEDS *s, char *err, size_t err_cap) {
  int fd = lock(s->dir);
  SUBS l;
  int r = subs_read(s->dir, &l, &s->subs_ino, err, err_cap);
  if (r == 0) {
    if (subs_apply(s, &l) != 0) {
      snprintf(err, err_cap, "out of memory");
      r = -1;
    }
    ctui_wm_feeds_subs_free(&l);
  }
  unlock(fd);
  return r;
}

void ctui_wm_feeds_shed(CTUI_WM_FEEDS_FEED *f) {
  int unread = f->unread;
  items_free(f);
  f->unread = unread;
}
