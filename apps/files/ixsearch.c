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

static int by_folder(CTUI_WM_FILES_IXSEARCH *x);

/* the index's column name into c: 0, or -1 when it has none */
static int load(CTUI_WM_FILES_IXSEARCH *x, const char *name,
                CTUI_WM_FILES_IXCOL *c) {
  if (c->state == 0) {
    CTUI_WM_FILES_IX_INFO in;
    ctui_wm_files_index_info(x->ix, &in);
    c->state = -1;
    if (ctui_wm_files_index_sparse(x->ix, name, &c->col) == 0 &&
        (c->slot = malloc(sizeof(int) * ((size_t)in.files + 1)))) {
      memset(c->slot, 0xff, sizeof(int) * ((size_t)in.files + 1));
      for (int i = 0; i < c->col.n; i++) {
        c->slot[c->col.ids[i]] = i;
      }
      c->state = 1;
    }
  }
  return c->state == 1 ? 0 : -1;
}

/* a meta field's column: 0, or -1 when it has none */
static int column(CTUI_WM_FILES_IXSEARCH *x, int k) {
  char name[96];
  snprintf(name, sizeof name, "col.%s",
           x->ff->fields[CTUI_WM_FILES_F_COUNT + k].name);
  return load(x, name, &x->col[k]);
}

/* file id's value in c: its slot, -1 none */
static int slot(const CTUI_WM_FILES_IXCOL *c, int id) {
  return c->state == 1 ? c->slot[id] : -1;
}

/* the files ctui-files set attributes on since the rebuild, as ids */
static void overrides(CTUI_WM_FILES_IXSEARCH *x) {
  if (x->over_state) {
    return;
  }
  x->over_state = 1;
  const CTUI_WM_FILES_XATTRS *a;
  const char *path;
  for (int i = 0;
       (path = ctui_wm_files_index_changes_file(x->changes, i, &a)) != NULL;
       i++) {
    /* the folder, then the name among its files */
    const char *slash = strrchr(path, '/');
    char dir[PATH_MAX];
    if (!slash || slash == path ||
        (size_t)snprintf(dir, sizeof dir, "%.*s", (int)(slash - path), path) >=
            sizeof dir) {
      continue;
    }
    int d = ctui_wm_files_index_find_dir(x->ix, dir), id = -1;
    for (int k = d >= 0 && by_folder(x) == 0 ? x->first[d] : 0;
         d >= 0 && k < x->first[d + 1] && id < 0; k++) {
      size_t n;
      const char *name = ctui_wm_files_index_name(x->ix, x->ids[k], &n);
      if (n == strlen(slash + 1) && !memcmp(name, slash + 1, n)) {
        id = x->ids[k];
      }
    }
    int *gi = id >= 0 ? realloc(x->over_id, sizeof *gi * (size_t)(x->nover + 1))
                      : NULL;
    if (gi) {
      x->over_id = gi;
    }
    const CTUI_WM_FILES_XATTRS **gx =
        gi ? realloc(x->over_x, sizeof *gx * (size_t)(x->nover + 1)) : NULL;
    if (gx) {
      x->over_x = gx;
      /* kept ascending */
      int at = x->nover;
      while (at > 0 && x->over_id[at - 1] > id) {
        x->over_id[at] = x->over_id[at - 1];
        x->over_x[at] = x->over_x[at - 1];
        at--;
      }
      x->over_id[at] = id;
      x->over_x[at] = a;
      x->nover++;
    }
  }
}

/* file id's attributes as the index (and what ctui-files set since) has
 * them */
static void attributes(CTUI_WM_FILES_IXSEARCH *x, int id,
                       CTUI_WM_FILES_XATTRS *a) {
  overrides(x);
  for (int lo = 0, hi = x->nover; lo < hi;) {
    int mid = (lo + hi) / 2;
    if (x->over_id[mid] == id) {
      *a = *x->over_x[mid];
      return;
    }
    if (x->over_id[mid] < id) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  a->tags[0] = a->comment[0] = '\0';
  a->rating = -1;
  int i;
  if ((i = slot(&x->xcol[0], id)) >= 0) {
    snprintf(a->tags, sizeof a->tags, "%s", x->xcol[0].col.str[i]);
  }
  if ((i = slot(&x->xcol[1], id)) >= 0) {
    a->rating = (int)x->xcol[1].col.num[i];
  }
  if ((i = slot(&x->xcol[2], id)) >= 0) {
    snprintf(a->comment, sizeof a->comment, "%s", x->xcol[2].col.str[i]);
  }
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
  /* the attributes: every entry's in the index (when it has them) */
  if (ctui_wm_files_xattr_field(ff, field) && !x->xattrs) {
    x->xattrs = load(x, "col.xtags", &x->xcol[0]) == 0 &&
                        load(x, "col.rating", &x->xcol[1]) == 0 &&
                        load(x, "col.comment", &x->xcol[2]) == 0
                    ? 1
                    : -1;
  }
  if (ctui_wm_files_xattr_field(ff, field) && record == x->cur &&
      x->cur_id >= 0 && x->xattrs == 1) {
    /* kept in x: a text value points into it after we return */
    CTUI_WM_FILES_XATTRS *a = &x->attr;
    CTUI_QUERY_VALUE base = {0};
    attributes(x, x->cur_id, a);
    if (field == ff->tag_field) {
      /* a note's own tags: meta's column, or the file (a dot-folder's) */
      int k = field - CTUI_WM_FILES_F_COUNT, i;
      if (indexed(x, record)) {
        if (column(x, k) == 0 && (i = x->col[k].slot[x->cur_id]) >= 0) {
          base = (CTUI_QUERY_VALUE){.s = x->col[k].col.str[i], .has = 1};
        }
      } else {
        const CTUI_WM_META_REC *r = ctui_wm_files_fields_read(ff, record, 0);
        base = r ? r->v[k] : base;
      }
    }
    x->from_index++;
    ctui_wm_files_xattr_value(ff, field, a, &base, v, buf, cap);
    return;
  }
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
  for (int k = 0; k < 3; k++) {
    free(x->xcol[k].slot);
  }
  free(x->over_id);
  free(x->over_x);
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

/* a note under way: a folder's new entries and gone names */
typedef struct {
  CTUI_WM_FILES_IX_ENTRY *add;
  const char **gone;
  char *names; /* the names, NUL after each */
  size_t nn, capn;
  int nadd, capadd, ngone, capgone;
} BUILT;

static int grow_to(void *pp, int *cap, int need, size_t size) {
  if (need <= *cap) {
    return 0;
  }
  int c = *cap ? *cap * 2 : 16;
  void *g = realloc(*(void **)pp, (size_t)c * size);
  if (!g) {
    return -1;
  }
  *(void **)pp = g;
  *cap = c;
  return 0;
}

/* name kept in b's names: its offset, or -1 */
static long keep_name(BUILT *b, const char *name) {
  size_t l = strlen(name) + 1;
  if (b->nn + l > b->capn) {
    size_t c = b->capn ? b->capn * 2 : 4096;
    while (c < b->nn + l) {
      c *= 2;
    }
    char *g = realloc(b->names, c);
    if (!g) {
      return -1;
    }
    b->names = g;
    b->capn = c;
  }
  memcpy(b->names + b->nn, name, l);
  b->nn += l;
  return (long)(b->nn - l);
}

static void built_free(BUILT *b) {
  free(b->add);
  free(b->gone);
  free(b->names);
}

/* folder path read: what the index doesn't have of it (d: its folder in
 * the index, -1 for one new since: all of it) as a note into b. 0, or
 * -1 when it can't be read */
static int read_folder(CTUI_WM_FILES_IXSEARCH *x, int d, const char *path,
                       BUILT *b) {
  int n = d >= 0 ? x->first[d + 1] - x->first[d] : 0;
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
    return -1;
  }
  for (int i = 0; i < n; i++) {
    k[i].name =
        ctui_wm_files_index_name(x->ix, x->ids[x->first[d] + i], &k[i].len);
    k[i].seen = 0;
  }
  qsort(k, (size_t)n, sizeof *k, known_cmp);
  /* the names go into one buffer that grows, in order: pointed at once
   * it's done */
  int rc = 0;
  struct dirent *de;
  while ((de = readdir(dir)) != NULL) {
    const char *e = de->d_name;
    if (!strcmp(e, ".") || !strcmp(e, "..")) {
      continue;
    }
    KNOWN key = {e, strlen(e), 0};
    KNOWN *hit = n ? bsearch(&key, k, (size_t)n, sizeof *k, known_cmp) : NULL;
    if (hit) {
      hit->seen = 1;
      continue;
    }
    CTUI_WM_FILE f;
    if (ctui_wm_files_stat_at(fd, e, &f) != 0) {
      continue;
    }
    if (keep_name(b, e) < 0 ||
        grow_to(&b->add, &b->capadd, b->nadd + 1, sizeof *b->add)) {
      rc = -1;
      break;
    }
    b->add[b->nadd++] = (CTUI_WM_FILES_IX_ENTRY){
        NULL, f.size, (long long)f.mtime * 1000000000LL + f.mtime_nsec,
        (unsigned)f.mode,
        (f.is_dir ? CTUI_WM_FILES_IXF_DIR : 0) |
            (f.is_link ? CTUI_WM_FILES_IXF_LINK : 0) |
            (f.broken ? CTUI_WM_FILES_IXF_BROKEN : 0) |
            (f.exec ? CTUI_WM_FILES_IXF_EXEC : 0)};
  }
  for (int i = 0; rc == 0 && i < n; i++) {
    if (!k[i].seen) {
      char name[NAME_MAX + 1];
      snprintf(name, sizeof name, "%.*s", (int)k[i].len, k[i].name);
      if (keep_name(b, name) < 0 ||
          grow_to(&b->gone, &b->capgone, b->ngone + 1, sizeof *b->gone)) {
        rc = -1;
        break;
      }
      b->ngone++;
    }
  }
  const char *at = b->names;
  for (int i = 0; rc == 0 && i < b->nadd; i++, at += strlen(at) + 1) {
    b->add[i].name = at;
  }
  for (int i = 0; rc == 0 && i < b->ngone; i++, at += strlen(at) + 1) {
    b->gone[i] = at;
  }
  closedir(dir);
  free(k);
  return rc;
}

/* past this many folders new since the index, one inside another, no
 * deeper (a path that long can't be named anyway) */
#define NEW_DEPTH 256

/* folder path (rel its path from the start), changed since the index (d
 * its folder there) or new (d -1): what's new in it from the change file,
 * else read and noted there; each matched, as it is now, and passed on, a
 * new folder gone into. 0, 1 stopped by found() */
static int changed(CTUI_WM_FILES_IXSEARCH *x, int d, const char *path,
                   const char *rel, const struct stat *dst, int depth,
                   const CTUI_QUERY *q, const CTUI_WM_FILES_WALK *w,
                   CTUI_WM_FILES_WALK_STATS *st) {
  long long m =
      (long long)dst->st_mtim.tv_sec * 1000000000LL + dst->st_mtim.tv_nsec;
  const CTUI_WM_FILES_IX_NOTE *note =
      ctui_wm_files_index_changes_get(x->changes, path, m);
  BUILT b = {0};
  CTUI_WM_FILES_IX_NOTE made;
  if (note) {
    x->from_notes++;
  } else {
    if (read_folder(x, d, path, &b) != 0) {
      built_free(&b);
      return 0;
    }
    made = (CTUI_WM_FILES_IX_NOTE){d < 0, b.nadd, b.ngone, b.add,
                                   (const char *const *)b.gone};
    ctui_wm_files_index_changes_note(x->changes, path, m, &made);
    note = &made;
    x->changed++;
  }
  int rc = 0;
  char name[PATH_MAX], sub[PATH_MAX * 2];
  for (int i = 0; i < note->nadd && rc == 0; i++) {
    const CTUI_WM_FILES_IX_ENTRY *e = &note->add[i];
    if ((e->name[0] == '.' && !w->hidden) ||
        (size_t)snprintf(name, sizeof name, "%s%s%s", rel, *rel ? "/" : "",
                         e->name) >= sizeof name ||
        (size_t)snprintf(sub, sizeof sub, "%s/%s", path, e->name) >=
            sizeof sub) {
      continue;
    }
    long long sub_ns =
        (e->mtime_ns % 1000000000LL + 1000000000LL) % 1000000000LL;
    CTUI_WM_FILE f = {.name = name,
                      .is_dir = (e->flags & CTUI_WM_FILES_IXF_DIR) != 0,
                      .is_link = (e->flags & CTUI_WM_FILES_IXF_LINK) != 0,
                      .broken = (e->flags & CTUI_WM_FILES_IXF_BROKEN) != 0,
                      .exec = (e->flags & CTUI_WM_FILES_IXF_EXEC) != 0,
                      .size = e->size,
                      .mtime = (time_t)((e->mtime_ns - sub_ns) / 1000000000LL),
                      .mtime_nsec = (long)sub_ns,
                      .mode = (mode_t)e->mode};
    if (!q || ctui_query_match(q, &f)) {
      /* as it is now: gone, or changed (matched again) */
      CTUI_WM_FILE now;
      if (ctui_wm_files_stat_at(AT_FDCWD, sub, &now) == 0) {
        now.name = name;
        int again = now.size != f.size || now.mtime != f.mtime ||
                    now.mtime_nsec != f.mtime_nsec || now.is_dir != f.is_dir;
        if (!again || !q || ctui_query_match(q, &now)) {
          st->found++;
          if (w->found && w->found(w->ud, &now)) {
            rc = 1;
          }
        }
      }
    }
    /* a new folder: all of it is new (the walk's rules: not a link, not
     * node_modules / .git, not another device) */
    struct stat sst;
    if (rc == 0 && f.is_dir && !f.is_link && depth < NEW_DEPTH &&
        strcmp(e->name, "node_modules") && strcmp(e->name, ".git") &&
        lstat(sub, &sst) == 0 && S_ISDIR(sst.st_mode) &&
        sst.st_dev == dst->st_dev) {
      st->folders++;
      rc = changed(x, -1, sub, name, &sst, depth + 1, q, w, st);
    }
  }
  built_free(&b);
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
    rc = changed(x, d, path, names + off[d], &dst, 0, q, w, st);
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
  if (!x->changes) {
    x->changes =
        ctui_wm_files_index_changes_open(ctui_wm_files_index_file(x->ix));
  }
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
