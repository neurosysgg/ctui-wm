#ifndef CTUI_WM_FILES_SEARCH_H
#define CTUI_WM_FILES_SEARCH_H

#include "dir.h"

#include "query/query.h"

#include <stdio.h>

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
  /* each match (f->name its path from the start: "a/b.flac"; valid during
   * the call); nonzero stops the walk */
  int (*found)(void *ud, const CTUI_WM_FILE *f);
  /* now and then (every 64 folders, or progress_ms), and at the end */
  void (*progress)(void *ud, const CTUI_WM_FILES_WALK_STATS *st);
  int progress_ms; /* 0: by folders only */
  void *ud;
} CTUI_WM_FILES_WALK;

/* walks below root, q (NULL: everything) over fields.h's schema; *st
 * counted. 0 done, 1 stopped by found(), -1 root unreadable (errno) */
int ctui_wm_files_walk(const char *root, const CTUI_QUERY *q,
                       const CTUI_WM_FILES_WALK *w,
                       CTUI_WM_FILES_WALK_STATS *st);

/* `ctui-files --search [OPTIONS] QUERY [DIR...]` (argv[0] is "--search"),
 * written to out, messages to err: its exit status (grep's: 0 found, 1
 * nothing, 2 an error). `--help` for the options. */
int ctui_wm_files_search_main(int argc, char **argv, FILE *out, FILE *err);

/* the results pane's child: `self --search --format=json --progress
 * --limit=N [--hidden] -- QUERY ROOT` into argv (at least 10 slots; the
 * strings point at the arguments and limit_buf) */
void ctui_wm_files_search_argv(const char *self, const char *query,
                               const char *root, int hidden, long long limit,
                               char *limit_buf, size_t cap, const char **argv);

/* one of the child's lines: 1 a result (*f filled, f->name = name: its
 * path from root, cap bytes), 2 a progress line (*st filled), 0 neither
 * (bad, or outside root) */
int ctui_wm_files_search_line(const char *line, const char *root,
                              CTUI_WM_FILE *f, char *name, size_t cap,
                              CTUI_WM_FILES_WALK_STATS *st);

/* `ctui-files --fields`: the queryable fields, a line each (name, kind,
 * help) */
int ctui_wm_files_fields_main(FILE *out);

#endif
