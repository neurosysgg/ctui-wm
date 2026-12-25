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

/* the index's column name into `ixcol`: 0, or -1 when it has none */
static int load(CTUI_WM_FILES_IXSEARCH *x, const char *name,
                CTUI_WM_FILES_IXCOL *ixcol) {
  if (ixcol->state == 0) {
    CTUI_WM_FILES_IX_INFO in;
    ctui_wm_files_index_info(x->ix, &in);
    ixcol->state = -1;

    if (ctui_wm_files_index_sparse(x->ix, name, &ixcol->col) == 0 &&
        (ixcol->slot = malloc(sizeof(int) * ((size_t)in.files + 1)))) {
      memset(ixcol->slot, 0xff, sizeof(int) * ((size_t)in.files + 1));
      for (int i = 0; i < ixcol->col.n; i++) {
        ixcol->slot[ixcol->col.ids[i]] = i;
      }

      ixcol->state = 1;
    }
  }

  return ixcol->state == 1 ? 0 : -1;
}

/* a meta field's column: 0, or -1 when it has none */
static int column(CTUI_WM_FILES_IXSEARCH *x, int index_at) {
  char name[96];
  snprintf(name, sizeof name, "col.%s",
           x->ff->fields[CTUI_WM_FILES_F_COUNT + index_at].name);
  return load(x, name, &x->col[index_at]);
}

/* file id's value in `ixcol`: its slot, -1 none */
static int slot(const CTUI_WM_FILES_IXCOL *ixcol, int id) {
  return ixcol->state == 1 ? ixcol->slot[id] : -1;
}

/* the files ctui-files set attributes on since the rebuild, as ids */
static void overrides(CTUI_WM_FILES_IXSEARCH *x) {
  if (x->over_state) {
    return;
  }

  x->over_state = 1;
  const CTUI_WM_FILES_XATTRS *xattrs;
  const char *path;

  for (int i = 0; (path = ctui_wm_files_index_changes_file(x->changes, i,
                                                           &xattrs)) != NULL;
       i++) {
    /* the folder, then the name among its files */
    const char *slash = strrchr(path, '/');
    char dir[PATH_MAX];

    if (!slash || slash == path ||
        (size_t)snprintf(dir, sizeof dir, "%.*s", (int)(slash - path), path) >=
            sizeof dir) {
      continue;
    }

    int found = ctui_wm_files_index_find_dir(x->ix, dir);
    int id = -1;

    for (int k = found >= 0 && by_folder(x) == 0 ? x->first[found] : 0;
         found >= 0 && k < x->first[found + 1] && id < 0; k++) {
      size_t len;
      const char *name = ctui_wm_files_index_name(x->ix, x->ids[k], &len);

      if (len == strlen(slash + 1) && !memcmp(name, slash + 1, len)) {
        id = x->ids[k];
      }
    }

    int *grown_ids =
        id >= 0
            ? realloc(x->over_id, sizeof *grown_ids * (size_t)(x->nover + 1))
            : NULL;
    if (grown_ids) {
      x->over_id = grown_ids;
    }

    const CTUI_WM_FILES_XATTRS **grown_xattrs =
        grown_ids
            ? realloc(x->over_x, sizeof *grown_xattrs * (size_t)(x->nover + 1))
            : NULL;
    if (grown_xattrs) {
      x->over_x = grown_xattrs;
      /* kept ascending */
      int at = x->nover;

      while (at > 0 && x->over_id[at - 1] > id) {
        x->over_id[at] = x->over_id[at - 1];
        x->over_x[at] = x->over_x[at - 1];
        at--;
      }

      x->over_id[at] = id;
      x->over_x[at] = xattrs;
      x->nover++;
    }
  }
}

/* file id's attributes as the index (and what ctui-files set since) has
 * them */
static void attributes(CTUI_WM_FILES_IXSEARCH *x, int id,
                       CTUI_WM_FILES_XATTRS *xattrs) {
  overrides(x);
  for (int lo = 0, hi = x->nover; lo < hi;) {
    int mid = (lo + hi) / 2;
    if (x->over_id[mid] == id) {
      *xattrs = *x->over_x[mid];
      return;
    }

    if (x->over_id[mid] < id) {
      lo = mid + 1;
    }

    else {
      hi = mid;
    }
  }

  xattrs->tags[0] = xattrs->comment[0] = '\0';
  xattrs->rating = -1;
  int i;

  if ((i = slot(&x->xcol[0], id)) >= 0) {
    snprintf(xattrs->tags, sizeof xattrs->tags, "%s", x->xcol[0].col.str[i]);
  }

  if ((i = slot(&x->xcol[1], id)) >= 0) {
    xattrs->rating = (int)x->xcol[1].col.num[i];
  }

  if ((i = slot(&x->xcol[2], id)) >= 0) {
    snprintf(xattrs->comment, sizeof xattrs->comment, "%s",
             x->xcol[2].col.str[i]);
  }
}

/* the record being matched as the index has it: meta read it then */
static int indexed(const CTUI_WM_FILES_IXSEARCH *x, const void *record) {
  if (!x->meta || record != x->cur || x->cur_id < 0) {
    return 0;
  }

  int dir_at = ctui_wm_files_index_file_dir(x->ix, x->cur_id);
  size_t len;
  return dir_at >= 0 && x->seen[dir_at] &&
         ctui_wm_files_index_name(x->ix, x->cur_id, &len)[0] != '.';
}

static void get(const void *record, int field, CTUI_QUERY_VALUE *value,
                char *buf, size_t cap, void *ctx) {
  CTUI_WM_FILES_IXSEARCH *x = ctx;
  CTUI_WM_FILES_FIELDS *fields = x->ff;

  /* the attributes: every entry's in the index (when it has them) */
  if (ctui_wm_files_xattr_field(fields, field) && !x->xattrs) {
    x->xattrs = load(x, "col.xtags", &x->xcol[0]) == 0 &&
                        load(x, "col.rating", &x->xcol[1]) == 0 &&
                        load(x, "col.comment", &x->xcol[2]) == 0
                    ? 1
                    : -1;
  }

  if (ctui_wm_files_xattr_field(fields, field) && record == x->cur &&
      x->cur_id >= 0 && x->xattrs == 1) {
    /* kept in x: a text value points into it after we return */
    CTUI_WM_FILES_XATTRS *files_xattrs = &x->attr;
    CTUI_QUERY_VALUE base = {0};

    attributes(x, x->cur_id, files_xattrs);
    if (field == fields->tag_field) {
      /* a note's own tags: meta's column, or the file (a dot-folder's) */
      int index_at = field - CTUI_WM_FILES_F_COUNT;
      int i;

      if (indexed(x, record)) {
        if (column(x, index_at) == 0 &&
            (i = x->col[index_at].slot[x->cur_id]) >= 0) {
          base = (CTUI_QUERY_VALUE){.s = x->col[index_at].col.str[i], .has = 1};
        }
      }

      else {
        const CTUI_WM_META_REC *record_at =
            ctui_wm_files_fields_read(fields, record, 0);
        base = record_at ? record_at->v[index_at] : base;
      }
    }

    x->from_index++;
    ctui_wm_files_xattr_value(fields, field, files_xattrs, &base, value, buf,
                              cap);
    return;
  }

  if (field >= CTUI_WM_FILES_F_COUNT && indexed(x, record)) {
    int attr_at = field - CTUI_WM_FILES_F_COUNT;
    x->from_index++;
    int i = column(x, attr_at) == 0 ? x->col[attr_at].slot[x->cur_id] : -1;

    if (i >= 0 && x->col[attr_at].col.str) {
      value->s = x->col[attr_at].col.str[i];
      value->has = 1;
    }

    else if (i >= 0) {
      value->n = x->col[attr_at].col.num[i];
      value->has = 1;
    }

    return;
  }

  if (field >= CTUI_WM_FILES_F_COUNT) {
    x->read++;
    if (x->want_cache && fields->meta && !fields->cache) {
      fields->cache = ctui_wm_files_cache_open(fields->meta, NULL);
    }

    x->want_cache = 0;
  }

  fields->schema.get(record, field, value, buf, cap, fields);
}

int ctui_wm_files_ixsearch_init(CTUI_WM_FILES_IXSEARCH *x,
                                CTUI_WM_FILES_INDEX *index,
                                CTUI_WM_FILES_FIELDS *files_fields, int cache) {
  memset(x, 0, sizeof *x);
  x->ix = index;
  x->ff = files_fields;
  x->cur_id = -1;
  x->fresh = 1;
  x->want_cache = cache;
  x->schema = (CTUI_QUERY_SCHEMA){files_fields->fields,
                                  files_fields->schema.nfields, get, x};

  if (ctui_wm_files_index_dirs(index) != 0) {
    return -1;
  }

  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(index, &in);
  x->min_entries = in.files / CTUI_WM_FILES_IX_SHARE;

  if (x->min_entries < CTUI_WM_FILES_IX_FLOOR) {
    x->min_entries = CTUI_WM_FILES_IX_FLOOR;
  }

  x->meta = files_fields->meta &&
            in.meta_version == files_fields->meta->version &&
            in.meta_fields == files_fields->meta->nfields;
  /* which folders' files meta read when indexing: those with no dot-part
   * below their root (parents come first) */
  x->seen = malloc((size_t)in.dirs + 1);

  if (!x->seen) {
    return -1;
  }

  for (int dir_at = 0; dir_at < in.dirs; dir_at++) {
    const CTUI_WM_FILES_IX_DIR *dir = ctui_wm_files_index_dir(index, dir_at);
    x->seen[dir_at] =
        dir->parent < 0 || (x->seen[dir->parent] && dir->name[0] != '.');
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

static int columns(CTUI_WM_FILES_IXSEARCH *x, const CTUI_QUERY *query,
                   COLS *cols) {
  int used[CTUI_WM_FILES_FIELDS_MAX];
  int count =
      query ? ctui_query_fields(query, used, CTUI_WM_FILES_FIELDS_MAX) : 0;
  int want_size = 0;
  int want_mtime = 0;

  for (int i = 0; i < count && i < CTUI_WM_FILES_FIELDS_MAX; i++) {
    int meta = used[i] >= CTUI_WM_FILES_F_COUNT;
    want_size |= meta || used[i] == CTUI_WM_FILES_F_SIZE ||
                 used[i] == CTUI_WM_FILES_F_EMPTY;
    want_mtime |= meta || used[i] == CTUI_WM_FILES_F_MODIFIED ||
                  used[i] == CTUI_WM_FILES_F_AGE;
  }

  cols->flags = ctui_wm_files_index_dense(x->ix, "col.flags");
  cols->size = want_size ? ctui_wm_files_index_dense(x->ix, "col.size") : NULL;
  cols->mtime =
      want_mtime ? ctui_wm_files_index_dense(x->ix, "col.mtime") : NULL;

  return cols->flags && (!want_size || cols->size) &&
                 (!want_mtime || cols->mtime)
             ? 0
             : -1;
}

/* the index's record of file id into `file`, named rel (what isn't loaded:
 * 0) */
static void record(int id, const COLS *cols, char *rel, CTUI_WM_FILE *file) {
  long long flag = cols->flags[id];
  *file = (CTUI_WM_FILE){.name = rel,
                         .is_dir = (flag & CTUI_WM_FILES_IXF_DIR) != 0,
                         .is_link = (flag & CTUI_WM_FILES_IXF_LINK) != 0,
                         .broken = (flag & CTUI_WM_FILES_IXF_BROKEN) != 0,
                         .exec = (flag & CTUI_WM_FILES_IXF_EXEC) != 0};

  if (cols->size) {
    file->size = cols->size[id];
  }

  if (cols->mtime) {
    long long ns = cols->mtime[id];
    long long sub = (ns % 1000000000LL + 1000000000LL) % 1000000000LL;

    file->mtime = (time_t)((ns - sub) / 1000000000LL);
    file->mtime_nsec = (long)sub;
  }
}

/* `file` (the index's) still what's there now, as far as it was loaded */
static int same(const COLS *cols, const CTUI_WM_FILE *file,
                const CTUI_WM_FILE *now) {
  return file->is_dir == now->is_dir && file->is_link == now->is_link &&
         file->broken == now->broken && file->exec == now->exec &&
         (!cols->size || file->size == now->size) &&
         (!cols->mtime ||
          (file->mtime == now->mtime && file->mtime_nsec == now->mtime_nsec));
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

  for (int dir_at = 0; dir_at <= in.dirs; dir_at++) {
    x->first[dir_at + 1] += x->first[dir_at];
  }

  /* first[dir_at + 1] counts up as `dir_at`'s ids land: then it's `dir_at`'s
   * start */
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
  const KNOWN *known = a;
  const KNOWN *other = b;
  size_t size = known->len < other->len ? known->len : other->len;
  int order = memcmp(known->name, other->name, size);

  return order ? order : (known->len > other->len) - (known->len < other->len);
}

/* a note under way: a folder's new entries and gone names */
typedef struct {
  CTUI_WM_FILES_IX_ENTRY *add;
  const char **gone;
  char *names; /* the names, NUL after each */
  size_t nn, capn;
  int nadd, capadd, ngone, capgone;
} BUILT;

static int grow_to(void *array_at, int *cap, int need, size_t size) {
  if (need <= *cap) {
    return 0;
  }

  int new_cap = *cap ? *cap * 2 : 16;
  void *glyphs = realloc(*(void **)array_at, (size_t)new_cap * size);

  if (!glyphs) {
    return -1;
  }

  *(void **)array_at = glyphs;
  *cap = new_cap;
  return 0;
}

/* name kept in b's names: its offset, or -1 */
static long keep_name(BUILT *built, const char *name) {
  size_t len = strlen(name) + 1;
  if (built->nn + len > built->capn) {
    size_t new_cap = built->capn ? built->capn * 2 : 4096;
    while (new_cap < built->nn + len) {
      new_cap *= 2;
    }

    char *buf = realloc(built->names, new_cap);
    if (!buf) {
      return -1;
    }

    built->names = buf;
    built->capn = new_cap;
  }

  memcpy(built->names + built->nn, name, len);
  built->nn += len;
  return (long)(built->nn - len);
}

static void built_free(BUILT *built) {
  free(built->add);
  free(built->gone);
  free(built->names);
}

/* folder path read: what the index doesn't have of it (`dir_at`: its folder in
 * the index, -1 for one new since: all of it) as a note into b. 0, or
 * -1 when it can't be read */
static int read_folder(CTUI_WM_FILES_IXSEARCH *x, int dir_at, const char *path,
                       BUILT *built) {
  int count = dir_at >= 0 ? x->first[dir_at + 1] - x->first[dir_at] : 0;
  KNOWN *known = malloc(sizeof *known * ((size_t)count + 1));
  int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  DIR *dir = fd >= 0 ? fdopendir(fd) : NULL;

  if (!known || !dir) {
    free(known);
    if (dir) {
      closedir(dir);
    }

    else if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  for (int i = 0; i < count; i++) {
    known[i].name = ctui_wm_files_index_name(
        x->ix, x->ids[x->first[dir_at] + i], &known[i].len);
    known[i].seen = 0;
  }

  qsort(known, (size_t)count, sizeof *known, known_cmp);
  /* the names go into one buffer that grows, in order: pointed at once
   * it's done */
  int rc = 0;
  struct dirent *entry;

  while ((entry = readdir(dir)) != NULL) {
    const char *end = entry->d_name;
    if (!strcmp(end, ".") || !strcmp(end, "..")) {
      continue;
    }

    KNOWN key = {end, strlen(end), 0};
    KNOWN *hit =
        count ? bsearch(&key, known, (size_t)count, sizeof *known, known_cmp)
              : NULL;

    if (hit) {
      hit->seen = 1;
      continue;
    }

    CTUI_WM_FILE file;
    if (ctui_wm_files_stat_at(fd, end, &file) != 0) {
      continue;
    }

    if (keep_name(built, end) < 0 ||
        grow_to(&built->add, &built->capadd, built->nadd + 1,
                sizeof *built->add)) {
      rc = -1;
      break;
    }

    built->add[built->nadd++] = (CTUI_WM_FILES_IX_ENTRY){
        NULL, file.size, (long long)file.mtime * 1000000000LL + file.mtime_nsec,
        (unsigned)file.mode,
        (file.is_dir ? CTUI_WM_FILES_IXF_DIR : 0) |
            (file.is_link ? CTUI_WM_FILES_IXF_LINK : 0) |
            (file.broken ? CTUI_WM_FILES_IXF_BROKEN : 0) |
            (file.exec ? CTUI_WM_FILES_IXF_EXEC : 0)};
  }

  for (int i = 0; rc == 0 && i < count; i++) {
    if (!known[i].seen) {
      char name[NAME_MAX + 1];
      snprintf(name, sizeof name, "%.*s", (int)known[i].len, known[i].name);

      if (keep_name(built, name) < 0 ||
          grow_to(&built->gone, &built->capgone, built->ngone + 1,
                  sizeof *built->gone)) {
        rc = -1;
        break;
      }

      built->ngone++;
    }
  }

  const char *at = built->names;
  for (int i = 0; rc == 0 && i < built->nadd; i++, at += strlen(at) + 1) {
    built->add[i].name = at;
  }

  for (int i = 0; rc == 0 && i < built->ngone; i++, at += strlen(at) + 1) {
    built->gone[i] = at;
  }

  closedir(dir);
  free(known);
  return rc;
}

/* past this many folders new since the index, one inside another, no
 * deeper (a path that long can't be named anyway) */
#define NEW_DEPTH 256

/* folder path (rel its path from the start), changed since the index
 * (`dir_at` its folder there) or new (`dir_at` -1): what's new in it from the
 * change file, else read and noted there; each matched, as it is now, and
 * passed on, a new folder gone into. 0, 1 stopped by found() */
static int changed(CTUI_WM_FILES_IXSEARCH *x, int dir_at, const char *path,
                   const char *rel, const struct stat *dst, int depth,
                   const CTUI_QUERY *query, const CTUI_WM_FILES_WALK *w,
                   CTUI_WM_FILES_WALK_STATS *st) {
  long long mtime =
      (long long)dst->st_mtim.tv_sec * 1000000000LL + dst->st_mtim.tv_nsec;
  const CTUI_WM_FILES_IX_NOTE *note =
      ctui_wm_files_index_changes_get(x->changes, path, mtime);
  BUILT built = {0};
  CTUI_WM_FILES_IX_NOTE made;

  if (note) {
    x->from_notes++;
  }

  else {
    if (read_folder(x, dir_at, path, &built) != 0) {
      built_free(&built);
      return 0;
    }

    made = (CTUI_WM_FILES_IX_NOTE){dir_at < 0, built.nadd, built.ngone,
                                   built.add, (const char *const *)built.gone};
    ctui_wm_files_index_changes_note(x->changes, path, mtime, &made);
    note = &made;
    x->changed++;
  }

  int rc = 0;
  char name[PATH_MAX];
  char sub[PATH_MAX * 2];

  for (int i = 0; i < note->nadd && rc == 0; i++) {
    const CTUI_WM_FILES_IX_ENTRY *entry = &note->add[i];
    if ((entry->name[0] == '.' && !w->hidden) ||
        (size_t)snprintf(name, sizeof name, "%s%s%s", rel, *rel ? "/" : "",
                         entry->name) >= sizeof name ||
        (size_t)snprintf(sub, sizeof sub, "%s/%s", path, entry->name) >=
            sizeof sub) {
      continue;
    }

    long long sub_ns =
        (entry->mtime_ns % 1000000000LL + 1000000000LL) % 1000000000LL;
    CTUI_WM_FILE file = {
        .name = name,
        .is_dir = (entry->flags & CTUI_WM_FILES_IXF_DIR) != 0,
        .is_link = (entry->flags & CTUI_WM_FILES_IXF_LINK) != 0,
        .broken = (entry->flags & CTUI_WM_FILES_IXF_BROKEN) != 0,
        .exec = (entry->flags & CTUI_WM_FILES_IXF_EXEC) != 0,
        .size = entry->size,
        .mtime = (time_t)((entry->mtime_ns - sub_ns) / 1000000000LL),
        .mtime_nsec = (long)sub_ns,
        .mode = (mode_t)entry->mode};

    if (!query || ctui_query_match(query, &file)) {
      /* as it is now: gone, or changed (matched again) */
      CTUI_WM_FILE now;
      if (ctui_wm_files_stat_at(AT_FDCWD, sub, &now) == 0) {
        now.name = name;
        int again = now.size != file.size || now.mtime != file.mtime ||
                    now.mtime_nsec != file.mtime_nsec ||
                    now.is_dir != file.is_dir;

        if (!again || !query || ctui_query_match(query, &now)) {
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
    if (rc == 0 && file.is_dir && !file.is_link && depth < NEW_DEPTH &&
        strcmp(entry->name, "node_modules") && strcmp(entry->name, ".git") &&
        lstat(sub, &sst) == 0 && S_ISDIR(sst.st_mode) &&
        sst.st_dev == dst->st_dev) {
      st->folders++;
      rc = changed(x, -1, sub, name, &sst, depth + 1, query, w, st);
    }
  }

  built_free(&built);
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
  size_t len = strlen(abs);
  snprintf(out, cap, "%s%s%s", abs,
           *rel && !(len && abs[len - 1] == '/') ? "/" : "", rel);
}

static void *stat_slice(void *arg) {
  SLICE *slice = arg;
  char path[PATH_MAX * 2];

  for (int i = slice->from; i < slice->to; i++) {
    struct stat file_info;
    folder_path(slice->abs, slice->names + slice->off[slice->list[i]], path,
                sizeof path);
    slice->mtime[i] = stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode)
                          ? (long long)file_info.st_mtim.tv_sec * 1000000000LL +
                                file_info.st_mtim.tv_nsec
                          : -1;
  }

  return NULL;
}

/* a stat costs ~1.3 us (a deep path looked up): 89k folders 115 ms on
 * one thread */
#define STAT_THREADS 4

/* every folder below the start stat'ed: the ones whose mtime isn't the
 * index's read again. 0, 1 stopped by found() */
static int fresh(CTUI_WM_FILES_IXSEARCH *x, const char *abs, int dir_from,
                 const unsigned char *below, const char *names,
                 const size_t *off, const CTUI_QUERY *query,
                 const CTUI_WM_FILES_WALK *w, CTUI_WM_FILES_WALK_STATS *st) {
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(x->ix, &in);

  if (!x->changes) {
    x->changes =
        ctui_wm_files_index_changes_open(ctui_wm_files_index_file(x->ix));
  }

  int *list = malloc(sizeof *list * ((size_t)in.dirs + 1));
  int count = 0;
  long long *mtime = malloc(sizeof *mtime * ((size_t)in.dirs + 1));

  if (!list || !mtime) {
    free(list);
    free(mtime);
    return 0;
  }

  for (int dir_at = dir_from; dir_at < in.dirs; dir_at++) {
    if (below[dir_at]) {
      list[count++] = dir_at;
    }
  }

  SLICE slices[STAT_THREADS] = {{0}};
  pthread_t threads_at[STAT_THREADS];
  int threads = count >= 4096 ? STAT_THREADS : 1;
  int started[STAT_THREADS] = {0};

  for (int thread_at = 0; thread_at < threads; thread_at++) {
    slices[thread_at] = (SLICE){list,
                                count * thread_at / threads,
                                count * (thread_at + 1) / threads,
                                abs,
                                names,
                                off,
                                mtime};
    started[thread_at] =
        thread_at > 0 && pthread_create(&threads_at[thread_at], NULL,
                                        stat_slice, &slices[thread_at]) == 0;

    if (thread_at > 0 && !started[thread_at]) {
      stat_slice(&slices[thread_at]); /* no thread: here */
    }
  }

  stat_slice(&slices[0]);
  for (int thread_at = 1; thread_at < threads; thread_at++) {
    if (started[thread_at]) {
      pthread_join(threads_at[thread_at], NULL);
    }
  }

  char path[PATH_MAX * 2];
  int rc = 0;

  for (int i = 0; i < count && rc == 0; i++) {
    int dir_at = list[i];
    struct stat dst;

    /* gone: its entries were dropped when they matched */
    if (mtime[i] < 0 ||
        mtime[i] == ctui_wm_files_index_dir(x->ix, dir_at)->mtime_ns) {
      continue;
    }

    folder_path(abs, names + off[dir_at], path, sizeof path);
    if (stat(path, &dst) != 0 || by_folder(x) != 0) {
      continue;
    }

    rc = changed(x, dir_at, path, names + off[dir_at], &dst, 0, query, w, st);
  }

  free(list);
  free(mtime);
  return rc;
}

int ctui_wm_files_ixsearch_run(CTUI_WM_FILES_IXSEARCH *x, const char *dir,
                               const CTUI_QUERY *query,
                               const CTUI_WM_FILES_WALK *w,
                               CTUI_WM_FILES_WALK_STATS *st) {
  *st = (CTUI_WM_FILES_WALK_STATS){0};
  char abs[PATH_MAX];
  int found_at =
      realpath(dir, abs) ? ctui_wm_files_index_find_dir(x->ix, abs) : -1;

  if (!x->changes) {
    x->changes =
        ctui_wm_files_index_changes_open(ctui_wm_files_index_file(x->ix));
  }

  if (found_at < 0 ||
      ctui_wm_files_index_dir(x->ix, found_at)->count < x->min_entries ||
      ctui_wm_files_index_tables(x->ix) != 0) {
    return -1;
  }

  /* the walk stays on its start's device: so did the index's, from its
   * root */
  int root = found_at;
  while (ctui_wm_files_index_dir(x->ix, root)->parent >= 0) {
    root = ctui_wm_files_index_dir(x->ix, root)->parent;
  }

  struct stat info;
  struct stat root_stat;

  if (stat(abs, &info) != 0 ||
      stat(ctui_wm_files_index_dir(x->ix, root)->name, &root_stat) != 0 ||
      info.st_dev != root_stat.st_dev) {
    return -1;
  }

  COLS cols;
  if (columns(x, query, &cols) != 0) {
    return -1;
  }

  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(x->ix, &in);

  /* the folders below the start, each with its path from it ("" the
   * start itself); a dot-folder's (and what's in it) only with hidden */
  size_t *off = malloc(sizeof *off * ((size_t)in.dirs + 1));
  size_t *len = malloc(sizeof *len * ((size_t)in.dirs + 1));
  unsigned char *below = calloc((size_t)in.dirs + 1, 1);
  size_t base_len = 1;
  size_t bcap = 4096;
  char *names = malloc(bcap);

  if (!off || !len || !below || !names) {
    free(off);
    free(len);
    free(below);
    free(names);

    return -1;
  }

  names[0] = '\0';
  off[found_at] = 0;
  len[found_at] = 0;
  below[found_at] = 1;
  st->folders = 1;

  for (int dir_at = found_at + 1; dir_at < in.dirs; dir_at++) {
    const CTUI_WM_FILES_IX_DIR *ix_dir = ctui_wm_files_index_dir(x->ix, dir_at);
    if (ix_dir->parent < found_at || !below[ix_dir->parent] ||
        (ix_dir->name[0] == '.' && !w->hidden)) {
      continue;
    }

    const char *up = names + off[ix_dir->parent];
    size_t path_len = strlen(up) + 1 + strlen(ix_dir->name) + 1;

    if (base_len + path_len > bcap) {
      while (base_len + path_len > bcap) {
        bcap *= 2;
      }

      char *buf = realloc(names, bcap);
      if (!buf) {
        free(off);
        free(len);
        free(below);
        free(names);

        return -1;
      }

      names = buf;
      up = names + off[ix_dir->parent];
    }

    off[dir_at] = base_len;
    len[dir_at] = (size_t)snprintf(names + base_len, bcap - base_len, "%s%s%s",
                                   up, *up ? "/" : "", ix_dir->name);
    base_len += len[dir_at] + 1;
    below[dir_at] = 1;
    st->folders++;
  }

  size_t text_len = strlen(abs);
  int rc = 0;
  char rel[PATH_MAX];
  char path[PATH_MAX * 2];

  for (int id = 0; id < in.files && rc == 0; id++) {
    int dir_at = ctui_wm_files_index_file_dir(x->ix, id);
    size_t nl;
    const char *name = ctui_wm_files_index_name(x->ix, id, &nl);

    if (!below[dir_at] || (name[0] == '.' && !w->hidden)) {
      continue;
    }

    /* the folder's path, "/", the name (no snprintf: this runs for
     * every entry below the start) */
    size_t url_len = len[dir_at];
    if (url_len + 1 + nl >= sizeof rel) {
      continue;
    }

    memcpy(rel, names + off[dir_at], url_len);
    rel[url_len] = '/';
    memcpy(rel + url_len + (url_len > 0), name, nl);
    rel[url_len + (url_len > 0) + nl] = '\0';
    record(id, &cols, rel, &x->rec);
    x->cur = &x->rec;
    x->cur_id = id;

    if (query && !ctui_query_match(query, &x->rec)) {
      continue;
    }

    /* as it is now: gone, or changed (matched again from the file) */
    snprintf(path, sizeof path, "%s%s%s", abs,
             text_len && abs[text_len - 1] == '/' ? "" : "/", rel);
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
    }

    else {
      x->cur = NULL;
      x->cur_id = -1;

      if (query && !ctui_query_match(query, &x->now)) {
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
    rc = fresh(x, abs, found_at, below, names, off, query, w, st);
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
