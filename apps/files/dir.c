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
  }

  else {
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof cwd)) {
      return -1;
    }

    snprintf(buf, sizeof buf, "%s/%s", cwd, path);
  }

  /* walk the parts, each kept one appended to out */
  size_t count = 0;
  out[0] = '\0';

  for (char *text = buf; *text;) {
    while (*text == '/') {
      text++;
    }

    char *end = text;
    while (*end && *end != '/') {
      end++;
    }

    size_t len = (size_t)(end - text);
    if (len == 0 || (len == 1 && text[0] == '.')) {
      /* nothing */
    }

    else if (len == 2 && text[0] == '.' && text[1] == '.') {
      while (count > 0 && out[count - 1] != '/') {
        count--;
      }

      count = count > 0 ? count - 1 : 0;
      out[count] = '\0';
    }

    else {
      if (count + 1 + len + 1 > cap) {
        return -1;
      }

      out[count++] = '/';
      memcpy(out + count, text, len);
      count += len;
      out[count] = '\0';
    }

    text = end;
  }

  if (count == 0) {
    if (cap < 2) {
      return -1;
    }

    strcpy(out, "/");
  }

  return 0;
}

int ctui_wm_files_join(const CTUI_WM_FILES_DIR *dir, const char *name,
                       char *out, size_t cap) {
  int root = strcmp(dir->path, "/") == 0;
  int written = snprintf(out, cap, "%s%s%s", dir->path, root ? "" : "/", name);
  return written >= 0 && (size_t)written < cap ? 0 : -1;
}

static void free_entries(CTUI_WM_FILES_DIR *dir) {
  for (int i = 0; i < dir->all_count; i++) {
    free(dir->all[i].name);
    free(dir->all[i].cols);
  }

  free(dir->all);
  free(dir->shown);
  dir->all = NULL;
  dir->shown = NULL;
  dir->all_count = dir->shown_count = dir->all_cap = 0;
}

void ctui_wm_files_free(CTUI_WM_FILES_DIR *dir) { free_entries(dir); }

int ctui_wm_files_load(CTUI_WM_FILES_DIR *files_dir, const char *path) {
  char tidy[PATH_MAX];
  if (ctui_wm_files_tidy(path, tidy, sizeof tidy) != 0) {
    files_dir->error = ENAMETOOLONG;
    return -1;
  }

  free_entries(files_dir);
  snprintf(files_dir->path, sizeof files_dir->path, "%s", tidy);
  files_dir->error = 0;
  int fd = open(tidy, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  DIR *dir = fd >= 0 ? fdopendir(fd) : NULL;

  if (!dir) {
    files_dir->error = errno;
    if (fd >= 0) {
      close(fd);
    }

    ctui_logf(E_WRN, "[CTUI_WM:FILES] - can't read %s: %s\n", tidy,
              strerror(files_dir->error));
    return -1;
  }

  int cap = 64;
  files_dir->all = malloc((size_t)cap * sizeof *files_dir->all);
  struct dirent *entry;

  while (files_dir->all && (entry = readdir(dir))) {
    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
      continue;
    }

    if (files_dir->all_count == cap) {
      CTUI_WM_FILE *grown =
          realloc(files_dir->all, (size_t)cap * 2 * sizeof *grown);
      if (!grown) {
        break;
      }

      files_dir->all = grown;
      cap *= 2;
    }

    CTUI_WM_FILE *file = &files_dir->all[files_dir->all_count];
    if (ctui_wm_files_stat_at(fd, entry->d_name, file) != 0) {
      continue; /* gone meanwhile */
    }

    file->name = strdup(entry->d_name);
    if (!file->name) {
      continue;
    }

    files_dir->all_count++;
  }

  closedir(dir);
  files_dir->all_cap = files_dir->all ? cap : 0;
  files_dir->shown =
      malloc(((size_t)files_dir->all_count + 1) * sizeof *files_dir->shown);
  ctui_logf(E_INF, "[CTUI_WM:FILES] - read %s: %d entries @ tick %d\n", tidy,
            files_dir->all_count, ctui_tick_advance());
  ctui_wm_files_view(files_dir);

  return 0;
}

int ctui_wm_files_stat_at(int dirfd, const char *name, CTUI_WM_FILE *file) {
  *file = (CTUI_WM_FILE){0};
  struct stat file_info;

  if (fstatat(dirfd, name, &file_info, AT_SYMLINK_NOFOLLOW) != 0) {
    return -1;
  }

  if (S_ISLNK(file_info.st_mode)) {
    file->is_link = 1;
    struct stat to;

    if (fstatat(dirfd, name, &to, 0) == 0) {
      file_info = to;
    }

    else {
      file->broken = 1;
    }
  }

  file->is_dir = S_ISDIR(file_info.st_mode);
  file->exec = S_ISREG(file_info.st_mode) && (file_info.st_mode & 0111);
  file->size = (long long)file_info.st_size;
  file->mtime = file_info.st_mtime;
  file->mtime_nsec = file_info.st_mtim.tv_nsec;
  file->mode = file_info.st_mode;

  return 0;
}

int ctui_wm_files_marks_carry(CTUI_WM_FILES_DIR *dir,
                              const CTUI_WM_FILES_DIR *old) {
  int found = 0;
  for (int i = 0; i < old->all_count; i++) {
    if (!old->all[i].marked) {
      continue;
    }

    for (int k = 0; k < dir->all_count; k++) {
      if (!strcmp(dir->all[k].name, old->all[i].name)) {
        dir->all[k].marked = 1;
        found++;
        break;
      }
    }
  }

  return found;
}

int ctui_wm_files_marked(const CTUI_WM_FILES_DIR *dir) {
  int count = 0;
  for (int i = 0; i < dir->shown_count; i++) {
    count += ctui_wm_files_at(dir, i)->marked;
  }

  return count;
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

      size_t a_len = 0;
      size_t label_len = 0;

      while (isdigit((unsigned char)a[a_len])) {
        a_len++;
      }

      while (isdigit((unsigned char)b[label_len])) {
        label_len++;
      }

      if (a_len != label_len) {
        return a_len < label_len ? -1 : 1;
      }

      int order = strncmp(a, b, a_len);
      if (order) {
        return order;
      }

      a += a_len;
      b += label_len;
      continue;
    }

    int a_ch = tolower((unsigned char)*a);
    int b_ch = tolower((unsigned char)*b);

    if (a_ch != b_ch) {
      return a_ch < b_ch ? -1 : 1;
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
  size_t a_folder_len;
  size_t b_folder_len;
  const char *a_base = base_of(a->name, &a_folder_len);
  const char *b_base = base_of(b->name, &b_folder_len);
  char a_folder[PATH_MAX];
  char db[PATH_MAX];

  snprintf(a_folder, sizeof a_folder, "%.*s", (int)a_folder_len, a->name);
  snprintf(db, sizeof db, "%.*s", (int)b_folder_len, b->name);
  int byname = ctui_wm_files_natcmp(a_base, b_base);
  int byfolder = ctui_wm_files_natcmp(a_folder, db);
  int order = folder_first ? (byfolder ? byfolder : byname)
                           : (byname ? byname : byfolder);

  return order ? order : strcmp(a->name, b->name);
}

/* cols' text number `col_at` (its length in *len); "" past them */
static const char *col_of(const CTUI_WM_FILE *file, int col_at, size_t *len) {
  const char *text = file->cols ? file->cols : "";
  for (; col_at > 0 && *text; col_at--) {
    const char *sep = strchr(text, '\x1f');
    text = sep ? sep + 1 : text + strlen(text);
  }

  *len = strcspn(text, "\x1f");
  return text;
}

static int column_cmp(const CTUI_WM_FILE *a, const CTUI_WM_FILE *b,
                      int col_at) {
  size_t arg_len;
  size_t byte_count;
  const char *a_str = col_of(a, col_at, &arg_len);
  const char *sub_text = col_of(b, col_at, &byte_count);
  char a_text[256];
  char b_text[256];

  snprintf(a_text, sizeof a_text, "%.*s", (int)arg_len, a_str);
  snprintf(b_text, sizeof b_text, "%.*s", (int)byte_count, sub_text);
  return ctui_wm_files_natcmp(a_text, b_text);
}

static int cmp(const void *pa, const void *pb, void *ctx) {
  const CTUI_WM_FILES_DIR *dir = ctx;
  const CTUI_WM_FILE *a = &dir->all[*(const int *)pa];
  const CTUI_WM_FILE *b = &dir->all[*(const int *)pb];

  if (a->is_dir != b->is_dir && !dir->results) {
    return a->is_dir ? -1 : 1; /* directories first, either way */
  }

  int order = 0;
  if (dir->sort == CTUI_WM_FILES_BY_SIZE && !a->is_dir) {
    order = (a->size > b->size) - (a->size < b->size);
  }

  else if (dir->sort == CTUI_WM_FILES_BY_TIME) {
    order = (a->mtime > b->mtime) - (a->mtime < b->mtime);
  }

  else if (dir->sort == CTUI_WM_FILES_BY_COLUMN) {
    size_t arg_len;
    size_t byte_count;

    col_of(a, dir->sort_column, &arg_len);
    col_of(b, dir->sort_column, &byte_count);

    if (!arg_len != !byte_count) {
      return arg_len ? -1 : 1; /* the ones without one last, either way */
    }

    order = column_cmp(a, b, dir->sort_column);
  }

  if (order) {
    return dir->desc ? -order : order;
  }

  if ((dir->sort == CTUI_WM_FILES_BY_NAME ||
       dir->sort == CTUI_WM_FILES_BY_FOLDER) &&
      dir->desc) {
    const CTUI_WM_FILE *file = a;
    a = b;
    b = file;
  }

  if (dir->results) {
    return results_cmp(a, b, dir->sort == CTUI_WM_FILES_BY_FOLDER);
  }

  /* ties by name, A to Z whichever way the key goes */
  order = ctui_wm_files_natcmp(a->name, b->name);
  return order ? order : strcmp(a->name, b->name);
}

int ctui_wm_files_add(CTUI_WM_FILES_DIR *dir, const CTUI_WM_FILE *file) {
  if (dir->all_count == dir->all_cap) {
    int cap = dir->all_cap ? dir->all_cap * 2 : 256;
    CTUI_WM_FILE *all = realloc(dir->all, (size_t)cap * sizeof *all);

    if (!all) {
      return -1;
    }

    dir->all = all;
    int *shown = realloc(dir->shown, ((size_t)cap + 1) * sizeof *shown);

    if (!shown) {
      return -1;
    }

    dir->shown = shown;
    dir->all_cap = cap;
  }

  dir->all[dir->all_count] = *file;
  dir->all[dir->all_count].name = strdup(file->name);
  dir->all[dir->all_count].cols = file->cols ? strdup(file->cols) : NULL;

  if (!dir->all[dir->all_count].name ||
      (file->cols && !dir->all[dir->all_count].cols)) {
    free(dir->all[dir->all_count].name);
    free(dir->all[dir->all_count].cols);
    return -1;
  }

  dir->all_count++;
  return 0;
}

void ctui_wm_files_view(CTUI_WM_FILES_DIR *dir) {
  dir->shown_count = 0;
  if (!dir->shown) {
    return;
  }

  /* compiled again on each view (microseconds): nothing held in `dir` */
  CTUI_QUERY *query = NULL;
  char err[CTUI_QUERY_ERR_MAX];

  if (dir->fields) {
    snprintf(dir->fields->root, sizeof dir->fields->root, "%s", dir->path);
  }

  if (dir->filter[0] &&
      ctui_wm_files_filter_compile(dir->filter, dir->fields, &query, err,
                                   sizeof err) != 0) {
    query = NULL;
  }

  for (int i = 0; i < dir->all_count; i++) {
    const char *name = dir->all[i].name;
    if (!dir->hidden && name[0] == '.') {
      continue;
    }

    if (dir->filter[0] && (query ? !ctui_query_match(query, &dir->all[i])
                                 : !strcasestr(name, dir->filter))) {
      continue;
    }

    if (dir->keep && !dir->all[i].is_dir &&
        !dir->keep(&dir->all[i], dir->keep_ctx)) {
      continue;
    }

    dir->shown[dir->shown_count++] = i;
  }

  ctui_query_free(query);
  qsort_r(dir->shown, (size_t)dir->shown_count, sizeof *dir->shown, cmp, dir);
}

int ctui_wm_files_find(const CTUI_WM_FILES_DIR *dir, const char *name) {
  for (int i = 0; i < dir->shown_count; i++) {
    if (strcmp(dir->all[dir->shown[i]].name, name) == 0) {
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

  double value = (double)size / 1024;
  int unit = 0;

  while (value >= 1024 && unit < 5) {
    value /= 1024;
    unit++;
  }

  snprintf(out, cap, value < 10 ? "%.1f %c" : "%.0f %c", value, units[unit]);
}

void ctui_wm_files_time(time_t when, time_t now, char *out, size_t cap) {
  struct tm tm;
  struct tm today;

  localtime_r(&when, &tm);
  localtime_r(&now, &today);
  const char *fmt = tm.tm_year != today.tm_year   ? "%Y-%m-%d"
                    : tm.tm_yday != today.tm_yday ? "%b %d %H:%M"
                                                  : "%H:%M";

  if (!strftime(out, cap, fmt, &tm) && cap) {
    out[0] = '\0';
  }
}
