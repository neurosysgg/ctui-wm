#ifndef CTUI_WM_FILES_SEARCH_H
#define CTUI_WM_FILES_SEARCH_H

#include "dir.h"
#include "fields.h"

#include "query/query.h"

#include <stdio.h>
#include <sys/stat.h>

/* ctui-files' search (notes/files-search.md f1): a walk below a folder,
 * each entry matched against a query over fields.h's fields. A command
 * first (`ctui-files --search`, ctui_wm_files_search_main()), which the
 * results pane runs as its child; the walk itself is here, headless.
 *
 * The walk goes breadth first (nearer results first), from the start
 * folder's descriptor (openat: no descriptors held per level), and by
 * default stays on the start's device, doesn't follow symlinked folders,
 * leaves dot-entries out, and node_modules and .git too unless the start
 * is inside one. An unreadable folder is counted, not an error. */

typedef struct {
  long long folders; /* read */
  long long found;
  long long denied; /* couldn't be read */
} CTUI_WM_FILES_WALK_STATS;

typedef struct {
  int hidden; /* dot-entries too */
  /* each match (file->name its path from the start: "a/b.flac"; valid during
   * the call); nonzero stops the walk */
  int (*found)(void *userdata, const CTUI_WM_FILE *file);
  /* now and then (every 64 folders, or progress_ms), and at the end */
  void (*progress)(void *userdata, const CTUI_WM_FILES_WALK_STATS *stats);
  int progress_ms; /* 0: by folders only */
  /* optional: each folder as it's opened, before its entries -- rel its path
   * from the start ("" the start itself), id its place in the walk (0 the
   * start; one counted for every folder queued, so an unreadable one takes an
   * id it's never called with), parent the id of the folder holding it (-1
   * for the start), `file_info` its fstat. Nonzero stops the walk */
  int (*folder)(void *userdata, const char *rel, int id, int parent,
                const struct stat *file_info);
  void *ud;
} CTUI_WM_FILES_WALK;

/* walks below root, `query` (NULL: everything) over fields.h's schema; *st
 * counted. 0 done, 1 stopped by found(), -1 root unreadable (errno) */
int ctui_wm_files_walk(const char *root, const CTUI_QUERY *query,
                       const CTUI_WM_FILES_WALK *w,
                       CTUI_WM_FILES_WALK_STATS *st);

/* `ctui-files --search [OPTIONS] QUERY [DIR...]` (argv[0] is "--search"),
 * written to out, messages to err: its exit status (grep's: 0 found, 1
 * nothing, 2 an error). `--help` for the options. */
int ctui_wm_files_search_main(int argc, char **argv, FILE *out, FILE *err);

/* the results pane's child: `self --search --format=json --progress
 * --limit=N [--hidden] [FIELDS] -- QUERY ROOT` into argv (at least 11
 * slots; the strings point at the arguments and limit_buf); fields: a
 * "--fields=a,b" or NULL */
void ctui_wm_files_search_argv(const char *self, const char *query,
                               const char *root, int hidden, long long limit,
                               const char *fields, char *limit_buf, size_t cap,
                               const char **argv);

/* the fields a results pane shows beside Name, Folder, Size, Modified for
 * `query`: the kinds' fields it names (`files_fields`'s past fields.h's),
 * each kind's companions first -- a song's field brings artist, album and
 * length, a photo's camera and taken. Indexes into `files_fields`, at most
 * max: how many */
int ctui_wm_files_search_columns(const CTUI_WM_FILES_FIELDS *files_fields,
                                 const CTUI_QUERY *query, int *out, int max);

/* a result line's values of fields (`count` indexes into `files_fields`) as
 * texts, \x1f between them, into out: a length as 3:25, a date as 2025-06-01,
 * "" for none */
void ctui_wm_files_search_cols(const char *line,
                               const CTUI_WM_FILES_FIELDS *files_fields,
                               const int *fields, int count, char *out,
                               size_t cap);

/* one of the child's lines: 1 a result (*file filled, file->name = name: its
 * path from root, cap bytes), 2 a progress line (*st filled), 0 neither
 * (bad, or outside root) */
int ctui_wm_files_search_line(const char *line, const char *root,
                              CTUI_WM_FILE *file, char *name, size_t cap,
                              CTUI_WM_FILES_WALK_STATS *st);

/* what's said where meta's fields were wanted and plugins/meta isn't
 * there (an install without it falls back to fields.h's quietly
 * otherwise) */
#define CTUI_WM_FILES_NO_META                                                  \
  "no plugins/meta: the media fields are missing (make install?)"

/* `ctui-files --fields`: the queryable fields, a line each (name, kind,
 * help); meta's too when plugins/meta is there, else CTUI_WM_FILES_NO_META
 * on err */
int ctui_wm_files_fields_main(FILE *out, FILE *err);

/* `ctui-files --meta FILE...` (argv[0] "--meta"): a JSON line per file,
 * every field plugins/meta reads (and its cover's type and size). 0 all
 * read, 1 one wasn't (no provider takes it, or unreadable), 2 no meta */
int ctui_wm_files_meta_main(int argc, char **argv, FILE *out, FILE *err);

#endif
