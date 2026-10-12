#define _GNU_SOURCE /* fstatat, strcasestr */

#include "dir.h"

#include "fields.h"

#include "ctui.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int ctui_wm_files_tidy(const char *path, char *out, size_t cap) {
  char buf[PATH_MAX * 2];
  if (path[0] == '/') {
    snprintf(buf, sizeof buf, "%s", path);
  } else {
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof cwd)) {
      return -1;
    }
    snprintf(buf, sizeof buf, "%s/%s", cwd, path);
  }
  /* walk the parts, each kept one appended to out */
  size_t n = 0;
  out[0] = '\0';
  for (char *s = buf; *s;) {
    while (*s == '/') {
      s++;
    }
    char *e = s;
    while (*e && *e != '/') {
      e++;
    }
    size_t len = (size_t)(e - s);
    if (len == 0 || (len == 1 && s[0] == '.')) {
      /* nothing */
    } else if (len == 2 && s[0] == '.' && s[1] == '.') {
      while (n > 0 && out[n - 1] != '/') {
        n--;
      }
      n = n > 0 ? n - 1 : 0;
      out[n] = '\0';
    } else {
      if (n + 1 + len + 1 > cap) {
        return -1;
      }
      out[n++] = '/';
      memcpy(out + n, s, len);
      n += len;
      out[n] = '\0';
    }
    s = e;
  }
  if (n == 0) {
    if (cap < 2) {
      return -1;
    }
    strcpy(out, "/");
  }
  return 0;
}

int ctui_wm_files_join(const CTUI_WM_FILES_DIR *d, const char *name, char *out,
                       size_t cap) {
  int root = strcmp(d->path, "/") == 0;
  int n = snprintf(out, cap, "%s%s%s", d->path, root ? "" : "/", name);
  return n >= 0 && (size_t)n < cap ? 0 : -1;
}

static void free_entries(CTUI_WM_FILES_DIR *d) {
  for (int i = 0; i < d->all_count; i++) {
    free(d->all[i].name);
    free(d->all[i].cols);
  }
  free(d->all);
  free(d->shown);
  d->all = NULL;
  d->shown = NULL;
  d->all_count = d->shown_count = d->all_cap = 0;
}

void ctui_wm_files_free(CTUI_WM_FILES_DIR *d) { free_entries(d); }

int ctui_wm_files_load(CTUI_WM_FILES_DIR *d, const char *path) {
  char tidy[PATH_MAX];
  if (ctui_wm_files_tidy(path, tidy, sizeof tidy) != 0) {
    d->error = ENAMETOOLONG;
    return -1;
  }
  free_entries(d);
  snprintf(d->path, sizeof d->path, "%s", tidy);
  d->error = 0;
  int fd = open(tidy, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  DIR *dir = fd >= 0 ? fdopendir(fd) : NULL;
  if (!dir) {
    d->error = errno;
    if (fd >= 0) {
      close(fd);
    }
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - can't read %s: %s\n", tidy,
              strerror(d->error));
    return -1;
  }
  int cap = 64;
  d->all = malloc((size_t)cap * sizeof *d->all);
  struct dirent *de;
  while (d->all && (de = readdir(dir))) {
    if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) {
      continue;
    }
    if (d->all_count == cap) {
      CTUI_WM_FILE *grown = realloc(d->all, (size_t)cap * 2 * sizeof *grown);
      if (!grown) {
        break;
      }
      d->all = grown;
      cap *= 2;
    }
    CTUI_WM_FILE *f = &d->all[d->all_count];
    if (ctui_wm_files_stat_at(fd, de->d_name, f) != 0) {
      continue; /* gone meanwhile */
    }
    f->name = strdup(de->d_name);
    if (!f->name) {
      continue;
    }
    d->all_count++;
  }
  closedir(dir);
  d->all_cap = d->all ? cap : 0;
  d->shown = malloc(((size_t)d->all_count + 1) * sizeof *d->shown);
  ctui_logf(E_INF, "[CTUI_WM:FILES] - read %s: %d entries @ tick %d\n", tidy,
            d->all_count, ctui_tick_advance());
  ctui_wm_files_view(d);
  return 0;
}

int ctui_wm_files_stat_at(int dirfd, const char *name, CTUI_WM_FILE *f) {
  *f = (CTUI_WM_FILE){0};
  struct stat st;
  if (fstatat(dirfd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
    return -1;
  }
  if (S_ISLNK(st.st_mode)) {
    f->is_link = 1;
    struct stat to;
    if (fstatat(dirfd, name, &to, 0) == 0) {
      st = to;
    } else {
      f->broken = 1;
    }
  }
  f->is_dir = S_ISDIR(st.st_mode);
  f->exec = S_ISREG(st.st_mode) && (st.st_mode & 0111);
  f->size = (long long)st.st_size;
  f->mtime = st.st_mtime;
  f->mtime_nsec = st.st_mtim.tv_nsec;
  f->mode = st.st_mode;
  return 0;
}

int ctui_wm_files_marks_carry(CTUI_WM_FILES_DIR *d,
                              const CTUI_WM_FILES_DIR *old) {
  int found = 0;
  for (int i = 0; i < old->all_count; i++) {
    if (!old->all[i].marked) {
      continue;
    }
    for (int k = 0; k < d->all_count; k++) {
      if (!strcmp(d->all[k].name, old->all[i].name)) {
        d->all[k].marked = 1;
        found++;
        break;
      }
    }
  }
  return found;
}

int ctui_wm_files_marked(const CTUI_WM_FILES_DIR *d) {
  int n = 0;
  for (int i = 0; i < d->shown_count; i++) {
    n += ctui_wm_files_at(d, i)->marked;
  }
  return n;
}

int ctui_wm_files_natcmp(const char *a, const char *b) {
  while (*a && *b) {
    if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
      while (*a == '0') {
        a++;
      }
      while (*b == '0') {
        b++;
      }
      size_t la = 0, lb = 0;
      while (isdigit((unsigned char)a[la])) {
        la++;
      }
      while (isdigit((unsigned char)b[lb])) {
        lb++;
      }
      if (la != lb) {
        return la < lb ? -1 : 1;
      }
      int c = strncmp(a, b, la);
      if (c) {
        return c;
      }
      a += la;
      b += lb;
      continue;
    }
    int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
    if (ca != cb) {
      return ca < cb ? -1 : 1;
    }
    a++;
    b++;
  }
  if (*a || *b) {
    return *a ? 1 : -1;
  }
  return 0;
}

/* qsort_r's: d the directory being sorted */
/* a search's result: its last part, and its folder's length */
static const char *base_of(const char *name, size_t *folder) {
  const char *slash = strrchr(name, '/');
  *folder = slash ? (size_t)(slash - name) : 0;
  return slash ? slash + 1 : name;
}

/* two results by name then folder (or folder then name) */
static int results_cmp(const CTUI_WM_FILE *a, const CTUI_WM_FILE *b,
                       int folder_first) {
  size_t fa, fb;
  const char *ba = base_of(a->name, &fa), *bb = base_of(b->name, &fb);
  char da[PATH_MAX], db[PATH_MAX];
  snprintf(da, sizeof da, "%.*s", (int)fa, a->name);
  snprintf(db, sizeof db, "%.*s", (int)fb, b->name);
  int byname = ctui_wm_files_natcmp(ba, bb);
  int byfolder = ctui_wm_files_natcmp(da, db);
  int c = folder_first ? (byfolder ? byfolder : byname)
                       : (byname ? byname : byfolder);
  return c ? c : strcmp(a->name, b->name);
}

/* cols' k-th text (its length in *n); "" past them */
static const char *col_of(const CTUI_WM_FILE *f, int k, size_t *n) {
  const char *s = f->cols ? f->cols : "";
  for (; k > 0 && *s; k--) {
    const char *sep = strchr(s, '\x1f');
    s = sep ? sep + 1 : s + strlen(s);
  }
  *n = strcspn(s, "\x1f");
  return s;
}

static int column_cmp(const CTUI_WM_FILE *a, const CTUI_WM_FILE *b, int k) {
  size_t na, nb;
  const char *sa = col_of(a, k, &na), *sb = col_of(b, k, &nb);
  char ta[256], tb[256];
  snprintf(ta, sizeof ta, "%.*s", (int)na, sa);
  snprintf(tb, sizeof tb, "%.*s", (int)nb, sb);
  return ctui_wm_files_natcmp(ta, tb);
}

static int cmp(const void *pa, const void *pb, void *d) {
  const CTUI_WM_FILES_DIR *dir = d;
  const CTUI_WM_FILE *a = &dir->all[*(const int *)pa];
  const CTUI_WM_FILE *b = &dir->all[*(const int *)pb];
  if (a->is_dir != b->is_dir && !dir->results) {
    return a->is_dir ? -1 : 1; /* directories first, either way */
  }
  int c = 0;
  if (dir->sort == CTUI_WM_FILES_BY_SIZE && !a->is_dir) {
    c = (a->size > b->size) - (a->size < b->size);
  } else if (dir->sort == CTUI_WM_FILES_BY_TIME) {
    c = (a->mtime > b->mtime) - (a->mtime < b->mtime);
  } else if (dir->sort == CTUI_WM_FILES_BY_COLUMN) {
    size_t na, nb;
    col_of(a, dir->sort_column, &na);
    col_of(b, dir->sort_column, &nb);
    if (!na != !nb) {
      return na ? -1 : 1; /* the ones without one last, either way */
    }
    c = column_cmp(a, b, dir->sort_column);
  }
  if (c) {
    return dir->desc ? -c : c;
  }
  if ((dir->sort == CTUI_WM_FILES_BY_NAME ||
       dir->sort == CTUI_WM_FILES_BY_FOLDER) &&
      dir->desc) {
    const CTUI_WM_FILE *t = a;
    a = b;
    b = t;
  }
  if (dir->results) {
    return results_cmp(a, b, dir->sort == CTUI_WM_FILES_BY_FOLDER);
  }
  /* ties by name, A to Z whichever way the key goes */
  c = ctui_wm_files_natcmp(a->name, b->name);
  return c ? c : strcmp(a->name, b->name);
}

int ctui_wm_files_add(CTUI_WM_FILES_DIR *d, const CTUI_WM_FILE *f) {
  if (d->all_count == d->all_cap) {
    int cap = d->all_cap ? d->all_cap * 2 : 256;
    CTUI_WM_FILE *all = realloc(d->all, (size_t)cap * sizeof *all);
    if (!all) {
      return -1;
    }
    d->all = all;
    int *shown = realloc(d->shown, ((size_t)cap + 1) * sizeof *shown);
    if (!shown) {
      return -1;
    }
    d->shown = shown;
    d->all_cap = cap;
  }
  d->all[d->all_count] = *f;
  d->all[d->all_count].name = strdup(f->name);
  d->all[d->all_count].cols = f->cols ? strdup(f->cols) : NULL;
  if (!d->all[d->all_count].name || (f->cols && !d->all[d->all_count].cols)) {
    free(d->all[d->all_count].name);
    free(d->all[d->all_count].cols);
    return -1;
  }
  d->all_count++;
  return 0;
}

void ctui_wm_files_view(CTUI_WM_FILES_DIR *d) {
  d->shown_count = 0;
  if (!d->shown) {
    return;
  }
  /* compiled again on each view (microseconds): nothing held in d */
  CTUI_QUERY *q = NULL;
  char err[CTUI_QUERY_ERR_MAX];
  if (d->fields) {
    snprintf(d->fields->root, sizeof d->fields->root, "%s", d->path);
  }
  if (d->filter[0] && ctui_wm_files_filter_compile(d->filter, d->fields, &q,
                                                   err, sizeof err) != 0) {
    q = NULL;
  }
  for (int i = 0; i < d->all_count; i++) {
    const char *name = d->all[i].name;
    if (!d->hidden && name[0] == '.') {
      continue;
    }
    if (d->filter[0] &&
        (q ? !ctui_query_match(q, &d->all[i]) : !strcasestr(name, d->filter))) {
      continue;
    }
    if (d->keep && !d->all[i].is_dir && !d->keep(&d->all[i], d->keep_ctx)) {
      continue;
    }
    d->shown[d->shown_count++] = i;
  }
  ctui_query_free(q);
  qsort_r(d->shown, (size_t)d->shown_count, sizeof *d->shown, cmp, d);
}

int ctui_wm_files_find(const CTUI_WM_FILES_DIR *d, const char *name) {
  for (int i = 0; i < d->shown_count; i++) {
    if (strcmp(d->all[d->shown[i]].name, name) == 0) {
      return i;
    }
  }
  return -1;
}

void ctui_wm_files_size(long long size, char *out, size_t cap) {
  static const char units[] = "KMGTPE";
  if (size < 1024) {
    snprintf(out, cap, "%lld B", size);
    return;
  }
  double v = (double)size / 1024;
  int u = 0;
  while (v >= 1024 && u < 5) {
    v /= 1024;
    u++;
  }
  snprintf(out, cap, v < 10 ? "%.1f %c" : "%.0f %c", v, units[u]);
}

void ctui_wm_files_time(time_t t, time_t now, char *out, size_t cap) {
  struct tm tm, today;
  localtime_r(&t, &tm);
  localtime_r(&now, &today);
  const char *fmt = tm.tm_year != today.tm_year   ? "%Y-%m-%d"
                    : tm.tm_yday != today.tm_yday ? "%b %d %H:%M"
                                                  : "%H:%M";
  if (!strftime(out, cap, fmt, &tm) && cap) {
    out[0] = '\0';
  }
}
