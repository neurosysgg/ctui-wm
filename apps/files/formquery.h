#ifndef CTUI_WM_FILES_FORMQUERY_H
#define CTUI_WM_FILES_FORMQUERY_H

#include "query/query.h"

#include <stddef.h>

/* The search's form (`F`, notes/files-search.md f5): what its rows hold
 * and the query text they make. The form writes the query, so what it
 * builds is the same text `/` takes, seen and edited there. */

enum {
  CTUI_WM_FILES_FORM_TYPE,
  CTUI_WM_FILES_FORM_SIZE,
  CTUI_WM_FILES_FORM_MODIFIED
};

/* a kind's own fields (a song's artist, a photo's camera), its likeliest
 * first and, with `more`, the rest after them: at most this many rows */
#define CTUI_WM_FILES_FORM_KIND_MAX 18

typedef struct {
  char name[256]; /* words in the name */
  int type;       /* the CTUI_WM_FILES_FORM_TYPE option, 0 = any */
  int size;       /* ..._SIZE's, 0 = any */
  int modified;   /* ..._MODIFIED's, 0 = any */
  int more;       /* the type's other fields too */
  /* the type's fields' values, in ctui_wm_files_form_kind_fields' order:
   * "boards", ">1999", "1M..5M" (a value starting with < > = or : is
   * taken with its operator, as typed); a flag's "yes" or "no" */
  char kind[CTUI_WM_FILES_FORM_KIND_MAX][128];
  char also[1024]; /* more query, as typed */
} CTUI_WM_FILES_FORM;

/* the choices of a CTUI_WM_FILES_FORM_* row: their labels, *count of them */
const char *const *ctui_wm_files_form_options(int which, int *count);

/* type's own fields that schema has (meta's: none without the plugin),
 * their names into out: how many. more: its other fields after them */
int ctui_wm_files_form_kind_fields(int type, int more,
                                   const CTUI_QUERY_SCHEMA *schema,
                                   const char **out, int max);
/* how many of type's fields `more` adds (0: no "More fields" to show) */
int ctui_wm_files_form_more_count(int type, const CTUI_QUERY_SCHEMA *schema);

/* `form` as query text into out ("" for an empty form): 0, or -1 when it
 * doesn't fit. schema: the fields kind's values are read against (their
 * names from ctui_wm_files_form_kind_fields) */
int ctui_wm_files_form_query(const CTUI_WM_FILES_FORM *form,
                             const CTUI_QUERY_SCHEMA *schema, char *out,
                             size_t cap);

#endif
