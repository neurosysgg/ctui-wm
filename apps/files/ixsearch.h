#ifndef CTUI_WM_FILES_IXSEARCH_H
#define CTUI_WM_FILES_IXSEARCH_H

#include "fields.h"
#include "fileindex.h"
#include "search.h"

/* A search answered from the index (notes/files-search.md f6 step 2):
 * what the walk would find below a folder the index holds, from its
 * tables -- the same entries (dot-entries only with hidden), in the same
 * order (the index is the walk's, breadth first), the same names (paths
 * from the start); then what's new since the index was built (folders'
 * mtimes checked: below), after the rest. Meta's fields come from the index's
 * columns while the file is as it was indexed, else from the file (through the
 * fields cache). Every match is stat'ed again before it's passed on: one that's
 * gone is dropped, one that changed is matched again as it is now. */

/* a sparse column of the index, loaded the first time it's asked for */
typedef struct {
  int state; /* 0 not yet, 1 loaded, -1 none */
  CTUI_WM_FILES_IX_SPARSE col;
  int *slot; /* a file's place in col, -1 none */
} CTUI_WM_FILES_IXCOL;

typedef struct {
  CTUI_WM_FILES_INDEX *ix;
  CTUI_WM_FILES_FIELDS *ff;
  /* ff's fields, their values from the index where it has them: compile
   * the query over this (the indexes are ff's) */
  CTUI_QUERY_SCHEMA schema;
  /* the record being matched and its id (-1: none, ask ff): rec as the
   * index has it, now as it's found when it matched */
  const CTUI_WM_FILE *cur;
  CTUI_WM_FILE rec, now;
  int cur_id;
  int meta; /* the index's meta columns are ff->meta's */
  /* folder d's entries outside dot-folders (meta read them when indexed) */
  unsigned char *seen;
  /* a meta field's column, loaded the first time it's asked for */
  CTUI_WM_FILES_IXCOL col[CTUI_WM_FILES_FIELDS_MAX];
  /* the attributes: tags, rating, comment (an index without them: read
   * from the files) */
  CTUI_WM_FILES_IXCOL xcol[3];
  int xattrs; /* 0 not looked at, 1 there, -1 not in this index */
  CTUI_WM_FILES_XATTRS attr; /* the record's, as last asked */
  /* what ctui-files set since the rebuild (the change file's file lines):
   * ids ascending, their attributes (-1 state: none resolved yet) */
  int nover, over_state;
  int *over_id;
  const CTUI_WM_FILES_XATTRS **over_x;
  /* a start with fewer entries below it is walked: reading the index's
   * names costs more than walking that few (init: CTUI_WM_FILES_IX_SHARE) */
  long long min_entries;
  /* the fields cache opened when a file must be read after all */
  int want_cache;
  long long from_index, read; /* meta values answered each way */
  /* the folders below the start checked against the index after its
   * answer (init: 1): one changed since is read again, what's new in it
   * matched and passed on (a new folder gone into), and noted in the
   * change file -- unless it's noted there at its mtime already: then
   * the note says what's new */
  int fresh;
  long long changed;    /* folders read again (and noted) */
  long long from_notes; /* folders answered from the change file */
  int *first, *ids;     /* the files by folder, built for the first changed */
  CTUI_WM_FILES_IX_CHANGES *changes;
} CTUI_WM_FILES_IXSEARCH;

/* a walk costs ~1.8 us an entry, reading the index's names ~50 ns one of
 * its own: below a 32nd of the index a walk is quicker (measured,
 * notes/files-search.md "Step 2 built") */
#define CTUI_WM_FILES_IX_SHARE 32
/* and below this many anyway: opening the index and finding the start in
 * its folders takes ~5 ms, a walk of ~2700 entries */
#define CTUI_WM_FILES_IX_FLOOR 2048

/* x over `index` (its folders read) and `files_fields` (meta set before, if
 * wanted): 0, or -1 (no memory, or the index is broken) */
int ctui_wm_files_ixsearch_init(CTUI_WM_FILES_IXSEARCH *x,
                                CTUI_WM_FILES_INDEX *index,
                                CTUI_WM_FILES_FIELDS *files_fields, int cache);
void ctui_wm_files_ixsearch_fini(CTUI_WM_FILES_IXSEARCH *x);

/* the walk's work below dir from the index, `query` compiled over x->schema:
 * found() and progress() as ctui_wm_files_walk calls them. 0 done, 1
 * stopped by found(), -1 the index doesn't hold dir, or too little below
 * it (walk it) */
int ctui_wm_files_ixsearch_run(CTUI_WM_FILES_IXSEARCH *x, const char *dir,
                               const CTUI_QUERY *query,
                               const CTUI_WM_FILES_WALK *w,
                               CTUI_WM_FILES_WALK_STATS *st);

#endif
