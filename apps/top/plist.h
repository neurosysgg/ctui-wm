#ifndef CTUI_WM_TOP_PLIST_H
#define CTUI_WM_TOP_PLIST_H

#include "sys/collect.h"

#include <stddef.h>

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
  CTUI_WM_TOP_SORT_GPU, /* its VRAM, then whether it's on a GPU at all */
  CTUI_WM_TOP_SORTS,
};

/* a uid's name (the caller's cache) */
typedef const char *(*CTUI_WM_TOP_USER_FN)(unsigned uid, void *ctx);

/* a row's place in the tree */
typedef struct {
  int depth;               /* 0 = a root */
  unsigned long long last; /* bit d: its line's process at depth d is
                            * its parent's last child (the guides) */
  unsigned char kids;      /* has children shown */
  unsigned char folded;    /* they're folded away */
  unsigned char match;     /* passes the filter (else only above a match) */
  double cpu;              /* itself, or its branch summed when folded */
  unsigned long long rss;
} CTUI_WM_TOP_TREEROW;

/* a folded branch, by its process */
typedef struct {
  int pid;
  unsigned long long start;
} CTUI_WM_TOP_FOLD;

typedef struct {
  int *rows; /* indexes into CTUI_WM_TOP.procs */
  int count, cap;
  int tree;                  /* children under their parents */
  CTUI_WM_TOP_TREEROW *info; /* the tree's: one per row */
  CTUI_WM_TOP_FOLD *folds;
  int nfolds, cap_folds;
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
void ctui_wm_top_plist_init(CTUI_WM_TOP_PLIST *list, unsigned uid,
                            CTUI_WM_TOP_USER_FN user, void *ctx);
void ctui_wm_top_plist_free(CTUI_WM_TOP_PLIST *list);
/* the rows again from t's processes; the cursor found on its pid (gone:
 * the row it was on, now someone else's) */
void ctui_wm_top_plist_build(CTUI_WM_TOP_PLIST *list,
                             const CTUI_WM_TOP *top_state);
/* the cursor onto row (clamped) and its process */
void ctui_wm_top_plist_select(CTUI_WM_TOP_PLIST *list,
                              const CTUI_WM_TOP *top_state, int row);
/* the process under the cursor, or NULL */
const CTUI_WM_TOP_PROC *ctui_wm_top_plist_cursor(const CTUI_WM_TOP_PLIST *list,
                                                 const CTUI_WM_TOP *top_state);
/* whether `proc` passes the filter */
int ctui_wm_top_plist_match(const CTUI_WM_TOP_PLIST *list,
                            const CTUI_WM_TOP_PROC *proc);
/* the tree's guides and fold mark before row's command ("│ ├─▾ "),
 * into out; "" outside the tree */
void ctui_wm_top_plist_guides(const CTUI_WM_TOP_PLIST *list, int row, char *out,
                              size_t cap);
/* folds (1) or unfolds (0) row's branch; 0 if it has none to change */
int ctui_wm_top_plist_fold(CTUI_WM_TOP_PLIST *list,
                           const CTUI_WM_TOP *top_state, int row, int fold);
/* row's parent's row, or -1 (a root, or outside the tree) */
int ctui_wm_top_plist_parent(const CTUI_WM_TOP_PLIST *list, int row);
/* a column's sort key's name ("cpu"), and back (-1 unknown) */
const char *ctui_wm_top_sort_name(int sort);
int ctui_wm_top_sort_parse(const char *name);

#endif
