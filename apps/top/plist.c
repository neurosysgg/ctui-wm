/* ctui-top's process table as rows: filter, sort, the cursor on its pid. */
#define _GNU_SOURCE
#include "plist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const SORT_NAMES[CTUI_WM_TOP_SORTS] = {
    "pid", "user", "cpu", "mem", "threads", "io", "name", "gpu"};

const char *ctui_wm_top_sort_name(int sort) {
  return sort >= 0 && sort < CTUI_WM_TOP_SORTS ? SORT_NAMES[sort] : "";
}

int ctui_wm_top_sort_parse(const char *name) {
  for (int i = 0; name && i < CTUI_WM_TOP_SORTS; i++) {
    if (!strcmp(name, SORT_NAMES[i])) {
      return i;
    }
  }

  return -1;
}

void ctui_wm_top_plist_init(CTUI_WM_TOP_PLIST *list, unsigned uid,
                            CTUI_WM_TOP_USER_FN user, void *ctx) {
  memset(list, 0, sizeof *list);
  list->sort = CTUI_WM_TOP_SORT_CPU;
  list->desc = 1;
  list->uid = uid;
  list->user = user;
  list->user_ctx = ctx;
}

void ctui_wm_top_plist_free(CTUI_WM_TOP_PLIST *list) {
  free(list->rows);
  free(list->info);
  free(list->folds);
  list->rows = NULL;
  list->info = NULL;
  list->folds = NULL;
  list->count = list->cap = list->nfolds = list->cap_folds = 0;
}

int ctui_wm_top_plist_match(const CTUI_WM_TOP_PLIST *list,
                            const CTUI_WM_TOP_PROC *proc) {
  if (list->own_only && proc->uid != list->uid) {
    return 0;
  }

  const char *filter = list->filter;
  if (!filter[0]) {
    return 1;
  }

  char *end;
  long pid = strtol(filter, &end, 10);

  if (!*end && pid > 0) {
    return proc->pid == pid;
  }

  return strcasestr(proc->comm, filter) ||
         (proc->cmdline && strcasestr(proc->cmdline, filter));
}

static double io_rate(const CTUI_WM_TOP_PROC *proc) {
  return proc->io_read_rate < 0 ? -1 : proc->io_read_rate + proc->io_write_rate;
}

/* qsort_r's context: the list being sorted, the processes it's of */
typedef struct {
  const CTUI_WM_TOP_PLIST *pl;
  const CTUI_WM_TOP *t;
} SORTING;

static int cmp_d(double a, double b) { return (a > b) - (a < b); }

static int compare(const void *x, const void *y, void *ctx) {
  const SORTING *sorting = ctx;
  const CTUI_WM_TOP_PROC *a = &sorting->t->procs[*(const int *)x];
  const CTUI_WM_TOP_PROC *b = &sorting->t->procs[*(const int *)y];
  const CTUI_WM_TOP_PLIST *list = sorting->pl;
  int order = 0;

  switch (list->sort) {
  case CTUI_WM_TOP_SORT_USER:
    if (list->user) {
      const char *a_user = list->user(a->uid, list->user_ctx);
      const char *b_user = list->user(b->uid, list->user_ctx);

      order = strcmp(a_user ? a_user : "", b_user ? b_user : "");
    }

    else {
      order = (a->uid > b->uid) - (a->uid < b->uid);
    }

    break;
  case CTUI_WM_TOP_SORT_CPU:
    order = cmp_d(a->cpu, b->cpu);
    break;
  case CTUI_WM_TOP_SORT_MEM:
    order = (a->rss > b->rss) - (a->rss < b->rss);
    break;
  case CTUI_WM_TOP_SORT_THREADS:
    order = (a->threads > b->threads) - (a->threads < b->threads);
    break;
  case CTUI_WM_TOP_SORT_IO:
    order = cmp_d(io_rate(a), io_rate(b));
    break;
  case CTUI_WM_TOP_SORT_NAME:
    order = strcasecmp(a->comm, b->comm);
    break;
  case CTUI_WM_TOP_SORT_GPU:
    order = (a->gpu_mem > b->gpu_mem) - (a->gpu_mem < b->gpu_mem);
    if (!order) {
      order = a->on_gpu - b->on_gpu;
    }

    break;
  default:
    break;
  }

  if (list->desc) {
    order = -order;
  }

  /* ties by pid, always rising: rows don't swap places between ticks */
  return order ? order : (a->pid > b->pid) - (a->pid < b->pid);
}

static int folded(const CTUI_WM_TOP_PLIST *list, const CTUI_WM_TOP_PROC *proc) {
  for (int i = 0; i < list->nfolds; i++) {
    if (list->folds[i].pid == proc->pid &&
        list->folds[i].start == proc->start) {
      return 1;
    }
  }

  return 0;
}

/* the folds of processes still there */
static void prune_folds(CTUI_WM_TOP_PLIST *list, const CTUI_WM_TOP *top_state) {
  int count = 0;
  for (int i = 0; i < list->nfolds; i++) {
    const CTUI_WM_TOP_PROC *proc =
        ctui_wm_top_proc(top_state, list->folds[i].pid);
    if (proc && proc->start == list->folds[i].start) {
      list->folds[count++] = list->folds[i];
    }
  }

  list->nfolds = count;
}

/* the subtree of i summed into *cpu / *rss (its kept processes) */
static void branch_sum(const CTUI_WM_TOP *top_state, const int *first,
                       const int *next, int i, double *cpu,
                       unsigned long long *rss, int depth) {
  const CTUI_WM_TOP_PROC *proc = &top_state->procs[i];
  *cpu += proc->cpu > 0 ? proc->cpu : 0;
  *rss += proc->rss;

  for (int c = first[i]; c >= 0 && depth < 64; c = next[c]) {
    branch_sum(top_state, first, next, c, cpu, rss, depth + 1);
  }
}

/* children under their parents, siblings in the sort's order, depth
 * first; a match's branch above it is kept (dim) */
static void build_tree(CTUI_WM_TOP_PLIST *list, const CTUI_WM_TOP *top_state) {
  int total = top_state->nprocs;
  int *par = malloc((size_t)total * sizeof *par);
  int *first = malloc((size_t)total * sizeof *first);
  int *next = malloc((size_t)total * sizeof *next);
  int *tail = malloc((size_t)total * sizeof *tail);
  int *order = malloc((size_t)total * sizeof *order);
  int *stack = malloc((size_t)total * sizeof *stack);
  unsigned char *keep = calloc((size_t)total, 1);
  unsigned char *match = calloc((size_t)total, 1);

  if (!par || !first || !next || !tail || !order || !stack || !keep || !match) {
    goto out;
  }

  for (int i = 0; i < total; i++) {
    const CTUI_WM_TOP_PROC *top_proc =
        ctui_wm_top_proc(top_state, top_state->procs[i].ppid);
    par[i] = top_proc && top_proc != &top_state->procs[i]
                 ? (int)(top_proc - top_state->procs)
                 : -1;
    first[i] = next[i] = tail[i] = -1;
  }

  for (int i = 0; i < total; i++) {
    if (!ctui_wm_top_plist_match(list, &top_state->procs[i])) {
      continue;
    }

    match[i] = 1;
    for (int ancestor = i, depth = 0;
         ancestor >= 0 && !keep[ancestor] && depth < 64;
         ancestor = par[ancestor], depth++) {
      keep[ancestor] = 1;
    }
  }

  int kept = 0;
  int roots = -1;
  int roots_tail = -1;

  for (int i = 0; i < total; i++) {
    if (keep[i]) {
      order[kept++] = i;
    }
  }

  SORTING sorting = {list, top_state};
  qsort_r(order, (size_t)kept, sizeof *order, compare, &sorting);

  /* in the sort's order: each onto its parent's list (roots their own) */
  for (int k = 0; k < kept; k++) {
    int i = order[k];
    int parent = par[i] >= 0 && keep[par[i]] ? par[i] : -1;
    int *head = parent >= 0 ? &first[parent] : &roots;
    int *end = parent >= 0 ? &tail[parent] : &roots_tail;

    if (*end >= 0) {
      next[*end] = i;
    }

    else {
      *head = i;
    }

    *end = i;
  }

  /* depth first, a stack of the next sibling to visit at each depth */
  int stack_len = 0;
  int depth = 0;
  unsigned long long last = 0;

  if (roots >= 0) {
    stack[stack_len++] = roots;
  }

  while (stack_len > 0) {
    int i = stack[stack_len - 1];
    if (i < 0) {
      stack_len--; /* this level is done */
      continue;
    }

    depth = stack_len - 1;
    stack[stack_len - 1] = next[i];

    if (next[i] < 0) {
      last |= 1ull << (depth < 63 ? depth : 63);
    }

    else {
      last &= ~(1ull << (depth < 63 ? depth : 63));
    }

    const CTUI_WM_TOP_PROC *proc = &top_state->procs[i];
    CTUI_WM_TOP_TREEROW *row = &list->info[list->count];

    list->rows[list->count++] = i;
    *row = (CTUI_WM_TOP_TREEROW){.depth = depth,
                                 .last = last,
                                 .kids = first[i] >= 0,
                                 .folded = first[i] >= 0 && folded(list, proc),
                                 .match = match[i],
                                 .cpu = proc->cpu,
                                 .rss = proc->rss};

    if (row->folded) {
      row->cpu = 0;
      row->rss = 0;
      branch_sum(top_state, first, next, i, &row->cpu, &row->rss, 0);
    }

    else if (first[i] >= 0 && stack_len < total) {
      stack[stack_len++] = first[i];
    }
  }

out:
  free(par);
  free(first);
  free(next);
  free(tail);
  free(order);
  free(stack);
  free(keep);
  free(match);
}

void ctui_wm_top_plist_build(CTUI_WM_TOP_PLIST *list,
                             const CTUI_WM_TOP *top_state) {
  if (list->cap < top_state->nprocs) {
    int *grown = realloc(list->rows, (size_t)top_state->nprocs * sizeof *grown);
    CTUI_WM_TOP_TREEROW *row =
        grown ? realloc(list->info, (size_t)top_state->nprocs * sizeof *row)
              : NULL;

    if (grown) {
      list->rows = grown;
    }

    if (!row) {
      return;
    }

    list->info = row;
    list->cap = top_state->nprocs;
  }

  list->count = 0;
  if (list->tree) {
    prune_folds(list, top_state);
    build_tree(list, top_state);
  }

  else {
    for (int i = 0; i < top_state->nprocs; i++) {
      if (ctui_wm_top_plist_match(list, &top_state->procs[i])) {
        list->rows[list->count++] = i;
      }
    }

    SORTING sorting = {list, top_state};
    qsort_r(list->rows, (size_t)list->count, sizeof *list->rows, compare,
            &sorting);
  }

  for (int r = 0; list->cursor_pid && r < list->count; r++) {
    if (top_state->procs[list->rows[r]].pid == list->cursor_pid) {
      list->selected = r;
      return;
    }
  }

  /* its process is gone (or none yet): the row it was on */
  ctui_wm_top_plist_select(list, top_state, list->selected);
}

void ctui_wm_top_plist_guides(const CTUI_WM_TOP_PLIST *list, int row, char *out,
                              size_t cap) {
  size_t off = 0;
  out[0] = '\0';

  if (!list->tree || row < 0 || row >= list->count || cap < 8) {
    return;
  }

  const CTUI_WM_TOP_TREEROW *treerow = &list->info[row];
  for (int depth = 1; depth < treerow->depth && off + 8 < cap; depth++) {
    int is_last = (treerow->last >> (depth < 63 ? depth : 63)) & 1;
    off += (size_t)snprintf(out + off, cap - off, "%s",
                            is_last ? "  " : "\xe2\x94\x82 ");
  }

  if (treerow->depth > 0 && off + 8 < cap) {
    int is_last =
        (treerow->last >> (treerow->depth < 63 ? treerow->depth : 63)) & 1;
    off += (size_t)snprintf(out + off, cap - off, "%s",
                            is_last ? "\xe2\x94\x94\xe2\x94\x80"   /* └─ */
                                    : "\xe2\x94\x9c\xe2\x94\x80"); /* ├─ */
  }

  if (off + 8 < cap) {
    snprintf(out + off, cap - off, "%s",
             treerow->kids
                 ? (treerow->folded ? "\xe2\x96\xb8 " : "\xe2\x96\xbe ")
             : treerow->depth ? "\xe2\x94\x80 "
                              : "");
  }
}

int ctui_wm_top_plist_fold(CTUI_WM_TOP_PLIST *list,
                           const CTUI_WM_TOP *top_state, int row, int fold) {
  if (!list->tree || row < 0 || row >= list->count || !list->info[row].kids ||
      list->info[row].folded == !!fold) {
    return 0;
  }

  const CTUI_WM_TOP_PROC *proc = &top_state->procs[list->rows[row]];
  if (fold) {
    if (list->nfolds == list->cap_folds) {
      int cap = list->cap_folds ? list->cap_folds * 2 : 16;
      CTUI_WM_TOP_FOLD *top_fold =
          realloc(list->folds, (size_t)cap * sizeof *top_fold);

      if (!top_fold) {
        return 0;
      }

      list->folds = top_fold;
      list->cap_folds = cap;
    }

    list->folds[list->nfolds++] = (CTUI_WM_TOP_FOLD){proc->pid, proc->start};
  }

  else {
    for (int i = 0; i < list->nfolds; i++) {
      if (list->folds[i].pid == proc->pid &&
          list->folds[i].start == proc->start) {
        list->folds[i] = list->folds[--list->nfolds];
        break;
      }
    }
  }

  ctui_wm_top_plist_build(list, top_state);
  return 1;
}

int ctui_wm_top_plist_parent(const CTUI_WM_TOP_PLIST *list, int row) {
  if (!list->tree || row <= 0 || row >= list->count) {
    return -1;
  }

  int depth = list->info[row].depth;
  for (int r = row - 1; r >= 0; r--) {
    if (list->info[r].depth < depth) {
      return r;
    }
  }

  return -1;
}

void ctui_wm_top_plist_select(CTUI_WM_TOP_PLIST *list,
                              const CTUI_WM_TOP *top_state, int row) {
  if (row >= list->count) {
    row = list->count - 1;
  }

  if (row < 0) {
    row = 0;
  }

  list->selected = row;
  list->cursor_pid =
      row < list->count ? top_state->procs[list->rows[row]].pid : 0;
}

const CTUI_WM_TOP_PROC *ctui_wm_top_plist_cursor(const CTUI_WM_TOP_PLIST *list,
                                                 const CTUI_WM_TOP *top_state) {
  return list->selected >= 0 && list->selected < list->count
             ? &top_state->procs[list->rows[list->selected]]
             : NULL;
}
