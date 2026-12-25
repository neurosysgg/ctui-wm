#ifndef CTUI_WM_FILES_DIR_H
#define CTUI_WM_FILES_DIR_H

#include <limits.h>
#include <stddef.h>
#include <sys/types.h>
#include <time.h>

/* ctui-files' directory: every entry read once (lstat, then stat through
 * a link), and the view over them the table shows -- the filter, dotfiles
 * or not, sorted with directories first. Changing the view doesn't read
 * the directory again. */

typedef struct {
  char *name;
  int is_dir; /* a directory, or a link to one */
  int is_link;
  int broken; /* a link to nothing */
  int exec;   /* a regular file someone may run */
  int marked; /* picked for an operation (the app's; kept by name over a
               * reload through ctui_wm_files_marks_carry()) */
  long long size;
  time_t mtime;
  long mtime_nsec; /* the nanoseconds past mtime */
  mode_t mode;
  /* a search result's extra columns (its fields as texts, \x1f between),
   * owned like name; NULL: none */
  char *cols;
} CTUI_WM_FILE;

enum {
  CTUI_WM_FILES_BY_NAME,
  CTUI_WM_FILES_BY_SIZE,
  CTUI_WM_FILES_BY_TIME,
  CTUI_WM_FILES_BY_FOLDER, /* a search's results: by folder, then name */
  CTUI_WM_FILES_BY_COLUMN  /* by cols' sort_column-th text (naturally) */
};

typedef struct {
  char path[PATH_MAX]; /* absolute, no "." / ".." / trailing '/' */
  CTUI_WM_FILE *all;
  int all_count, all_cap;
  /* a search's results (search.h): the entries are named by their path
   * from path ("a/b.flac"); by name is by the last part, folders aren't
   * first */
  int results;
  int *shown; /* indexes into all: what the view shows, in order */
  int shown_count;
  int hidden; /* dotfiles too */
  int sort;   /* CTUI_WM_FILES_BY_* */
  int desc;
  int sort_column; /* CTUI_WM_FILES_BY_COLUMN's */
  /* a query over the entries (fields.h: "size>10M", "ext:flac,mp3",
   * plain words in the name); one that doesn't parse is a
   * case-insensitive substring of the name */
  char filter[256];
  int error; /* errno of the last load, else 0 */
  /* optional: which files (never folders) the view shows, e.g. a file
   * chooser's filter */
  int (*keep)(const CTUI_WM_FILE *file, void *ctx);
  void *keep_ctx;
  /* optional: the filter's fields beyond fields.h's (meta's, read from
   * the files below path) */
  struct CTUI_WM_FILES_FIELDS *fields;
} CTUI_WM_FILES_DIR;

/* reads path (made absolute and tidied) into `files_dir`, keeping
 * `files_dir`'s view settings; 0, or -1 with files_dir->error set
 * (`files_dir` then holds nothing, path kept) */
int ctui_wm_files_load(CTUI_WM_FILES_DIR *files_dir, const char *path);

/* name (in the folder dirfd) into *file, the way a listing reads it: lstat,
 * then stat through a link (broken when that fails); file->name left NULL.
 * 0, or -1 when it's gone */
int ctui_wm_files_stat_at(int dirfd, const char *name, CTUI_WM_FILE *file);

/* `file` appended to d's entries (its name copied; shown grows with them):
 * the view needs a ctui_wm_files_view() after. 0, or -1 (no memory) */
int ctui_wm_files_add(CTUI_WM_FILES_DIR *dir, const CTUI_WM_FILE *file);

/* recomputes shown from all and the view settings */
void ctui_wm_files_view(CTUI_WM_FILES_DIR *dir);

void ctui_wm_files_free(CTUI_WM_FILES_DIR *dir);

/* the entry at view row i */
static inline CTUI_WM_FILE *ctui_wm_files_at(const CTUI_WM_FILES_DIR *d,
                                             int i) {
  return &d->all[d->shown[i]];
}

/* marks old's marked names in `dir` (`dir`: the same directory read again);
 * returns how many it found */
int ctui_wm_files_marks_carry(CTUI_WM_FILES_DIR *dir,
                              const CTUI_WM_FILES_DIR *old);

/* how many entries the view shows marked */
int ctui_wm_files_marked(const CTUI_WM_FILES_DIR *dir);

/* the view row showing name, or -1 */
int ctui_wm_files_find(const CTUI_WM_FILES_DIR *dir, const char *name);

/* d's path joined with name into out; 0, or -1 if it doesn't fit */
int ctui_wm_files_join(const CTUI_WM_FILES_DIR *dir, const char *name,
                       char *out, size_t cap);

/* path tidied: absolute (from the cwd), "." and ".." resolved by name
 * (not through links, like a shell's cd), no doubled or trailing '/'.
 * 0, or -1 if it doesn't fit */
int ctui_wm_files_tidy(const char *path, char *out, size_t cap);

/* "12 B", "4.2 K", "1.5 G" */
void ctui_wm_files_size(long long size, char *out, size_t cap);

/* "18:40" today, "Sep 24 18:40" this year, "2025-12-01" before */
void ctui_wm_files_time(time_t when, time_t now, char *out, size_t cap);

/* natural, case-insensitive name order ("a2" before "a10", "B" after "a") */
int ctui_wm_files_natcmp(const char *a, const char *b);

#endif
