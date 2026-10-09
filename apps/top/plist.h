#ifndef CTUI_WM_TOP_PLIST_H
#define CTUI_WM_TOP_PLIST_H

#include "collect.h"

/* ctui-top's process table as rows: the processes a filter and "own
 * only" let through, sorted, with the cursor on a process rather than a
 * row -- the list reorders every tick, the cursor stays on its pid. */

enum {
  CTUI_WM_TOP_SORT_PID,
  CTUI_WM_TOP_SORT_USER,
  CTUI_WM_TOP_SORT_CPU,
  CTUI_WM_TOP_SORT_MEM,
  CTUI_WM_TOP_SORT_THREADS,
  CTUI_WM_TOP_SORT_IO,
  CTUI_WM_TOP_SORT_NAME,
  CTUI_WM_TOP_SORTS,
};

/* a uid's name (the caller's cache) */
typedef const char *(*CTUI_WM_TOP_USER_FN)(unsigned uid, void *ctx);

typedef struct {
  int *rows; /* indexes into CTUI_WM_TOP.procs */
  int count, cap;
  int sort, desc;
  char filter[128]; /* in the name or the command, any case; or a pid */
  int own_only;
  unsigned uid;   /* own_only's */
  int cursor_pid; /* the process the cursor is on, 0 = none yet */
  int selected;   /* its row; where it was when it's gone */
  CTUI_WM_TOP_USER_FN user;
  void *user_ctx;
} CTUI_WM_TOP_PLIST;

/* sorted by CPU, the busiest first */
void ctui_wm_top_plist_init(CTUI_WM_TOP_PLIST *pl, unsigned uid,
                            CTUI_WM_TOP_USER_FN user, void *ctx);
void ctui_wm_top_plist_free(CTUI_WM_TOP_PLIST *pl);
/* the rows again from t's processes; the cursor found on its pid (gone:
 * the row it was on, now someone else's) */
void ctui_wm_top_plist_build(CTUI_WM_TOP_PLIST *pl, const CTUI_WM_TOP *t);
/* the cursor onto row (clamped) and its process */
void ctui_wm_top_plist_select(CTUI_WM_TOP_PLIST *pl, const CTUI_WM_TOP *t,
                              int row);
/* the process under the cursor, or NULL */
const CTUI_WM_TOP_PROC *ctui_wm_top_plist_cursor(const CTUI_WM_TOP_PLIST *pl,
                                                 const CTUI_WM_TOP *t);
/* whether p passes the filter */
int ctui_wm_top_plist_match(const CTUI_WM_TOP_PLIST *pl,
                            const CTUI_WM_TOP_PROC *p);
/* a column's sort key's name ("cpu"), and back (-1 unknown) */
const char *ctui_wm_top_sort_name(int sort);
int ctui_wm_top_sort_parse(const char *name);

#endif
