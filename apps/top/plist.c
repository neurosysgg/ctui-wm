/* ctui-top's process table as rows: filter, sort, the cursor on its pid. */
#define _GNU_SOURCE
#include "plist.h"

#include <stdlib.h>
#include <string.h>

static const char *const SORT_NAMES[CTUI_WM_TOP_SORTS] = {
    "pid", "user", "cpu", "mem", "threads", "io", "name"};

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
  pl->rows = NULL;
  pl->count = pl->cap = 0;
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

static const CTUI_WM_TOP_PLIST *g_sort_pl; /* qsort has no context */
static const CTUI_WM_TOP *g_sort_t;

static int cmp_d(double a, double b) { return (a > b) - (a < b); }

static int compare(const void *x, const void *y) {
  const CTUI_WM_TOP_PROC *a = &g_sort_t->procs[*(const int *)x];
  const CTUI_WM_TOP_PROC *b = &g_sort_t->procs[*(const int *)y];
  const CTUI_WM_TOP_PLIST *pl = g_sort_pl;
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
  default:
    break;
  }
  if (pl->desc) {
    c = -c;
  }
  /* ties by pid, always rising: rows don't swap places between ticks */
  return c ? c : (a->pid > b->pid) - (a->pid < b->pid);
}

void ctui_wm_top_plist_build(CTUI_WM_TOP_PLIST *pl, const CTUI_WM_TOP *t) {
  if (pl->cap < t->nprocs) {
    int *g = realloc(pl->rows, (size_t)t->nprocs * sizeof *g);
    if (!g) {
      return;
    }
    pl->rows = g;
    pl->cap = t->nprocs;
  }
  pl->count = 0;
  for (int i = 0; i < t->nprocs; i++) {
    if (ctui_wm_top_plist_match(pl, &t->procs[i])) {
      pl->rows[pl->count++] = i;
    }
  }
  g_sort_pl = pl;
  g_sort_t = t;
  qsort(pl->rows, (size_t)pl->count, sizeof *pl->rows, compare);
  g_sort_pl = NULL;
  g_sort_t = NULL;
  for (int r = 0; pl->cursor_pid && r < pl->count; r++) {
    if (t->procs[pl->rows[r]].pid == pl->cursor_pid) {
      pl->selected = r;
      return;
    }
  }
  /* its process is gone (or none yet): the row it was on */
  ctui_wm_top_plist_select(pl, t, pl->selected);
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
