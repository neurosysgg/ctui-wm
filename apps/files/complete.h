#ifndef CTUI_WM_FILES_COMPLETE_H
#define CTUI_WM_FILES_COMPLETE_H

#include "query/query.h"

#include <stddef.h>

/* Field names completed in a query as it's typed (the search's `/`, the
 * filter, the form's Also): the word at the cursor against a schema's
 * names -- those starting with it first, then those holding it; after
 * "is:" the flags. Picking one writes "artist:" for a text field,
 * "bitrate" for the others (its comparison is the typist's: >900, :24),
 * "is:cover " for a flag. Nothing inside quotes, and nothing for a word
 * that already has its operator. */

#define CTUI_WM_FILES_COMPLETE_MAX 8

typedef struct {
  int fields[CTUI_WM_FILES_COMPLETE_MAX]; /* the schema's indexes */
  int n;
  size_t start, end; /* the part a pick replaces: [start, end) */
  int flags_only;    /* after "is:": the flag's name alone goes in */
} CTUI_WM_FILES_COMPLETION;

/* the candidates for text's word at cursor into `completion`: how many */
int ctui_wm_files_complete(const CTUI_QUERY_SCHEMA *schema, const char *text,
                           size_t cursor, CTUI_WM_FILES_COMPLETION *completion);

/* c's candidate i written into text (cap bytes, a string), *cursor after
 * it: 0, or -1 when it doesn't fit (text untouched) */
int ctui_wm_files_complete_apply(const CTUI_QUERY_SCHEMA *schema,
                                 const CTUI_WM_FILES_COMPLETION *completion,
                                 int i, char *text, size_t cap, size_t *cursor);

#endif
