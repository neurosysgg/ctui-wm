/* ctui-files' index of chosen folders: building it (fileindex.h) */
/* st_mtim, flock(), O_CLOEXEC are POSIX / BSD */
#define _GNU_SOURCE

#include "fileindex.h"
#include "ixjson.h"

#include "metacache.h"
#include "search.h"
#include "xtags.h"

#include "xdg/mime.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int grow(void *pp, int *cap, int need, size_t size) {
  if (need <= *cap) {
    return 0;
  }
  int c = *cap ? *cap : 256;
  while (c < need) {
    c *= 2;
  }
  void *g = realloc(*(void **)pp, (size_t)c * size);
  if (!g) {
    return -1;
  }
  *(void **)pp = g;
  *cap = c;
  return 0;
}

static void put_file(void *ctx, const char *p, size_t n) {
  fwrite(p, 1, n, ctx);
}

static void put_str(FILE *f, const char *s) { ixj_put_str(put_file, f, s); }

/* --- building --- */

typedef struct {
  int parent, file;
  long long mtime_ns;
  size_t name;     /* into text */
  long long count; /* the entries below it */
} BDIR;

typedef struct {
  int dir;
  int flags;
  size_t name;
  long long size, mtime_ns;
  unsigned mode;
} BFILE;

/* a sparse column under way: a text's value is its offset in text */
typedef struct {
  int *ids;
  long long *v;
  int n, capi, capv;
} BCOL;

typedef struct {
  const CTUI_WM_FILES_IX_BUILD *b;
  CTUI_WM_FILES_IX_STATS *st;
  char *text; /* the names and meta's texts, NUL after each */
  size_t tn, tcap;
  BDIR *dirs;
  int ndirs, capdirs;
  BFILE *files;
  int nfiles, capfiles;
  int *walk_dir; /* the walk's folder ids -> ours (-1: not read) */
  int nwalk, capwalk;
  int *pending; /* folders seen as entries, not yet walked into */
  int phead, pn, pcap;
  int cur;          /* the folder being read */
  const char *root; /* the root being walked */
  /* meta */
  CTUI_WM_FILES_FIELDS *ff;
  BCOL kind, none, *cols;      /* cols: one per meta field */
  BCOL xtags, rating, comment; /* the attributes (xtags.h) */
  int failed;                  /* out of memory */
} BUILDER;

static size_t add_text(BUILDER *bd, const char *s) {
  size_t n = strlen(s) + 1;
  if (bd->tn + n > bd->tcap) {
    size_t c = bd->tcap ? bd->tcap : 1 << 16;
    while (c < bd->tn + n) {
      c *= 2;
    }
    char *g = realloc(bd->text, c);
    if (!g) {
      bd->failed = 1;
      return 0;
    }
    bd->text = g;
    bd->tcap = c;
  }
  memcpy(bd->text + bd->tn, s, n);
  bd->tn += n;
  return bd->tn - n;
}

static void col_add(BUILDER *bd, BCOL *c, int id, long long v) {
  if (grow(&c->ids, &c->capi, c->n + 1, sizeof *c->ids) != 0 ||
      grow(&c->v, &c->capv, c->n + 1, sizeof *c->v) != 0) {
    bd->failed = 1;
    return;
  }
  c->ids[c->n] = id;
  c->v[c->n++] = v;
}

static const char *base_of(const char *name) {
  const char *slash = strrchr(name, '/');
  return slash ? slash + 1 : name;
}

static int is_hidden_path(const char *rel) {
  for (const char *p = rel; *p; p++) {
    if (*p == '.' && (p == rel || p[-1] == '/')) {
      return 1;
    }
  }
  return 0;
}

static const char *builder_root(void *ctx, const CTUI_WM_FILE *f) {
  (void)f;
  return ((BUILDER *)ctx)->root;
}

static int on_folder(void *ud, const char *rel, int id, int parent,
                     const struct stat *st) {
  BUILDER *bd = ud;
  if (grow(&bd->dirs, &bd->capdirs, bd->ndirs + 1, sizeof *bd->dirs) != 0 ||
      grow(&bd->walk_dir, &bd->capwalk, id + 1, sizeof *bd->walk_dir) != 0) {
    bd->failed = 1;
    return 1;
  }
  while (bd->nwalk <= id) {
    bd->walk_dir[bd->nwalk++] = -1;
  }
  BDIR *d = &bd->dirs[bd->ndirs];
  d->mtime_ns =
      (long long)st->st_mtim.tv_sec * 1000000000LL + st->st_mtim.tv_nsec;
  if (parent < 0) {
    d->parent = -1;
    d->file = -1;
    d->name = add_text(bd, bd->root);
  } else {
    /* the entries queued come in the order the walk queued them; the
     * ones it didn't go into (another device, unreadable) are passed */
    int pd = parent < bd->nwalk ? bd->walk_dir[parent] : -1;
    const char *base = base_of(rel);
    d->parent = pd;
    d->file = -1;
    while (bd->phead < bd->pn) {
      int fid = bd->pending[bd->phead++];
      if (bd->files[fid].dir == pd &&
          !strcmp(bd->text + bd->files[fid].name, base)) {
        d->file = fid;
        break;
      }
    }
    if (d->file < 0 || pd < 0) {
      bd->cur = -1; /* can't be placed: left out, its entries too */
      return 0;
    }
    d->name = bd->files[d->file].name;
  }
  bd->walk_dir[id] = bd->ndirs;
  bd->cur = bd->ndirs++;
  bd->st->dirs = bd->ndirs;
  if (bd->b->progress && bd->ndirs % 256 == 0) {
    bd->b->progress(bd->b->ud, bd->st);
  }
  return bd->failed;
}

static void read_meta(BUILDER *bd, const CTUI_WM_FILE *f, int id) {
  const CTUI_WM_META_OPS *meta = bd->b->meta;
  const char *base = base_of(f->name);
  char mime[256];
  if (ctui_wm_mime_type_of_name(base, mime, sizeof mime) != 0) {
    snprintf(mime, sizeof mime, "application/octet-stream");
  }
  if (!meta->kind(base, mime)) {
    return;
  }
  bd->st->meta_read++;
  const CTUI_WM_META_REC *r = ctui_wm_files_fields_read(bd->ff, f, 0);
  if (!r || !r->kind) {
    col_add(bd, &bd->none, id, 0);
    return;
  }
  col_add(bd, &bd->kind, id, (long long)add_text(bd, r->kind));
  for (int i = 0; i < meta->nfields; i++) {
    const CTUI_QUERY_VALUE *v = &r->v[i];
    CTUI_QUERY_KIND k = meta->fields[i].kind;
    if (!v->has || k == CTUI_QUERY_AGE ||
        (k == CTUI_QUERY_TEXT && (!v->s || !*v->s))) {
      continue;
    }
    col_add(bd, &bd->cols[i], id,
            k == CTUI_QUERY_TEXT ? (long long)add_text(bd, v->s) : v->n);
  }
}

/* f's tags, rating, comment: every entry's, dot-folders' too (one
 * listxattr for most: none) */
static void read_xattrs(BUILDER *bd, const CTUI_WM_FILE *f, int id) {
  char path[PATH_MAX];
  CTUI_WM_FILES_XATTRS x;
  if (f->broken ||
      (size_t)snprintf(path, sizeof path, "%s/%s", bd->root, f->name) >=
          sizeof path ||
      !ctui_wm_files_xattrs_read(path, &x)) {
    return;
  }
  if (x.tags[0]) {
    col_add(bd, &bd->xtags, id, (long long)add_text(bd, x.tags));
  }
  if (x.rating >= 0) {
    col_add(bd, &bd->rating, id, x.rating);
  }
  if (x.comment[0]) {
    col_add(bd, &bd->comment, id, (long long)add_text(bd, x.comment));
  }
  bd->st->tagged++;
}

static int on_found(void *ud, const CTUI_WM_FILE *f) {
  BUILDER *bd = ud;
  if (bd->cur < 0 ||
      grow(&bd->files, &bd->capfiles, bd->nfiles + 1, sizeof *bd->files) != 0) {
    bd->failed = bd->cur >= 0;
    return bd->failed;
  }
  int id = bd->nfiles;
  BFILE *e = &bd->files[id];
  e->dir = bd->cur;
  e->name = add_text(bd, base_of(f->name));
  e->size = f->size;
  e->mtime_ns = (long long)f->mtime * 1000000000LL + f->mtime_nsec;
  e->mode = (unsigned)f->mode;
  e->flags = (f->is_dir ? CTUI_WM_FILES_IXF_DIR : 0) |
             (f->is_link ? CTUI_WM_FILES_IXF_LINK : 0) |
             (f->broken ? CTUI_WM_FILES_IXF_BROKEN : 0) |
             (f->exec ? CTUI_WM_FILES_IXF_EXEC : 0);
  bd->nfiles++;
  bd->st->files = bd->nfiles;
  if (f->is_dir && !f->is_link) {
    if (grow(&bd->pending, &bd->pcap, bd->pn + 1, sizeof *bd->pending) != 0) {
      bd->failed = 1;
      return 1;
    }
    bd->pending[bd->pn++] = id;
  } else if (bd->ff && !f->broken && !is_hidden_path(f->name)) {
    read_meta(bd, f, id);
  }
  read_xattrs(bd, f, id);
  return bd->failed;
}

/* the sections, in the order they're written */
typedef struct {
  char name[96];
  long long off, len;
} WSEC;

static void header(FILE *f, const BUILDER *bd, const WSEC *s, int n,
                   int worst) {
  const CTUI_WM_META_OPS *meta = bd->b->meta;
  fprintf(f,
          "{\"%s\":1,\"built\":%lld,\"meta\":{\"version\":%d,\"fields\":%d},"
          "\"count\":{\"dirs\":%d,\"files\":%d},\"roots\":[",
          CTUI_WM_FILES_IX_MAGIC, (long long)time(NULL),
          meta ? meta->version : 0, meta ? meta->nfields : 0, bd->ndirs,
          bd->nfiles);
  /* the roots on the first line too: a rebuild finds them even when the
   * rest is broken */
  for (int i = 0; i < bd->b->nroots; i++) {
    if (i) {
      fputc(',', f);
    }
    put_str(f, bd->b->roots[i]);
  }
  fputs("],\"at\":{", f);
  for (int i = 0; i < n; i++) {
    if (worst) {
      fprintf(f, "%s\"%s\":[%lld,%lld]", i ? "," : "", s[i].name, LLONG_MAX,
              LLONG_MAX);
    } else {
      fprintf(f, "%s\"%s\":[%lld,%lld]", i ? "," : "", s[i].name, s[i].off,
              s[i].len);
    }
  }
  fputc('}', f);
}

/* a line break now and then in a long array */
static void sep(FILE *f, int i, int n) {
  if (i + 1 < n) {
    fputc(',', f);
    if (i % 32 == 31) {
      fputc('\n', f);
    }
  }
}

static void put_ids(FILE *f, const int *ids, int n) {
  fputc('[', f);
  for (int i = 0; i < n; i++) {
    fprintf(f, "%d", ids[i]);
    sep(f, i, n);
  }
  fputc(']', f);
}

/* numbers, or texts (v: their offsets in bd's text) */
static void put_vals(FILE *f, const long long *v, int n, const BUILDER *bd,
                     int text) {
  fputc('[', f);
  for (int i = 0; i < n; i++) {
    if (text) {
      put_str(f, bd->text + v[i]);
    } else {
      fprintf(f, "%lld", v[i]);
    }
    sep(f, i, n);
  }
  fputc(']', f);
}

/* the section s's value written at the file's end, where it's noted */
static void begin(FILE *f, WSEC *s) {
  fprintf(f, ",\"%s\":", s->name);
  s->off = ftello(f);
}

static void end(FILE *f, WSEC *s) {
  s->len = ftello(f) - s->off;
  fputc('\n', f);
}

static int write_index(BUILDER *bd, FILE *f) {
  const CTUI_WM_META_OPS *meta = bd->b->meta;
  int nsec = 9 + (meta ? 2 + meta->nfields : 0), n = 0;
  WSEC *s = calloc((size_t)nsec, sizeof *s);
  long long *v = malloc(sizeof *v * (size_t)(bd->nfiles ? bd->nfiles : 1));
  if (!s || !v) {
    free(s);
    free(v);
    return -1;
  }
  static const char *const BASE[] = {"dirs",      "files",    "col.size",
                                     "col.mtime", "col.mode", "col.flags"};
  for (int i = 0; i < 6; i++) {
    snprintf(s[n++].name, sizeof s->name, "%s", BASE[i]);
  }
  static const char *const XATTRS[] = {"col.xtags", "col.rating",
                                       "col.comment"};
  for (int i = 0; i < 3; i++) {
    snprintf(s[n++].name, sizeof s->name, "%s", XATTRS[i]);
  }
  if (meta) {
    snprintf(s[n++].name, sizeof s->name, "meta.none");
    snprintf(s[n++].name, sizeof s->name, "col.kind");
    for (int i = 0; i < meta->nfields; i++) {
      if (meta->fields[i].kind != CTUI_QUERY_AGE) {
        snprintf(s[n++].name, sizeof s->name, "col.%s", meta->fields[i].name);
      }
    }
  }
  /* room for the header at its longest, then the sections */
  header(f, bd, s, n, 1);
  long long room = ftello(f) + 1;
  if (fseeko(f, room, SEEK_SET) != 0) {
    free(s);
    free(v);
    return -1;
  }
  int k = 0;
  begin(f, &s[k]);
  fputc('[', f);
  for (int i = 0; i < bd->ndirs; i++) {
    const BDIR *d = &bd->dirs[i];
    fprintf(f, "%s[%d,", i ? ",\n" : "\n", d->parent);
    put_str(f, bd->text + d->name);
    fprintf(f, ",%lld,%d,%lld]", d->mtime_ns, d->file, d->count);
  }
  fputc(']', f);
  end(f, &s[k++]);
  begin(f, &s[k]);
  fputc('[', f);
  for (int i = 0; i < bd->nfiles; i++) {
    fprintf(f, "%s[%d,", i ? ",\n" : "\n", bd->files[i].dir);
    put_str(f, bd->text + bd->files[i].name);
    fputc(']', f);
  }
  fputc(']', f);
  end(f, &s[k++]);
  for (int c = 0; c < 4; c++) {
    for (int i = 0; i < bd->nfiles; i++) {
      const BFILE *e = &bd->files[i];
      v[i] = c == 0   ? e->size
             : c == 1 ? e->mtime_ns
             : c == 2 ? (long long)e->mode
                      : e->flags;
    }
    begin(f, &s[k]);
    put_vals(f, v, bd->nfiles, bd, 0);
    end(f, &s[k++]);
  }
  const BCOL *xc[] = {&bd->xtags, &bd->rating, &bd->comment};
  for (int i = 0; i < 3; i++) {
    begin(f, &s[k]);
    fputs("{\"ids\":", f);
    put_ids(f, xc[i]->ids, xc[i]->n);
    fputs(",\n\"vals\":", f);
    put_vals(f, xc[i]->v, xc[i]->n, bd, i != 1);
    fputc('}', f);
    end(f, &s[k++]);
  }
  if (meta) {
    begin(f, &s[k]);
    put_ids(f, bd->none.ids, bd->none.n);
    end(f, &s[k++]);
    for (int i = -1; i < meta->nfields; i++) {
      if (i >= 0 && meta->fields[i].kind == CTUI_QUERY_AGE) {
        continue;
      }
      const BCOL *c = i < 0 ? &bd->kind : &bd->cols[i];
      begin(f, &s[k]);
      fputs("{\"ids\":", f);
      put_ids(f, c->ids, c->n);
      fputs(",\n\"vals\":", f);
      put_vals(f, c->v, c->n, bd,
               i < 0 || meta->fields[i].kind == CTUI_QUERY_TEXT);
      fputc('}', f);
      end(f, &s[k++]);
    }
  }
  fputs("}\n", f);
  /* the header over the room left for it, padded */
  int rc = fseeko(f, 0, SEEK_SET);
  if (rc == 0) {
    header(f, bd, s, n, 0);
    long long at = ftello(f);
    for (; at < room - 1; at++) {
      fputc(' ', f);
    }
    fputc('\n', f);
  }
  free(s);
  free(v);
  return rc == 0 && !ferror(f) ? 0 : -1;
}

/* the written index read back whole: 0 when it says what went in */
static int check(const char *path, const BUILDER *bd, char *err, size_t cap) {
  CTUI_WM_FILES_INDEX *ix = ctui_wm_files_index_open(path, err, cap);
  if (!ix) {
    return -1;
  }
  int rc = 0;
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(ix, &in);
  if (in.dirs != bd->ndirs || in.files != bd->nfiles ||
      ctui_wm_files_index_tables(ix) != 0) {
    rc = -1;
  }
  for (int i = 0; rc == 0; i++) {
    const char *name = ctui_wm_files_index_section_name(ix, i);
    if (!name) {
      break;
    }
    CTUI_WM_FILES_IX_SPARSE sp;
    const int *ids;
    if (!strncmp(name, "col.", 4) && strcmp(name, "col.size") &&
        strcmp(name, "col.mtime") && strcmp(name, "col.mode") &&
        strcmp(name, "col.flags")) {
      rc = ctui_wm_files_index_sparse(ix, name, &sp);
    } else if (!strncmp(name, "col.", 4)) {
      rc = ctui_wm_files_index_dense(ix, name) ? 0 : -1;
    } else if (!strcmp(name, "meta.none")) {
      rc = ctui_wm_files_index_ids(ix, name, &ids) == bd->none.n ? 0 : -1;
    }
    if (rc != 0) {
      snprintf(err, cap, "section %s doesn't read back", name);
    }
  }
  if (rc == 0) {
    for (int i = 0; i < bd->nfiles && rc == 0; i++) {
      const char *want = bd->text + bd->files[i].name;
      size_t n;
      const char *got = ctui_wm_files_index_name(ix, i, &n);
      if (!got || n != strlen(want) || memcmp(got, want, n) ||
          ctui_wm_files_index_file_dir(ix, i) != bd->files[i].dir) {
        snprintf(err, cap, "file %d doesn't read back", i);
        rc = -1;
      }
    }
  } else if (!err[0]) {
    snprintf(err, cap, "the counts don't read back");
  }
  ctui_wm_files_index_close(ix);
  return rc;
}

static int mkdirs(const char *file) {
  char d[PATH_MAX];
  snprintf(d, sizeof d, "%s", file);
  for (char *p = d + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      if (mkdir(d, 0755) != 0 && errno != EEXIST) {
        return -1;
      }
      *p = '/';
    }
  }
  return 0;
}

static void builder_free(BUILDER *bd) {
  free(bd->text);
  free(bd->dirs);
  free(bd->files);
  free(bd->walk_dir);
  free(bd->pending);
  free(bd->xtags.ids);
  free(bd->xtags.v);
  free(bd->rating.ids);
  free(bd->rating.v);
  free(bd->comment.ids);
  free(bd->comment.v);
  free(bd->kind.ids);
  free(bd->kind.v);
  free(bd->none.ids);
  free(bd->none.v);
  for (int i = 0; bd->cols && i < bd->b->meta->nfields; i++) {
    free(bd->cols[i].ids);
    free(bd->cols[i].v);
  }
  free(bd->cols);
  if (bd->ff) {
    if (bd->ff->cache) {
      ctui_wm_files_cache_close(bd->ff->cache);
      bd->ff->cache = NULL;
    }
    ctui_wm_files_fields_fini(bd->ff);
    free(bd->ff);
  }
}

int ctui_wm_files_index_build(const char *path, const CTUI_WM_FILES_IX_BUILD *b,
                              CTUI_WM_FILES_IX_STATS *st, char *err,
                              size_t cap) {
  *st = (CTUI_WM_FILES_IX_STATS){0};
  err[0] = '\0';
  char def[PATH_MAX], lock[PATH_MAX + 16], tmp[PATH_MAX + 32];
  if (!path) {
    if (ctui_wm_files_index_path(def, sizeof def) != 0) {
      snprintf(err, cap, "no $XDG_CACHE_HOME or $HOME");
      return -1;
    }
    path = def;
  }
  if (mkdirs(path) != 0) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    return -1;
  }
  ctui_wm_files_index_lock_path(path, lock, sizeof lock);
  int lfd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (lfd < 0) {
    snprintf(err, cap, "%s: %s", lock, strerror(errno));
    return -1;
  }
  if (flock(lfd, LOCK_EX | LOCK_NB) != 0) {
    close(lfd);
    return 1; /* another build */
  }
  BUILDER bd = {.b = b, .st = st, .cur = -1};
  if (b->meta) {
    bd.ff = calloc(1, sizeof *bd.ff);
    bd.cols = calloc((size_t)b->meta->nfields + 1, sizeof *bd.cols);
    if (!bd.ff || !bd.cols) {
      bd.failed = 1;
    } else {
      ctui_wm_files_fields_init(bd.ff, b->meta, "");
      bd.ff->root_of = builder_root;
      bd.ff->root_ctx = &bd;
      if (!b->no_cache) {
        bd.ff->cache = ctui_wm_files_cache_open(b->meta, NULL);
      }
    }
  }
  long long t0 = now_ms();
  CTUI_WM_FILES_WALK w = {
      .hidden = 1, .found = on_found, .folder = on_folder, .ud = &bd};
  for (int i = 0; i < b->nroots && !bd.failed; i++) {
    CTUI_WM_FILES_WALK_STATS ws;
    bd.root = b->roots[i];
    bd.nwalk = 0;
    bd.phead = bd.pn = 0;
    bd.cur = -1;
    if (ctui_wm_files_walk(b->roots[i], NULL, &w, &ws) < 0) {
      snprintf(err, cap, "%s: %s", b->roots[i], strerror(errno));
      builder_free(&bd);
      close(lfd);
      return -1;
    }
    st->denied += ws.denied;
  }
  st->walk_ms = now_ms() - t0;
  if (bd.failed) {
    snprintf(err, cap, "out of memory");
    builder_free(&bd);
    close(lfd);
    return -1;
  }
  if (b->progress) {
    b->progress(b->ud, st);
  }
  /* each folder's entries below it: its own, then its folders' (a
   * folder comes after its parent) */
  for (int i = 0; i < bd.ndirs; i++) {
    bd.dirs[i].count = 0;
  }
  for (int i = 0; i < bd.nfiles; i++) {
    bd.dirs[bd.files[i].dir].count++;
  }
  for (int i = bd.ndirs - 1; i > 0; i--) {
    if (bd.dirs[i].parent >= 0) {
      bd.dirs[bd.dirs[i].parent].count += bd.dirs[i].count;
    }
  }
  t0 = now_ms();
  snprintf(tmp, sizeof tmp, "%s.%ld.tmp", path, (long)getpid());
  FILE *f = fopen(tmp, "we");
  int rc = f ? write_index(&bd, f) : -1, e = errno;
  if (f) {
    if (rc == 0 && (fflush(f) != 0 || fsync(fileno(f)) != 0)) {
      rc = -1;
      e = errno;
    }
    if (fclose(f) != 0 && rc == 0) {
      rc = -1;
      e = errno;
    }
  }
  if (rc != 0) {
    snprintf(err, cap, "%s: %s", tmp, e ? strerror(e) : "not written");
  }
  st->write_ms = now_ms() - t0;
  t0 = now_ms();
  if (rc == 0) {
    struct stat ts;
    if (stat(tmp, &ts) == 0) {
      st->bytes = (long long)ts.st_size;
    }
    rc = check(tmp, &bd, err, cap);
  }
  st->check_ms = now_ms() - t0;
  if (rc == 0 && rename(tmp, path) != 0) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    rc = -1;
  }
  if (rc == 0) {
    /* what searches found changed since the last: in the new one now */
    char changes[PATH_MAX + 16];
    if (ctui_wm_files_index_changes_path(path, changes, sizeof changes) == 0) {
      unlink(changes);
    }
  }
  if (rc != 0) {
    unlink(tmp);
  }
  builder_free(&bd);
  close(lfd); /* the lock with it */
  return rc;
}

/* --- the commands --- */

static void build_progress(void *ud, const CTUI_WM_FILES_IX_STATS *st) {
  FILE *err = ud;
  fprintf(err, "\r%lld folders, %lld files, %lld read by meta", st->dirs,
          st->files, st->meta_read);
  fflush(err);
}

int ctui_wm_files_index_rebuild_main(int argc, char **argv, FILE *out,
                                     FILE *err) {
  const char *roots[64];
  char *owned[64];
  int n = 0, use_meta = 1, no_cache = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--no-meta")) {
      use_meta = 0;
    } else if (!strcmp(argv[i], "--no-cache")) {
      no_cache = 1;
    } else if (!strcmp(argv[i], "--background")) {
      /* the window's: out of the way of what's in front */
      errno = 0;
      if (nice(10) == -1 && errno) {
        fprintf(err, "ctui-files: nice: %s\n", strerror(errno));
      }
    } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
      fputs("usage: ctui-files --index-rebuild [--no-meta] [--no-cache] "
            "[DIR...]\n"
            "  DIR...       the folders indexed (default: the index's own,\n"
            "               else $HOME)\n"
            "  --no-meta    names, sizes and dates only\n"
            "  --no-cache   meta's fields read from every file (not from\n"
            "               ~/.cache/ctui-files/meta.ndjson)\n"
            "  --background at a lower priority (what ctui-files starts)\n",
            out);
      return 0;
    } else if (argv[i][0] == '-') {
      fprintf(err, "ctui-files: --index-rebuild: unknown option %s\n", argv[i]);
      return 2;
    } else if (n < 64) {
      char *r = realpath(argv[i], NULL);
      if (!r) {
        fprintf(err, "ctui-files: %s: %s\n", argv[i], strerror(errno));
        for (int k = 0; k < n; k++) {
          free(owned[k]);
        }
        return 2;
      }
      owned[n] = r;
      roots[n++] = r;
    }
  }
  /* the index's own roots, from its first line (there even when the rest
   * is broken) */
  char e[512], path[PATH_MAX];
  static char found[64][PATH_MAX];
  int there = ctui_wm_files_index_path(path, sizeof path) == 0 &&
              access(path, F_OK) == 0;
  if (!n && there) {
    int k = ctui_wm_files_index_roots(path, found, 64);
    for (int i = 0; i < k; i++) {
      if ((owned[n] = strdup(found[i])) != NULL) {
        roots[n] = owned[n];
        n++;
      }
    }
  }
  int unreadable = !n && there;
  const char *home = getenv("HOME");
  if (!n && home && *home && (owned[0] = strdup(home))) {
    roots[n++] = owned[0];
    if (unreadable) {
      fprintf(err,
              "ctui-files: the index there can't be read (an older "
              "format?): indexing %s; name the folders to index others\n",
              home);
    }
  }
  if (!n) {
    fprintf(err, "ctui-files: --index-rebuild: no folder to index\n");
    return 2;
  }
  CTUI_WM_FILES_IX_BUILD b = {.roots = roots,
                              .nroots = n,
                              .meta = use_meta ? ctui_wm_files_meta() : NULL,
                              .no_cache = no_cache,
                              .progress =
                                  isatty(fileno(err)) ? build_progress : NULL,
                              .ud = err};
  if (use_meta && !b.meta) {
    fprintf(err, "ctui-files: %s\n", CTUI_WM_FILES_NO_META);
  }
  CTUI_WM_FILES_IX_STATS st;
  int rc = ctui_wm_files_index_build(NULL, &b, &st, e, sizeof e);
  if (b.progress) {
    fputc('\n', err);
  }
  for (int k = 0; k < n; k++) {
    free(owned[k]);
  }
  if (rc == 1) {
    fprintf(err, "ctui-files: another rebuild is under way\n");
    return 1;
  }
  if (rc != 0) {
    fprintf(err, "ctui-files: --index-rebuild: %s\n", e);
    return 2;
  }
  fprintf(out,
          "%lld folders, %lld files (%lld unreadable folders), %lld read by "
          "meta, %lld tagged; %.1f MB; walk %lld ms, write %lld ms, check "
          "%lld ms\n",
          st.dirs, st.files, st.denied, st.meta_read, st.tagged,
          (double)st.bytes / (1 << 20), st.walk_ms, st.write_ms, st.check_ms);
  return 0;
}
