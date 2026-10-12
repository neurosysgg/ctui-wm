/* ctui-files' search answered from its index (ixsearch.h) */
/* realpath, fstatat */
#define _GNU_SOURCE

#include "ixsearch.h"

#include "metacache.h"

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* a meta field's column from the index: 0, or -1 when it has none */
static int column(CTUI_WM_FILES_IXSEARCH *x, int k) {
  if (x->col[k].state == 0) {
    char name[96];
    CTUI_WM_FILES_IX_INFO in;
    ctui_wm_files_index_info(x->ix, &in);
    snprintf(name, sizeof name, "col.%s",
             x->ff->fields[CTUI_WM_FILES_F_COUNT + k].name);
    x->col[k].state = -1;
    if (ctui_wm_files_index_sparse(x->ix, name, &x->col[k].col) == 0 &&
        (x->col[k].slot = malloc(sizeof(int) * ((size_t)in.files + 1)))) {
      memset(x->col[k].slot, 0xff, sizeof(int) * ((size_t)in.files + 1));
      for (int i = 0; i < x->col[k].col.n; i++) {
        x->col[k].slot[x->col[k].col.ids[i]] = i;
      }
      x->col[k].state = 1;
    }
  }
  return x->col[k].state == 1 ? 0 : -1;
}

/* the record being matched as the index has it: meta read it then */
static int indexed(const CTUI_WM_FILES_IXSEARCH *x, const void *record) {
  if (!x->meta || record != x->cur || x->cur_id < 0) {
    return 0;
  }
  int d = ctui_wm_files_index_file_dir(x->ix, x->cur_id);
  size_t n;
  return d >= 0 && x->seen[d] &&
         ctui_wm_files_index_name(x->ix, x->cur_id, &n)[0] != '.';
}

static void get(const void *record, int field, CTUI_QUERY_VALUE *v, char *buf,
                size_t cap, void *ud) {
  CTUI_WM_FILES_IXSEARCH *x = ud;
  CTUI_WM_FILES_FIELDS *ff = x->ff;
  if (field >= CTUI_WM_FILES_F_COUNT && indexed(x, record)) {
    int k = field - CTUI_WM_FILES_F_COUNT;
    x->from_index++;
    int i = column(x, k) == 0 ? x->col[k].slot[x->cur_id] : -1;
    if (i >= 0 && x->col[k].col.str) {
      v->s = x->col[k].col.str[i];
      v->has = 1;
    } else if (i >= 0) {
      v->n = x->col[k].col.num[i];
      v->has = 1;
    }
    return;
  }
  if (field >= CTUI_WM_FILES_F_COUNT) {
    x->read++;
    if (x->want_cache && ff->meta && !ff->cache) {
      ff->cache = ctui_wm_files_cache_open(ff->meta, NULL);
    }
    x->want_cache = 0;
  }
  ff->schema.get(record, field, v, buf, cap, ff);
}

int ctui_wm_files_ixsearch_init(CTUI_WM_FILES_IXSEARCH *x,
                                CTUI_WM_FILES_INDEX *ix,
                                CTUI_WM_FILES_FIELDS *ff, int cache) {
  memset(x, 0, sizeof *x);
  x->ix = ix;
  x->ff = ff;
  x->cur_id = -1;
  x->fresh = 1;
  x->want_cache = cache;
  x->schema = (CTUI_QUERY_SCHEMA){ff->fields, ff->schema.nfields, get, x};
  if (ctui_wm_files_index_dirs(ix) != 0) {
    return -1;
  }
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(ix, &in);
  x->min_entries = in.files / CTUI_WM_FILES_IX_SHARE;
  if (x->min_entries < CTUI_WM_FILES_IX_FLOOR) {
    x->min_entries = CTUI_WM_FILES_IX_FLOOR;
  }
  x->meta = ff->meta && in.meta_version == ff->meta->version &&
            in.meta_fields == ff->meta->nfields;
  /* which folders' files meta read when indexing: those with no dot-part
   * below their root (parents come first) */
  x->seen = malloc((size_t)in.dirs + 1);
  if (!x->seen) {
    return -1;
  }
  for (int d = 0; d < in.dirs; d++) {
    const CTUI_WM_FILES_IX_DIR *e = ctui_wm_files_index_dir(ix, d);
    x->seen[d] = e->parent < 0 || (x->seen[e->parent] && e->name[0] != '.');
  }
  return 0;
}

void ctui_wm_files_ixsearch_fini(CTUI_WM_FILES_IXSEARCH *x) {
  for (int k = 0; k < CTUI_WM_FILES_FIELDS_MAX; k++) {
    free(x->col[k].slot);
  }
  free(x->seen);
  free(x->first);
  free(x->ids);
  ctui_wm_files_index_changes_close(x->changes);
  memset(x, 0, sizeof *x);
}

/* the index's record of file id into f, named rel */
/* the columns a query needs: flags always (a folder's fields differ),
 * size and mtime for the fields that read them and for meta's (whose
 * values hold while both are as indexed); mode never (a match's line
 * gets it from the stat every match gets) */
typedef struct {
  const long long *size, *mtime, *flags;
} COLS;

static int columns(CTUI_WM_FILES_IXSEARCH *x, const CTUI_QUERY *q, COLS *c) {
  int used[CTUI_WM_FILES_FIELDS_MAX];
  int n = q ? ctui_query_fields(q, used, CTUI_WM_FILES_FIELDS_MAX) : 0;
  int want_size = 0, want_mtime = 0;
  for (int i = 0; i < n && i < CTUI_WM_FILES_FIELDS_MAX; i++) {
    int meta = used[i] >= CTUI_WM_FILES_F_COUNT;
    want_size |= meta || used[i] == CTUI_WM_FILES_F_SIZE ||
                 used[i] == CTUI_WM_FILES_F_EMPTY;
    want_mtime |= meta || used[i] == CTUI_WM_FILES_F_MODIFIED ||
                  used[i] == CTUI_WM_FILES_F_AGE;
  }
  c->flags = ctui_wm_files_index_dense(x->ix, "col.flags");
  c->size = want_size ? ctui_wm_files_index_dense(x->ix, "col.size") : NULL;
  c->mtime = want_mtime ? ctui_wm_files_index_dense(x->ix, "col.mtime") : NULL;
  return c->flags && (!want_size || c->size) && (!want_mtime || c->mtime) ? 0
                                                                          : -1;
}

/* the index's record of file id into f, named rel (what isn't loaded: 0) */
static void record(int id, const COLS *c, char *rel, CTUI_WM_FILE *f) {
  long long fl = c->flags[id];
  *f = (CTUI_WM_FILE){.name = rel,
                      .is_dir = (fl & CTUI_WM_FILES_IXF_DIR) != 0,
                      .is_link = (fl & CTUI_WM_FILES_IXF_LINK) != 0,
                      .broken = (fl & CTUI_WM_FILES_IXF_BROKEN) != 0,
                      .exec = (fl & CTUI_WM_FILES_IXF_EXEC) != 0};
  if (c->size) {
    f->size = c->size[id];
  }
  if (c->mtime) {
    long long ns = c->mtime[id];
    long long sub = (ns % 1000000000LL + 1000000000LL) % 1000000000LL;
    f->mtime = (time_t)((ns - sub) / 1000000000LL);
    f->mtime_nsec = (long)sub;
  }
}

/* f (the index's) still what's there now, as far as it was loaded */
static int same(const COLS *c, const CTUI_WM_FILE *f, const CTUI_WM_FILE *now) {
  return f->is_dir == now->is_dir && f->is_link == now->is_link &&
         f->broken == now->broken && f->exec == now->exec &&
         (!c->size || f->size == now->size) &&
         (!c->mtime ||
          (f->mtime == now->mtime && f->mtime_nsec == now->mtime_nsec));
}

/* --- freshness: what changed since the index was built --- */

/* the files of each folder (ids by folder, built the first time a folder
 * turns out changed) */
static int by_folder(CTUI_WM_FILES_IXSEARCH *x) {
  if (x->first) {
    return 0;
  }
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(x->ix, &in);
  x->first = calloc((size_t)in.dirs + 2, sizeof *x->first);
  x->ids = malloc(sizeof *x->ids * ((size_t)in.files + 1));
  if (!x->first || !x->ids) {
    return -1;
  }
  for (int id = 0; id < in.files; id++) {
    x->first[ctui_wm_files_index_file_dir(x->ix, id) + 2]++;
  }
  for (int d = 0; d <= in.dirs; d++) {
    x->first[d + 1] += x->first[d];
  }
  /* first[d + 1] counts up as d's ids land: then it's d's start */
  for (int id = 0; id < in.files; id++) {
    x->ids[x->first[ctui_wm_files_index_file_dir(x->ix, id) + 1]++] = id;
  }
  return 0;
}

typedef struct {
  const char *name;
  size_t len;
  int seen;
} KNOWN;

static int known_cmp(const void *a, const void *b) {
  const KNOWN *p = a, *q = b;
  size_t n = p->len < q->len ? p->len : q->len;
  int c = memcmp(p->name, q->name, n);
  return c ? c : (p->len > q->len) - (p->len < q->len);
}

/* a walk below a folder that's new since the index: its records named
 * from the search's start */
typedef struct {
  const CTUI_WM_FILES_WALK *w;
  const char *prefix;
  char name[PATH_MAX];
} UNDER;

static int under_found(void *ud, const CTUI_WM_FILE *f) {
  UNDER *u = ud;
  if ((size_t)snprintf(u->name, sizeof u->name, "%s/%s", u->prefix, f->name) >=
      sizeof u->name) {
    return 0;
  }
  CTUI_WM_FILE g = *f;
  g.name = u->name;
  return u->w->found ? u->w->found(u->w->ud, &g) : 0;
}

/* folder d (path its path, rel its path from the start) read again: what
 * the index doesn't have of it matched and passed on, new folders walked.
 * 0, 1 stopped by found() */
static int fresh_folder(CTUI_WM_FILES_IXSEARCH *x, int d, const char *path,
                        const char *rel, const struct stat *dst,
                        const CTUI_QUERY *q, const CTUI_WM_FILES_WALK *w,
                        CTUI_WM_FILES_WALK_STATS *st) {
  int n = x->first[d + 1] - x->first[d];
  KNOWN *k = malloc(sizeof *k * ((size_t)n + 1));
  int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  DIR *dir = fd >= 0 ? fdopendir(fd) : NULL;
  if (!k || !dir) {
    free(k);
    if (dir) {
      closedir(dir);
    } else if (fd >= 0) {
      close(fd);
    }
    return 0;
  }
  for (int i = 0; i < n; i++) {
    k[i].name =
        ctui_wm_files_index_name(x->ix, x->ids[x->first[d] + i], &k[i].len);
    k[i].seen = 0;
  }
  qsort(k, (size_t)n, sizeof *k, known_cmp);
  int rc = 0, added = 0, gone = 0;
  char name[PATH_MAX], sub[PATH_MAX * 2];
  struct dirent *de;
  while (rc == 0 && (de = readdir(dir)) != NULL) {
    const char *e = de->d_name;
    if (!strcmp(e, ".") || !strcmp(e, "..")) {
      continue;
    }
    KNOWN key = {e, strlen(e), 0};
    KNOWN *hit = bsearch(&key, k, (size_t)n, sizeof *k, known_cmp);
    if (hit) {
      hit->seen = 1;
      continue;
    }
    added++;
    CTUI_WM_FILE f;
    if ((e[0] == '.' && !w->hidden) ||
        (size_t)snprintf(name, sizeof name, "%s%s%s", rel, *rel ? "/" : "",
                         e) >= sizeof name ||
        ctui_wm_files_stat_at(fd, e, &f) != 0) {
      continue;
    }
    f.name = name;
    if (!q || ctui_query_match(q, &f)) {
      st->found++;
      if (w->found && w->found(w->ud, &f)) {
        rc = 1;
      }
    }
    /* a new folder: all of it is new (the walk's rules: not a link, not
     * node_modules / .git, not another device) */
    struct stat sst;
    if (rc == 0 && f.is_dir && !f.is_link && strcmp(e, "node_modules") &&
        strcmp(e, ".git") && fstatat(fd, e, &sst, AT_SYMLINK_NOFOLLOW) == 0 &&
        sst.st_dev == dst->st_dev) {
      UNDER u = {w, name, ""};
      CTUI_WM_FILES_WALK uw = {
          .hidden = w->hidden, .found = under_found, .ud = &u};
      CTUI_WM_FILES_WALK_STATS ws;
      snprintf(sub, sizeof sub, "%s/%s", path, e);
      rc = ctui_wm_files_walk(sub, q, &uw, &ws) == 1;
      st->found += ws.found;
      st->folders += ws.folders;
    }
  }
  for (int i = 0; i < n; i++) {
    gone += !k[i].seen;
  }
  closedir(dir);
  free(k);
  ctui_wm_files_index_changes_note(
      x->changes, path,
      (long long)dst->st_mtim.tv_sec * 1000000000LL + dst->st_mtim.tv_nsec,
      added, gone);
  x->changed++;
  return rc;
}

/* the folders to check, stat'ed side by side: each one's mtime now, -1
 * when it's gone (or no longer a folder) */
typedef struct {
  const int *list;
  int from, to;
  const char *abs, *names;
  const size_t *off;
  long long *mtime;
} SLICE;

static void folder_path(const char *abs, const char *rel, char *out,
                        size_t cap) {
  size_t al = strlen(abs);
  snprintf(out, cap, "%s%s%s", abs,
           *rel && !(al && abs[al - 1] == '/') ? "/" : "", rel);
}

static void *stat_slice(void *arg) {
  SLICE *s = arg;
  char path[PATH_MAX * 2];
  for (int i = s->from; i < s->to; i++) {
    struct stat st;
    folder_path(s->abs, s->names + s->off[s->list[i]], path, sizeof path);
    s->mtime[i] =
        stat(path, &st) == 0 && S_ISDIR(st.st_mode)
            ? (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec
            : -1;
  }
  return NULL;
}

/* a stat costs ~1.3 us (a deep path looked up): 89k folders 115 ms on
 * one thread */
#define STAT_THREADS 4

/* every folder below the start stat'ed: the ones whose mtime isn't the
 * index's read again. 0, 1 stopped by found() */
static int fresh(CTUI_WM_FILES_IXSEARCH *x, const char *abs, int d0,
                 const unsigned char *below, const char *names,
                 const size_t *off, const CTUI_QUERY *q,
                 const CTUI_WM_FILES_WALK *w, CTUI_WM_FILES_WALK_STATS *st) {
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(x->ix, &in);
  if (!x->changes) {
    x->changes =
        ctui_wm_files_index_changes_open(ctui_wm_files_index_file(x->ix));
  }
  int *list = malloc(sizeof *list * ((size_t)in.dirs + 1)), n = 0;
  long long *mtime = malloc(sizeof *mtime * ((size_t)in.dirs + 1));
  if (!list || !mtime) {
    free(list);
    free(mtime);
    return 0;
  }
  for (int d = d0; d < in.dirs; d++) {
    if (below[d]) {
      list[n++] = d;
    }
  }
  SLICE sl[STAT_THREADS] = {{0}};
  pthread_t th[STAT_THREADS];
  int threads = n >= 4096 ? STAT_THREADS : 1, started[STAT_THREADS] = {0};
  for (int t = 0; t < threads; t++) {
    sl[t] = (SLICE){
        list, n * t / threads, n * (t + 1) / threads, abs, names, off, mtime};
    started[t] = t > 0 && pthread_create(&th[t], NULL, stat_slice, &sl[t]) == 0;
    if (t > 0 && !started[t]) {
      stat_slice(&sl[t]); /* no thread: here */
    }
  }
  stat_slice(&sl[0]);
  for (int t = 1; t < threads; t++) {
    if (started[t]) {
      pthread_join(th[t], NULL);
    }
  }
  char path[PATH_MAX * 2];
  int rc = 0;
  for (int i = 0; i < n && rc == 0; i++) {
    int d = list[i];
    struct stat dst;
    /* gone: its entries were dropped when they matched */
    if (mtime[i] < 0 ||
        mtime[i] == ctui_wm_files_index_dir(x->ix, d)->mtime_ns) {
      continue;
    }
    folder_path(abs, names + off[d], path, sizeof path);
    if (stat(path, &dst) != 0 || by_folder(x) != 0) {
      continue;
    }
    rc = fresh_folder(x, d, path, names + off[d], &dst, q, w, st);
  }
  free(list);
  free(mtime);
  return rc;
}

int ctui_wm_files_ixsearch_run(CTUI_WM_FILES_IXSEARCH *x, const char *dir,
                               const CTUI_QUERY *q, const CTUI_WM_FILES_WALK *w,
                               CTUI_WM_FILES_WALK_STATS *st) {
  *st = (CTUI_WM_FILES_WALK_STATS){0};
  char abs[PATH_MAX];
  int d0 = realpath(dir, abs) ? ctui_wm_files_index_find_dir(x->ix, abs) : -1;
  if (d0 < 0 || ctui_wm_files_index_dir(x->ix, d0)->count < x->min_entries ||
      ctui_wm_files_index_tables(x->ix) != 0) {
    return -1;
  }
  /* the walk stays on its start's device: so did the index's, from its
   * root */
  int root = d0;
  while (ctui_wm_files_index_dir(x->ix, root)->parent >= 0) {
    root = ctui_wm_files_index_dir(x->ix, root)->parent;
  }
  struct stat ds, rs;
  if (stat(abs, &ds) != 0 ||
      stat(ctui_wm_files_index_dir(x->ix, root)->name, &rs) != 0 ||
      ds.st_dev != rs.st_dev) {
    return -1;
  }
  COLS cols;
  if (columns(x, q, &cols) != 0) {
    return -1;
  }
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(x->ix, &in);
  /* the folders below the start, each with its path from it ("" the
   * start itself); a dot-folder's (and what's in it) only with hidden */
  size_t *off = malloc(sizeof *off * ((size_t)in.dirs + 1));
  size_t *len = malloc(sizeof *len * ((size_t)in.dirs + 1));
  unsigned char *below = calloc((size_t)in.dirs + 1, 1);
  size_t bn = 1, bcap = 4096;
  char *names = malloc(bcap);
  if (!off || !len || !below || !names) {
    free(off);
    free(len);
    free(below);
    free(names);
    return -1;
  }
  names[0] = '\0';
  off[d0] = 0;
  len[d0] = 0;
  below[d0] = 1;
  st->folders = 1;
  for (int d = d0 + 1; d < in.dirs; d++) {
    const CTUI_WM_FILES_IX_DIR *e = ctui_wm_files_index_dir(x->ix, d);
    if (e->parent < d0 || !below[e->parent] ||
        (e->name[0] == '.' && !w->hidden)) {
      continue;
    }
    const char *up = names + off[e->parent];
    size_t n = strlen(up) + 1 + strlen(e->name) + 1;
    if (bn + n > bcap) {
      while (bn + n > bcap) {
        bcap *= 2;
      }
      char *g = realloc(names, bcap);
      if (!g) {
        free(off);
        free(len);
        free(below);
        free(names);
        return -1;
      }
      names = g;
      up = names + off[e->parent];
    }
    off[d] = bn;
    len[d] = (size_t)snprintf(names + bn, bcap - bn, "%s%s%s", up,
                              *up ? "/" : "", e->name);
    bn += len[d] + 1;
    below[d] = 1;
    st->folders++;
  }
  size_t al = strlen(abs);
  int rc = 0;
  char rel[PATH_MAX], path[PATH_MAX * 2];
  for (int id = 0; id < in.files && rc == 0; id++) {
    int d = ctui_wm_files_index_file_dir(x->ix, id);
    size_t nl;
    const char *name = ctui_wm_files_index_name(x->ix, id, &nl);
    if (!below[d] || (name[0] == '.' && !w->hidden)) {
      continue;
    }
    /* the folder's path, "/", the name (no snprintf: this runs for
     * every entry below the start) */
    size_t ul = len[d];
    if (ul + 1 + nl >= sizeof rel) {
      continue;
    }
    memcpy(rel, names + off[d], ul);
    rel[ul] = '/';
    memcpy(rel + ul + (ul > 0), name, nl);
    rel[ul + (ul > 0) + nl] = '\0';
    record(id, &cols, rel, &x->rec);
    x->cur = &x->rec;
    x->cur_id = id;
    if (q && !ctui_query_match(q, &x->rec)) {
      continue;
    }
    /* as it is now: gone, or changed (matched again from the file) */
    snprintf(path, sizeof path, "%s%s%s", abs,
             al && abs[al - 1] == '/' ? "" : "/", rel);
    if (ctui_wm_files_stat_at(AT_FDCWD, path, &x->now) != 0) {
      continue;
    }
    /* passed on as it is now (its line's mtime and mode); the index's
     * meta still stands for it while nothing it was matched by changed */
    x->now.name = rel;
    if (same(&cols, &x->rec, &x->now)) {
      /* meta's values only when size and mtime were there to compare
       * (--fields may name what the query doesn't) */
      x->cur = cols.size && cols.mtime ? &x->now : NULL;
    } else {
      x->cur = NULL;
      x->cur_id = -1;
      if (q && !ctui_query_match(q, &x->now)) {
        continue;
      }
    }
    st->found++;
    if (w->found && w->found(w->ud, &x->now)) {
      rc = 1;
    }
    if (w->progress && st->found % 4096 == 0) {
      w->progress(w->ud, st);
    }
  }
  x->cur = NULL;
  x->cur_id = -1;
  if (rc == 0 && x->fresh) {
    rc = fresh(x, abs, d0, below, names, off, q, w, st);
  }
  free(off);
  free(len);
  free(below);
  free(names);
  if (w->progress) {
    w->progress(w->ud, st);
  }
  return rc;
}
