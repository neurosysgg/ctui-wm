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

void ctui_wm_top_plist_init(CTUI_WM_TOP_PLIST *pl, unsigned uid,
                            CTUI_WM_TOP_USER_FN user, void *ctx) {
  memset(pl, 0, sizeof *pl);
  pl->sort = CTUI_WM_TOP_SORT_CPU;
  pl->desc = 1;
  pl->uid = uid;
  pl->user = user;
  pl->user_ctx = ctx;
}

void ctui_wm_top_plist_free(CTUI_WM_TOP_PLIST *pl) {
  free(pl->rows);
  free(pl->info);
  free(pl->folds);
  pl->rows = NULL;
  pl->info = NULL;
  pl->folds = NULL;
  pl->count = pl->cap = pl->nfolds = pl->cap_folds = 0;
}

int ctui_wm_top_plist_match(const CTUI_WM_TOP_PLIST *pl,
                            const CTUI_WM_TOP_PROC *p) {
  if (pl->own_only && p->uid != pl->uid) {
    return 0;
  }
  const char *f = pl->filter;
  if (!f[0]) {
    return 1;
  }
  char *end;
  long pid = strtol(f, &end, 10);
  if (!*end && pid > 0) {
    return p->pid == pid;
  }
  return strcasestr(p->comm, f) || (p->cmdline && strcasestr(p->cmdline, f));
}

static double io_rate(const CTUI_WM_TOP_PROC *p) {
  return p->io_read_rate < 0 ? -1 : p->io_read_rate + p->io_write_rate;
}

/* qsort_r's context: the list being sorted, the processes it's of */
typedef struct {
  const CTUI_WM_TOP_PLIST *pl;
  const CTUI_WM_TOP *t;
} SORTING;

static int cmp_d(double a, double b) { return (a > b) - (a < b); }

static int compare(const void *x, const void *y, void *ctx) {
  const SORTING *s = ctx;
  const CTUI_WM_TOP_PROC *a = &s->t->procs[*(const int *)x];
  const CTUI_WM_TOP_PROC *b = &s->t->procs[*(const int *)y];
  const CTUI_WM_TOP_PLIST *pl = s->pl;
  int c = 0;
  switch (pl->sort) {
  case CTUI_WM_TOP_SORT_USER:
    if (pl->user) {
      const char *ua = pl->user(a->uid, pl->user_ctx);
      const char *ub = pl->user(b->uid, pl->user_ctx);
      c = strcmp(ua ? ua : "", ub ? ub : "");
    } else {
      c = (a->uid > b->uid) - (a->uid < b->uid);
    }
    break;
  case CTUI_WM_TOP_SORT_CPU:
    c = cmp_d(a->cpu, b->cpu);
    break;
  case CTUI_WM_TOP_SORT_MEM:
    c = (a->rss > b->rss) - (a->rss < b->rss);
    break;
  case CTUI_WM_TOP_SORT_THREADS:
    c = (a->threads > b->threads) - (a->threads < b->threads);
    break;
  case CTUI_WM_TOP_SORT_IO:
    c = cmp_d(io_rate(a), io_rate(b));
    break;
  case CTUI_WM_TOP_SORT_NAME:
    c = strcasecmp(a->comm, b->comm);
    break;
  case CTUI_WM_TOP_SORT_GPU:
    c = (a->gpu_mem > b->gpu_mem) - (a->gpu_mem < b->gpu_mem);
    if (!c) {
      c = a->on_gpu - b->on_gpu;
    }
    break;
  default:
    break;
  }
  if (pl->desc) {
    c = -c;
  }
  /* ties by pid, always rising: rows don't swap places between ticks */
  return c ? c : (a->pid > b->pid) - (a->pid < b->pid);
}

static int folded(const CTUI_WM_TOP_PLIST *pl, const CTUI_WM_TOP_PROC *p) {
  for (int i = 0; i < pl->nfolds; i++) {
    if (pl->folds[i].pid == p->pid && pl->folds[i].start == p->start) {
      return 1;
    }
  }
  return 0;
}

/* the folds of processes still there */
static void prune_folds(CTUI_WM_TOP_PLIST *pl, const CTUI_WM_TOP *t) {
  int n = 0;
  for (int i = 0; i < pl->nfolds; i++) {
    const CTUI_WM_TOP_PROC *p = ctui_wm_top_proc(t, pl->folds[i].pid);
    if (p && p->start == pl->folds[i].start) {
      pl->folds[n++] = pl->folds[i];
    }
  }
  pl->nfolds = n;
}

/* the subtree of i summed into *cpu / *rss (its kept processes) */
static void branch_sum(const CTUI_WM_TOP *t, const int *first, const int *next,
                       int i, double *cpu, unsigned long long *rss, int depth) {
  const CTUI_WM_TOP_PROC *p = &t->procs[i];
  *cpu += p->cpu > 0 ? p->cpu : 0;
  *rss += p->rss;
  for (int c = first[i]; c >= 0 && depth < 64; c = next[c]) {
    branch_sum(t, first, next, c, cpu, rss, depth + 1);
  }
}

/* children under their parents, siblings in the sort's order, depth
 * first; a match's branch above it is kept (dim) */
static void build_tree(CTUI_WM_TOP_PLIST *pl, const CTUI_WM_TOP *t) {
  int n = t->nprocs;
  int *par = malloc((size_t)n * sizeof *par);
  int *first = malloc((size_t)n * sizeof *first);
  int *next = malloc((size_t)n * sizeof *next);
  int *tail = malloc((size_t)n * sizeof *tail);
  int *order = malloc((size_t)n * sizeof *order);
  int *stack = malloc((size_t)n * sizeof *stack);
  unsigned char *keep = calloc((size_t)n, 1), *match = calloc((size_t)n, 1);
  if (!par || !first || !next || !tail || !order || !stack || !keep || !match) {
    goto out;
  }
  for (int i = 0; i < n; i++) {
    const CTUI_WM_TOP_PROC *pp = ctui_wm_top_proc(t, t->procs[i].ppid);
    par[i] = pp && pp != &t->procs[i] ? (int)(pp - t->procs) : -1;
    first[i] = next[i] = tail[i] = -1;
  }
  for (int i = 0; i < n; i++) {
    if (!ctui_wm_top_plist_match(pl, &t->procs[i])) {
      continue;
    }
    match[i] = 1;
    for (int a = i, d = 0; a >= 0 && !keep[a] && d < 64; a = par[a], d++) {
      keep[a] = 1;
    }
  }
  int kept = 0, roots = -1, roots_tail = -1;
  for (int i = 0; i < n; i++) {
    if (keep[i]) {
      order[kept++] = i;
    }
  }
  SORTING s = {pl, t};
  qsort_r(order, (size_t)kept, sizeof *order, compare, &s);
  /* in the sort's order: each onto its parent's list (roots their own) */
  for (int k = 0; k < kept; k++) {
    int i = order[k], p = par[i] >= 0 && keep[par[i]] ? par[i] : -1;
    int *head = p >= 0 ? &first[p] : &roots;
    int *end = p >= 0 ? &tail[p] : &roots_tail;
    if (*end >= 0) {
      next[*end] = i;
    } else {
      *head = i;
    }
    *end = i;
  }
  /* depth first, a stack of the next sibling to visit at each depth */
  int sp = 0, depth = 0;
  unsigned long long last = 0;
  if (roots >= 0) {
    stack[sp++] = roots;
  }
  while (sp > 0) {
    int i = stack[sp - 1];
    if (i < 0) {
      sp--; /* this level is done */
      continue;
    }
    depth = sp - 1;
    stack[sp - 1] = next[i];
    if (next[i] < 0) {
      last |= 1ull << (depth < 63 ? depth : 63);
    } else {
      last &= ~(1ull << (depth < 63 ? depth : 63));
    }
    const CTUI_WM_TOP_PROC *p = &t->procs[i];
    CTUI_WM_TOP_TREEROW *r = &pl->info[pl->count];
    pl->rows[pl->count++] = i;
    *r = (CTUI_WM_TOP_TREEROW){.depth = depth,
                               .last = last,
                               .kids = first[i] >= 0,
                               .folded = first[i] >= 0 && folded(pl, p),
                               .match = match[i],
                               .cpu = p->cpu,
                               .rss = p->rss};
    if (r->folded) {
      r->cpu = 0;
      r->rss = 0;
      branch_sum(t, first, next, i, &r->cpu, &r->rss, 0);
    } else if (first[i] >= 0 && sp < n) {
      stack[sp++] = first[i];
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

void ctui_wm_top_plist_build(CTUI_WM_TOP_PLIST *pl, const CTUI_WM_TOP *t) {
  if (pl->cap < t->nprocs) {
    int *g = realloc(pl->rows, (size_t)t->nprocs * sizeof *g);
    CTUI_WM_TOP_TREEROW *gi =
        g ? realloc(pl->info, (size_t)t->nprocs * sizeof *gi) : NULL;
    if (g) {
      pl->rows = g;
    }
    if (!gi) {
      return;
    }
    pl->info = gi;
    pl->cap = t->nprocs;
  }
  pl->count = 0;
  if (pl->tree) {
    prune_folds(pl, t);
    build_tree(pl, t);
  } else {
    for (int i = 0; i < t->nprocs; i++) {
      if (ctui_wm_top_plist_match(pl, &t->procs[i])) {
        pl->rows[pl->count++] = i;
      }
    }
    SORTING s = {pl, t};
    qsort_r(pl->rows, (size_t)pl->count, sizeof *pl->rows, compare, &s);
  }
  for (int r = 0; pl->cursor_pid && r < pl->count; r++) {
    if (t->procs[pl->rows[r]].pid == pl->cursor_pid) {
      pl->selected = r;
      return;
    }
  }
  /* its process is gone (or none yet): the row it was on */
  ctui_wm_top_plist_select(pl, t, pl->selected);
}

void ctui_wm_top_plist_guides(const CTUI_WM_TOP_PLIST *pl, int row, char *out,
                              size_t cap) {
  size_t o = 0;
  out[0] = '\0';
  if (!pl->tree || row < 0 || row >= pl->count || cap < 8) {
    return;
  }
  const CTUI_WM_TOP_TREEROW *r = &pl->info[row];
  for (int d = 1; d < r->depth && o + 8 < cap; d++) {
    int l = (r->last >> (d < 63 ? d : 63)) & 1;
    o += (size_t)snprintf(out + o, cap - o, "%s", l ? "  " : "\xe2\x94\x82 ");
  }
  if (r->depth > 0 && o + 8 < cap) {
    int l = (r->last >> (r->depth < 63 ? r->depth : 63)) & 1;
    o += (size_t)snprintf(out + o, cap - o, "%s",
                          l ? "\xe2\x94\x94\xe2\x94\x80"   /* └─ */
                            : "\xe2\x94\x9c\xe2\x94\x80"); /* ├─ */
  }
  if (o + 8 < cap) {
    snprintf(out + o, cap - o, "%s",
             r->kids    ? (r->folded ? "\xe2\x96\xb8 " : "\xe2\x96\xbe ")
             : r->depth ? "\xe2\x94\x80 "
                        : "");
  }
}

int ctui_wm_top_plist_fold(CTUI_WM_TOP_PLIST *pl, const CTUI_WM_TOP *t, int row,
                           int fold) {
  if (!pl->tree || row < 0 || row >= pl->count || !pl->info[row].kids ||
      pl->info[row].folded == !!fold) {
    return 0;
  }
  const CTUI_WM_TOP_PROC *p = &t->procs[pl->rows[row]];
  if (fold) {
    if (pl->nfolds == pl->cap_folds) {
      int cap = pl->cap_folds ? pl->cap_folds * 2 : 16;
      CTUI_WM_TOP_FOLD *g = realloc(pl->folds, (size_t)cap * sizeof *g);
      if (!g) {
        return 0;
      }
      pl->folds = g;
      pl->cap_folds = cap;
    }
    pl->folds[pl->nfolds++] = (CTUI_WM_TOP_FOLD){p->pid, p->start};
  } else {
    for (int i = 0; i < pl->nfolds; i++) {
      if (pl->folds[i].pid == p->pid && pl->folds[i].start == p->start) {
        pl->folds[i] = pl->folds[--pl->nfolds];
        break;
      }
    }
  }
  ctui_wm_top_plist_build(pl, t);
  return 1;
}

int ctui_wm_top_plist_parent(const CTUI_WM_TOP_PLIST *pl, int row) {
  if (!pl->tree || row <= 0 || row >= pl->count) {
    return -1;
  }
  int d = pl->info[row].depth;
  for (int r = row - 1; r >= 0; r--) {
    if (pl->info[r].depth < d) {
      return r;
    }
  }
  return -1;
}

void ctui_wm_top_plist_select(CTUI_WM_TOP_PLIST *pl, const CTUI_WM_TOP *t,
                              int row) {
  if (row >= pl->count) {
    row = pl->count - 1;
  }
  if (row < 0) {
    row = 0;
  }
  pl->selected = row;
  pl->cursor_pid = row < pl->count ? t->procs[pl->rows[row]].pid : 0;
}

const CTUI_WM_TOP_PROC *ctui_wm_top_plist_cursor(const CTUI_WM_TOP_PLIST *pl,
                                                 const CTUI_WM_TOP *t) {
  return pl->selected >= 0 && pl->selected < pl->count
             ? &t->procs[pl->rows[pl->selected]]
             : NULL;
}
