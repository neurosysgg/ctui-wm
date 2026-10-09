/* ctui-top's process table: ctui's table over plist.h's rows, inside the
 * processes' box. The header sorts (again: the other way). */
#define _GNU_SOURCE
#include "top_internal.h"

#include <stdio.h>
#include <string.h>

enum {
  COL_PID,
  COL_USER,
  COL_CPU,
  COL_MEM,
  COL_GPU,
  COL_THR,
  COL_IO,
  COL_STATE,
  COL_CMD,
  COLS
};

static CTUI_TABLE_COLUMN g_columns[COLS] = {
    {.title = "PID", .width = 7, .align_right = 1},
    {.title = "User", .width = 9},
    {.title = "CPU", .width = 6, .align_right = 1},
    {.title = "Memory", .width = 7, .align_right = 1},
    {.title = "GPU", .width = 6, .align_right = 1},
    {.title = "Thr", .width = 4, .align_right = 1},
    {.title = "I/O", .width = 7, .align_right = 1},
    {.title = "S", .width = 1},
    {.title = "Command"},
};
/* the sort key each column's header picks (-1: none) */
static const int COL_SORT[COLS] = {
    CTUI_WM_TOP_SORT_PID, CTUI_WM_TOP_SORT_USER,
    CTUI_WM_TOP_SORT_CPU, CTUI_WM_TOP_SORT_MEM,
    CTUI_WM_TOP_SORT_GPU, CTUI_WM_TOP_SORT_THREADS,
    CTUI_WM_TOP_SORT_IO,  -1,
    CTUI_WM_TOP_SORT_NAME};

/* the columns shown (a narrow table drops I/O and threads, then the GPU's,
 * then the user and the state: the command keeps its room), as indexes
 * into g_columns */
static CTUI_TABLE_COLUMN g_shown_cols[COLS];
static int g_col_of[COLS];

CTUI_TABLE g_table = {
    .columns = g_shown_cols, .column_count = 0, .header = 1, .sort_col = -1};

static void pick_columns(int w) {
  int n = 0;
  for (int c = 0; c < COLS; c++) {
    /* the GPU's column only when there's a card */
    int drop = (c == COL_GPU && (!g_t.gpus.n || w < 66)) ||
               (w < 76 && (c == COL_IO || c == COL_THR)) ||
               (w < 56 && (c == COL_USER || c == COL_STATE));
    if (!drop) {
      g_col_of[n] = c;
      g_shown_cols[n++] = g_columns[c];
    }
  }
  g_table.column_count = n;
}

static const CTUI_WM_TOP_PROC *row_proc(int row) {
  return row >= 0 && row < g_pl.count ? &g_t.procs[g_pl.rows[row]] : NULL;
}

static const char *cell(void *ctx, int row, int col, char *s, size_t cap) {
  (void)ctx;
  const CTUI_WM_TOP_PROC *p = row_proc(row);
  if (!p || col < 0 || col >= g_table.column_count) {
    return "";
  }
  switch (g_col_of[col]) {
  case COL_PID:
    snprintf(s, cap, "%d", p->pid);
    return s;
  case COL_USER:
    return ctui_wm_top_user(p->uid, NULL);
  case COL_CPU: {
    /* a folded branch: its sum */
    double cpu = g_pl.tree && row < g_pl.count ? g_pl.info[row].cpu : p->cpu;
    if (cpu < 0) {
      return "";
    }
    snprintf(s, cap, cpu >= 10 ? "%.0f" : "%.1f", cpu);
    return s;
  }
  case COL_MEM:
    ctui_wm_top_bytes(g_pl.tree ? (double)g_pl.info[row].rss : (double)p->rss,
                      s, cap);
    return s;
  case COL_GPU:
    if (!p->on_gpu) {
      return "";
    }
    if (p->gpu_mem < 0) {
      return "\xe2\x97\x8f"; /* ●: on it, the amount unknown */
    }
    ctui_wm_top_bytes((double)p->gpu_mem, s, cap);
    return s;
  case COL_THR:
    snprintf(s, cap, "%d", p->threads);
    return s;
  case COL_IO:
    if (p->io_read < 0) {
      return "-";
    }
    if (p->io_read_rate < 0) {
      return "";
    }
    ctui_wm_top_bytes(p->io_read_rate + p->io_write_rate, s, cap);
    return s;
  case COL_STATE:
    snprintf(s, cap, "%c", p->state);
    return s;
  case COL_CMD: {
    char guides[192];
    ctui_wm_top_plist_guides(&g_pl, row, guides, sizeof guides);
    if (!p->cmdline[0]) {
      snprintf(s, cap, "%s[%s]", guides, p->comm);
    } else if (guides[0]) {
      snprintf(s, cap, "%s%s", guides, p->cmdline);
    } else {
      return p->cmdline;
    }
    return s;
  }
  default:
    return "";
  }
}

/* others' processes and kernel threads dim, a busy one standing out */
static unsigned char row_fg(void *ctx, int row) {
  (void)ctx;
  const CTUI_WM_TOP_PROC *p = row_proc(row);
  if (!p) {
    return 0;
  }
  if (p->state == 'Z' || p->state == 'D') {
    return CTUI_COLOR_RED;
  }
  if (p->kthread || p->uid != g_pl.uid ||
      (g_pl.tree && !g_pl.info[row].match)) {
    return g_sh.style.dim_fg;
  }
  return 0;
}

void ctui_wm_top_table_setup(void) {
  pick_columns(1000);
  g_table.cell = cell;
  g_table.row_fg = row_fg;
  g_table.style = &g_sh.style;
}

/* the header's mark and the cursor, after the rows changed */
void ctui_wm_top_table_sync(void) {
  g_table.count = g_pl.count;
  g_table.sort_col = -1;
  for (int c = 0; c < g_table.column_count; c++) {
    if (COL_SORT[g_col_of[c]] == g_pl.sort) {
      g_table.sort_col = c;
    }
  }
  g_table.sort_desc = g_pl.desc;
  ctui_table_select(&g_table, g_pl.selected);
}

/* a header click on col: that key, or the same the other way */
int ctui_wm_top_table_sort(int shown) {
  if (shown < 0 || shown >= g_table.column_count) {
    return 0;
  }
  int col = g_col_of[shown];
  if (COL_SORT[col] < 0) {
    return 0;
  }
  if (g_pl.sort == COL_SORT[col]) {
    g_pl.desc = !g_pl.desc;
  } else {
    g_pl.sort = COL_SORT[col];
    g_pl.desc = col != COL_PID && col != COL_USER && col != COL_CMD;
  }
  ctui_wm_top_plist_build(&g_pl, &g_t);
  ctui_wm_top_table_sync();
  return 1;
}

void ctui_wm_top_table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  (void)comp;
  const CTUI_WM_TOP_RECT *r = &g_box[CTUI_WM_TOP_BOX_PROCS];
  int filter = g_filtering || g_pl.filter[0];
  self->x = r->col + 2;
  self->y = r->row + 1;
  self->w = r->cols > 4 ? r->cols - 4 : 0;
  self->h = r->rows > 2 + filter ? r->rows - 2 - filter : 0;
  pick_columns(self->w);
  ctui_wm_top_table_sync();
}

void ctui_wm_top_table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  ctui_table_render(self, comp);
  g_pl.selected = g_table.selected;
}
