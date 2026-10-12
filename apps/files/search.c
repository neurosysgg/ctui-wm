/* ctui-files' search: the walk and the command (search.h) */
#define _GNU_SOURCE

#include "search.h"

#include "fields.h"
#include "ixsearch.h"
#include "metacache.h"

#include "xdg/mime.h"
#include "json/buf.h"
#include "json/json.h"

#include "ctui.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* --- the walk --- */

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* a folder named so is left out unless the start is inside one */
static const char *const PRUNED[] = {"node_modules", ".git", NULL};

static int has_component(const char *path, const char *name) {
  size_t n = strlen(name);
  for (const char *p = path; (p = strstr(p, name)) != NULL; p += n) {
    if ((p == path || p[-1] == '/') && (p[n] == '/' || !p[n])) {
      return 1;
    }
  }
  return 0;
}

typedef struct {
  char **v;
  int *parent; /* the folder that queued each */
  size_t head, n, cap;
} QUEUE;

static int queue_push(QUEUE *q, const char *rel, int parent) {
  if (q->n == q->cap) {
    size_t cap = q->cap ? q->cap * 2 : 64;
    char **grown = realloc(q->v, cap * sizeof *grown);
    if (grown) {
      q->v = grown;
    }
    int *grown_parent = realloc(q->parent, cap * sizeof *grown_parent);
    if (grown_parent) {
      q->parent = grown_parent;
    }
    if (!grown || !grown_parent) {
      return -1;
    }
    q->cap = cap;
  }
  q->v[q->n] = strdup(rel);
  if (!q->v[q->n]) {
    return -1;
  }
  q->parent[q->n] = parent;
  q->n++;
  return 0;
}

int ctui_wm_files_walk(const char *root, const CTUI_QUERY *q,
                       const CTUI_WM_FILES_WALK *w,
                       CTUI_WM_FILES_WALK_STATS *st) {
  *st = (CTUI_WM_FILES_WALK_STATS){0};
  int rootfd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  struct stat rst;
  if (rootfd < 0 || fstat(rootfd, &rst) != 0) {
    int e = errno;
    if (rootfd >= 0) {
      close(rootfd);
    }
    errno = e;
    return -1;
  }
  int pruned[sizeof PRUNED / sizeof *PRUNED] = {0};
  for (int i = 0; PRUNED[i]; i++) {
    pruned[i] = !has_component(root, PRUNED[i]);
  }
  QUEUE queue = {0};
  int rc = queue_push(&queue, "", -1) == 0 ? 0 : -1;
  long long last = now_ms();
  char rel[PATH_MAX];
  while (rc == 0 && queue.head < queue.n) {
    int id = (int)queue.head;
    char *folder = queue.v[queue.head];
    queue.v[queue.head++] = NULL;
    int fd = folder[0] ? openat(rootfd, folder,
                                O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)
                       : dup(rootfd);
    DIR *d = fd >= 0 ? fdopendir(fd) : NULL;
    if (!d) {
      if (fd >= 0) {
        close(fd);
      }
      st->denied++;
      free(folder);
      continue;
    }
    st->folders++;
    struct stat fst;
    if (w->folder && fstat(dirfd(d), &fst) == 0 &&
        w->folder(w->ud, folder, id, queue.parent[id], &fst)) {
      rc = 1;
    }
    struct dirent *de;
    while (rc == 0 && (de = readdir(d)) != NULL) {
      const char *name = de->d_name;
      if (!strcmp(name, ".") || !strcmp(name, "..") ||
          (name[0] == '.' && !w->hidden)) {
        continue;
      }
      if ((size_t)snprintf(rel, sizeof rel, "%s%s%s", folder,
                           folder[0] ? "/" : "", name) >= sizeof rel) {
        continue;
      }
      CTUI_WM_FILE f;
      if (ctui_wm_files_stat_at(fd, name, &f) != 0) {
        continue; /* gone meanwhile */
      }
      f.name = rel;
      if (f.is_dir && !f.is_link) {
        int skip = 0;
        for (int i = 0; PRUNED[i]; i++) {
          skip |= pruned[i] && !strcmp(name, PRUNED[i]);
        }
        struct stat dst;
        if (!skip && fstatat(fd, name, &dst, AT_SYMLINK_NOFOLLOW) == 0 &&
            dst.st_dev == rst.st_dev && queue_push(&queue, rel, id) != 0) {
          rc = -1;
          errno = ENOMEM;
        }
      }
      if (rc == 0 && (!q || ctui_query_match(q, &f))) {
        st->found++;
        if (w->found && w->found(w->ud, &f)) {
          rc = 1;
        }
      }
    }
    closedir(d);
    free(folder);
    long long now = now_ms();
    if (w->progress && (st->folders % 64 == 0 ||
                        (w->progress_ms && now - last >= w->progress_ms))) {
      last = now;
      w->progress(w->ud, st);
    }
  }
  for (size_t i = queue.head; i < queue.n; i++) {
    free(queue.v[i]);
  }
  free(queue.v);
  free(queue.parent);
  close(rootfd);
  if (w->progress) {
    w->progress(w->ud, st);
  }
  return rc;
}

/* --- the command --- */

enum { FMT_PATHS, FMT_PATHS0, FMT_JSON };

typedef struct {
  FILE *out;
  int format, progress;
  long long limit, printed;
  const char *dir; /* as given: what paths start with ("." -> nothing) */
  CTUI_WM_FILES_FIELDS *ff;
  /* where a line's fields come from: ff's, or the index's over them */
  const CTUI_QUERY_SCHEMA *schema;
  int fields[CTUI_WM_FILES_FIELDS_MAX], nfields;
  int failed; /* out went away */
  /* --sort: everything kept, then sorted */
  int sorting;
  CTUI_WM_FILE *kept;
  int *kept_dir; /* which DIR each came from */
  int nkept, capkept, dir_index;
  const char *const *dirs;
} SEARCH;

static void path_of(const char *dir, const char *rel, char *out, size_t cap) {
  if (!strcmp(dir, ".")) {
    snprintf(out, cap, "%s", rel);
  } else {
    size_t n = strlen(dir);
    snprintf(out, cap, "%s%s%s", dir, n && dir[n - 1] == '/' ? "" : "/", rel);
  }
}

/* one field's value as JSON */
static void field_json(CTUI_BUF *b, const CTUI_QUERY_SCHEMA *sc,
                       const CTUI_WM_FILE *f, int field) {
  CTUI_QUERY_VALUE v = {0};
  char buf[CTUI_QUERY_VALUE_MAX] = "";
  sc->get(f, field, &v, buf, sizeof buf, sc->ud);
  switch (sc->fields[field].kind) {
  case CTUI_QUERY_TEXT:
    ctui_json_quote(b, v.s ? v.s : "");
    break;
  case CTUI_QUERY_FLAG:
    ctui_buf_printf(b, "%s", v.has && v.n ? "true" : "false");
    break;
  default:
    if (v.has) {
      ctui_buf_printf(b, "%lld", v.n);
    } else {
      ctui_buf_printf(b, "null");
    }
  }
}

static void print_one(SEARCH *s, const CTUI_WM_FILE *f, const char *dir) {
  char path[PATH_MAX * 2];
  path_of(dir, f->name, path, sizeof path);
  if (s->format == FMT_PATHS || s->format == FMT_PATHS0) {
    fputs(path, s->out);
    fputc(s->format == FMT_PATHS ? '\n' : '\0', s->out);
  } else {
    char type[256] = "application/octet-stream";
    if (f->is_dir) {
      snprintf(type, sizeof type, "inode/directory");
    } else {
      const char *slash = strrchr(f->name, '/');
      ctui_wm_mime_type_of_name(slash ? slash + 1 : f->name, type, sizeof type);
    }
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{\"path\":");
    ctui_json_quote(&b, path);
    ctui_buf_printf(&b, ",\"size\":%lld,\"mtime\":%lld,\"mode\":%u,\"mime\":",
                    f->size, (long long)f->mtime, (unsigned)f->mode);
    ctui_json_quote(&b, type);
    if (f->is_dir) {
      ctui_buf_printf(&b, ",\"dir\":true");
    }
    if (f->is_link) {
      ctui_buf_printf(&b, ",\"link\":true");
    }
    if (f->broken) {
      ctui_buf_printf(&b, ",\"broken\":true");
    }
    if (f->exec) {
      ctui_buf_printf(&b, ",\"exec\":true");
    }
    for (int i = 0; i < s->nfields; i++) {
      int k = s->fields[i];
      if (k == CTUI_WM_FILES_F_PATH || k == CTUI_WM_FILES_F_SIZE ||
          k == CTUI_WM_FILES_F_MIME || k == CTUI_WM_FILES_F_DIR ||
          k == CTUI_WM_FILES_F_LINK || k == CTUI_WM_FILES_F_EXEC ||
          k == CTUI_WM_FILES_F_BROKEN) {
        continue; /* the line has them already (a flag when it's set) */
      }
      ctui_buf_printf(&b, ",");
      ctui_json_quote(&b, s->ff->fields[s->fields[i]].name);
      ctui_buf_printf(&b, ":");
      field_json(&b, s->schema, f, s->fields[i]);
    }
    ctui_buf_printf(&b, "}\n");
    fwrite(b.s, 1, b.len, s->out);
    free(b.s);
  }
  s->printed++;
  if (fflush(s->out) != 0 || ferror(s->out)) {
    s->failed = 1;
  }
}

static int on_found(void *ud, const CTUI_WM_FILE *f) {
  SEARCH *s = ud;
  if (s->sorting) {
    if (s->nkept == s->capkept) {
      int cap = s->capkept ? s->capkept * 2 : 256;
      CTUI_WM_FILE *grown = realloc(s->kept, (size_t)cap * sizeof *grown);
      int *grown_dir = realloc(s->kept_dir, (size_t)cap * sizeof *grown_dir);
      if (grown) {
        s->kept = grown;
      }
      if (grown_dir) {
        s->kept_dir = grown_dir;
      }
      if (!grown || !grown_dir) {
        s->failed = 1;
        return 1;
      }
      s->capkept = cap;
    }
    s->kept[s->nkept] = *f;
    s->kept[s->nkept].name = strdup(f->name);
    s->kept_dir[s->nkept] = s->dir_index;
    if (!s->kept[s->nkept].name) {
      s->failed = 1;
      return 1;
    }
    s->nkept++;
    return 0;
  }
  print_one(s, f, s->dir);
  return s->failed || (s->limit && s->printed >= s->limit);
}

static void on_progress(void *ud, const CTUI_WM_FILES_WALK_STATS *st) {
  SEARCH *s = ud;
  if (s->progress && s->format == FMT_JSON) {
    fprintf(s->out,
            "{\"progress\":{\"folders\":%lld,\"found\":%lld,\"denied\":%lld}}"
            "\n",
            st->folders, st->found, st->denied);
    if (fflush(s->out) != 0) {
      s->failed = 1;
    }
  }
}

static void usage(FILE *f) {
  fputs(
      "usage: ctui-files --search [OPTIONS] QUERY [DIR...]\n"
      "  DIR...            where to start (default: .)\n"
      "  --scope=home      start in $HOME instead\n"
      "  --format=paths    a path per line, starting with DIR (default)\n"
      "  --format=paths0   NUL after each path (xargs -0)\n"
      "  --format=json     a JSON object per line: path, size, mtime, mode,\n"
      "                    mime, dir/link/broken/exec when true, and --fields\n"
      "  --fields=A,B      fields added to each JSON line (default: those\n"
      "                    the query names); ctui-files --fields lists them\n"
      "  --hidden          dot-files and dot-folders too\n"
      "  --limit=N         stop after N results\n"
      "  --sort=F[,-F]     sorted (- descending): waits for the whole walk\n"
      "  --progress        also {\"progress\":{...}} lines (json)\n"
      "  --no-cache        read every file's fields (not from\n"
      "                    ~/.cache/ctui-files/meta.ndjson, nor kept there)\n"
      "  --no-index        walk the folders even where ctui-files' index\n"
      "                    holds them (--index-rebuild)\n"
      "  --index           the index wherever it holds them (by default only\n"
      "                    where it's quicker: a big folder)\n"
      "QUERY: words in the name, field:value, size>10M, age<7d, ext:a,b,\n"
      "-word, OR, ( ): docs/files.md \"Searching\". Exit status: 0 found,\n"
      "1 nothing, 2 an error.\n",
      f);
}

/* "size,-modified" -> " SORT BY size, modified DESCENDING" appended to q */
static int sort_clause(const char *spec, CTUI_BUF *q, FILE *err) {
  ctui_buf_printf(q, " SORT BY ");
  for (const char *p = spec; *p;) {
    size_t n = strcspn(p, ",");
    int desc = *p == '-';
    if (n - (size_t)desc == 0) {
      fprintf(err, "ctui-files: --sort: an empty field\n");
      return -1;
    }
    ctui_buf_printf(q, "%s%.*s%s", p == spec ? "" : ", ",
                    (int)(n - (size_t)desc), p + desc,
                    desc ? " DESCENDING" : "");
    p += n + (p[n] == ',');
  }
  return 0;
}

/* meta's fields too (plugins/meta), from now on: 1 if they're there */
static int with_meta(CTUI_WM_FILES_FIELDS *ff) {
  const CTUI_WM_META_OPS *meta = ff->meta ? ff->meta : ctui_wm_files_meta();
  if (meta && !ff->meta) {
    /* the fields before meta's keep their places: a query compiled
     * already stays valid */
    ctui_wm_files_fields_init(ff, meta, ff->root);
  }
  return meta != NULL;
}

static int field_index(const CTUI_WM_FILES_FIELDS *ff, const char *p,
                       size_t n) {
  for (int i = 0; i < ff->schema.nfields; i++) {
    const char *name = ff->fields[i].name;
    if (strlen(name) == n && !strncmp(name, p, n)) {
      return i;
    }
  }
  return -1;
}

static int field_list(SEARCH *s, const char *list, FILE *err) {
  for (const char *p = list; *p;) {
    size_t n = strcspn(p, ",");
    int found = field_index(s->ff, p, n);
    if (found < 0 && !s->ff->meta && with_meta(s->ff)) {
      found = field_index(s->ff, p, n);
    }
    if (found < 0 || s->ff->fields[found].kind == CTUI_QUERY_AGE) {
      fprintf(err, "ctui-files: --fields: no field \"%.*s\"\n", (int)n, p);
      return -1;
    }
    if (s->nfields < CTUI_WM_FILES_FIELDS_MAX) {
      s->fields[s->nfields++] = found;
    }
    p += n + (p[n] == ',');
  }
  return 0;
}

/* a kept record's folder (--sort: records from every DIR) */
static const char *kept_root(void *ctx, const CTUI_WM_FILE *f) {
  SEARCH *s = ctx;
  if (s->kept && f >= s->kept && f < s->kept + s->nkept) {
    return s->dirs[s->kept_dir[f - s->kept]];
  }
  return s->dir;
}

int ctui_wm_files_search_main(int argc, char **argv, FILE *out, FILE *err) {
  static CTUI_WM_FILES_FIELDS ff; /* big: off the stack */
  ctui_wm_files_fields_init(&ff, NULL, "");
  SEARCH s = {.out = out, .ff = &ff};
  const char *query = NULL, *sort = NULL, *fields = NULL;
  const char *dirs[64];
  int ndirs = 0, hidden = 0, home = 0, opts = 1, cache = 1, use_index = 1;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (opts && !strcmp(a, "--")) {
      opts = 0;
    } else if (opts && (!strcmp(a, "-h") || !strcmp(a, "--help"))) {
      usage(out);
      return 0;
    } else if (opts && !strcmp(a, "--format=paths")) {
      s.format = FMT_PATHS;
    } else if (opts && !strcmp(a, "--format=paths0")) {
      s.format = FMT_PATHS0;
    } else if (opts && !strcmp(a, "--format=json")) {
      s.format = FMT_JSON;
    } else if (opts && !strncmp(a, "--fields=", 9)) {
      fields = a + 9;
    } else if (opts && !strcmp(a, "--hidden")) {
      hidden = 1;
    } else if (opts && !strcmp(a, "--scope=home")) {
      home = 1;
    } else if (opts && !strncmp(a, "--limit=", 8)) {
      s.limit = atoll(a + 8);
    } else if (opts && !strncmp(a, "--sort=", 7)) {
      sort = a + 7;
    } else if (opts && !strcmp(a, "--progress")) {
      s.progress = 1;
    } else if (opts && !strcmp(a, "--no-cache")) {
      cache = 0;
    } else if (opts && !strcmp(a, "--no-index")) {
      use_index = 0;
    } else if (opts && !strcmp(a, "--index")) {
      use_index = 2;
    } else if (opts && a[0] == '-' && a[1] == '-') {
      fprintf(err, "ctui-files: --search: unknown option %s\n", a);
      usage(err);
      return 2;
    } else if (!query) {
      query = a;
    } else if (ndirs < 64) {
      dirs[ndirs++] = a;
    }
  }
  if (!query) {
    usage(err);
    return 2;
  }
  if (home) {
    const char *h = getenv("HOME");
    dirs[0] = h && *h ? h : "/";
    ndirs = 1;
  } else if (!ndirs) {
    dirs[ndirs++] = ".";
  }
  CTUI_BUF src = {0};
  ctui_buf_printf(&src, "%s", query);
  if (sort && sort_clause(sort, &src, err) != 0) {
    free(src.s);
    return 2;
  }
  ctui_buf_add(&src, "", 0); /* an empty query is a string too: ALL */
  char qerr[CTUI_QUERY_ERR_MAX];
  CTUI_QUERY *q = NULL;
  int qrc = ctui_query_compile(&ff.schema, src.s, (long long)time(NULL), &q,
                               qerr, sizeof qerr);
  if (qrc != 0 && !ff.meta && with_meta(&ff)) {
    qrc = ctui_query_compile(&ff.schema, src.s, (long long)time(NULL), &q, qerr,
                             sizeof qerr);
  }
  if (qrc != 0) {
    fprintf(err, "ctui-files: %s\n", qerr);
    if (!ff.meta) {
      fprintf(err, "ctui-files: %s\n", CTUI_WM_FILES_NO_META);
    }
    free(src.s);
    return 2;
  }
  if (fields) {
    if (field_list(&s, fields, err) != 0) {
      ctui_query_free(q);
      free(src.s);
      return 2;
    }
  } else {
    int f[CTUI_WM_FILES_FIELDS_MAX];
    int n = ctui_query_fields(q, f, CTUI_WM_FILES_FIELDS_MAX);
    for (int i = 0; i < n && i < CTUI_WM_FILES_FIELDS_MAX; i++) {
      /* not what every line has already */
      if (f[i] != CTUI_WM_FILES_F_PATH && f[i] != CTUI_WM_FILES_F_SIZE &&
          f[i] != CTUI_WM_FILES_F_MODIFIED && f[i] != CTUI_WM_FILES_F_MIME &&
          ff.fields[f[i]].kind != CTUI_QUERY_FLAG) {
        s.fields[s.nfields++] = f[i];
      }
    }
  }
  s.sorting = ctui_query_sorted(q);
  s.dirs = dirs;
  s.schema = &ff.schema;
  /* the index, where it holds a folder: the query again over its fields
   * (the same indexes as ff's) */
  static CTUI_WM_FILES_IXSEARCH xs;
  CTUI_WM_FILES_INDEX *ix = NULL;
  CTUI_QUERY *qx = NULL;
  char ierr[512];
  if (use_index && (ix = ctui_wm_files_index_open(NULL, ierr, sizeof ierr)) &&
      ctui_wm_files_ixsearch_init(&xs, ix, &ff, cache) == 0 &&
      ctui_query_compile(&xs.schema, src.s, (long long)time(NULL), &qx, qerr,
                         sizeof qerr) == 0) {
    s.schema = &xs.schema;
    xs.min_entries = use_index == 2 ? 0 : xs.min_entries;
  }
  free(src.s);
  ff.root_of = kept_root;
  ff.root_ctx = &s;
  CTUI_WM_FILES_WALK w = {.hidden = hidden,
                          .found = on_found,
                          .progress = on_progress,
                          .progress_ms = 100,
                          .ud = &s};
  int rc = 0;
  for (int i = 0; i < ndirs && !s.failed; i++) {
    s.dir = dirs[i];
    s.dir_index = i;
    CTUI_WM_FILES_WALK_STATS st;
    int r = qx ? ctui_wm_files_ixsearch_run(&xs, dirs[i], qx, &w, &st) : -1;
    if (r < 0) {
      /* what meta read before (only when it's needed: a query of names
       * and sizes never opens a file) */
      if (cache && ff.meta && !ff.cache) {
        ff.cache = ctui_wm_files_cache_open(ff.meta, NULL);
      }
      r = ctui_wm_files_walk(dirs[i], q, &w, &st);
    } else {
      ctui_logf(E_INF,
                "[CTUI_WM:FILES] - %s from the index: %lld found, meta %lld "
                "from it, %lld read @ tick %d\n",
                dirs[i], st.found, xs.from_index, xs.read, ctui_tick_advance());
    }
    if (r < 0) {
      fprintf(err, "ctui-files: %s: %s\n", dirs[i], strerror(errno));
      rc = 2;
    }
    if (r == 1) {
      break; /* the limit */
    }
  }
  if (s.sorting && !s.failed) {
    int *order = NULL;
    int n = ctui_query_run(q, s.kept, sizeof *s.kept, s.nkept, &order);
    for (int i = 0; s.kept && s.kept_dir && i < n && !s.failed &&
                    !(s.limit && s.printed >= s.limit);
         i++) {
      print_one(&s, &s.kept[order[i]], dirs[s.kept_dir[order[i]]]);
    }
    free(order);
  }
  for (int i = 0; s.kept && i < s.nkept; i++) {
    free(s.kept[i].name);
  }
  free(s.kept);
  free(s.kept_dir);
  ctui_query_free(q);
  ctui_query_free(qx);
  if (ix) {
    ctui_wm_files_ixsearch_fini(&xs);
    ctui_wm_files_index_close(ix);
  }
  ctui_wm_files_fields_fini(&ff);
  if (ff.cache) {
    CTUI_WM_FILES_CACHE_STATS cs;
    ctui_wm_files_cache_stats(ff.cache, &cs);
    ctui_logf(E_INF,
              "[CTUI_WM:FILES] - fields cache: %lld hits, %lld misses, %lld "
              "written (%lld lines read) @ tick %d\n",
              cs.hits, cs.misses, cs.written, cs.lines, ctui_tick_advance());
    ctui_wm_files_cache_close(ff.cache);
    ff.cache = NULL;
  }
  if (rc) {
    return rc;
  }
  return s.printed ? 0 : 1;
}

void ctui_wm_files_search_argv(const char *self, const char *query,
                               const char *root, int hidden, long long limit,
                               const char *fields, char *limit_buf, size_t cap,
                               const char **argv) {
  int n = 0;
  snprintf(limit_buf, cap, "--limit=%lld", limit);
  argv[n++] = self;
  argv[n++] = "--search";
  argv[n++] = "--format=json";
  argv[n++] = "--progress";
  argv[n++] = limit_buf;
  if (hidden) {
    argv[n++] = "--hidden";
  }
  if (fields) {
    argv[n++] = fields;
  }
  argv[n++] = "--";
  argv[n++] = query;
  argv[n++] = root;
  argv[n] = NULL;
}

/* the kinds' columns (plugins/meta's names): a field only a kind has
 * brings that kind's companions along; a shared one (title, length,
 * width, codec, ...) only itself */
static const struct {
  const char *const *only, *const *companions;
} KIND_COLUMNS[] = {
    {(const char *const[]){"artist", "album", "albumartist", "composer",
                           "genre", "track", "disc", "samplerate", "channels",
                           "bits", NULL},
     (const char *const[]){"artist", "album", "length", NULL}},
    {(const char *const[]){"camera", "taken", "lens", "iso", NULL},
     (const char *const[]){"camera", "taken", NULL}},
    {(const char *const[]){"vcodec", "fps", NULL},
     (const char *const[]){"length", "vcodec", "height", NULL}},
    /* (tag isn't a note's alone: a file's own tags answer it too) */
    {(const char *const[]){"author", "fm", NULL},
     (const char *const[]){"title", "tag", NULL}},
    {(const char *const[]){"pages", NULL},
     (const char *const[]){"title", "author", "pages", NULL}},
    {(const char *const[]){"family", "style", "weight", "glyphs", "variable",
                           NULL},
     (const char *const[]){"family", "style", "weight", NULL}},
    {(const char *const[]){"files", "total", "tracker", NULL},
     (const char *const[]){"title", "files", "total", NULL}},
};
#define NKINDS (sizeof KIND_COLUMNS / sizeof *KIND_COLUMNS)

static int in_list(const char *const *list, const char *name) {
  for (int i = 0; list[i]; i++) {
    if (!strcmp(list[i], name)) {
      return 1;
    }
  }
  return 0;
}

static int add_column(const CTUI_WM_FILES_FIELDS *ff, const char *name,
                      int *out, int n, int max) {
  for (int i = 0; i < n; i++) {
    if (!strcmp(ff->fields[out[i]].name, name)) {
      return n;
    }
  }
  for (int i = CTUI_WM_FILES_F_TAGGED; i < ff->schema.nfields && n < max; i++) {
    if (!strcmp(ff->fields[i].name, name)) {
      out[n++] = i;
      break;
    }
  }
  return n;
}

int ctui_wm_files_search_columns(const CTUI_WM_FILES_FIELDS *ff,
                                 const CTUI_QUERY *q, int *out, int max) {
  int used[CTUI_WM_FILES_FIELDS_MAX];
  int nu = ctui_query_fields(q, used, CTUI_WM_FILES_FIELDS_MAX), n = 0;
  for (size_t k = 0; k < NKINDS; k++) {
    int named = 0;
    for (int i = 0; i < nu && !named; i++) {
      named = used[i] >= CTUI_WM_FILES_F_COUNT &&
              in_list(KIND_COLUMNS[k].only, ff->fields[used[i]].name);
    }
    for (int i = 0; named && KIND_COLUMNS[k].companions[i]; i++) {
      n = add_column(ff, KIND_COLUMNS[k].companions[i], out, n, max);
    }
  }
  for (int i = 0; i < nu; i++) {
    int own =
        used[i] == CTUI_WM_FILES_F_RATING || used[i] == CTUI_WM_FILES_F_COMMENT;
    if (used[i] == CTUI_WM_FILES_F_TAGGED && ff->tag_field >= 0) {
      n = add_column(ff, "tag", out, n, max); /* is:tagged: which */
    } else if ((own || used[i] >= CTUI_WM_FILES_F_COUNT) &&
               ff->fields[used[i]].kind != CTUI_QUERY_FLAG &&
               ff->fields[used[i]].kind != CTUI_QUERY_AGE) {
      n = add_column(ff, ff->fields[used[i]].name, out, n, max);
    }
  }
  return n;
}

void ctui_wm_files_search_cols(const char *line, const CTUI_WM_FILES_FIELDS *ff,
                               const int *fields, int n, char *out,
                               size_t cap) {
  size_t o = 0;
  out[0] = '\0';
  char err[64];
  CTUI_JSON *j = ctui_json_parse(line, err, sizeof err);
  for (int i = 0; i < n && o + 1 < cap; i++) {
    const CTUI_QUERY_FIELD *fd = &ff->fields[fields[i]];
    const CTUI_JSON *v = ctui_json_get(j, fd->name);
    char t[256] = "";
    if (v && v->type == CTUI_JSON_STRING) {
      snprintf(t, sizeof t, "%s", ctui_json_str(v, ""));
      for (char *c = t; *c; c++) {
        *c = *c == '\x1f' ? ' ' : *c;
      }
    } else if (v && v->type == CTUI_JSON_NUMBER) {
      long long x = ctui_json_llong(v, 0);
      if (fd->kind == CTUI_QUERY_DURATION) {
        if (x >= 3600) {
          snprintf(t, sizeof t, "%lld:%02lld:%02lld", x / 3600, x / 60 % 60,
                   x % 60);
        } else {
          snprintf(t, sizeof t, "%lld:%02lld", x / 60, x % 60);
        }
      } else if (fd->kind == CTUI_QUERY_DATE) {
        time_t tt = (time_t)x;
        struct tm tm;
        if (localtime_r(&tt, &tm)) {
          strftime(t, sizeof t, "%Y-%m-%d", &tm);
        }
      } else if (fd->kind == CTUI_QUERY_SIZE) {
        ctui_wm_files_size(x, t, sizeof t);
      } else {
        snprintf(t, sizeof t, "%lld", x);
      }
    }
    int k = snprintf(out + o, cap - o, "%s%s", i ? "\x1f" : "", t);
    o = k >= 0 && (size_t)k < cap - o ? o + (size_t)k : cap - 1;
  }
  ctui_json_free(j);
}

int ctui_wm_files_search_line(const char *line, const char *root,
                              CTUI_WM_FILE *f, char *name, size_t cap,
                              CTUI_WM_FILES_WALK_STATS *st) {
  char err[64];
  CTUI_JSON *j = ctui_json_parse(line, err, sizeof err);
  if (!j) {
    return 0;
  }
  int rc = 0;
  const CTUI_JSON *p = ctui_json_get(j, "progress");
  const char *path = ctui_json_str(ctui_json_get(j, "path"), NULL);
  size_t rl = strlen(root);
  int slash = rl && root[rl - 1] == '/';
  if (p) {
    *st = (CTUI_WM_FILES_WALK_STATS){
        ctui_json_llong(ctui_json_get(p, "folders"), 0),
        ctui_json_llong(ctui_json_get(p, "found"), 0),
        ctui_json_llong(ctui_json_get(p, "denied"), 0)};
    rc = 2;
  } else if (path && !strncmp(path, root, rl) &&
             (slash ? path[rl] != '\0' : path[rl] == '/' && path[rl + 1]) &&
             strlen(path + rl + !slash) < cap) {
    snprintf(name, cap, "%s", path + rl + !slash);
    *f = (CTUI_WM_FILE){
        .name = name,
        .size = ctui_json_llong(ctui_json_get(j, "size"), 0),
        .mtime = (time_t)ctui_json_llong(ctui_json_get(j, "mtime"), 0),
        .mode = (mode_t)ctui_json_llong(ctui_json_get(j, "mode"), 0),
        .is_dir = ctui_json_bool(ctui_json_get(j, "dir"), 0),
        .is_link = ctui_json_bool(ctui_json_get(j, "link"), 0),
        .broken = ctui_json_bool(ctui_json_get(j, "broken"), 0),
        .exec = ctui_json_bool(ctui_json_get(j, "exec"), 0)};
    rc = 1;
  }
  ctui_json_free(j);
  return rc;
}

int ctui_wm_files_fields_main(FILE *out, FILE *err) {
  static const char *const KINDS[] = {"text", "number", "size", "length",
                                      "date", "age",    "flag"};
  static CTUI_WM_FILES_FIELDS ff;
  ctui_wm_files_fields_init(&ff, ctui_wm_files_meta(), "");
  if (!ff.meta) {
    fprintf(err, "ctui-files: %s\n", CTUI_WM_FILES_NO_META);
  }
  for (int i = 0; i < ff.schema.nfields; i++) {
    const CTUI_QUERY_FIELD *f = &ff.fields[i];
    fprintf(out, "%-11s %-7s %s\n", f->name, KINDS[f->kind],
            ctui_wm_files_fields_help(&ff, i));
  }
  return 0;
}

int ctui_wm_files_meta_main(int argc, char **argv, FILE *out, FILE *err) {
  static CTUI_WM_FILES_FIELDS ff;
  ctui_wm_files_fields_init(&ff, ctui_wm_files_meta(), "");
  if (!ff.meta) {
    fprintf(err, "ctui-files: --meta: %s\n", CTUI_WM_FILES_NO_META);
    return 2;
  }
  int rc = argc > 1 ? 0 : 2;
  for (int i = 1; i < argc; i++) {
    CTUI_WM_FILE f = {.name = argv[i]};
    struct stat st;
    if (stat(argv[i], &st) != 0) {
      fprintf(err, "ctui-files: %s: %s\n", argv[i], strerror(errno));
      rc = 1;
      continue;
    }
    f.is_dir = S_ISDIR(st.st_mode);
    f.size = st.st_size;
    f.mtime = st.st_mtime;
    const CTUI_WM_META_REC *r =
        ctui_wm_files_fields_read(&ff, &f, CTUI_WM_META_COVER);
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{\"path\":");
    ctui_json_quote(&b, argv[i]);
    if (r) {
      ctui_buf_printf(&b, ",\"kind\":");
      ctui_json_quote(&b, r->kind);
      for (int k = CTUI_WM_FILES_F_COUNT; k < ff.schema.nfields; k++) {
        const CTUI_QUERY_FIELD *fd = &ff.fields[k];
        const CTUI_QUERY_VALUE *v = &r->v[k - CTUI_WM_FILES_F_COUNT];
        if (fd->kind == CTUI_QUERY_AGE || !v->has ||
            (fd->kind == CTUI_QUERY_TEXT && (!v->s || !*v->s))) {
          continue;
        }
        ctui_buf_printf(&b, ",");
        ctui_json_quote(&b, fd->name);
        ctui_buf_printf(&b, ":");
        field_json(&b, &ff.schema, &f, k);
      }
      if (r->cover) {
        ctui_buf_printf(&b, ",\"cover_mime\":");
        ctui_json_quote(&b, r->cover_mime);
        ctui_buf_printf(&b, ",\"cover_bytes\":%zu", r->cover_len);
      }
    } else {
      rc = rc ? rc : 1;
    }
    ctui_buf_printf(&b, "}\n");
    fwrite(b.s, 1, b.len, out);
    free(b.s);
  }
  ctui_wm_files_fields_fini(&ff);
  return rc;
}
