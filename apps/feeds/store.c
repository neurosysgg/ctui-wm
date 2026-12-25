/* ctui-feeds' state (store.h): subscriptions, each feed's items, their
 * merging and trimming (OPML is opml.c's) */
/* mkstemp, fchmod, strdup, flock's <sys/file.h> */
#define _GNU_SOURCE

#include "store_internal.h"

#include "svc.h"

#include "json/json.h"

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
  const char *xdg = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  int written = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-feeds", xdg)
                : home && home[0]
                    ? snprintf(out, cap, "%s/.local/state/ctui-feeds", home)
                    : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

static char *dup0(const char *text) { return strdup(text ? text : ""); }

static void set_str(char **dst, const char *value) {
  char *copy = dup0(value);
  if (copy) {
    free(*dst);
    *dst = copy;
  }
}

/* --- files --- */

static int mkdirs(const char *dir) {
  char path[4200];
  if (snprintf(path, sizeof path, "%s/items", dir) >= (int)sizeof path) {
    return -1;
  }

  for (char *c = path + 1; *c; c++) {
    if (*c == '/') {
      *c = '\0';
      if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
      }

      *c = '/';
    }
  }

  return mkdir(path, 0700) == 0 || errno == EEXIST ? 0 : -1;
}

/* the folder's lock taken (flock, exclusive): its fd, or -1 */
static int lock(const char *dir) {
  char path[4200];
  snprintf(path, sizeof path, "%s/lock", dir);
  int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);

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
  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }

  char *buf = NULL;
  size_t size = 0;
  size_t cap = 0;

  for (;;) {
    if (cap - size < 65536) {
      cap = cap ? cap * 2 : 65536 + 1;
      char *bytes = realloc(buf, cap);

      if (!bytes) {
        free(buf);
        fclose(file);
        errno = ENOMEM;

        return NULL;
      }

      buf = bytes;
    }

    size_t want = cap - size - 1;
    size_t got = fread(buf + size, 1, want, file);

    size += got;
    if (got < want) {
      break; /* the end, or an error: what came is what there is */
    }
  }

  fclose(file);
  buf[size] = '\0';

  if (len) {
    *len = size;
  }

  return buf;
}

/* text[0..len) as path: a temporary file beside it renamed in (its inode into
 * *ino). 0, or -1 */
static int write_file(const char *path, const char *text, size_t len,
                      unsigned long long *ino) {
  char tmp[4300];
  snprintf(tmp, sizeof tmp, "%s.XXXXXX", path);
  int fd = mkstemp(tmp);

  if (fd < 0) {
    return -1;
  }

  fchmod(fd, 0600);
  size_t done = 0;

  while (done < len) {
    ssize_t w = write(fd, text + done, len - done);
    if (w < 0 && errno == EINTR) {
      continue;
    }

    if (w <= 0) {
      break;
    }

    done += (size_t)w;
  }

  int ok = done == len;
  struct stat file_info;

  if (ok && fstat(fd, &file_info) == 0) {
    *ino = (unsigned long long)file_info.st_ino;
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
int ctui_wm_feeds_write_file(const char *path, const char *text, size_t len,
                             unsigned long long *ino) {
  return write_file(path, text, len, ino);
}

/* url's items file: FNV-1a 64 of the URL */
static void items_path(const char *dir, const char *url, char *out,
                       size_t cap) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (const unsigned char *bytes = (const unsigned char *)url; *bytes;
       bytes++) {
    h = (h ^ *bytes) * 0x100000001b3ULL;
  }

  snprintf(out, cap, "%s/items/%016llx.json", dir, (unsigned long long)h);
}

/* --- items --- */

static void item_free(CTUI_WM_FEEDS_ITEM *item) {
  free(item->id);
  free(item->title);
  free(item->link);
  free(item->author);
  free(item->summary);
  free(item->content);
  free(item->enc_url);
  free(item->enc_type);
}

static void items_free(CTUI_WM_FEEDS_FEED *feed) {
  for (int k = 0; k < feed->nitems; k++) {
    item_free(&feed->items[k]);
  }

  free(feed->items);
  feed->items = NULL;
  feed->nitems = feed->capitems = 0;
}

static void feed_free(CTUI_WM_FEEDS_FEED *feed) {
  free(feed->url);
  free(feed->name);
  free(feed->folder);
  free(feed->title);
  free(feed->site);
  free(feed->err);
  items_free(feed);
}

static CTUI_WM_FEEDS_ITEM *item_add(CTUI_WM_FEEDS_FEED *feed) {
  if (feed->nitems == feed->capitems) {
    int cap = feed->capitems ? feed->capitems * 2 : 32;
    CTUI_WM_FEEDS_ITEM *feeds_item =
        realloc(feed->items, (size_t)cap * sizeof *feeds_item);

    if (!feeds_item) {
      return NULL;
    }

    feed->items = feeds_item;
    feed->capitems = cap;
  }

  CTUI_WM_FEEDS_ITEM *item = &feed->items[feed->nitems];
  memset(item, 0, sizeof *item);
  return item;
}

static int item_find(const CTUI_WM_FEEDS_FEED *feed, const char *id) {
  for (int k = 0; k < feed->nitems; k++) {
    if (!strcmp(feed->items[k].id, id)) {
      return k;
    }
  }

  return -1;
}

static int newest_first(const void *a, const void *b) {
  const CTUI_WM_FEEDS_ITEM *x = a;
  const CTUI_WM_FEEDS_ITEM *y = b;

  if (x->date != y->date) {
    return x->date < y->date ? 1 : -1;
  }

  if (x->seen != y->seen) {
    return x->seen < y->seen ? 1 : -1;
  }

  return strcmp(x->id, y->id);
}

static void recount(CTUI_WM_FEEDS_FEED *feed) {
  if (feed->nitems > 1) {
    qsort(feed->items, (size_t)feed->nitems, sizeof *feed->items, newest_first);
  }

  feed->unread = 0;
  for (int k = 0; k < feed->nitems; k++) {
    feed->unread += !(feed->items[k].flags & CTUI_WM_FEEDS_READ);
  }
}

static const char *jstr(const CTUI_JSON *object, const char *key) {
  return ctui_json_str(ctui_json_get(object, key), NULL);
}

/* an item file's JSON into `feed` (feed->url etc. left alone): 0, or -1 */
static int items_from_json(CTUI_WM_FEEDS_FEED *feed, const CTUI_JSON *value) {
  set_str(&feed->title, jstr(value, "title"));
  set_str(&feed->site, jstr(value, "site"));
  set_str(&feed->err, jstr(value, "err"));
  feed->checked = ctui_json_llong(ctui_json_get(value, "checked"), 0);
  feed->ok = ctui_json_llong(ctui_json_get(value, "ok"), 0);
  feed->fails = ctui_json_int(ctui_json_get(value, "fails"), 0);
  feed->next = ctui_json_llong(ctui_json_get(value, "next"), 0);
  const CTUI_JSON *array = ctui_json_get(value, "items");

  if (!array || array->type != CTUI_JSON_ARRAY) {
    return 0;
  }

  for (int i = 0; i < array->count; i++) {
    const CTUI_JSON *object = &array->items[i];
    const char *id = jstr(object, "id");

    if (object->type != CTUI_JSON_OBJECT || !id || item_find(feed, id) >= 0) {
      continue;
    }

    CTUI_WM_FEEDS_ITEM *item = item_add(feed);
    if (!item) {
      return -1;
    }

    item->id = strdup(id);
    if (!item->id) {
      return -1;
    }

    feed->nitems++;
    const char *text;

    item->title = (text = jstr(object, "title")) ? strdup(text) : NULL;
    item->link = (text = jstr(object, "link")) ? strdup(text) : NULL;
    item->author = (text = jstr(object, "author")) ? strdup(text) : NULL;
    item->summary = (text = jstr(object, "summary")) ? strdup(text) : NULL;
    item->content = (text = jstr(object, "content")) ? strdup(text) : NULL;
    item->enc_url = (text = jstr(object, "enc")) ? strdup(text) : NULL;
    item->enc_type = (text = jstr(object, "enc_type")) ? strdup(text) : NULL;
    item->enc_len = ctui_json_llong(ctui_json_get(object, "enc_len"), 0);
    item->date = ctui_json_llong(ctui_json_get(object, "date"), 0);
    item->seen = ctui_json_llong(ctui_json_get(object, "seen"), 0);
    item->in_feed = ctui_json_bool(ctui_json_get(object, "in"), 0);
    item->flags =
        (ctui_json_bool(ctui_json_get(object, "read"), 0) ? CTUI_WM_FEEDS_READ
                                                          : 0) |
        (ctui_json_bool(ctui_json_get(object, "star"), 0) ? CTUI_WM_FEEDS_STAR
                                                          : 0);
  }

  return 0;
}

/* url's items file into `feed` (fields zeroed first; url/name/folder not
 * touched): 0 (no file is 0 too, nothing in it), -1 unreadable */
static int items_read(const char *dir, const char *url,
                      CTUI_WM_FEEDS_FEED *feed) {
  char path[4300];
  items_path(dir, url, path, sizeof path);
  struct stat file_info;
  feed->ino =
      stat(path, &file_info) == 0 ? (unsigned long long)file_info.st_ino : 0;

  char *text = slurp(path, NULL);
  if (!text) {
    return errno == ENOENT ? 0 : -1;
  }

  char err[128];
  CTUI_JSON *value = ctui_json_parse(text, err, sizeof err);

  free(text);
  if (!value) {
    ctui_logf(E_WRN, "[CTUI_WM:FEEDS] - %s: %s (left as it is)\n", path, err);
    return -1;
  }

  int rc = items_from_json(feed, value);
  ctui_json_free(value);
  return rc;
}

void ctui_wm_feeds_put(CTUI_BUF *buf, const char *text) {
  ctui_buf_add(buf, text, strlen(text));
}

static void add_field(CTUI_BUF *buf, const char *key, const char *value) {
  if (value && value[0]) {
    ctui_buf_printf(buf, ",\"%s\":", key);
    ctui_json_quote(buf, value);
  }
}

static int items_write(const char *dir, CTUI_WM_FEEDS_FEED *feed) {
  CTUI_BUF buf = {0};
  ctui_wm_feeds_put(&buf, "{\"url\":");
  ctui_json_quote(&buf, feed->url);
  add_field(&buf, "title", feed->title);
  add_field(&buf, "site", feed->site);
  add_field(&buf, "err", feed->err);
  ctui_buf_printf(&buf, ",\"checked\":%lld,\"ok\":%lld", feed->checked,
                  feed->ok);

  if (feed->fails) {
    ctui_buf_printf(&buf, ",\"fails\":%d", feed->fails);
  }

  if (feed->next) {
    ctui_buf_printf(&buf, ",\"next\":%lld", feed->next);
  }

  ctui_wm_feeds_put(&buf, ",\"items\":[\n");
  for (int k = 0; k < feed->nitems; k++) {
    const CTUI_WM_FEEDS_ITEM *item = &feed->items[k];
    ctui_wm_feeds_put(&buf, k ? ",\n{\"id\":" : "{\"id\":");
    ctui_json_quote(&buf, item->id);
    ctui_buf_printf(&buf, ",\"date\":%lld,\"seen\":%lld", item->date,
                    item->seen);

    if (item->flags & CTUI_WM_FEEDS_READ) {
      ctui_wm_feeds_put(&buf, ",\"read\":true");
    }

    if (item->flags & CTUI_WM_FEEDS_STAR) {
      ctui_wm_feeds_put(&buf, ",\"star\":true");
    }

    if (item->in_feed) {
      ctui_wm_feeds_put(&buf, ",\"in\":true");
    }

    add_field(&buf, "title", item->title);
    add_field(&buf, "link", item->link);
    add_field(&buf, "author", item->author);
    add_field(&buf, "enc", item->enc_url);
    add_field(&buf, "enc_type", item->enc_type);

    if (item->enc_len > 0) {
      ctui_buf_printf(&buf, ",\"enc_len\":%lld", item->enc_len);
    }

    add_field(&buf, "summary", item->summary);
    add_field(&buf, "content", item->content);
    ctui_wm_feeds_put(&buf, "}");
  }

  ctui_wm_feeds_put(&buf, "\n]}\n");
  if (!buf.s) {
    return -1;
  }

  char path[4300];
  items_path(dir, feed->url, path, sizeof path);
  int sent = write_file(path, buf.s, buf.len, &feed->ino);

  free(buf.s);
  if (sent != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FEEDS] - can't write %s: %s\n", path,
              strerror(errno));
  }

  return sent;
}

/* --- subscriptions --- */

void ctui_wm_feeds_subs_free(SUBS *subs) {
  for (int i = 0; i < subs->n; i++) {
    free(subs->v[i].url);
    free(subs->v[i].name);
    free(subs->v[i].folder);
  }

  free(subs->v);
  memset(subs, 0, sizeof *subs);
}

int ctui_wm_feeds_subs_find(const SUBS *subs, const char *url) {
  for (int i = 0; i < subs->n; i++) {
    if (!strcmp(subs->v[i].url, url)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_feeds_subs_add(SUBS *subs, const char *url, const char *name,
                           const char *folder) {
  if (subs->n == subs->cap) {
    int cap = subs->cap ? subs->cap * 2 : 16;
    SUB *sub = realloc(subs->v, (size_t)cap * sizeof *sub);

    if (!sub) {
      return -1;
    }

    subs->v = sub;
    subs->cap = cap;
  }

  SUB *sub = &subs->v[subs->n];
  sub->url = dup0(url);
  sub->name = dup0(name);
  sub->folder = dup0(folder);

  if (!sub->url || !sub->name || !sub->folder) {
    free(sub->url);
    free(sub->name);
    free(sub->folder);

    return -1;
  }

  subs->n++;
  return 0;
}

static int subs_read(const char *dir, SUBS *subs, unsigned long long *ino,
                     char *err, size_t err_cap) {
  memset(subs, 0, sizeof *subs);
  char path[4200];
  snprintf(path, sizeof path, "%s/feeds.json", dir);
  struct stat file_info;
  *ino = stat(path, &file_info) == 0 ? (unsigned long long)file_info.st_ino : 0;

  char *text = slurp(path, NULL);
  if (!text) {
    if (errno == ENOENT) {
      return 0;
    }

    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
    return -1;
  }

  char perr[128];
  CTUI_JSON *value = ctui_json_parse(text, perr, sizeof perr);

  free(text);
  if (!value) {
    snprintf(err, err_cap, "%s: %s", path, perr);
    return -1;
  }

  const CTUI_JSON *array = ctui_json_get(value, "feeds");
  for (int i = 0; array && array->type == CTUI_JSON_ARRAY && i < array->count;
       i++) {
    const CTUI_JSON *object = &array->items[i];
    const char *url = jstr(object, "url");

    if (!url || !url[0] || ctui_wm_feeds_subs_find(subs, url) >= 0) {
      continue;
    }

    if (ctui_wm_feeds_subs_add(subs, url, jstr(object, "name"),
                               jstr(object, "folder")) != 0) {
      ctui_json_free(value);
      ctui_wm_feeds_subs_free(subs);
      snprintf(err, err_cap, "out of memory");

      return -1;
    }
  }

  ctui_json_free(value);
  return 0;
}

static int subs_write(const char *dir, const SUBS *subs,
                      unsigned long long *ino) {
  CTUI_BUF buf = {0};
  ctui_wm_feeds_put(&buf, "{\"feeds\": [\n");

  for (int i = 0; i < subs->n; i++) {
    ctui_wm_feeds_put(&buf, "  {\"url\": ");
    ctui_json_quote(&buf, subs->v[i].url);

    if (subs->v[i].name[0]) {
      ctui_wm_feeds_put(&buf, ", \"name\": ");
      ctui_json_quote(&buf, subs->v[i].name);
    }

    if (subs->v[i].folder[0]) {
      ctui_wm_feeds_put(&buf, ", \"folder\": ");
      ctui_json_quote(&buf, subs->v[i].folder);
    }

    ctui_wm_feeds_put(&buf, i + 1 < subs->n ? "},\n" : "}\n");
  }

  ctui_wm_feeds_put(&buf, "]}\n");
  if (!buf.s) {
    return -1;
  }

  char path[4200];
  snprintf(path, sizeof path, "%s/feeds.json", dir);
  int sent = write_file(path, buf.s, buf.len, ino);

  free(buf.s);
  return sent;
}

/* `feeds`'s feeds made `subs`'s, in `subs`'s order: a feed `feeds` had keeps
 * its items, a new one's are read. 0, or -1 without memory (`feeds` as it
 * was) */
static int subs_apply(CTUI_WM_FEEDS *feeds, const SUBS *subs) {
  CTUI_WM_FEEDS_FEED *new_feeds =
      calloc((size_t)(subs->n ? subs->n : 1), sizeof *new_feeds);
  unsigned char *used = calloc((size_t)(feeds->n ? feeds->n : 1), 1);

  if (!new_feeds || !used) {
    free(new_feeds);
    free(used);
    return -1;
  }

  for (int i = 0; i < subs->n; i++) {
    CTUI_WM_FEEDS_FEED *feed = &new_feeds[i];
    int old = ctui_wm_feeds_find(feeds, subs->v[i].url);

    if (old >= 0 && !used[old]) {
      *feed = feeds->feeds[old];
      used[old] = 1;
    }

    else {
      feed->url = dup0(subs->v[i].url);
      feed->title = dup0(NULL);
      feed->site = dup0(NULL);
      feed->err = dup0(NULL);
      items_read(feeds->dir, feed->url, feed);
      feed->synced = feed->checked;
      recount(feed);
    }

    free(feed->name);
    free(feed->folder);
    feed->name = dup0(subs->v[i].name);
    feed->folder = dup0(subs->v[i].folder);
  }

  for (int i = 0; i < feeds->n; i++) {
    if (!used[i]) {
      feed_free(&feeds->feeds[i]);
    }
  }

  free(used);
  free(feeds->feeds);
  feeds->feeds = new_feeds;
  feeds->n = feeds->cap = subs->n;
  ctui_wm_feeds_lists_mark(feeds);

  return 0;
}

int ctui_wm_feeds_load(CTUI_WM_FEEDS *feeds, const char *dir, char *err,
                       size_t err_cap) {
  memset(feeds, 0, sizeof *feeds);
  if (snprintf(feeds->dir, sizeof feeds->dir, "%s", dir) >=
          (int)sizeof feeds->dir ||
      mkdirs(dir) != 0) {
    snprintf(err, err_cap, "can't make %s", dir);
    return -1;
  }

  ctui_wm_feeds_svc_memo_at(&feeds->memo, dir);
  SUBS subs;

  if (subs_read(dir, &subs, &feeds->subs_ino, err, err_cap) != 0) {
    return -1;
  }

  int fd = lock(dir);
  int rc = ctui_wm_feeds_lists_read(feeds, err, err_cap);

  unlock(fd);
  if (rc != 0) {
    ctui_wm_feeds_subs_free(&subs);
    return -1;
  }

  rc = subs_apply(feeds, &subs);
  ctui_wm_feeds_subs_free(&subs);

  if (rc != 0) {
    snprintf(err, err_cap, "out of memory");
  }

  return rc;
}

void ctui_wm_feeds_free(CTUI_WM_FEEDS *feeds) {
  for (int i = 0; i < feeds->n; i++) {
    feed_free(&feeds->feeds[i]);
  }

  free(feeds->feeds);
  feeds->feeds = NULL;
  feeds->n = feeds->cap = 0;
  ctui_wm_feeds_lists_free(feeds);
}

int ctui_wm_feeds_find(const CTUI_WM_FEEDS *feeds, const char *url) {
  for (int i = 0; i < feeds->n; i++) {
    if (!strcmp(feeds->feeds[i].url, url)) {
      return i;
    }
  }

  return -1;
}

const char *ctui_wm_feeds_label(const CTUI_WM_FEEDS_FEED *feed) {
  return feed->name && feed->name[0]     ? feed->name
         : feed->title && feed->title[0] ? feed->title
                                         : feed->url;
}

int ctui_wm_feeds_subs_edit(CTUI_WM_FEEDS *feeds, EDIT edit, void *ctx,
                            char *err, size_t err_cap) {
  int fd = lock(feeds->dir);
  if (fd < 0) {
    snprintf(err, err_cap, "can't lock %s: %s", feeds->dir, strerror(errno));
    return -1;
  }

  SUBS subs;
  int rc = subs_read(feeds->dir, &subs, &feeds->subs_ino, err, err_cap);

  if (rc == 0) {
    rc = edit(&subs, ctx, err, err_cap);
  }

  if (rc == 0 && subs_write(feeds->dir, &subs, &feeds->subs_ino) != 0) {
    snprintf(err, err_cap, "can't write %s/feeds.json: %s", feeds->dir,
             strerror(errno));
    rc = -1;
  }

  if (rc == 0 && subs_apply(feeds, &subs) != 0) {
    snprintf(err, err_cap, "out of memory");
    rc = -1;
  }

  ctui_wm_feeds_subs_free(&subs);
  unlock(fd);
  return rc;
}

typedef struct {
  const char *url, *folder, *name;
  int remove; /* the file's items too */
} ONE;

static int edit_add(SUBS *subs, void *ctx, char *err, size_t err_cap) {
  ONE *one = ctx;
  if (ctui_wm_feeds_subs_find(subs, one->url) >= 0) {
    snprintf(err, err_cap, "already subscribed: %s", one->url);
    return -1;
  }

  if (ctui_wm_feeds_subs_add(subs, one->url, one->name, one->folder) != 0) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  return 0;
}

int ctui_wm_feeds_add(CTUI_WM_FEEDS *feeds, const char *url, const char *folder,
                      const char *name, char *err, size_t err_cap) {
  ONE one = {url, folder, name, 0};
  if (ctui_wm_feeds_subs_edit(feeds, edit_add, &one, err, err_cap) != 0) {
    return -1;
  }

  return ctui_wm_feeds_find(feeds, url);
}

typedef struct {
  const CTUI_WM_FEEDS_FOLLOW *f;
  int n, added;
  const char *folder;
} MANY;

static int edit_many(SUBS *subs, void *ctx, char *err, size_t err_cap) {
  MANY *many = ctx;
  for (int i = 0; i < many->n; i++) {
    if (ctui_wm_feeds_subs_find(subs, many->f[i].url) >= 0) {
      continue;
    }

    if (ctui_wm_feeds_subs_add(subs, many->f[i].url, many->f[i].title,
                               many->folder) != 0) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }

    many->added++;
  }

  return 0;
}

int ctui_wm_feeds_add_many(CTUI_WM_FEEDS *feeds,
                           const CTUI_WM_FEEDS_FOLLOW *follow, int count,
                           const char *folder, char *err, size_t err_cap) {
  MANY many = {follow, count, 0, folder};
  if (count <= 0) {
    return 0;
  }

  return ctui_wm_feeds_subs_edit(feeds, edit_many, &many, err, err_cap) == 0
             ? many.added
             : -1;
}

static int edit_remove(SUBS *subs, void *ctx, char *err, size_t err_cap) {
  ONE *one = ctx;
  int i = ctui_wm_feeds_subs_find(subs, one->url);

  if (i < 0) {
    snprintf(err, err_cap, "not subscribed: %s", one->url);
    return -1;
  }

  free(subs->v[i].url);
  free(subs->v[i].name);
  free(subs->v[i].folder);
  memmove(&subs->v[i], &subs->v[i + 1],
          (size_t)(subs->n - i - 1) * sizeof *subs->v);
  subs->n--;

  return 0;
}

int ctui_wm_feeds_remove(CTUI_WM_FEEDS *feeds, int i, char *err,
                         size_t err_cap) {
  if (i < 0 || i >= feeds->n) {
    snprintf(err, err_cap, "no such feed");
    return -1;
  }

  char url[4096];
  char path[4300];
  snprintf(url, sizeof url, "%s", feeds->feeds[i].url);
  ONE one = {url, NULL, NULL, 1};

  if (ctui_wm_feeds_subs_edit(feeds, edit_remove, &one, err, err_cap) != 0) {
    return -1;
  }

  items_path(feeds->dir, url, path, sizeof path);
  unlink(path);
  ctui_wm_feeds_lists_dismiss(feeds, url);

  return 0;
}

static int edit_set(SUBS *subs, void *ctx, char *err, size_t err_cap) {
  ONE *one = ctx;
  int i = ctui_wm_feeds_subs_find(subs, one->url);

  if (i < 0) {
    snprintf(err, err_cap, "not subscribed: %s", one->url);
    return -1;
  }

  if (one->name) {
    char *copy = dup0(one->name);
    if (!copy) {
      return -1;
    }

    free(subs->v[i].name);
    subs->v[i].name = copy;
  }

  if (one->folder) {
    char *text = dup0(one->folder);
    if (!text) {
      return -1;
    }

    free(subs->v[i].folder);
    subs->v[i].folder = text;
  }

  return 0;
}

int ctui_wm_feeds_set(CTUI_WM_FEEDS *feeds, int i, const char *name,
                      const char *folder, char *err, size_t err_cap) {
  if (i < 0 || i >= feeds->n) {
    snprintf(err, err_cap, "no such feed");
    return -1;
  }

  char url[4096];
  snprintf(url, sizeof url, "%s", feeds->feeds[i].url);
  ONE one = {url, folder, name, 0};

  return ctui_wm_feeds_subs_edit(feeds, edit_set, &one, err, err_cap);
}

/* --- a fetch merged in --- */

/* `item`'s text fields made the parsed item's (a NULL leaves one as it is:
 * the feed stopped carrying it, what we had is still true) */
static void take_text(CTUI_WM_FEEDS_ITEM *item,
                      const CTUI_WM_FEED_ITEM *feed_item) {
  if (feed_item->title) {
    set_str(&item->title, feed_item->title);
  }

  if (feed_item->link) {
    set_str(&item->link, feed_item->link);
  }

  if (feed_item->author) {
    set_str(&item->author, feed_item->author);
  }

  if (feed_item->summary) {
    set_str(&item->summary, feed_item->summary);
  }

  if (feed_item->content) {
    set_str(&item->content, feed_item->content);
  }

  if (feed_item->nenc > 0) {
    set_str(&item->enc_url, feed_item->enc[0].url);
    if (feed_item->enc[0].type) {
      set_str(&item->enc_type, feed_item->enc[0].type);
    }

    item->enc_len = feed_item->enc[0].length;
  }
}

static void trim(CTUI_WM_FEEDS_FEED *feed, long long now) {
  int kept = 0;
  int rest = 0;

  for (int k = 0; k < feed->nitems; k++) {
    CTUI_WM_FEEDS_ITEM *item = &feed->items[k];
    int keep = item->in_feed || (item->flags & CTUI_WM_FEEDS_STAR);

    if (!keep && item->seen >= now - KEEP_DAYS * 86400LL &&
        rest < CTUI_WM_FEEDS_KEEP_MAX) {
      keep = 1;
      rest++;
    }

    if (keep) {
      feed->items[kept++] = *item;
    }

    else {
      item_free(item);
    }
  }

  feed->nitems = kept;
}

int ctui_wm_feeds_merge(CTUI_WM_FEEDS_FEED *feed, const CTUI_WM_FEED *parsed,
                        const char *fail, long long now) {
  feed->checked = now;
  if (!parsed) {
    set_str(&feed->err, fail && fail[0] ? fail : "failed");
    return 0;
  }

  feed->ok = now;
  set_str(&feed->err, "");

  if (parsed->title) {
    set_str(&feed->title, parsed->title);
  }

  if (parsed->link) {
    set_str(&feed->site, parsed->link);
  }

  for (int k = 0; k < feed->nitems; k++) {
    feed->items[k].in_feed = 0;
  }

  int fresh = 0;
  for (int j = 0; j < parsed->nitems; j++) {
    const CTUI_WM_FEED_ITEM *feed_item = &parsed->items[j];
    int found = item_find(feed, feed_item->id);
    CTUI_WM_FEEDS_ITEM *item;

    if (found >= 0) {
      item = &feed->items[found];
      if (item->in_feed) {
        continue; /* the same id twice in one document */
      }
    }

    else {
      item = item_add(feed);
      if (!item || !(item->id = strdup(feed_item->id))) {
        break;
      }

      feed->nitems++;
      item->seen = now;
      fresh++;
    }

    item->in_feed = 1;
    take_text(item, feed_item);

    if (feed_item->date) {
      item->date = feed_item->date;
    }

    else if (!item->date) {
      item->date = item->seen;
    }
  }

  /* newest first before trimming: it keeps the newest of the rest */
  recount(feed);
  trim(feed, now);
  recount(feed);

  return fresh;
}

void ctui_wm_feeds_flag(CTUI_WM_FEEDS_FEED *feed, int slot, unsigned flag,
                        int on) {
  if (slot < 0 || slot >= feed->nitems) {
    return;
  }

  CTUI_WM_FEEDS_ITEM *item = &feed->items[slot];
  unsigned was = item->flags;

  item->flags = on ? item->flags | flag : item->flags & ~flag;
  if (item->flags != was) {
    item->changed |= flag;
    if (flag & CTUI_WM_FEEDS_READ) {
      feed->unread += on ? -1 : 1;
    }
  }
}

/* `feeds_feed` (the file as it is now) merged into `feed`: see
 * save_items() */
static void merge_file(CTUI_WM_FEEDS_FEED *feed,
                       CTUI_WM_FEEDS_FEED *feeds_feed) {
  int theirs = feeds_feed->checked > feed->checked;
  if (theirs) {
    set_str(&feed->title, feeds_feed->title);
    set_str(&feed->site, feeds_feed->site);
    set_str(&feed->err, feeds_feed->err);
    feed->checked = feeds_feed->checked;
    feed->ok = feeds_feed->ok > feed->ok ? feeds_feed->ok : feed->ok;
    feed->fails = feeds_feed->fails;
    feed->next = feeds_feed->next;
  }

  for (int j = 0; j < feeds_feed->nitems; j++) {
    CTUI_WM_FEEDS_ITEM *dst_item = &feeds_feed->items[j];
    int found = item_find(feed, dst_item->id);

    if (found >= 0) {
      CTUI_WM_FEEDS_ITEM *item = &feed->items[found];
      item->flags =
          (item->flags & item->changed) | (dst_item->flags & ~item->changed);

      if (theirs) {
        item->in_feed = dst_item->in_feed;
      }
    }

    else if (dst_item->seen > feed->synced) {
      /* came from another process: moved over */
      CTUI_WM_FEEDS_ITEM *item = item_add(feed);
      if (!item) {
        break;
      }

      *item = *dst_item;
      memset(dst_item, 0, sizeof *dst_item);
      feed->nitems++;
    }
  }

  recount(feed);
}

int ctui_wm_feeds_save_items(const CTUI_WM_FEEDS *feeds,
                             CTUI_WM_FEEDS_FEED *feed) {
  int fd = lock(feeds->dir);
  if (fd < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FEEDS] - can't lock %s: %s\n", feeds->dir,
              strerror(errno));
    return -1;
  }

  CTUI_WM_FEEDS_FEED feeds_feed = {0};
  if (items_read(feeds->dir, feed->url, &feeds_feed) == 0) {
    merge_file(feed, &feeds_feed);
  }

  feed_free(&feeds_feed);
  int rc = items_write(feeds->dir, feed);

  if (rc == 0) {
    for (int k = 0; k < feed->nitems; k++) {
      feed->items[k].changed = 0;
    }

    feed->synced = feed->checked;
  }

  unlock(fd);
  return rc;
}

int ctui_wm_feeds_reload_items(const CTUI_WM_FEEDS *feeds,
                               CTUI_WM_FEEDS_FEED *feed) {
  int fd = lock(feeds->dir);
  CTUI_WM_FEEDS_FEED feeds_feed = {0};
  int rc = items_read(feeds->dir, feed->url, &feeds_feed);

  unlock(fd);
  if (rc != 0) {
    feed_free(&feeds_feed);
    return -1;
  }

  /* the file's items, with our unsaved flag changes over them */
  for (int k = 0; k < feed->nitems; k++) {
    const CTUI_WM_FEEDS_ITEM *item = &feed->items[k];
    int j = item->changed ? item_find(&feeds_feed, item->id) : -1;

    if (j >= 0 && feeds_feed.items) {
      feeds_feed.items[j].flags = (feeds_feed.items[j].flags & ~item->changed) |
                                  (item->flags & item->changed);
      feeds_feed.items[j].changed = item->changed;
    }
  }

  items_free(feed);
  feed->items = feeds_feed.items;
  feed->nitems = feeds_feed.nitems;
  feed->capitems = feeds_feed.capitems;
  feeds_feed.items = NULL;
  feeds_feed.nitems = feeds_feed.capitems = 0;
  set_str(&feed->title, feeds_feed.title);
  set_str(&feed->site, feeds_feed.site);
  set_str(&feed->err, feeds_feed.err);
  feed->checked = feeds_feed.checked;
  feed->ok = feeds_feed.ok;
  feed->fails = feeds_feed.fails;
  feed->next = feeds_feed.next;
  feed->synced = feeds_feed.checked;
  feed->ino = feeds_feed.ino;
  feed_free(&feeds_feed);
  recount(feed);

  return 0;
}

int ctui_wm_feeds_changed(const CTUI_WM_FEEDS *feeds, const char *name,
                          int in_items) {
  char path[4300];
  struct stat file_info;

  if (!in_items && !strcmp(name, "lists.json")) {
    snprintf(path, sizeof path, "%s/lists.json", feeds->dir);
    return stat(path, &file_info) == 0 &&
                   (unsigned long long)file_info.st_ino == feeds->lists_ino
               ? -1
               : CTUI_WM_FEEDS_LISTS;
  }

  if (!in_items) {
    if (strcmp(name, "feeds.json") != 0) {
      return -1;
    }

    snprintf(path, sizeof path, "%s/feeds.json", feeds->dir);
    return stat(path, &file_info) == 0 &&
                   (unsigned long long)file_info.st_ino == feeds->subs_ino
               ? -1
               : CTUI_WM_FEEDS_SUBS;
  }

  for (int i = 0; i < feeds->n; i++) {
    items_path(feeds->dir, feeds->feeds[i].url, path, sizeof path);
    const char *base = strrchr(path, '/') + 1;

    if (strcmp(base, name) != 0) {
      continue;
    }

    if (stat(path, &file_info) == 0 &&
        (unsigned long long)file_info.st_ino == feeds->feeds[i].ino) {
      return -1;
    }

    return i;
  }

  return -1;
}

int ctui_wm_feeds_reload_subs(CTUI_WM_FEEDS *feeds, char *err, size_t err_cap) {
  int fd = lock(feeds->dir);
  SUBS subs;
  int rc = subs_read(feeds->dir, &subs, &feeds->subs_ino, err, err_cap);

  if (rc == 0) {
    if (subs_apply(feeds, &subs) != 0) {
      snprintf(err, err_cap, "out of memory");
      rc = -1;
    }

    ctui_wm_feeds_subs_free(&subs);
  }

  unlock(fd);
  return rc;
}

void ctui_wm_feeds_shed(CTUI_WM_FEEDS_FEED *feed) {
  int unread = feed->unread;
  items_free(feed);
  feed->unread = unread;
}
