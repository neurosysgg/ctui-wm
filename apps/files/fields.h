#ifndef CTUI_WM_FILES_FIELDS_H
#define CTUI_WM_FILES_FIELDS_H

#include "dir.h"

#include "query/query.h"

#include <stddef.h>

/* What a query (ctui's query/query.h) can ask of a file: its name and
 * type, size, date and flags. ctrl+f's folder filter matches the loaded
 * folder's entries against them; the search (notes/files-search.md f1)
 * walks with the same fields. The kinds' fields (audio tags, a photo's
 * camera) come later, from plugins/meta. */

enum {
  CTUI_WM_FILES_F_NAME,
  CTUI_WM_FILES_F_EXT,  /* the suffix after the last '.', none for a dir */
  CTUI_WM_FILES_F_TYPE, /* its categories: "audio", "code text", "dir" */
  CTUI_WM_FILES_F_MIME, /* by name (globs2), "inode/directory" */
  CTUI_WM_FILES_F_SIZE,
  CTUI_WM_FILES_F_MODIFIED,
  CTUI_WM_FILES_F_AGE,
  CTUI_WM_FILES_F_DIR,
  CTUI_WM_FILES_F_LINK,
  CTUI_WM_FILES_F_EXEC,
  CTUI_WM_FILES_F_BROKEN,
  CTUI_WM_FILES_F_EMPTY, /* a file of 0 bytes */
  CTUI_WM_FILES_F_HIDDEN,
  /* where it is: a search's entries are named by their path from where
   * it started ("a/b.flac"), a folder's by their own name */
  CTUI_WM_FILES_F_PATH,  /* the entry's name as it stands: "a/b.flac" */
  CTUI_WM_FILES_F_IN,    /* the folder part: "a" ("" in the start folder) */
  CTUI_WM_FILES_F_DEPTH, /* 1 in the start folder itself */
  CTUI_WM_FILES_F_COUNT
};

/* records CTUI_WM_FILE: name, ext, type, hidden are the last part of
 * its name */
extern const CTUI_QUERY_SCHEMA ctui_wm_files_schema;

/* field i's line of help (what --fields prints) */
const char *ctui_wm_files_field_help(int field);

/* a type's categories, space-separated, into out: audio image video text
 * code doc archive dir (code is text too); "" for none */
void ctui_wm_files_categories(const char *mime, char *out, size_t cap);

/* filter as a query over d's entries (CTUI_WM_FILE records): 0, or -1
 * with the error in err (filter is then plain text: a name substring) */
int ctui_wm_files_filter_compile(const char *filter, CTUI_QUERY **out,
                                 char *err, size_t cap);

#endif
