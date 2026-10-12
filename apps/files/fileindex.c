/* ctui-files' index of chosen folders: its writer and reader
 * (fileindex.h) */
/* st_mtim, flock(), O_CLOEXEC are POSIX / BSD */
#define _GNU_SOURCE

#include "fileindex.h"

#include "metacache.h"
#include "search.h"

#include "xdg/mime.h"
#include "json/json.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAGIC "ctui-files-index"
/* an index bigger than this isn't read (the drive's: ~50 MB) */
#define INDEX_MAX (2LL << 30)
/* a name or a meta text: what a section's string may decode to */
#define TEXT_MAX 65536

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int ctui_wm_files_index_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  int n = xdg && *xdg ? snprintf(out, cap, "%s/ctui-files/index.json", xdg)
          : home && *home
              ? snprintf(out, cap, "%s/.cache/ctui-files/index.json", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* --- strings: UTF-8 as it is, a stray byte as \udcXX --- */

/* the length of the well-formed UTF-8 sequence at p (no overlongs, no
 * surrogates, nothing past U+10FFFF), 0 for none */
static int utf8_len(const unsigned char *p) {
  if (p[0] >= 0xc2 && p[0] <= 0xdf) {
    return (p[1] & 0xc0) == 0x80 ? 2 : 0;
  }
  if (p[0] >= 0xe0 && p[0] <= 0xef) {
    unsigned lo = p[0] == 0xe0 ? 0xa0 : 0x80, hi = p[0] == 0xed ? 0x9f : 0xbf;
    return p[1] >= lo && p[1] <= hi && (p[2] & 0xc0) == 0x80 ? 3 : 0;
  }
  if (p[0] >= 0xf0 && p[0] <= 0xf4) {
    unsigned lo = p[0] == 0xf0 ? 0x90 : 0x80, hi = p[0] == 0xf4 ? 0x8f : 0xbf;
    return p[1] >= lo && p[1] <= hi && (p[2] & 0xc0) == 0x80 &&
                   (p[3] & 0xc0) == 0x80
               ? 4
               : 0;
  }
  return 0;
}

static void put_str(FILE *f, const char *s) {
  fputc('"', f);
  for (const unsigned char *p = (const unsigned char *)s; *p;) {
    int n;
    if (*p == '"' || *p == '\\') {
      fputc('\\', f);
      fputc(*p++, f);
    } else if (*p < 0x20) {
      fprintf(f, "\\u%04x", *p++);
    } else if (*p < 0x80) {
      fputc(*p++, f);
    } else if ((n = utf8_len(p)) > 0) {
      fwrite(p, 1, (size_t)n, f);
      p += n;
    } else {
      fprintf(f, "\\udc%02x", *p++);
    }
  }
  fputc('"', f);
}

/* --- building --- */

typedef struct {
  int parent, file;
  long long mtime_ns;
  size_t name; /* into text */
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
  BCOL kind, none, *cols; /* cols: one per meta field */
  int failed;             /* out of memory */
} BUILDER;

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
          "\"count\":{\"dirs\":%d,\"files\":%d},\"at\":{",
          MAGIC, (long long)time(NULL), meta ? meta->version : 0,
          meta ? meta->nfields : 0, bd->ndirs, bd->nfiles);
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
  int nsec = 6 + (meta ? 2 + meta->nfields : 0), n = 0;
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
    fprintf(f, ",%lld,%d]", d->mtime_ns, d->file);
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
      if (strcmp(ctui_wm_files_index_name(ix, i),
                 bd->text + bd->files[i].name) ||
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

static void lock_path(const char *path, char *out, size_t cap) {
  const char *slash = strrchr(path, '/');
  snprintf(out, cap, "%.*sindex.lock", slash ? (int)(slash - path + 1) : 0,
           path);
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
  lock_path(path, lock, sizeof lock);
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
  if (rc != 0) {
    unlink(tmp);
  }
  builder_free(&bd);
  close(lfd); /* the lock with it */
  return rc;
}

/* --- reading --- */

typedef struct {
  char *name;
  size_t off, len;
  int state; /* 0 unread, 1 read, -1 broken */
  long long *dense;
  int *ids;
  int n;
  long long *num;
  char **str;
  char *strbuf;
} SECTION;

struct CTUI_WM_FILES_INDEX {
  const char *map;
  size_t len;
  CTUI_WM_FILES_IX_INFO info;
  SECTION *sec;
  int nsec;
  int tables; /* 0 unread, 1 read, -1 broken */
  CTUI_WM_FILES_IX_DIR *dirs;
  char *dirnames;
  int *fdir;
  uint32_t *fname; /* into names */
  char *names;
};

/* a cursor over a section's text */
typedef struct {
  const char *p, *end;
} CUR;

static void ws(CUR *c) {
  while (c->p < c->end &&
         (*c->p == ' ' || *c->p == '\n' || *c->p == '\t' || *c->p == '\r')) {
    c->p++;
  }
}

static int expect(CUR *c, char ch) {
  ws(c);
  if (c->p < c->end && *c->p == ch) {
    c->p++;
    return 1;
  }
  return 0;
}

/* an integer: 0, or -1 */
static int num(CUR *c, long long *out) {
  ws(c);
  int neg = c->p < c->end && *c->p == '-';
  const char *p = c->p + neg;
  if (p >= c->end || *p < '0' || *p > '9') {
    return -1;
  }
  unsigned long long v = 0;
  for (; p < c->end && *p >= '0' && *p <= '9'; p++) {
    if (v > (ULLONG_MAX - 9) / 10) {
      return -1;
    }
    v = v * 10 + (unsigned)(*p - '0');
  }
  if (v > (unsigned long long)LLONG_MAX) {
    return -1;
  }
  c->p = p;
  *out = neg ? -(long long)v : (long long)v;
  return 0;
}

static int hex4(const char *p, const char *end, unsigned *out) {
  if (end - p < 4) {
    return -1;
  }
  unsigned v = 0;
  for (int i = 0; i < 4; i++) {
    char h = p[i];
    int d = h >= '0' && h <= '9'   ? h - '0'
            : h >= 'a' && h <= 'f' ? h - 'a' + 10
            : h >= 'A' && h <= 'F' ? h - 'A' + 10
                                   : -1;
    if (d < 0) {
      return -1;
    }
    v = v * 16 + (unsigned)d;
  }
  *out = v;
  return 0;
}

static size_t put_utf8(char *o, unsigned cp) {
  if (cp < 0x80) {
    o[0] = (char)cp;
    return 1;
  }
  if (cp < 0x800) {
    o[0] = (char)(0xc0 | cp >> 6);
    o[1] = (char)(0x80 | (cp & 0x3f));
    return 2;
  }
  if (cp < 0x10000) {
    o[0] = (char)(0xe0 | cp >> 12);
    o[1] = (char)(0x80 | (cp >> 6 & 0x3f));
    o[2] = (char)(0x80 | (cp & 0x3f));
    return 3;
  }
  o[0] = (char)(0xf0 | cp >> 18);
  o[1] = (char)(0x80 | (cp >> 12 & 0x3f));
  o[2] = (char)(0x80 | (cp >> 6 & 0x3f));
  o[3] = (char)(0x80 | (cp & 0x3f));
  return 4;
}

/* a string decoded into o (room: as long as its text, which it never
 * outgrows), NUL-terminated: its length, or -1 (a NUL in it, broken) */
static long str(CUR *c, char *o) {
  ws(c);
  if (c->p >= c->end || *c->p != '"') {
    return -1;
  }
  const char *p = c->p + 1;
  size_t n = 0;
  while (p < c->end && *p != '"') {
    unsigned char ch = (unsigned char)*p;
    if (ch < 0x20) {
      return -1;
    }
    if (ch != '\\') {
      o[n++] = (char)ch;
      p++;
      continue;
    }
    if (++p >= c->end) {
      return -1;
    }
    char e = *p++;
    unsigned cp;
    switch (e) {
    case '"':
    case '\\':
    case '/':
      o[n++] = e;
      break;
    case 'b':
      o[n++] = '\b';
      break;
    case 'f':
      o[n++] = '\f';
      break;
    case 'n':
      o[n++] = '\n';
      break;
    case 'r':
      o[n++] = '\r';
      break;
    case 't':
      o[n++] = '\t';
      break;
    case 'u':
      if (hex4(p, c->end, &cp) != 0 || cp == 0) {
        return -1;
      }
      p += 4;
      if (cp >= 0xd800 && cp <= 0xdbff) {
        unsigned lo;
        if (c->end - p < 6 || p[0] != '\\' || p[1] != 'u' ||
            hex4(p + 2, c->end, &lo) != 0 || lo < 0xdc00 || lo > 0xdfff) {
          return -1;
        }
        p += 6;
        cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
      } else if (cp >= 0xdc80 && cp <= 0xdcff) {
        o[n++] = (char)(cp & 0xff); /* a byte that wasn't UTF-8 */
        break;
      } else if (cp >= 0xdc00 && cp <= 0xdfff) {
        return -1;
      }
      n += put_utf8(o + n, cp);
      break;
    default:
      return -1;
    }
  }
  if (p >= c->end || n >= TEXT_MAX) {
    return -1;
  }
  c->p = p + 1;
  o[n] = '\0';
  return (long)n;
}

/* the next element of an array: 1 there's one, 0 the array ended, -1
 * broken. first: none read yet */
static int next(CUR *c, int first) {
  ws(c);
  if (c->p < c->end && *c->p == ']') {
    c->p++;
    return 0;
  }
  return first || expect(c, ',') ? 1 : -1;
}

static int at_end(CUR *c) {
  ws(c);
  return c->p == c->end;
}

CTUI_WM_FILES_INDEX *ctui_wm_files_index_open(const char *path, char *err,
                                              size_t cap) {
  char def[PATH_MAX];
  if (!path) {
    if (ctui_wm_files_index_path(def, sizeof def) != 0) {
      snprintf(err, cap, "no $XDG_CACHE_HOME or $HOME");
      return NULL;
    }
    path = def;
  }
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  struct stat st;
  if (fd < 0 || fstat(fd, &st) != 0) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    if (fd >= 0) {
      close(fd);
    }
    return NULL;
  }
  if (st.st_size < 2 || st.st_size > INDEX_MAX) {
    snprintf(err, cap, "%s: not an index", path);
    close(fd);
    return NULL;
  }
  const char *map =
      mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (map == MAP_FAILED) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    return NULL;
  }
  CTUI_WM_FILES_INDEX *ix = calloc(1, sizeof *ix);
  if (!ix) {
    munmap((void *)map, (size_t)st.st_size);
    snprintf(err, cap, "out of memory");
    return NULL;
  }
  ix->map = map;
  ix->len = (size_t)st.st_size;
  ix->info.bytes = (long long)st.st_size;
  /* the header: the first line, its object left open (the sections
   * follow it), closed here to be parsed */
  const char *nl = memchr(map, '\n', ix->len);
  char *head = NULL;
  CTUI_JSON *j = NULL;
  if (nl && (size_t)(nl - map) < (1u << 20)) {
    size_t n = (size_t)(nl - map);
    head = malloc(n + 2);
    if (head) {
      memcpy(head, map, n);
      head[n] = '}';
      head[n + 1] = '\0';
      char jerr[64];
      j = ctui_json_parse(head, jerr, sizeof jerr);
    }
  }
  free(head);
  const CTUI_JSON *at = ctui_json_get(j, "at");
  const CTUI_JSON *count = ctui_json_get(j, "count");
  const CTUI_JSON *meta = ctui_json_get(j, "meta");
  int ok = j && ctui_json_llong(ctui_json_get(j, MAGIC), 0) == 1 && at &&
           at->type == CTUI_JSON_OBJECT && count;
  if (ok) {
    ix->info.built = ctui_json_llong(ctui_json_get(j, "built"), 0);
    long long d = ctui_json_llong(ctui_json_get(count, "dirs"), -1);
    long long f = ctui_json_llong(ctui_json_get(count, "files"), -1);
    ok = d >= 0 && f >= 0 && d <= INT_MAX && f <= INT_MAX &&
         (size_t)f <= ix->len;
    ix->info.dirs = (int)d;
    ix->info.files = (int)f;
    ix->info.meta_version =
        (int)ctui_json_llong(ctui_json_get(meta, "version"), 0);
    ix->info.meta_fields =
        (int)ctui_json_llong(ctui_json_get(meta, "fields"), 0);
  }
  if (ok) {
    ix->sec = calloc((size_t)at->count + 1, sizeof *ix->sec);
    ok = ix->sec != NULL;
  }
  for (int i = 0; ok && i < at->count; i++) {
    const CTUI_JSON *v = &at->items[i];
    int pair = v->type == CTUI_JSON_ARRAY && v->count == 2;
    long long off = pair ? ctui_json_llong(&v->items[0], -1) : -1;
    long long len = pair ? ctui_json_llong(&v->items[1], -1) : -1;
    if (off < (long long)(nl - map) || len < 0 ||
        (unsigned long long)off + (unsigned long long)len > ix->len) {
      ok = 0;
      break;
    }
    SECTION *s = &ix->sec[ix->nsec];
    s->name = strdup(at->keys[i]);
    s->off = (size_t)off;
    s->len = (size_t)len;
    ok = s->name != NULL;
    ix->nsec += ok;
  }
  ctui_json_free(j);
  /* written whole: the object's closing brace after the last section (a
   * file cut short could hold every section yet) */
  size_t last = 0;
  for (int i = 0; i < ix->nsec; i++) {
    size_t e = ix->sec[i].off + ix->sec[i].len;
    last = e > last ? e : last;
  }
  CUR tail = {map + last, map + ix->len};
  ok = ok && expect(&tail, '}') && at_end(&tail);
  if (!ok || !ctui_wm_files_index_section(ix, "dirs", NULL) ||
      !ctui_wm_files_index_section(ix, "files", NULL)) {
    snprintf(err, cap, "%s: not an index of this version", path);
    ctui_wm_files_index_close(ix);
    return NULL;
  }
  return ix;
}

static void section_free(SECTION *s) {
  free(s->name);
  free(s->dense);
  free(s->ids);
  free(s->num);
  free(s->str);
  free(s->strbuf);
}

void ctui_wm_files_index_close(CTUI_WM_FILES_INDEX *ix) {
  if (!ix) {
    return;
  }
  for (int i = 0; i < ix->nsec; i++) {
    section_free(&ix->sec[i]);
  }
  free(ix->sec);
  free(ix->dirs);
  free(ix->dirnames);
  free(ix->fdir);
  free(ix->fname);
  free(ix->names);
  if (ix->map) {
    munmap((void *)ix->map, ix->len);
  }
  free(ix);
}

void ctui_wm_files_index_info(const CTUI_WM_FILES_INDEX *ix,
                              CTUI_WM_FILES_IX_INFO *out) {
  *out = ix->info;
}

static SECTION *find_section(const CTUI_WM_FILES_INDEX *ix, const char *name) {
  for (int i = 0; i < ix->nsec; i++) {
    if (!strcmp(ix->sec[i].name, name)) {
      return &ix->sec[i];
    }
  }
  return NULL;
}

const char *ctui_wm_files_index_section(const CTUI_WM_FILES_INDEX *ix,
                                        const char *name, size_t *len) {
  const SECTION *s = find_section(ix, name);
  if (s && len) {
    *len = s->len;
  }
  return s ? ix->map + s->off : NULL;
}

const char *ctui_wm_files_index_section_name(const CTUI_WM_FILES_INDEX *ix,
                                             int i) {
  return i >= 0 && i < ix->nsec ? ix->sec[i].name : NULL;
}

static CUR cur_of(const CTUI_WM_FILES_INDEX *ix, const SECTION *s) {
  return (CUR){ix->map + s->off, ix->map + s->off + s->len};
}

static int read_tables(CTUI_WM_FILES_INDEX *ix) {
  SECTION *sd = find_section(ix, "dirs"), *sf = find_section(ix, "files");
  int nd = ix->info.dirs, nf = ix->info.files;
  ix->dirs = calloc((size_t)nd + 1, sizeof *ix->dirs);
  ix->dirnames = malloc(sd->len + 1);
  ix->fdir = malloc(sizeof *ix->fdir * ((size_t)nf + 1));
  ix->fname = malloc(sizeof *ix->fname * ((size_t)nf + 1));
  ix->names = malloc(sf->len + 1);
  if (!ix->dirs || !ix->dirnames || !ix->fdir || !ix->fname || !ix->names ||
      sf->len > UINT32_MAX) {
    return -1;
  }
  CUR c = cur_of(ix, sf);
  size_t o = 0;
  int i = 0, more;
  if (!expect(&c, '[')) {
    return -1;
  }
  while ((more = next(&c, i == 0)) == 1) {
    long long dir;
    long n;
    if (i >= nf || !expect(&c, '[') || num(&c, &dir) != 0 || dir < 0 ||
        dir >= nd || !expect(&c, ',') || (n = str(&c, ix->names + o)) <= 0 ||
        !expect(&c, ']')) {
      return -1;
    }
    ix->fdir[i] = (int)dir;
    ix->fname[i++] = (uint32_t)o;
    o += (size_t)n + 1;
  }
  if (more < 0 || i != nf || !at_end(&c)) {
    return -1;
  }
  c = cur_of(ix, sd);
  o = 0;
  i = 0;
  if (!expect(&c, '[')) {
    return -1;
  }
  while ((more = next(&c, i == 0)) == 1) {
    long long parent, mtime, file;
    long n;
    if (i >= nd || !expect(&c, '[') || num(&c, &parent) != 0 || parent < -1 ||
        parent >= i || !expect(&c, ',') ||
        (n = str(&c, ix->dirnames + o)) <= 0 || !expect(&c, ',') ||
        num(&c, &mtime) != 0 || !expect(&c, ',') || num(&c, &file) != 0 ||
        file < -1 || file >= nf || (parent < 0) != (file < 0) ||
        !expect(&c, ']')) {
      return -1;
    }
    /* a root's name is its path, a folder's its entry's */
    if ((parent < 0 && ix->dirnames[o] != '/') ||
        (file >= 0 &&
         (ix->fdir[file] != (int)parent ||
          strcmp(ix->names + ix->fname[file], ix->dirnames + o)))) {
      return -1;
    }
    ix->dirs[i] =
        (CTUI_WM_FILES_IX_DIR){(int)parent, (int)file, mtime, ix->dirnames + o};
    i++;
    o += (size_t)n + 1;
  }
  if (more < 0 || i != nd || !at_end(&c)) {
    return -1;
  }
  /* a file's folder comes before it (the walk's order): no file sits in a
   * folder that's its own descendant */
  for (int k = 0; k < nd; k++) {
    if (ix->dirs[k].file >= 0) {
      int holder = ix->fdir[ix->dirs[k].file];
      if (holder >= k) {
        return -1;
      }
    }
  }
  return 0;
}

int ctui_wm_files_index_tables(CTUI_WM_FILES_INDEX *ix) {
  if (!ix->tables) {
    ix->tables = read_tables(ix) == 0 ? 1 : -1;
  }
  return ix->tables == 1 ? 0 : -1;
}

const CTUI_WM_FILES_IX_DIR *
ctui_wm_files_index_dir(const CTUI_WM_FILES_INDEX *ix, int i) {
  return ix->tables == 1 && i >= 0 && i < ix->info.dirs ? &ix->dirs[i] : NULL;
}

int ctui_wm_files_index_file_dir(const CTUI_WM_FILES_INDEX *ix, int id) {
  return ix->tables == 1 && id >= 0 && id < ix->info.files ? ix->fdir[id] : -1;
}

const char *ctui_wm_files_index_name(const CTUI_WM_FILES_INDEX *ix, int id) {
  return ix->tables == 1 && id >= 0 && id < ix->info.files
             ? ix->names + ix->fname[id]
             : NULL;
}

/* a folder's depth past which a path can't fit anyway */
#define DEPTH_MAX (PATH_MAX / 2)

size_t ctui_wm_files_index_path_of(const CTUI_WM_FILES_INDEX *ix, int dir,
                                   int id, char *out, size_t cap) {
  if (ix->tables != 1 || cap == 0) {
    return 0;
  }
  if (id >= 0) {
    if (id >= ix->info.files) {
      return 0;
    }
    dir = ix->fdir[id];
  }
  if (dir < 0 || dir >= ix->info.dirs) {
    return 0;
  }
  /* the folders from the root down (parents come first: the walk's
   * order, checked when the tables were read) */
  int chain[DEPTH_MAX], n = 0;
  for (int d = dir; d >= 0; d = ix->dirs[d].parent) {
    if (n == DEPTH_MAX) {
      return 0;
    }
    chain[n++] = d;
  }
  size_t at = 0;
  for (int i = n - 1; i >= -1; i--) {
    const char *part = i >= 0    ? ix->dirs[chain[i]].name
                       : id >= 0 ? ix->names + ix->fname[id]
                                 : NULL;
    if (!part) {
      break;
    }
    size_t pl = strlen(part);
    int slash = at > 0 && out[at - 1] != '/';
    if (at + (size_t)slash + pl >= cap) {
      return 0;
    }
    if (slash) {
      out[at++] = '/';
    }
    memcpy(out + at, part, pl);
    at += pl;
  }
  out[at] = '\0';
  return at;
}

const long long *ctui_wm_files_index_dense(CTUI_WM_FILES_INDEX *ix,
                                           const char *name) {
  SECTION *s = find_section(ix, name);
  if (!s || s->state < 0) {
    return NULL;
  }
  if (s->state == 0) {
    int nf = ix->info.files, i = 0, more;
    s->state = -1;
    s->dense = malloc(sizeof *s->dense * ((size_t)nf + 1));
    CUR c = cur_of(ix, s);
    if (!s->dense || !expect(&c, '[')) {
      return NULL;
    }
    while ((more = next(&c, i == 0)) == 1) {
      if (i >= nf || num(&c, &s->dense[i++]) != 0) {
        return NULL;
      }
    }
    if (more < 0 || i != nf || !at_end(&c)) {
      return NULL;
    }
    s->n = nf;
    s->state = 1;
  }
  return s->dense;
}

/* an array of ascending ids below the file count into *ids: how many, or
 * -1 */
static int read_ids(CUR *c, int nf, int **ids) {
  int n = 0, cap = 0, more;
  long long prev = -1;
  if (!expect(c, '[')) {
    return -1;
  }
  while ((more = next(c, n == 0)) == 1) {
    long long id;
    if (num(c, &id) != 0 || id <= prev || id >= nf ||
        grow(ids, &cap, n + 1, sizeof **ids) != 0) {
      return -1;
    }
    (*ids)[n++] = (int)(prev = id);
  }
  return more < 0 ? -1 : n;
}

int ctui_wm_files_index_ids(CTUI_WM_FILES_INDEX *ix, const char *name,
                            const int **ids) {
  SECTION *s = find_section(ix, name);
  if (!s || s->state < 0) {
    return -1;
  }
  if (s->state == 0) {
    CUR c = cur_of(ix, s);
    s->state = -1;
    s->n = read_ids(&c, ix->info.files, &s->ids);
    if (s->n < 0 || !at_end(&c)) {
      return -1;
    }
    s->state = 1;
  }
  *ids = s->ids;
  return s->n;
}

static int read_sparse(CTUI_WM_FILES_INDEX *ix, SECTION *s) {
  /* {"ids":[...],"vals":[...]}: the keys in that order (ours) */
  CUR c = cur_of(ix, s);
  if (!expect(&c, '{')) {
    return -1;
  }
  ws(&c);
  if ((size_t)(c.end - c.p) < 6 || memcmp(c.p, "\"ids\"", 5)) {
    return -1;
  }
  c.p += 5;
  if (!expect(&c, ':') || (s->n = read_ids(&c, ix->info.files, &s->ids)) < 0 ||
      !expect(&c, ',')) {
    return -1;
  }
  ws(&c);
  if ((size_t)(c.end - c.p) < 7 || memcmp(c.p, "\"vals\"", 6)) {
    return -1;
  }
  c.p += 6;
  if (!expect(&c, ':') || !expect(&c, '[')) {
    return -1;
  }
  ws(&c);
  int text = c.p < c.end && *c.p == '"';
  if (text) {
    s->str = malloc(sizeof *s->str * ((size_t)s->n + 1));
    s->strbuf = malloc(s->len + 1);
  } else {
    s->num = malloc(sizeof *s->num * ((size_t)s->n + 1));
  }
  if (text ? !s->str || !s->strbuf : !s->num) {
    return -1;
  }
  size_t o = 0;
  int i = 0, more;
  while ((more = next(&c, i == 0)) == 1) {
    if (i >= s->n) {
      return -1;
    }
    if (text) {
      long n = str(&c, s->strbuf + o);
      if (n < 0) {
        return -1;
      }
      s->str[i++] = s->strbuf + o;
      o += (size_t)n + 1;
    } else if (num(&c, &s->num[i++]) != 0) {
      return -1;
    }
  }
  return more < 0 || i != s->n || !expect(&c, '}') || !at_end(&c) ? -1 : 0;
}

int ctui_wm_files_index_sparse(CTUI_WM_FILES_INDEX *ix, const char *name,
                               CTUI_WM_FILES_IX_SPARSE *out) {
  SECTION *s = find_section(ix, name);
  if (!s || s->state < 0) {
    return -1;
  }
  if (s->state == 0) {
    s->state = read_sparse(ix, s) == 0 ? 1 : -1;
    if (s->state < 0) {
      return -1;
    }
  }
  *out = (CTUI_WM_FILES_IX_SPARSE){s->n, s->ids, s->num,
                                   (const char *const *)s->str};
  return 0;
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
    } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
      fputs("usage: ctui-files --index-rebuild [--no-meta] [--no-cache] "
            "[DIR...]\n"
            "  DIR...       the folders indexed (default: the index's own,\n"
            "               else $HOME)\n"
            "  --no-meta    names, sizes and dates only\n"
            "  --no-cache   meta's fields read from every file (not from\n"
            "               ~/.cache/ctui-files/meta.ndjson)\n",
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
  CTUI_WM_FILES_INDEX *old = NULL;
  char e[512];
  if (!n && (old = ctui_wm_files_index_open(NULL, e, sizeof e)) != NULL &&
      ctui_wm_files_index_tables(old) == 0) {
    for (int d = 0; d < old->info.dirs && n < 64; d++) {
      if (old->dirs[d].parent < 0 && (owned[n] = strdup(old->dirs[d].name))) {
        roots[n] = owned[n];
        n++;
      }
    }
  }
  ctui_wm_files_index_close(old);
  const char *home = getenv("HOME");
  if (!n && home && *home && (owned[0] = strdup(home))) {
    roots[n++] = owned[0];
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
          "meta; %.1f MB; walk %lld ms, write %lld ms, check %lld ms\n",
          st.dirs, st.files, st.denied, st.meta_read,
          (double)st.bytes / (1 << 20), st.walk_ms, st.write_ms, st.check_ms);
  return 0;
}

int ctui_wm_files_index_info_main(FILE *out, FILE *err) {
  char e[512];
  CTUI_WM_FILES_INDEX *ix = ctui_wm_files_index_open(NULL, e, sizeof e);
  if (!ix) {
    fprintf(err, "ctui-files: %s\n", e);
    return 2;
  }
  long long t0 = now_ms();
  if (ctui_wm_files_index_tables(ix) != 0) {
    fprintf(err, "ctui-files: the index is broken: rebuild it\n");
    ctui_wm_files_index_close(ix);
    return 2;
  }
  long long tables = now_ms() - t0;
  time_t built = (time_t)ix->info.built;
  char when[64] = "";
  struct tm tm;
  if (localtime_r(&built, &tm)) {
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
  }
  fprintf(out, "built %s; %d folders, %d files; %.1f MB\n", when, ix->info.dirs,
          ix->info.files, (double)ix->info.bytes / (1 << 20));
  for (int d = 0; d < ix->info.dirs; d++) {
    if (ix->dirs[d].parent < 0) {
      fprintf(out, "root %s\n", ix->dirs[d].name);
    }
  }
  fprintf(out, "%-18s %10s %8s\n", "section", "bytes", "read ms");
  fprintf(out, "%-18s %10s %8lld\n", "dirs + files", "", tables);
  for (int i = 0; i < ix->nsec; i++) {
    SECTION *s = &ix->sec[i];
    t0 = now_ms();
    int ok = 1;
    CTUI_WM_FILES_IX_SPARSE sp;
    const int *ids;
    if (!strcmp(s->name, "dirs") || !strcmp(s->name, "files")) {
      t0 = -1;
    } else if (!strcmp(s->name, "meta.none")) {
      ok = ctui_wm_files_index_ids(ix, s->name, &ids) >= 0;
    } else if (!strcmp(s->name, "col.size") || !strcmp(s->name, "col.mtime") ||
               !strcmp(s->name, "col.mode") || !strcmp(s->name, "col.flags")) {
      ok = ctui_wm_files_index_dense(ix, s->name) != NULL;
    } else {
      ok = ctui_wm_files_index_sparse(ix, s->name, &sp) == 0;
    }
    if (t0 < 0) {
      fprintf(out, "%-18s %10zu\n", s->name, s->len);
    } else {
      fprintf(out, "%-18s %10zu %8lld%s\n", s->name, s->len, now_ms() - t0,
              ok ? "" : "  broken");
    }
  }
  ctui_wm_files_index_close(ix);
  return 0;
}
