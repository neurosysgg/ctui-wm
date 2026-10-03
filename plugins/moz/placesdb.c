/* mkdtemp, strdup are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "placesdb.h"

#include <errno.h>
#include <fcntl.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* folders in folders followed this deep at most */
#define DEPTH_MAX 16

/* src copied to dst: 0, 1 if there's no src, -1 */
static int copy(const char *src, const char *dst) {
  int in = open(src, O_RDONLY | O_CLOEXEC);
  if (in < 0) {
    return errno == ENOENT ? 1 : -1;
  }
  int out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  int ok = out >= 0;
  char buf[1 << 16];
  for (ssize_t r; ok && (r = read(in, buf, sizeof buf)) != 0;) {
    ok = r > 0 && write(out, buf, (size_t)r) == r;
  }
  close(in);
  if (out >= 0 && close(out) != 0) {
    ok = 0;
  }
  return ok ? 0 : -1;
}

/* the scratch copy: its folder and database file */
typedef struct {
  char dir[64], db[128];
  sqlite3 *h;
} COPY;

static void copy_drop(COPY *c) {
  if (c->h) {
    sqlite3_close(c->h);
  }
  static const char *const parts[] = {"", "-wal", "-shm", "-journal"};
  for (size_t i = 0; c->dir[0] && i < sizeof parts / sizeof *parts; i++) {
    char p[160];
    snprintf(p, sizeof p, "%s%s", c->db, parts[i]);
    unlink(p);
  }
  if (c->dir[0]) {
    rmdir(c->dir);
  }
}

/* the profile at dir's places.sqlite (and its log) copied and opened:
 * 0, or -1 with why in err (nothing left behind) */
static int copy_open(const char *dir, COPY *c, char *err, size_t err_cap) {
  memset(c, 0, sizeof *c);
  const char *tmp = getenv("TMPDIR");
  snprintf(c->dir, sizeof c->dir, "%s/ctui-places-XXXXXX",
           tmp && tmp[0] == '/' && strlen(tmp) < 40 ? tmp : "/tmp");
  if (!mkdtemp(c->dir)) {
    snprintf(err, err_cap, "a scratch folder: %s", strerror(errno));
    c->dir[0] = '\0';
    return -1;
  }
  snprintf(c->db, sizeof c->db, "%s/places.sqlite", c->dir);
  char src[4096], wal[160];
  snprintf(src, sizeof src, "%s/places.sqlite", dir);
  int r = copy(src, c->db);
  if (r != 0) {
    snprintf(err, err_cap, "%s: %s", src,
             r > 0 ? "not there (not a Firefox / Zen profile?)"
                   : "can't be copied");
    copy_drop(c);
    return -1;
  }
  snprintf(src, sizeof src, "%s/places.sqlite-wal", dir);
  snprintf(wal, sizeof wal, "%s-wal", c->db);
  if (copy(src, wal) < 0) {
    snprintf(err, err_cap, "%s: can't be copied", src);
    copy_drop(c);
    return -1;
  }
  if (sqlite3_open_v2(c->db, &c->h, SQLITE_OPEN_READWRITE, NULL) != SQLITE_OK) {
    snprintf(err, err_cap, "places.sqlite: %s",
             c->h ? sqlite3_errmsg(c->h) : "can't be opened");
    copy_drop(c);
    return -1;
  }
  sqlite3_busy_timeout(c->h, 2000);
  return 0;
}

/* a column as a new string ("" for NULL), NULL without memory */
static char *text(sqlite3_stmt *st, int col) {
  const unsigned char *t = sqlite3_column_text(st, col);
  return strdup(t ? (const char *)t : "");
}

/* --- bookmarks --- */

typedef struct {
  long long id, parent;
  int type; /* 1 a link, 2 a folder, 3 a separator */
  char *title, *url, *guid;
} ROW;

typedef struct {
  ROW *r;
  int n;
  CTUI_WM_PLACES_MARK *out;
  int nout, cap, oom;
} TREE;

static void put(TREE *t, const char *url, const char *title, int depth) {
  if (t->oom) {
    return;
  }
  if (t->nout == t->cap) {
    int c = t->cap ? t->cap * 2 : 64;
    CTUI_WM_PLACES_MARK *g = realloc(t->out, sizeof *g * (size_t)c);
    if (!g) {
      t->oom = 1;
      return;
    }
    t->out = g;
    t->cap = c;
  }
  CTUI_WM_PLACES_MARK *m = &t->out[t->nout];
  m->url = url ? strdup(url) : NULL;
  m->title = strdup(title);
  m->depth = depth;
  if ((url && !m->url) || !m->title) {
    free(m->url);
    free(m->title);
    t->oom = 1;
    return;
  }
  t->nout++;
}

/* what folder id holds (the rows are in their order), at depth */
static void walk(TREE *t, long long id, int depth) {
  for (int i = 0; i < t->n && depth < DEPTH_MAX; i++) {
    const ROW *r = &t->r[i];
    if (r->parent != id) {
      continue;
    }
    if (r->type == 1 && r->url[0] && strncmp(r->url, "place:", 6)) {
      put(t, r->url, r->title[0] ? r->title : r->url, depth);
    } else if (r->type == 2) {
      put(t, NULL, r->title[0] ? r->title : "(untitled)", depth);
      walk(t, r->id, depth + 1);
    }
  }
}

int ctui_wm_moz_places_bookmarks(const char *dir, CTUI_WM_PLACES_MARK **out,
                                 int *n, char *err, size_t err_cap) {
  *out = NULL;
  *n = 0;
  COPY c;
  if (copy_open(dir, &c, err, err_cap) != 0) {
    return -1;
  }
  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(c.h,
                         "SELECT b.id, b.parent, b.type, b.title, p.url, "
                         "b.guid FROM moz_bookmarks b LEFT JOIN moz_places p "
                         "ON p.id = b.fk ORDER BY b.parent, b.position",
                         -1, &st, NULL) != SQLITE_OK) {
    snprintf(err, err_cap, "places.sqlite: %s", sqlite3_errmsg(c.h));
    copy_drop(&c);
    return -1;
  }
  TREE t = {0};
  int cap = 0, rc;
  while ((rc = sqlite3_step(st)) == SQLITE_ROW && !t.oom) {
    if (t.n == cap) {
      cap = cap ? cap * 2 : 256;
      ROW *g = realloc(t.r, sizeof *g * (size_t)cap);
      if (!g) {
        t.oom = 1;
        break;
      }
      t.r = g;
    }
    ROW *r = &t.r[t.n];
    r->id = sqlite3_column_int64(st, 0);
    r->parent = sqlite3_column_int64(st, 1);
    r->type = sqlite3_column_int(st, 2);
    r->title = text(st, 3);
    r->url = text(st, 4);
    r->guid = text(st, 5);
    t.n++;
    t.oom = !r->title || !r->url || !r->guid;
  }
  if (rc != SQLITE_DONE && !t.oom) {
    snprintf(err, err_cap, "places.sqlite: %s", sqlite3_errmsg(c.h));
  }
  sqlite3_finalize(st);
  int ok = rc == SQLITE_DONE && !t.oom;
  /* the roots by their fixed ids, in the browser's own order */
  static const char *const roots[][2] = {{"toolbar_____", "Bookmarks Toolbar"},
                                         {"menu________", "Bookmarks Menu"},
                                         {"unfiled_____", "Other Bookmarks"},
                                         {"mobile______", "Mobile Bookmarks"}};
  for (size_t k = 0; ok && k < sizeof roots / sizeof *roots; k++) {
    for (int i = 0; i < t.n; i++) {
      if (strcmp(t.r[i].guid, roots[k][0])) {
        continue;
      }
      int at = t.nout;
      put(&t, NULL, roots[k][1], 0);
      walk(&t, t.r[i].id, 1);
      if (t.nout == at + 1) {
        /* an empty one left out */
        t.nout--;
        free(t.out[t.nout].title);
      }
      break;
    }
  }
  for (int i = 0; i < t.n; i++) {
    free(t.r[i].title);
    free(t.r[i].url);
    free(t.r[i].guid);
  }
  free(t.r);
  copy_drop(&c);
  if (!ok || t.oom) {
    if (t.oom) {
      snprintf(err, err_cap, "out of memory");
    }
    ctui_wm_moz_places_marks_free(t.out, t.nout);
    return -1;
  }
  *out = t.out;
  *n = t.nout;
  return 0;
}

void ctui_wm_moz_places_marks_free(CTUI_WM_PLACES_MARK *m, int n) {
  for (int i = 0; m && i < n; i++) {
    free(m[i].url);
    free(m[i].title);
  }
  free(m);
}

/* --- history --- */

int ctui_wm_moz_places_history(const char *dir, long long since, int max,
                               CTUI_WM_PLACES_VISIT **out, int *n, char *err,
                               size_t err_cap) {
  *out = NULL;
  *n = 0;
  COPY c;
  if (copy_open(dir, &c, err, err_cap) != 0) {
    return -1;
  }
  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(c.h,
                         "SELECT url, title, last_visit_date FROM moz_places "
                         "WHERE last_visit_date >= ? AND hidden = 0 AND "
                         "url NOT LIKE 'place:%' ORDER BY last_visit_date "
                         "DESC LIMIT ?",
                         -1, &st, NULL) != SQLITE_OK) {
    snprintf(err, err_cap, "places.sqlite: %s", sqlite3_errmsg(c.h));
    copy_drop(&c);
    return -1;
  }
  /* its times are microseconds */
  sqlite3_bind_int64(st, 1, since * 1000000);
  sqlite3_bind_int(st, 2, max > 0 ? max : 0);
  CTUI_WM_PLACES_VISIT *v = NULL;
  int k = 0, cap = 0, oom = 0, rc;
  while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
    if (k == cap) {
      cap = cap ? cap * 2 : 256;
      CTUI_WM_PLACES_VISIT *g = realloc(v, sizeof *g * (size_t)cap);
      if (!g) {
        oom = 1;
        break;
      }
      v = g;
    }
    v[k].url = text(st, 0);
    v[k].title = text(st, 1);
    v[k].when = sqlite3_column_int64(st, 2) / 1000000;
    if (!v[k].url || !v[k].title) {
      free(v[k].url);
      free(v[k].title);
      oom = 1;
      break;
    }
    k++;
  }
  if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
    snprintf(err, err_cap, "places.sqlite: %s", sqlite3_errmsg(c.h));
  } else if (oom) {
    snprintf(err, err_cap, "out of memory");
  }
  sqlite3_finalize(st);
  copy_drop(&c);
  if (oom || (rc != SQLITE_DONE && rc != SQLITE_ROW)) {
    ctui_wm_moz_places_visits_free(v, k);
    return -1;
  }
  *out = v;
  *n = k;
  return 0;
}

void ctui_wm_moz_places_visits_free(CTUI_WM_PLACES_VISIT *v, int n) {
  for (int i = 0; v && i < n; i++) {
    free(v[i].url);
    free(v[i].title);
  }
  free(v);
}
