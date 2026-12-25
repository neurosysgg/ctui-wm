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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int grow(void *array_at, int *cap, int need, size_t size) {
  if (need <= *cap) {
    return 0;
  }

  int new_cap = *cap ? *cap : 256;
  while (new_cap < need) {
    new_cap *= 2;
  }

  void *glyphs = realloc(*(void **)array_at, (size_t)new_cap * size);
  if (!glyphs) {
    return -1;
  }

  *(void **)array_at = glyphs;
  *cap = new_cap;
  return 0;
}

static void put_file(void *ctx, const char *cur, size_t len) {
  fwrite(cur, 1, len, ctx);
}

static void put_str(FILE *file, const char *text) {
  ixj_put_str(put_file, file, text);
}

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

static size_t add_text(BUILDER *builder, const char *text) {
  size_t len = strlen(text) + 1;
  if (builder->tn + len > builder->tcap) {
    size_t new_cap = builder->tcap ? builder->tcap : 1 << 16;
    while (new_cap < builder->tn + len) {
      new_cap *= 2;
    }

    char *buf = realloc(builder->text, new_cap);
    if (!buf) {
      builder->failed = 1;
      return 0;
    }

    builder->text = buf;
    builder->tcap = new_cap;
  }

  memcpy(builder->text + builder->tn, text, len);
  builder->tn += len;
  return builder->tn - len;
}

static void col_add(BUILDER *builder, BCOL *bcol, int id, long long value) {
  if (grow(&bcol->ids, &bcol->capi, bcol->n + 1, sizeof *bcol->ids) != 0 ||
      grow(&bcol->v, &bcol->capv, bcol->n + 1, sizeof *bcol->v) != 0) {
    builder->failed = 1;
    return;
  }

  bcol->ids[bcol->n] = id;
  bcol->v[bcol->n++] = value;
}

static const char *base_of(const char *name) {
  const char *slash = strrchr(name, '/');
  return slash ? slash + 1 : name;
}

static int is_hidden_path(const char *rel) {
  for (const char *cur = rel; *cur; cur++) {
    if (*cur == '.' && (cur == rel || cur[-1] == '/')) {
      return 1;
    }
  }

  return 0;
}

static const char *builder_root(void *ctx, const CTUI_WM_FILE *file) {
  (void)file;
  return ((BUILDER *)ctx)->root;
}

static int on_folder(void *ctx, const char *rel, int id, int parent,
                     const struct stat *file_info) {
  BUILDER *builder = ctx;
  if (grow(&builder->dirs, &builder->capdirs, builder->ndirs + 1,
           sizeof *builder->dirs) != 0 ||
      grow(&builder->walk_dir, &builder->capwalk, id + 1,
           sizeof *builder->walk_dir) != 0) {
    builder->failed = 1;
    return 1;
  }

  while (builder->nwalk <= id) {
    builder->walk_dir[builder->nwalk++] = -1;
  }

  BDIR *bdir = &builder->dirs[builder->ndirs];
  bdir->mtime_ns = (long long)file_info->st_mtim.tv_sec * 1000000000LL +
                   file_info->st_mtim.tv_nsec;

  if (parent < 0) {
    bdir->parent = -1;
    bdir->file = -1;
    bdir->name = add_text(builder, builder->root);
  }

  else {
    /* the entries queued come in the order the walk queued them; the
     * ones it didn't go into (another device, unreadable) are passed */
    int parent_dir = parent < builder->nwalk ? builder->walk_dir[parent] : -1;
    const char *base = base_of(rel);

    bdir->parent = parent_dir;
    bdir->file = -1;

    while (builder->phead < builder->pn) {
      int fid = builder->pending[builder->phead++];
      if (builder->files[fid].dir == parent_dir &&
          !strcmp(builder->text + builder->files[fid].name, base)) {
        bdir->file = fid;
        break;
      }
    }

    if (bdir->file < 0 || parent_dir < 0) {
      builder->cur = -1; /* can't be placed: left out, its entries too */
      return 0;
    }

    bdir->name = builder->files[bdir->file].name;
  }

  builder->walk_dir[id] = builder->ndirs;
  builder->cur = builder->ndirs++;
  builder->st->dirs = builder->ndirs;

  if (builder->b->progress && builder->ndirs % 256 == 0) {
    builder->b->progress(builder->b->ud, builder->st);
  }

  return builder->failed;
}

static void read_meta(BUILDER *builder, const CTUI_WM_FILE *file, int id) {
  const CTUI_WM_META_OPS *meta = builder->b->meta;
  const char *base = base_of(file->name);
  char mime[256];

  if (ctui_wm_mime_type_of_name(base, mime, sizeof mime) != 0) {
    snprintf(mime, sizeof mime, "application/octet-stream");
  }

  if (!meta->kind(base, mime)) {
    return;
  }

  builder->st->meta_read++;
  const CTUI_WM_META_REC *rec = ctui_wm_files_fields_read(builder->ff, file, 0);

  if (!rec || !rec->kind) {
    col_add(builder, &builder->none, id, 0);
    return;
  }

  col_add(builder, &builder->kind, id, (long long)add_text(builder, rec->kind));
  for (int i = 0; i < meta->nfields; i++) {
    const CTUI_QUERY_VALUE *value = &rec->v[i];
    CTUI_QUERY_KIND query_kind = meta->fields[i].kind;

    if (!value->has || query_kind == CTUI_QUERY_AGE ||
        (query_kind == CTUI_QUERY_TEXT && (!value->s || !*value->s))) {
      continue;
    }

    col_add(builder, &builder->cols[i], id,
            query_kind == CTUI_QUERY_TEXT
                ? (long long)add_text(builder, value->s)
                : value->n);
  }
}

/* `file`'s tags, rating, comment: every entry's, dot-folders' too (one
 * listxattr for most: none) */
static void read_xattrs(BUILDER *builder, const CTUI_WM_FILE *file, int id) {
  char path[PATH_MAX];
  CTUI_WM_FILES_XATTRS x;

  if (file->broken ||
      (size_t)snprintf(path, sizeof path, "%s/%s", builder->root, file->name) >=
          sizeof path ||
      !ctui_wm_files_xattrs_read(path, &x)) {
    return;
  }

  if (x.tags[0]) {
    col_add(builder, &builder->xtags, id, (long long)add_text(builder, x.tags));
  }

  if (x.rating >= 0) {
    col_add(builder, &builder->rating, id, x.rating);
  }

  if (x.comment[0]) {
    col_add(builder, &builder->comment, id,
            (long long)add_text(builder, x.comment));
  }

  builder->st->tagged++;
}

static int on_found(void *ctx, const CTUI_WM_FILE *file) {
  BUILDER *builder = ctx;
  if (builder->cur < 0 ||
      grow(&builder->files, &builder->capfiles, builder->nfiles + 1,
           sizeof *builder->files) != 0) {
    builder->failed = builder->cur >= 0;
    return builder->failed;
  }

  int id = builder->nfiles;
  BFILE *bfile = &builder->files[id];

  bfile->dir = builder->cur;
  bfile->name = add_text(builder, base_of(file->name));
  bfile->size = file->size;
  bfile->mtime_ns = (long long)file->mtime * 1000000000LL + file->mtime_nsec;
  bfile->mode = (unsigned)file->mode;
  bfile->flags = (file->is_dir ? CTUI_WM_FILES_IXF_DIR : 0) |
                 (file->is_link ? CTUI_WM_FILES_IXF_LINK : 0) |
                 (file->broken ? CTUI_WM_FILES_IXF_BROKEN : 0) |
                 (file->exec ? CTUI_WM_FILES_IXF_EXEC : 0);
  builder->nfiles++;
  builder->st->files = builder->nfiles;

  if (file->is_dir && !file->is_link) {
    if (grow(&builder->pending, &builder->pcap, builder->pn + 1,
             sizeof *builder->pending) != 0) {
      builder->failed = 1;
      return 1;
    }

    builder->pending[builder->pn++] = id;
  }

  else if (builder->ff && !file->broken && !is_hidden_path(file->name)) {
    read_meta(builder, file, id);
  }

  read_xattrs(builder, file, id);
  return builder->failed;
}

/* the sections, in the order they're written */
typedef struct {
  char name[96];
  long long off, len;
} WSEC;

static void header(FILE *file, const BUILDER *builder, const WSEC *section,
                   int count, int worst) {
  const CTUI_WM_META_OPS *meta = builder->b->meta;
  fprintf(file,
          "{\"%s\":1,\"built\":%lld,\"meta\":{\"version\":%d,\"fields\":%d},"
          "\"count\":{\"dirs\":%d,\"files\":%d},\"roots\":[",
          CTUI_WM_FILES_IX_MAGIC, (long long)time(NULL),
          meta ? meta->version : 0, meta ? meta->nfields : 0, builder->ndirs,
          builder->nfiles);

  /* the roots on the first line too: a rebuild finds them even when the
   * rest is broken */
  for (int i = 0; i < builder->b->nroots; i++) {
    if (i) {
      fputc(',', file);
    }

    put_str(file, builder->b->roots[i]);
  }

  fputs("],\"at\":{", file);
  for (int i = 0; i < count; i++) {
    if (worst) {
      fprintf(file, "%s\"%s\":[%lld,%lld]", i ? "," : "", section[i].name,
              LLONG_MAX, LLONG_MAX);
    }

    else {
      fprintf(file, "%s\"%s\":[%lld,%lld]", i ? "," : "", section[i].name,
              section[i].off, section[i].len);
    }
  }

  fputc('}', file);
}

/* a line break now and then in a long array */
static void sep(FILE *file, int i, int count) {
  if (i + 1 < count) {
    fputc(',', file);
    if (i % 32 == 31) {
      fputc('\n', file);
    }
  }
}

static void put_ids(FILE *file, const int *ids, int count) {
  fputc('[', file);
  for (int i = 0; i < count; i++) {
    fprintf(file, "%d", ids[i]);
    sep(file, i, count);
  }

  fputc(']', file);
}

/* numbers, or texts (`values`: their offsets in `builder`'s text) */
static void put_vals(FILE *file, const long long *values, int count,
                     const BUILDER *builder, int text) {
  fputc('[', file);
  for (int i = 0; i < count; i++) {
    if (text) {
      put_str(file, builder->text + values[i]);
    }

    else {
      fprintf(file, "%lld", values[i]);
    }

    sep(file, i, count);
  }

  fputc(']', file);
}

/* the section `section`'s value written at the file's end, where it's noted */
static void begin(FILE *file, WSEC *section) {
  fprintf(file, ",\"%s\":", section->name);
  section->off = ftello(file);
}

static void end(FILE *file, WSEC *section) {
  section->len = ftello(file) - section->off;
  fputc('\n', file);
}

static int write_index(BUILDER *builder, FILE *file) {
  const CTUI_WM_META_OPS *meta = builder->b->meta;
  int nsec = 9 + (meta ? 2 + meta->nfields : 0);
  int total = 0;
  WSEC *section = calloc((size_t)nsec, sizeof *section);
  long long *values =
      malloc(sizeof *values * (size_t)(builder->nfiles ? builder->nfiles : 1));

  if (!section || !values) {
    free(section);
    free(values);
    return -1;
  }

  static const char *const BASE[] = {"dirs",      "files",    "col.size",
                                     "col.mtime", "col.mode", "col.flags"};
  for (int i = 0; i < 6; i++) {
    snprintf(section[total++].name, sizeof section->name, "%s", BASE[i]);
  }

  static const char *const XATTRS[] = {"col.xtags", "col.rating",
                                       "col.comment"};
  for (int i = 0; i < 3; i++) {
    snprintf(section[total++].name, sizeof section->name, "%s", XATTRS[i]);
  }

  if (meta) {
    snprintf(section[total++].name, sizeof section->name, "meta.none");
    snprintf(section[total++].name, sizeof section->name, "col.kind");

    for (int i = 0; i < meta->nfields; i++) {
      if (meta->fields[i].kind != CTUI_QUERY_AGE) {
        snprintf(section[total++].name, sizeof section->name, "col.%s",
                 meta->fields[i].name);
      }
    }
  }

  /* room for the header at its longest, then the sections */
  header(file, builder, section, total, 1);
  long long room = ftello(file) + 1;

  if (fseeko(file, room, SEEK_SET) != 0) {
    free(section);
    free(values);
    return -1;
  }

  int slot = 0;
  begin(file, &section[slot]);
  fputc('[', file);

  for (int i = 0; i < builder->ndirs; i++) {
    const BDIR *bdir = &builder->dirs[i];
    fprintf(file, "%s[%d,", i ? ",\n" : "\n", bdir->parent);
    put_str(file, builder->text + bdir->name);
    fprintf(file, ",%lld,%d,%lld]", bdir->mtime_ns, bdir->file, bdir->count);
  }

  fputc(']', file);
  end(file, &section[slot++]);
  begin(file, &section[slot]);
  fputc('[', file);

  for (int i = 0; i < builder->nfiles; i++) {
    fprintf(file, "%s[%d,", i ? ",\n" : "\n", builder->files[i].dir);
    put_str(file, builder->text + builder->files[i].name);
    fputc(']', file);
  }

  fputc(']', file);
  end(file, &section[slot++]);

  for (int c = 0; c < 4; c++) {
    for (int i = 0; i < builder->nfiles; i++) {
      const BFILE *bfile = &builder->files[i];
      values[i] = c == 0   ? bfile->size
                  : c == 1 ? bfile->mtime_ns
                  : c == 2 ? (long long)bfile->mode
                           : bfile->flags;
    }

    begin(file, &section[slot]);
    put_vals(file, values, builder->nfiles, builder, 0);
    end(file, &section[slot++]);
  }

  const BCOL *index_cols[] = {&builder->xtags, &builder->rating,
                              &builder->comment};
  for (int i = 0; i < 3; i++) {
    begin(file, &section[slot]);
    fputs("{\"ids\":", file);
    put_ids(file, index_cols[i]->ids, index_cols[i]->n);
    fputs(",\n\"vals\":", file);
    put_vals(file, index_cols[i]->v, index_cols[i]->n, builder, i != 1);
    fputc('}', file);
    end(file, &section[slot++]);
  }

  if (meta) {
    begin(file, &section[slot]);
    put_ids(file, builder->none.ids, builder->none.n);
    end(file, &section[slot++]);

    for (int i = -1; i < meta->nfields; i++) {
      if (i >= 0 && meta->fields[i].kind == CTUI_QUERY_AGE) {
        continue;
      }

      const BCOL *bcol = i < 0 ? &builder->kind : &builder->cols[i];
      begin(file, &section[slot]);
      fputs("{\"ids\":", file);
      put_ids(file, bcol->ids, bcol->n);
      fputs(",\n\"vals\":", file);
      put_vals(file, bcol->v, bcol->n, builder,
               i < 0 || meta->fields[i].kind == CTUI_QUERY_TEXT);
      fputc('}', file);
      end(file, &section[slot++]);
    }
  }

  fputs("}\n", file);
  /* the header over the room left for it, padded */
  int rc = fseeko(file, 0, SEEK_SET);

  if (rc == 0) {
    header(file, builder, section, total, 0);
    long long at = ftello(file);

    for (; at < room - 1; at++) {
      fputc(' ', file);
    }

    fputc('\n', file);
  }

  free(section);
  free(values);
  return rc == 0 && !ferror(file) ? 0 : -1;
}

/* the written index read back whole: 0 when it says what went in */
static int check(const char *path, const BUILDER *builder, char *err,
                 size_t cap) {
  CTUI_WM_FILES_INDEX *index = ctui_wm_files_index_open(path, err, cap);
  if (!index) {
    return -1;
  }

  int rc = 0;
  CTUI_WM_FILES_IX_INFO in;
  ctui_wm_files_index_info(index, &in);

  if (in.dirs != builder->ndirs || in.files != builder->nfiles ||
      ctui_wm_files_index_tables(index) != 0) {
    rc = -1;
  }

  for (int i = 0; rc == 0; i++) {
    const char *name = ctui_wm_files_index_section_name(index, i);
    if (!name) {
      break;
    }

    CTUI_WM_FILES_IX_SPARSE sparse;
    const int *ids;

    if (!strncmp(name, "col.", 4) && strcmp(name, "col.size") &&
        strcmp(name, "col.mtime") && strcmp(name, "col.mode") &&
        strcmp(name, "col.flags")) {
      rc = ctui_wm_files_index_sparse(index, name, &sparse);
    }

    else if (!strncmp(name, "col.", 4)) {
      rc = ctui_wm_files_index_dense(index, name) ? 0 : -1;
    }

    else if (!strcmp(name, "meta.none")) {
      rc = ctui_wm_files_index_ids(index, name, &ids) == builder->none.n ? 0
                                                                         : -1;
    }

    if (rc != 0) {
      snprintf(err, cap, "section %s doesn't read back", name);
    }
  }

  if (rc == 0) {
    for (int i = 0; i < builder->nfiles && rc == 0; i++) {
      const char *want = builder->text + builder->files[i].name;
      size_t len;
      const char *got = ctui_wm_files_index_name(index, i, &len);

      if (!got || len != strlen(want) || memcmp(got, want, len) ||
          ctui_wm_files_index_file_dir(index, i) != builder->files[i].dir) {
        snprintf(err, cap, "file %d doesn't read back", i);
        rc = -1;
      }
    }
  }

  else if (!err[0]) {
    snprintf(err, cap, "the counts don't read back");
  }

  ctui_wm_files_index_close(index);
  return rc;
}

static int mkdirs(const char *file) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s", file);

  for (char *cur = path + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        return -1;
      }

      *cur = '/';
    }
  }

  return 0;
}

static void builder_free(BUILDER *builder) {
  free(builder->text);
  free(builder->dirs);
  free(builder->files);
  free(builder->walk_dir);
  free(builder->pending);
  free(builder->xtags.ids);
  free(builder->xtags.v);
  free(builder->rating.ids);
  free(builder->rating.v);
  free(builder->comment.ids);
  free(builder->comment.v);
  free(builder->kind.ids);
  free(builder->kind.v);
  free(builder->none.ids);
  free(builder->none.v);

  for (int i = 0; builder->cols && i < builder->b->meta->nfields; i++) {
    free(builder->cols[i].ids);
    free(builder->cols[i].v);
  }

  free(builder->cols);
  if (builder->ff) {
    if (builder->ff->cache) {
      ctui_wm_files_cache_close(builder->ff->cache);
      builder->ff->cache = NULL;
    }

    ctui_wm_files_fields_fini(builder->ff);
    free(builder->ff);
  }
}

int ctui_wm_files_index_build(const char *path,
                              const CTUI_WM_FILES_IX_BUILD *build,
                              CTUI_WM_FILES_IX_STATS *st, char *err,
                              size_t cap) {
  *st = (CTUI_WM_FILES_IX_STATS){0};
  err[0] = '\0';
  char default_path[PATH_MAX];
  char lock[PATH_MAX + 16];
  char tmp[PATH_MAX + 32];

  if (!path) {
    if (ctui_wm_files_index_path(default_path, sizeof default_path) != 0) {
      snprintf(err, cap, "no $XDG_CACHE_HOME or $HOME");
      return -1;
    }

    path = default_path;
  }

  if (mkdirs(path) != 0) {
    snprintf(err, cap, "%s: %s", path, strerror(errno));
    return -1;
  }

  ctui_wm_files_index_lock_path(path, lock, sizeof lock);
  int fd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0644);

  if (fd < 0) {
    snprintf(err, cap, "%s: %s", lock, strerror(errno));
    return -1;
  }

  if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
    close(fd);
    return 1; /* another build */
  }

  BUILDER builder = {.b = build, .st = st, .cur = -1};
  if (build->meta) {
    builder.ff = calloc(1, sizeof *builder.ff);
    builder.cols =
        calloc((size_t)build->meta->nfields + 1, sizeof *builder.cols);

    if (!builder.ff || !builder.cols) {
      builder.failed = 1;
    }

    else {
      ctui_wm_files_fields_init(builder.ff, build->meta, "");
      builder.ff->root_of = builder_root;
      builder.ff->root_ctx = &builder;

      if (!build->no_cache) {
        builder.ff->cache = ctui_wm_files_cache_open(build->meta, NULL);
      }
    }
  }

  long long started = now_ms();
  CTUI_WM_FILES_WALK w = {
      .hidden = 1, .found = on_found, .folder = on_folder, .ud = &builder};

  for (int i = 0; i < build->nroots && !builder.failed; i++) {
    CTUI_WM_FILES_WALK_STATS stats;
    builder.root = build->roots[i];
    builder.nwalk = 0;
    builder.phead = builder.pn = 0;
    builder.cur = -1;

    if (ctui_wm_files_walk(build->roots[i], NULL, &w, &stats) < 0) {
      snprintf(err, cap, "%s: %s", build->roots[i], strerror(errno));
      builder_free(&builder);
      close(fd);

      return -1;
    }

    st->denied += stats.denied;
  }

  st->walk_ms = now_ms() - started;
  if (builder.failed) {
    snprintf(err, cap, "out of memory");
    builder_free(&builder);
    close(fd);

    return -1;
  }

  if (build->progress) {
    build->progress(build->ud, st);
  }

  /* each folder's entries below it: its own, then its folders' (a
   * folder comes after its parent) */
  for (int i = 0; i < builder.ndirs; i++) {
    builder.dirs[i].count = 0;
  }

  for (int i = 0; i < builder.nfiles; i++) {
    builder.dirs[builder.files[i].dir].count++;
  }

  for (int i = builder.ndirs - 1; i > 0; i--) {
    if (builder.dirs[i].parent >= 0) {
      builder.dirs[builder.dirs[i].parent].count += builder.dirs[i].count;
    }
  }

  started = now_ms();
  snprintf(tmp, sizeof tmp, "%s.%ld.tmp", path, (long)getpid());
  FILE *file = fopen(tmp, "we");
  int rc = file ? write_index(&builder, file) : -1;
  int saved_errno = errno;

  if (file) {
    if (rc == 0 && (fflush(file) != 0 || fsync(fileno(file)) != 0)) {
      rc = -1;
      saved_errno = errno;
    }

    if (fclose(file) != 0 && rc == 0) {
      rc = -1;
      saved_errno = errno;
    }
  }

  if (rc != 0) {
    snprintf(err, cap, "%s: %s", tmp,
             saved_errno ? strerror(saved_errno) : "not written");
  }

  st->write_ms = now_ms() - started;
  started = now_ms();

  if (rc == 0) {
    struct stat info;
    if (stat(tmp, &info) == 0) {
      st->bytes = (long long)info.st_size;
    }

    rc = check(tmp, &builder, err, cap);
  }

  st->check_ms = now_ms() - started;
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

  builder_free(&builder);
  close(fd); /* the lock with it */
  return rc;
}

/* --- the commands --- */

static void build_progress(void *ctx, const CTUI_WM_FILES_IX_STATS *st) {
  FILE *err = ctx;
  fprintf(err, "\r%lld folders, %lld files, %lld read by meta", st->dirs,
          st->files, st->meta_read);
  fflush(err);
}

int ctui_wm_files_index_rebuild_main(int argc, char **argv, FILE *out,
                                     FILE *err) {
  const char *roots[64];
  char *owned[64];
  int count = 0;
  int use_meta = 1;
  int no_cache = 0;

  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--no-meta")) {
      use_meta = 0;
    }

    else if (!strcmp(argv[i], "--no-cache")) {
      no_cache = 1;
    }

    else if (!strcmp(argv[i], "--background")) {
      /* the window's: out of the way of what's in front */
      errno = 0;
      if (nice(10) == -1 && errno) {
        fprintf(err, "ctui-files: nice: %s\n", strerror(errno));
      }
    }

    else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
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
    }

    else if (argv[i][0] == '-') {
      fprintf(err, "ctui-files: --index-rebuild: unknown option %s\n", argv[i]);
      return 2;
    }

    else if (count < 64) {
      char *rest = realpath(argv[i], NULL);
      if (!rest) {
        fprintf(err, "ctui-files: %s: %s\n", argv[i], strerror(errno));
        for (int k = 0; k < count; k++) {
          free(owned[k]);
        }

        return 2;
      }

      owned[count] = rest;
      roots[count++] = rest;
    }
  }

  /* the index's own roots, from its first line (there even when the rest
   * is broken) */
  char stop[512];
  char path[PATH_MAX];
  static char found[64][PATH_MAX];
  int there = ctui_wm_files_index_path(path, sizeof path) == 0 &&
              access(path, F_OK) == 0;

  if (!count && there) {
    int slot = ctui_wm_files_index_roots(path, found, 64);
    for (int i = 0; i < slot; i++) {
      if ((owned[count] = strdup(found[i])) != NULL) {
        roots[count] = owned[count];
        count++;
      }
    }
  }

  int unreadable = !count && there;
  const char *home = getenv("HOME");

  if (!count && home && *home && (owned[0] = strdup(home))) {
    roots[count++] = owned[0];
    if (unreadable) {
      fprintf(err,
              "ctui-files: the index there can't be read (an older "
              "format?): indexing %s; name the folders to index others\n",
              home);
    }
  }

  if (!count) {
    fprintf(err, "ctui-files: --index-rebuild: no folder to index\n");
    return 2;
  }

  CTUI_WM_FILES_IX_BUILD build = {
      .roots = roots,
      .nroots = count,
      .meta = use_meta ? ctui_wm_files_meta() : NULL,
      .no_cache = no_cache,
      .progress = isatty(fileno(err)) ? build_progress : NULL,
      .ud = err};
  if (use_meta && !build.meta) {
    fprintf(err, "ctui-files: %s\n", CTUI_WM_FILES_NO_META);
  }

  CTUI_WM_FILES_IX_STATS st;
  int rc = ctui_wm_files_index_build(NULL, &build, &st, stop, sizeof stop);

  if (build.progress) {
    fputc('\n', err);
  }

  for (int k = 0; k < count; k++) {
    free(owned[k]);
  }

  if (rc == 1) {
    fprintf(err, "ctui-files: another rebuild is under way\n");
    return 1;
  }

  if (rc != 0) {
    fprintf(err, "ctui-files: --index-rebuild: %s\n", stop);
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
