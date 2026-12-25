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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* a folder named so is left out unless the start is inside one */
static const char *const PRUNED[] = {"node_modules", ".git", NULL};

static int has_component(const char *path, const char *name) {
  size_t len = strlen(name);
  for (const char *cur = path; (cur = strstr(cur, name)) != NULL; cur += len) {
    if ((cur == path || cur[-1] == '/') && (cur[len] == '/' || !cur[len])) {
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

static int queue_push(QUEUE *queue, const char *rel, int parent) {
  if (queue->n == queue->cap) {
    size_t cap = queue->cap ? queue->cap * 2 : 64;
    char **grown = realloc(queue->v, cap * sizeof *grown);

    if (grown) {
      queue->v = grown;
    }

    int *grown_parent = realloc(queue->parent, cap * sizeof *grown_parent);
    if (grown_parent) {
      queue->parent = grown_parent;
    }

    if (!grown || !grown_parent) {
      return -1;
    }

    queue->cap = cap;
  }

  queue->v[queue->n] = strdup(rel);
  if (!queue->v[queue->n]) {
    return -1;
  }

  queue->parent[queue->n] = parent;
  queue->n++;
  return 0;
}

int ctui_wm_files_walk(const char *root, const CTUI_QUERY *query,
                       const CTUI_WM_FILES_WALK *w,
                       CTUI_WM_FILES_WALK_STATS *st) {
  *st = (CTUI_WM_FILES_WALK_STATS){0};
  int rootfd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  struct stat rst;

  if (rootfd < 0 || fstat(rootfd, &rst) != 0) {
    int saved_errno = errno;
    if (rootfd >= 0) {
      close(rootfd);
    }

    errno = saved_errno;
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
    DIR *dir = fd >= 0 ? fdopendir(fd) : NULL;

    if (!dir) {
      if (fd >= 0) {
        close(fd);
      }

      st->denied++;
      free(folder);
      continue;
    }

    st->folders++;
    struct stat fst;

    if (w->folder && fstat(dirfd(dir), &fst) == 0 &&
        w->folder(w->ud, folder, id, queue.parent[id], &fst)) {
      rc = 1;
    }

    struct dirent *entry;
    while (rc == 0 && (entry = readdir(dir)) != NULL) {
      const char *name = entry->d_name;
      if (!strcmp(name, ".") || !strcmp(name, "..") ||
          (name[0] == '.' && !w->hidden)) {
        continue;
      }

      if ((size_t)snprintf(rel, sizeof rel, "%s%s%s", folder,
                           folder[0] ? "/" : "", name) >= sizeof rel) {
        continue;
      }

      CTUI_WM_FILE file;
      if (ctui_wm_files_stat_at(fd, name, &file) != 0) {
        continue; /* gone meanwhile */
      }

      file.name = rel;
      if (file.is_dir && !file.is_link) {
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

      if (rc == 0 && (!query || ctui_query_match(query, &file))) {
        st->found++;
        if (w->found && w->found(w->ud, &file)) {
          rc = 1;
        }
      }
    }

    closedir(dir);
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
  }

  else {
    size_t len = strlen(dir);
    snprintf(out, cap, "%s%s%s", dir, len && dir[len - 1] == '/' ? "" : "/",
             rel);
  }
}

/* one field's value as JSON */
static void field_json(CTUI_BUF *out_buf, const CTUI_QUERY_SCHEMA *schema,
                       const CTUI_WM_FILE *file, int field) {
  CTUI_QUERY_VALUE value = {0};
  char buf[CTUI_QUERY_VALUE_MAX] = "";

  schema->get(file, field, &value, buf, sizeof buf, schema->ud);
  switch (schema->fields[field].kind) {
  case CTUI_QUERY_TEXT:
    ctui_json_quote(out_buf, value.s ? value.s : "");
    break;
  case CTUI_QUERY_FLAG:
    ctui_buf_printf(out_buf, "%s", value.has && value.n ? "true" : "false");
    break;
  default:
    if (value.has) {
      ctui_buf_printf(out_buf, "%lld", value.n);
    }

    else {
      ctui_buf_printf(out_buf, "null");
    }
  }
}

static void print_one(SEARCH *search, const CTUI_WM_FILE *file,
                      const char *dir) {
  char path[PATH_MAX * 2];
  path_of(dir, file->name, path, sizeof path);

  if (search->format == FMT_PATHS || search->format == FMT_PATHS0) {
    fputs(path, search->out);
    fputc(search->format == FMT_PATHS ? '\n' : '\0', search->out);
  }

  else {
    char type[256] = "application/octet-stream";
    if (file->is_dir) {
      snprintf(type, sizeof type, "inode/directory");
    }

    else {
      const char *slash = strrchr(file->name, '/');
      ctui_wm_mime_type_of_name(slash ? slash + 1 : file->name, type,
                                sizeof type);
    }

    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf, "{\"path\":");
    ctui_json_quote(&buf, path);
    ctui_buf_printf(&buf, ",\"size\":%lld,\"mtime\":%lld,\"mode\":%u,\"mime\":",
                    file->size, (long long)file->mtime, (unsigned)file->mode);
    ctui_json_quote(&buf, type);

    if (file->is_dir) {
      ctui_buf_printf(&buf, ",\"dir\":true");
    }

    if (file->is_link) {
      ctui_buf_printf(&buf, ",\"link\":true");
    }

    if (file->broken) {
      ctui_buf_printf(&buf, ",\"broken\":true");
    }

    if (file->exec) {
      ctui_buf_printf(&buf, ",\"exec\":true");
    }

    for (int i = 0; i < search->nfields; i++) {
      int field = search->fields[i];
      if (field == CTUI_WM_FILES_F_PATH || field == CTUI_WM_FILES_F_SIZE ||
          field == CTUI_WM_FILES_F_MIME || field == CTUI_WM_FILES_F_DIR ||
          field == CTUI_WM_FILES_F_LINK || field == CTUI_WM_FILES_F_EXEC ||
          field == CTUI_WM_FILES_F_BROKEN) {
        continue; /* the line has them already (a flag when it's set) */
      }

      ctui_buf_printf(&buf, ",");
      ctui_json_quote(&buf, search->ff->fields[search->fields[i]].name);
      ctui_buf_printf(&buf, ":");
      field_json(&buf, search->schema, file, search->fields[i]);
    }

    ctui_buf_printf(&buf, "}\n");
    fwrite(buf.s, 1, buf.len, search->out);
    free(buf.s);
  }

  search->printed++;
  if (fflush(search->out) != 0 || ferror(search->out)) {
    search->failed = 1;
  }
}

static int on_found(void *ctx, const CTUI_WM_FILE *file) {
  SEARCH *search = ctx;
  if (search->sorting) {
    if (search->nkept == search->capkept) {
      int cap = search->capkept ? search->capkept * 2 : 256;
      CTUI_WM_FILE *grown = realloc(search->kept, (size_t)cap * sizeof *grown);
      int *grown_dir =
          realloc(search->kept_dir, (size_t)cap * sizeof *grown_dir);

      if (grown) {
        search->kept = grown;
      }

      if (grown_dir) {
        search->kept_dir = grown_dir;
      }

      if (!grown || !grown_dir) {
        search->failed = 1;
        return 1;
      }

      search->capkept = cap;
    }

    search->kept[search->nkept] = *file;
    search->kept[search->nkept].name = strdup(file->name);
    search->kept_dir[search->nkept] = search->dir_index;

    if (!search->kept[search->nkept].name) {
      search->failed = 1;
      return 1;
    }

    search->nkept++;
    return 0;
  }

  print_one(search, file, search->dir);
  return search->failed || (search->limit && search->printed >= search->limit);
}

static void on_progress(void *ctx, const CTUI_WM_FILES_WALK_STATS *st) {
  SEARCH *search = ctx;
  if (search->progress && search->format == FMT_JSON) {
    fprintf(search->out,
            "{\"progress\":{\"folders\":%lld,\"found\":%lld,\"denied\":%lld}}"
            "\n",
            st->folders, st->found, st->denied);
    if (fflush(search->out) != 0) {
      search->failed = 1;
    }
  }
}

static void usage(FILE *file) {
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
      file);
}

/* "size,-modified" -> " SORT BY size, modified DESCENDING" appended to `buf` */
static int sort_clause(const char *spec, CTUI_BUF *buf, FILE *err) {
  ctui_buf_printf(buf, " SORT BY ");
  for (const char *cur = spec; *cur;) {
    size_t len = strcspn(cur, ",");
    int desc = *cur == '-';

    if (len - (size_t)desc == 0) {
      fprintf(err, "ctui-files: --sort: an empty field\n");
      return -1;
    }

    ctui_buf_printf(buf, "%s%.*s%s", cur == spec ? "" : ", ",
                    (int)(len - (size_t)desc), cur + desc,
                    desc ? " DESCENDING" : "");
    cur += len + (cur[len] == ',');
  }

  return 0;
}

/* meta's fields too (plugins/meta), from now on: 1 if they're there */
static int with_meta(CTUI_WM_FILES_FIELDS *fields) {
  const CTUI_WM_META_OPS *meta =
      fields->meta ? fields->meta : ctui_wm_files_meta();
  if (meta && !fields->meta) {
    /* the fields before meta's keep their places: a query compiled
     * already stays valid */
    ctui_wm_files_fields_init(fields, meta, fields->root);
  }

  return meta != NULL;
}

static int field_index(const CTUI_WM_FILES_FIELDS *files_fields,
                       const char *cur, size_t len) {
  for (int i = 0; i < files_fields->schema.nfields; i++) {
    const char *name = files_fields->fields[i].name;
    if (strlen(name) == len && !strncmp(name, cur, len)) {
      return i;
    }
  }

  return -1;
}

static int field_list(SEARCH *search, const char *list, FILE *err) {
  for (const char *cur = list; *cur;) {
    size_t len = strcspn(cur, ",");
    int found = field_index(search->ff, cur, len);

    if (found < 0 && !search->ff->meta && with_meta(search->ff)) {
      found = field_index(search->ff, cur, len);
    }

    if (found < 0 || search->ff->fields[found].kind == CTUI_QUERY_AGE) {
      fprintf(err, "ctui-files: --fields: no field \"%.*s\"\n", (int)len, cur);
      return -1;
    }

    if (search->nfields < CTUI_WM_FILES_FIELDS_MAX) {
      search->fields[search->nfields++] = found;
    }

    cur += len + (cur[len] == ',');
  }

  return 0;
}

/* a kept record's folder (--sort: records from every DIR) */
static const char *kept_root(void *ctx, const CTUI_WM_FILE *file) {
  SEARCH *search = ctx;
  if (search->kept && file >= search->kept &&
      file < search->kept + search->nkept) {
    return search->dirs[search->kept_dir[file - search->kept]];
  }

  return search->dir;
}

int ctui_wm_files_search_main(int argc, char **argv, FILE *out, FILE *err) {
  static CTUI_WM_FILES_FIELDS files_fields; /* big: off the stack */
  ctui_wm_files_fields_init(&files_fields, NULL, "");

  SEARCH search = {.out = out, .ff = &files_fields};
  const char *query = NULL;
  const char *sort = NULL;
  const char *fields = NULL;
  const char *dirs[64];
  int ndirs = 0;
  int hidden = 0;
  int home = 0;
  int opts = 1;
  int cache = 1;
  int use_index = 1;

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (opts && !strcmp(arg, "--")) {
      opts = 0;
    }

    else if (opts && (!strcmp(arg, "-h") || !strcmp(arg, "--help"))) {
      usage(out);
      return 0;
    }

    else if (opts && !strcmp(arg, "--format=paths")) {
      search.format = FMT_PATHS;
    }

    else if (opts && !strcmp(arg, "--format=paths0")) {
      search.format = FMT_PATHS0;
    }

    else if (opts && !strcmp(arg, "--format=json")) {
      search.format = FMT_JSON;
    }

    else if (opts && !strncmp(arg, "--fields=", 9)) {
      fields = arg + 9;
    }

    else if (opts && !strcmp(arg, "--hidden")) {
      hidden = 1;
    }

    else if (opts && !strcmp(arg, "--scope=home")) {
      home = 1;
    }

    else if (opts && !strncmp(arg, "--limit=", 8)) {
      search.limit = atoll(arg + 8);
    }

    else if (opts && !strncmp(arg, "--sort=", 7)) {
      sort = arg + 7;
    }

    else if (opts && !strcmp(arg, "--progress")) {
      search.progress = 1;
    }

    else if (opts && !strcmp(arg, "--no-cache")) {
      cache = 0;
    }

    else if (opts && !strcmp(arg, "--no-index")) {
      use_index = 0;
    }

    else if (opts && !strcmp(arg, "--index")) {
      use_index = 2;
    }

    else if (opts && arg[0] == '-' && arg[1] == '-') {
      fprintf(err, "ctui-files: --search: unknown option %s\n", arg);
      usage(err);
      return 2;
    }

    else if (!query) {
      query = arg;
    }

    else if (ndirs < 64) {
      dirs[ndirs++] = arg;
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
  }

  else if (!ndirs) {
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
  CTUI_QUERY *parsed = NULL;
  int qrc =
      ctui_query_compile(&files_fields.schema, src.s, (long long)time(NULL),
                         &parsed, qerr, sizeof qerr);

  if (qrc != 0 && !files_fields.meta && with_meta(&files_fields)) {
    qrc = ctui_query_compile(&files_fields.schema, src.s, (long long)time(NULL),
                             &parsed, qerr, sizeof qerr);
  }

  if (qrc != 0) {
    fprintf(err, "ctui-files: %s\n", qerr);
    if (!files_fields.meta) {
      fprintf(err, "ctui-files: %s\n", CTUI_WM_FILES_NO_META);
    }

    free(src.s);
    return 2;
  }

  if (fields) {
    if (field_list(&search, fields, err) != 0) {
      ctui_query_free(parsed);
      free(src.s);
      return 2;
    }
  }

  else {
    int field_ids[CTUI_WM_FILES_FIELDS_MAX];
    int count = ctui_query_fields(parsed, field_ids, CTUI_WM_FILES_FIELDS_MAX);

    for (int i = 0; i < count && i < CTUI_WM_FILES_FIELDS_MAX; i++) {
      /* not what every line has already */
      if (field_ids[i] != CTUI_WM_FILES_F_PATH &&
          field_ids[i] != CTUI_WM_FILES_F_SIZE &&
          field_ids[i] != CTUI_WM_FILES_F_MODIFIED &&
          field_ids[i] != CTUI_WM_FILES_F_MIME &&
          files_fields.fields[field_ids[i]].kind != CTUI_QUERY_FLAG) {
        search.fields[search.nfields++] = field_ids[i];
      }
    }
  }

  search.sorting = ctui_query_sorted(parsed);
  search.dirs = dirs;
  search.schema = &files_fields.schema;
  /* the index, where it holds a folder: the query again over its fields
   * (the same indexes as `files_fields`'s) */
  static CTUI_WM_FILES_IXSEARCH ix_search;
  CTUI_WM_FILES_INDEX *index = NULL;
  CTUI_QUERY *qx = NULL;
  char ierr[512];

  if (use_index &&
      (index = ctui_wm_files_index_open(NULL, ierr, sizeof ierr)) &&
      ctui_wm_files_ixsearch_init(&ix_search, index, &files_fields, cache) ==
          0 &&
      ctui_query_compile(&ix_search.schema, src.s, (long long)time(NULL), &qx,
                         qerr, sizeof qerr) == 0) {
    search.schema = &ix_search.schema;
    ix_search.min_entries = use_index == 2 ? 0 : ix_search.min_entries;
  }

  free(src.s);
  files_fields.root_of = kept_root;
  files_fields.root_ctx = &search;
  CTUI_WM_FILES_WALK w = {.hidden = hidden,
                          .found = on_found,
                          .progress = on_progress,
                          .progress_ms = 100,
                          .ud = &search};
  int rc = 0;

  for (int i = 0; i < ndirs && !search.failed; i++) {
    search.dir = dirs[i];
    search.dir_index = i;
    CTUI_WM_FILES_WALK_STATS st;
    int result =
        qx ? ctui_wm_files_ixsearch_run(&ix_search, dirs[i], qx, &w, &st) : -1;

    if (result < 0) {
      /* what meta read before (only when it's needed: a query of names
       * and sizes never opens a file) */
      if (cache && files_fields.meta && !files_fields.cache) {
        files_fields.cache = ctui_wm_files_cache_open(files_fields.meta, NULL);
      }

      result = ctui_wm_files_walk(dirs[i], parsed, &w, &st);
    }

    else {
      ctui_logf(E_INF,
                "[CTUI_WM:FILES] - %s from the index: %lld found, meta %lld "
                "from it, %lld read @ tick %d\n",
                dirs[i], st.found, ix_search.from_index, ix_search.read,
                ctui_tick_advance());
    }

    if (result < 0) {
      fprintf(err, "ctui-files: %s: %s\n", dirs[i], strerror(errno));
      rc = 2;
    }

    if (result == 1) {
      break; /* the limit */
    }
  }

  if (search.sorting && !search.failed) {
    int *order = NULL;
    int total = ctui_query_run(parsed, search.kept, sizeof *search.kept,
                               search.nkept, &order);

    for (int i = 0;
         search.kept && search.kept_dir && i < total && !search.failed &&
         !(search.limit && search.printed >= search.limit);
         i++) {
      print_one(&search, &search.kept[order[i]],
                dirs[search.kept_dir[order[i]]]);
    }

    free(order);
  }

  for (int i = 0; search.kept && i < search.nkept; i++) {
    free(search.kept[i].name);
  }

  free(search.kept);
  free(search.kept_dir);
  ctui_query_free(parsed);
  ctui_query_free(qx);

  if (index) {
    ctui_wm_files_ixsearch_fini(&ix_search);
    ctui_wm_files_index_close(index);
  }

  ctui_wm_files_fields_fini(&files_fields);
  if (files_fields.cache) {
    CTUI_WM_FILES_CACHE_STATS stats;
    ctui_wm_files_cache_stats(files_fields.cache, &stats);
    ctui_logf(E_INF,
              "[CTUI_WM:FILES] - fields cache: %lld hits, %lld misses, %lld "
              "written (%lld lines read) @ tick %d\n",
              stats.hits, stats.misses, stats.written, stats.lines,
              ctui_tick_advance());
    ctui_wm_files_cache_close(files_fields.cache);
    files_fields.cache = NULL;
  }

  if (rc) {
    return rc;
  }

  return search.printed ? 0 : 1;
}

void ctui_wm_files_search_argv(const char *self, const char *query,
                               const char *root, int hidden, long long limit,
                               const char *fields, char *limit_buf, size_t cap,
                               const char **argv) {
  int count = 0;
  snprintf(limit_buf, cap, "--limit=%lld", limit);
  argv[count++] = self;
  argv[count++] = "--search";
  argv[count++] = "--format=json";
  argv[count++] = "--progress";
  argv[count++] = limit_buf;

  if (hidden) {
    argv[count++] = "--hidden";
  }

  if (fields) {
    argv[count++] = fields;
  }

  argv[count++] = "--";
  argv[count++] = query;
  argv[count++] = root;
  argv[count] = NULL;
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

static int add_column(const CTUI_WM_FILES_FIELDS *files_fields,
                      const char *name, int *out, int count, int max) {
  for (int i = 0; i < count; i++) {
    if (!strcmp(files_fields->fields[out[i]].name, name)) {
      return count;
    }
  }

  for (int i = CTUI_WM_FILES_F_TAGGED;
       i < files_fields->schema.nfields && count < max; i++) {
    if (!strcmp(files_fields->fields[i].name, name)) {
      out[count++] = i;
      break;
    }
  }

  return count;
}

int ctui_wm_files_search_columns(const CTUI_WM_FILES_FIELDS *files_fields,
                                 const CTUI_QUERY *query, int *out, int max) {
  int used[CTUI_WM_FILES_FIELDS_MAX];
  int used_count = ctui_query_fields(query, used, CTUI_WM_FILES_FIELDS_MAX);
  int count = 0;

  for (size_t k = 0; k < NKINDS; k++) {
    int named = 0;
    for (int i = 0; i < used_count && !named; i++) {
      named = used[i] >= CTUI_WM_FILES_F_COUNT &&
              in_list(KIND_COLUMNS[k].only, files_fields->fields[used[i]].name);
    }

    for (int i = 0; named && KIND_COLUMNS[k].companions[i]; i++) {
      count = add_column(files_fields, KIND_COLUMNS[k].companions[i], out,
                         count, max);
    }
  }

  for (int i = 0; i < used_count; i++) {
    int own =
        used[i] == CTUI_WM_FILES_F_RATING || used[i] == CTUI_WM_FILES_F_COMMENT;
    if (used[i] == CTUI_WM_FILES_F_TAGGED && files_fields->tag_field >= 0) {
      count = add_column(files_fields, "tag", out, count,
                         max); /* is:tagged: which */
    }

    else if ((own || used[i] >= CTUI_WM_FILES_F_COUNT) &&
             files_fields->fields[used[i]].kind != CTUI_QUERY_FLAG &&
             files_fields->fields[used[i]].kind != CTUI_QUERY_AGE) {
      count = add_column(files_fields, files_fields->fields[used[i]].name, out,
                         count, max);
    }
  }

  return count;
}

void ctui_wm_files_search_cols(const char *line,
                               const CTUI_WM_FILES_FIELDS *files_fields,
                               const int *fields, int count, char *out,
                               size_t cap) {
  size_t off = 0;
  out[0] = '\0';
  char err[64];
  CTUI_JSON *json = ctui_json_parse(line, err, sizeof err);

  for (int i = 0; i < count && off + 1 < cap; i++) {
    const CTUI_QUERY_FIELD *fd = &files_fields->fields[fields[i]];
    const CTUI_JSON *value = ctui_json_get(json, fd->name);
    char text[256] = "";

    if (value && value->type == CTUI_JSON_STRING) {
      snprintf(text, sizeof text, "%s", ctui_json_str(value, ""));
      for (char *c = text; *c; c++) {
        *c = *c == '\x1f' ? ' ' : *c;
      }
    }

    else if (value && value->type == CTUI_JSON_NUMBER) {
      long long x = ctui_json_llong(value, 0);
      if (fd->kind == CTUI_QUERY_DURATION) {
        if (x >= 3600) {
          snprintf(text, sizeof text, "%lld:%02lld:%02lld", x / 3600,
                   x / 60 % 60, x % 60);
        }

        else {
          snprintf(text, sizeof text, "%lld:%02lld", x / 60, x % 60);
        }
      }

      else if (fd->kind == CTUI_QUERY_DATE) {
        time_t when = (time_t)x;
        struct tm tm;

        if (localtime_r(&when, &tm)) {
          strftime(text, sizeof text, "%Y-%m-%d", &tm);
        }
      }

      else if (fd->kind == CTUI_QUERY_SIZE) {
        ctui_wm_files_size(x, text, sizeof text);
      }

      else {
        snprintf(text, sizeof text, "%lld", x);
      }
    }

    int written = snprintf(out + off, cap - off, "%s%s", i ? "\x1f" : "", text);
    off = written >= 0 && (size_t)written < cap - off ? off + (size_t)written
                                                      : cap - 1;
  }

  ctui_json_free(json);
}

int ctui_wm_files_search_line(const char *line, const char *root,
                              CTUI_WM_FILE *file, char *name, size_t cap,
                              CTUI_WM_FILES_WALK_STATS *st) {
  char err[64];
  CTUI_JSON *json = ctui_json_parse(line, err, sizeof err);

  if (!json) {
    return 0;
  }

  int rc = 0;
  const CTUI_JSON *part = ctui_json_get(json, "progress");
  const char *path = ctui_json_str(ctui_json_get(json, "path"), NULL);
  size_t len = strlen(root);
  int slash = len && root[len - 1] == '/';

  if (part) {
    *st = (CTUI_WM_FILES_WALK_STATS){
        ctui_json_llong(ctui_json_get(part, "folders"), 0),
        ctui_json_llong(ctui_json_get(part, "found"), 0),
        ctui_json_llong(ctui_json_get(part, "denied"), 0)};
    rc = 2;
  }

  else if (path && !strncmp(path, root, len) &&
           (slash ? path[len] != '\0' : path[len] == '/' && path[len + 1]) &&
           strlen(path + len + !slash) < cap) {
    snprintf(name, cap, "%s", path + len + !slash);
    *file = (CTUI_WM_FILE){
        .name = name,
        .size = ctui_json_llong(ctui_json_get(json, "size"), 0),
        .mtime = (time_t)ctui_json_llong(ctui_json_get(json, "mtime"), 0),
        .mode = (mode_t)ctui_json_llong(ctui_json_get(json, "mode"), 0),
        .is_dir = ctui_json_bool(ctui_json_get(json, "dir"), 0),
        .is_link = ctui_json_bool(ctui_json_get(json, "link"), 0),
        .broken = ctui_json_bool(ctui_json_get(json, "broken"), 0),
        .exec = ctui_json_bool(ctui_json_get(json, "exec"), 0)};
    rc = 1;
  }

  ctui_json_free(json);
  return rc;
}

int ctui_wm_files_fields_main(FILE *out, FILE *err) {
  static const char *const KINDS[] = {"text", "number", "size", "length",
                                      "date", "age",    "flag"};
  static CTUI_WM_FILES_FIELDS files_fields;
  ctui_wm_files_fields_init(&files_fields, ctui_wm_files_meta(), "");

  if (!files_fields.meta) {
    fprintf(err, "ctui-files: %s\n", CTUI_WM_FILES_NO_META);
  }

  for (int i = 0; i < files_fields.schema.nfields; i++) {
    const CTUI_QUERY_FIELD *field = &files_fields.fields[i];
    fprintf(out, "%-11s %-7s %s\n", field->name, KINDS[field->kind],
            ctui_wm_files_fields_help(&files_fields, i));
  }

  return 0;
}

int ctui_wm_files_meta_main(int argc, char **argv, FILE *out, FILE *err) {
  static CTUI_WM_FILES_FIELDS files_fields;
  ctui_wm_files_fields_init(&files_fields, ctui_wm_files_meta(), "");

  if (!files_fields.meta) {
    fprintf(err, "ctui-files: --meta: %s\n", CTUI_WM_FILES_NO_META);
    return 2;
  }

  int rc = argc > 1 ? 0 : 2;
  for (int i = 1; i < argc; i++) {
    CTUI_WM_FILE file = {.name = argv[i]};
    struct stat file_info;

    if (stat(argv[i], &file_info) != 0) {
      fprintf(err, "ctui-files: %s: %s\n", argv[i], strerror(errno));
      rc = 1;
      continue;
    }

    file.is_dir = S_ISDIR(file_info.st_mode);
    file.size = file_info.st_size;
    file.mtime = file_info.st_mtime;
    const CTUI_WM_META_REC *rec =
        ctui_wm_files_fields_read(&files_fields, &file, CTUI_WM_META_COVER);
    CTUI_BUF buf = {0};

    ctui_buf_printf(&buf, "{\"path\":");
    ctui_json_quote(&buf, argv[i]);

    if (rec) {
      ctui_buf_printf(&buf, ",\"kind\":");
      ctui_json_quote(&buf, rec->kind);

      for (int k = CTUI_WM_FILES_F_COUNT; k < files_fields.schema.nfields;
           k++) {
        const CTUI_QUERY_FIELD *fd = &files_fields.fields[k];
        const CTUI_QUERY_VALUE *value = &rec->v[k - CTUI_WM_FILES_F_COUNT];

        if (fd->kind == CTUI_QUERY_AGE || !value->has ||
            (fd->kind == CTUI_QUERY_TEXT && (!value->s || !*value->s))) {
          continue;
        }

        ctui_buf_printf(&buf, ",");
        ctui_json_quote(&buf, fd->name);
        ctui_buf_printf(&buf, ":");
        field_json(&buf, &files_fields.schema, &file, k);
      }

      if (rec->cover) {
        ctui_buf_printf(&buf, ",\"cover_mime\":");
        ctui_json_quote(&buf, rec->cover_mime);
        ctui_buf_printf(&buf, ",\"cover_bytes\":%zu", rec->cover_len);
      }
    }

    else {
      rc = rc ? rc : 1;
    }

    ctui_buf_printf(&buf, "}\n");
    fwrite(buf.s, 1, buf.len, out);
    free(buf.s);
  }

  ctui_wm_files_fields_fini(&files_fields);
  return rc;
}
