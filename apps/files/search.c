/* ctui-files' search: the walk and the command (search.h) */
#define _GNU_SOURCE

#include "search.h"

#include "fields.h"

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
  size_t head, n, cap;
} QUEUE;

static int queue_push(QUEUE *q, const char *rel) {
  if (q->n == q->cap) {
    size_t cap = q->cap ? q->cap * 2 : 64;
    char **grown = realloc(q->v, cap * sizeof *grown);
    if (!grown) {
      return -1;
    }
    q->v = grown;
    q->cap = cap;
  }
  q->v[q->n] = strdup(rel);
  if (!q->v[q->n]) {
    return -1;
  }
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
  int rc = queue_push(&queue, "") == 0 ? 0 : -1;
  long long last = now_ms();
  char rel[PATH_MAX];
  while (rc == 0 && queue.head < queue.n) {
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
            dst.st_dev == rst.st_dev && queue_push(&queue, rel) != 0) {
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
  int fields[CTUI_WM_FILES_F_COUNT], nfields;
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
static void field_json(CTUI_BUF *b, const CTUI_WM_FILE *f, int field) {
  CTUI_QUERY_VALUE v = {0};
  char buf[CTUI_QUERY_VALUE_MAX] = "";
  ctui_wm_files_schema.get(f, field, &v, buf, sizeof buf, NULL);
  switch (ctui_wm_files_schema.fields[field].kind) {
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
      ctui_buf_printf(&b, ",");
      ctui_json_quote(&b, ctui_wm_files_schema.fields[s->fields[i]].name);
      ctui_buf_printf(&b, ":");
      field_json(&b, f, s->fields[i]);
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

static int field_list(SEARCH *s, const char *list, FILE *err) {
  for (const char *p = list; *p;) {
    size_t n = strcspn(p, ",");
    int found = -1;
    for (int i = 0; i < CTUI_WM_FILES_F_COUNT; i++) {
      const char *name = ctui_wm_files_schema.fields[i].name;
      if (strlen(name) == n && !strncmp(name, p, n)) {
        found = i;
      }
    }
    if (found < 0 ||
        ctui_wm_files_schema.fields[found].kind == CTUI_QUERY_AGE) {
      fprintf(err, "ctui-files: --fields: no field \"%.*s\"\n", (int)n, p);
      return -1;
    }
    if (s->nfields < CTUI_WM_FILES_F_COUNT) {
      s->fields[s->nfields++] = found;
    }
    p += n + (p[n] == ',');
  }
  return 0;
}

int ctui_wm_files_search_main(int argc, char **argv, FILE *out, FILE *err) {
  SEARCH s = {.out = out};
  const char *query = NULL, *sort = NULL, *fields = NULL;
  const char *dirs[64];
  int ndirs = 0, hidden = 0, home = 0, opts = 1;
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
  if (ctui_query_compile(&ctui_wm_files_schema, src.s, (long long)time(NULL),
                         &q, qerr, sizeof qerr) != 0) {
    fprintf(err, "ctui-files: %s\n", qerr);
    free(src.s);
    return 2;
  }
  free(src.s);
  if (fields) {
    if (field_list(&s, fields, err) != 0) {
      ctui_query_free(q);
      return 2;
    }
  } else {
    int f[CTUI_WM_FILES_F_COUNT];
    int n = ctui_query_fields(q, f, CTUI_WM_FILES_F_COUNT);
    for (int i = 0; i < n && i < CTUI_WM_FILES_F_COUNT; i++) {
      /* not what every line has already */
      if (f[i] != CTUI_WM_FILES_F_PATH && f[i] != CTUI_WM_FILES_F_SIZE &&
          f[i] != CTUI_WM_FILES_F_MODIFIED && f[i] != CTUI_WM_FILES_F_MIME &&
          ctui_wm_files_schema.fields[f[i]].kind != CTUI_QUERY_FLAG) {
        s.fields[s.nfields++] = f[i];
      }
    }
  }
  s.sorting = ctui_query_sorted(q);
  s.dirs = dirs;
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
    int r = ctui_wm_files_walk(dirs[i], q, &w, &st);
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
  if (rc) {
    return rc;
  }
  return s.printed ? 0 : 1;
}

void ctui_wm_files_search_argv(const char *self, const char *query,
                               const char *root, int hidden, long long limit,
                               char *limit_buf, size_t cap, const char **argv) {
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
  argv[n++] = "--";
  argv[n++] = query;
  argv[n++] = root;
  argv[n] = NULL;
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

int ctui_wm_files_fields_main(FILE *out) {
  static const char *const KINDS[] = {"text", "number", "size", "length",
                                      "date", "age",    "flag"};
  for (int i = 0; i < CTUI_WM_FILES_F_COUNT; i++) {
    const CTUI_QUERY_FIELD *f = &ctui_wm_files_schema.fields[i];
    fprintf(out, "%-9s %-7s %s\n", f->name, KINDS[f->kind],
            ctui_wm_files_field_help(i));
  }
  return 0;
}
