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

  for (ssize_t got; ok && (got = read(in, buf, sizeof buf)) != 0;) {
    ok = got > 0 && write(out, buf, (size_t)got) == got;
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

static void copy_drop(COPY *db_copy) {
  if (db_copy->h) {
    sqlite3_close(db_copy->h);
  }

  static const char *const parts[] = {"", "-wal", "-shm", "-journal"};
  for (size_t i = 0; db_copy->dir[0] && i < sizeof parts / sizeof *parts; i++) {
    char path[160];
    snprintf(path, sizeof path, "%s%s", db_copy->db, parts[i]);
    unlink(path);
  }

  if (db_copy->dir[0]) {
    rmdir(db_copy->dir);
  }
}

/* the profile at dir's places.sqlite (and its log) copied and opened:
 * 0, or -1 with why in err (nothing left behind) */
static int copy_open(const char *dir, COPY *db_copy, char *err,
                     size_t err_cap) {
  memset(db_copy, 0, sizeof *db_copy);
  const char *tmp = getenv("TMPDIR");

  snprintf(db_copy->dir, sizeof db_copy->dir, "%s/ctui-places-XXXXXX",
           tmp && tmp[0] == '/' && strlen(tmp) < 40 ? tmp : "/tmp");
  if (!mkdtemp(db_copy->dir)) {
    snprintf(err, err_cap, "a scratch folder: %s", strerror(errno));
    db_copy->dir[0] = '\0';
    return -1;
  }

  snprintf(db_copy->db, sizeof db_copy->db, "%s/places.sqlite", db_copy->dir);
  char src[4096];
  char wal[160];
  snprintf(src, sizeof src, "%s/places.sqlite", dir);
  int rc = copy(src, db_copy->db);

  if (rc != 0) {
    snprintf(err, err_cap, "%s: %s", src,
             rc > 0 ? "not there (not a Firefox / Zen profile?)"
                    : "can't be copied");
    copy_drop(db_copy);
    return -1;
  }

  snprintf(src, sizeof src, "%s/places.sqlite-wal", dir);
  snprintf(wal, sizeof wal, "%s-wal", db_copy->db);

  if (copy(src, wal) < 0) {
    snprintf(err, err_cap, "%s: can't be copied", src);
    copy_drop(db_copy);
    return -1;
  }

  if (sqlite3_open_v2(db_copy->db, &db_copy->h, SQLITE_OPEN_READWRITE, NULL) !=
      SQLITE_OK) {
    snprintf(err, err_cap, "places.sqlite: %s",
             db_copy->h ? sqlite3_errmsg(db_copy->h) : "can't be opened");
    copy_drop(db_copy);
    return -1;
  }

  sqlite3_busy_timeout(db_copy->h, 2000);
  return 0;
}

/* a column as a new string ("" for NULL), NULL without memory */
static char *text(sqlite3_stmt *st, int col) {
  const unsigned char *trie_at = sqlite3_column_text(st, col);
  return strdup(trie_at ? (const char *)trie_at : "");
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

static void put(TREE *tree, const char *url, const char *title, int depth) {
  if (tree->oom) {
    return;
  }

  if (tree->nout == tree->cap) {
    int new_cap = tree->cap ? tree->cap * 2 : 64;
    CTUI_WM_PLACES_MARK *mark =
        realloc(tree->out, sizeof *mark * (size_t)new_cap);

    if (!mark) {
      tree->oom = 1;
      return;
    }

    tree->out = mark;
    tree->cap = new_cap;
  }

  CTUI_WM_PLACES_MARK *places_mark = &tree->out[tree->nout];
  places_mark->url = url ? strdup(url) : NULL;
  places_mark->title = strdup(title);
  places_mark->depth = depth;

  if ((url && !places_mark->url) || !places_mark->title) {
    free(places_mark->url);
    free(places_mark->title);
    tree->oom = 1;

    return;
  }

  tree->nout++;
}

/* what folder id holds (the rows are in their order), at depth */
static void walk(TREE *tree, long long id, int depth) {
  for (int i = 0; i < tree->n && depth < DEPTH_MAX; i++) {
    const ROW *row = &tree->r[i];
    if (row->parent != id) {
      continue;
    }

    if (row->type == 1 && row->url[0] && strncmp(row->url, "place:", 6)) {
      put(tree, row->url, row->title[0] ? row->title : row->url, depth);
    }

    else if (row->type == 2) {
      put(tree, NULL, row->title[0] ? row->title : "(untitled)", depth);
      walk(tree, row->id, depth + 1);
    }
  }
}

int ctui_wm_moz_places_bookmarks(const char *dir, CTUI_WM_PLACES_MARK **out,
                                 int *count, char *err, size_t err_cap) {
  *out = NULL;
  *count = 0;
  COPY db_copy;

  if (copy_open(dir, &db_copy, err, err_cap) != 0) {
    return -1;
  }

  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(db_copy.h,
                         "SELECT b.id, b.parent, b.type, b.title, p.url, "
                         "b.guid FROM moz_bookmarks b LEFT JOIN moz_places p "
                         "ON p.id = b.fk ORDER BY b.parent, b.position",
                         -1, &st, NULL) != SQLITE_OK) {
    snprintf(err, err_cap, "places.sqlite: %s", sqlite3_errmsg(db_copy.h));
    copy_drop(&db_copy);
    return -1;
  }

  TREE tree = {0};
  int cap = 0;
  int rc;

  while ((rc = sqlite3_step(st)) == SQLITE_ROW && !tree.oom) {
    if (tree.n == cap) {
      cap = cap ? cap * 2 : 256;
      ROW *row = realloc(tree.r, sizeof *row * (size_t)cap);

      if (!row) {
        tree.oom = 1;
        break;
      }

      tree.r = row;
    }

    ROW *row = &tree.r[tree.n];
    row->id = sqlite3_column_int64(st, 0);
    row->parent = sqlite3_column_int64(st, 1);
    row->type = sqlite3_column_int(st, 2);
    row->title = text(st, 3);
    row->url = text(st, 4);
    row->guid = text(st, 5);
    tree.n++;
    tree.oom = !row->title || !row->url || !row->guid;
  }

  if (rc != SQLITE_DONE && !tree.oom) {
    snprintf(err, err_cap, "places.sqlite: %s", sqlite3_errmsg(db_copy.h));
  }

  sqlite3_finalize(st);
  int ok = rc == SQLITE_DONE && !tree.oom;
  /* the roots by their fixed ids, in the browser's own order */
  static const char *const roots[][2] = {{"toolbar_____", "Bookmarks Toolbar"},
                                         {"menu________", "Bookmarks Menu"},
                                         {"unfiled_____", "Other Bookmarks"},
                                         {"mobile______", "Mobile Bookmarks"}};

  for (size_t k = 0; ok && k < sizeof roots / sizeof *roots; k++) {
    for (int i = 0; i < tree.n; i++) {
      if (strcmp(tree.r[i].guid, roots[k][0])) {
        continue;
      }

      int at = tree.nout;
      put(&tree, NULL, roots[k][1], 0);
      walk(&tree, tree.r[i].id, 1);

      if (tree.nout == at + 1) {
        /* an empty one left out */
        tree.nout--;
        free(tree.out[tree.nout].title);
      }

      break;
    }
  }

  for (int i = 0; i < tree.n; i++) {
    free(tree.r[i].title);
    free(tree.r[i].url);
    free(tree.r[i].guid);
  }

  free(tree.r);
  copy_drop(&db_copy);

  if (!ok || tree.oom) {
    if (tree.oom) {
      snprintf(err, err_cap, "out of memory");
    }

    ctui_wm_moz_places_marks_free(tree.out, tree.nout);
    return -1;
  }

  *out = tree.out;
  *count = tree.nout;
  return 0;
}

void ctui_wm_moz_places_marks_free(CTUI_WM_PLACES_MARK *mark, int count) {
  for (int i = 0; mark && i < count; i++) {
    free(mark[i].url);
    free(mark[i].title);
  }

  free(mark);
}

/* --- history --- */

int ctui_wm_moz_places_history(const char *dir, long long since, int max,
                               CTUI_WM_PLACES_VISIT **out, int *count,
                               char *err, size_t err_cap) {
  *out = NULL;
  *count = 0;
  COPY db_copy;

  if (copy_open(dir, &db_copy, err, err_cap) != 0) {
    return -1;
  }

  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(db_copy.h,
                         "SELECT url, title, last_visit_date FROM moz_places "
                         "WHERE last_visit_date >= ? AND hidden = 0 AND "
                         "url NOT LIKE 'place:%' ORDER BY last_visit_date "
                         "DESC LIMIT ?",
                         -1, &st, NULL) != SQLITE_OK) {
    snprintf(err, err_cap, "places.sqlite: %s", sqlite3_errmsg(db_copy.h));
    copy_drop(&db_copy);
    return -1;
  }

  /* its times are microseconds */
  sqlite3_bind_int64(st, 1, since * 1000000);
  sqlite3_bind_int(st, 2, max > 0 ? max : 0);
  CTUI_WM_PLACES_VISIT *visit = NULL;
  int slot = 0;
  int cap = 0;
  int oom = 0;
  int rc;

  while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
    if (slot == cap) {
      cap = cap ? cap * 2 : 256;
      CTUI_WM_PLACES_VISIT *places_visit =
          realloc(visit, sizeof *places_visit * (size_t)cap);

      if (!places_visit) {
        oom = 1;
        break;
      }

      visit = places_visit;
    }

    visit[slot].url = text(st, 0);
    visit[slot].title = text(st, 1);
    visit[slot].when = sqlite3_column_int64(st, 2) / 1000000;

    if (!visit[slot].url || !visit[slot].title) {
      free(visit[slot].url);
      free(visit[slot].title);
      oom = 1;
      break;
    }

    slot++;
  }

  if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
    snprintf(err, err_cap, "places.sqlite: %s", sqlite3_errmsg(db_copy.h));
  }

  else if (oom) {
    snprintf(err, err_cap, "out of memory");
  }

  sqlite3_finalize(st);
  copy_drop(&db_copy);

  if (oom || (rc != SQLITE_DONE && rc != SQLITE_ROW)) {
    ctui_wm_moz_places_visits_free(visit, slot);
    return -1;
  }

  *out = visit;
  *count = slot;
  return 0;
}

void ctui_wm_moz_places_visits_free(CTUI_WM_PLACES_VISIT *visit, int count) {
  for (int i = 0; visit && i < count; i++) {
    free(visit[i].url);
    free(visit[i].title);
  }

  free(visit);
}
