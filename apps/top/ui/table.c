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
_Static_assert(COLS == TOP_COLS, "top_internal.h's count");

static const CTUI_TABLE_COLUMN COLUMNS[COLS] = {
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

/* the columns shown: a narrow table drops I/O and threads, then the GPU's,
 * then the user and the state (the command keeps its room) */

static void pick_columns(TOP_UI *ui, int w) {
  int count = 0;
  for (int c = 0; c < COLS; c++) {
    /* the GPU's column only when there's a card */
    int drop = (c == COL_GPU && (!ui->t.gpus.n || w < 66)) ||
               (w < 76 && (c == COL_IO || c == COL_THR)) ||
               (w < 56 && (c == COL_USER || c == COL_STATE));
    if (!drop) {
      ui->col_of[count] = c;
      ui->shown_cols[count++] = COLUMNS[c];
    }
  }

  ui->table.column_count = count;
}

static const CTUI_WM_TOP_PROC *row_proc(TOP_UI *ui, int row) {
  return row >= 0 && row < ui->pl.count ? &ui->t.procs[ui->pl.rows[row]] : NULL;
}

static const char *cell(void *ctx, int row, int col, char *text, size_t cap) {
  TOP_UI *ui = ctx;
  const CTUI_WM_TOP_PROC *proc = row_proc(ui, row);

  if (!proc || col < 0 || col >= ui->table.column_count) {
    return "";
  }

  switch (ui->col_of[col]) {
  case COL_PID:
    snprintf(text, cap, "%d", proc->pid);
    return text;
  case COL_USER:
    return ctui_wm_top_user(proc->uid, ui);
  case COL_CPU: {
    /* a folded branch: its sum */
    double cpu =
        ui->pl.tree && row < ui->pl.count ? ui->pl.info[row].cpu : proc->cpu;
    if (cpu < 0) {
      return "";
    }

    /* the clock's ns tell idle processes apart: two places under 1 % */
    snprintf(text, cap, cpu >= 10 ? "%.0f" : cpu >= 1 ? "%.1f" : "%.2f", cpu);
    return text;
  }

  case COL_MEM:
    ctui_wm_top_bytes(ui->pl.tree ? (double)ui->pl.info[row].rss
                                  : (double)proc->rss,
                      text, cap);
    return text;
  case COL_GPU:
    if (!proc->on_gpu) {
      return "";
    }

    if (proc->gpu_mem < 0) {
      return "\xe2\x97\x8f"; /* ●: on it, the amount unknown */
    }

    ctui_wm_top_bytes((double)proc->gpu_mem, text, cap);
    return text;
  case COL_THR:
    snprintf(text, cap, "%d", proc->threads);
    return text;
  case COL_IO:
    if (proc->io_read < 0) {
      return "-";
    }

    if (proc->io_read_rate < 0) {
      return "";
    }

    ctui_wm_top_bytes(proc->io_read_rate + proc->io_write_rate, text, cap);
    return text;
  case COL_STATE:
    snprintf(text, cap, "%c", proc->state);
    return text;
  case COL_CMD: {
    char guides[192];
    ctui_wm_top_plist_guides(&ui->pl, row, guides, sizeof guides);

    if (!proc->cmdline[0]) {
      snprintf(text, cap, "%s[%s]", guides, proc->comm);
    }

    else if (guides[0]) {
      snprintf(text, cap, "%s%s", guides, proc->cmdline);
    }

    else {
      return proc->cmdline;
    }

    return text;
  }

  default:
    return "";
  }
}

/* others' processes and kernel threads dim, a busy one standing out */
static unsigned char row_fg(void *ctx, int row) {
  TOP_UI *ui = ctx;
  const CTUI_WM_TOP_PROC *proc = row_proc(ui, row);

  if (!proc) {
    return 0;
  }

  if (proc->state == 'Z' || proc->state == 'D') {
    return CTUI_COLOR_RED;
  }

  if (proc->kthread || proc->uid != ui->pl.uid ||
      (ui->pl.tree && !ui->pl.info[row].match)) {
    return ui->sh.style.dim_fg;
  }

  return 0;
}

void ctui_wm_top_table_setup(TOP_UI *ui) {
  pick_columns(ui, 1000);
  ui->table.cell = cell;
  ui->table.row_fg = row_fg;
  ui->table.style = &ui->sh.style;
}

/* the header's mark and the cursor, after the rows changed */
void ctui_wm_top_table_sync(TOP_UI *ui) {
  ui->table.count = ui->pl.count;
  ui->table.sort_col = -1;

  for (int c = 0; c < ui->table.column_count; c++) {
    if (COL_SORT[ui->col_of[c]] == ui->pl.sort) {
      ui->table.sort_col = c;
    }
  }

  ui->table.sort_desc = ui->pl.desc;
  ctui_table_select(&ui->table, ui->pl.selected);
}

/* a header click on col: that key, or the same the other way */
int ctui_wm_top_table_sort(TOP_UI *ui, int shown) {
  if (shown < 0 || shown >= ui->table.column_count) {
    return 0;
  }

  int col = ui->col_of[shown];
  if (COL_SORT[col] < 0) {
    return 0;
  }

  if (ui->pl.sort == COL_SORT[col]) {
    ui->pl.desc = !ui->pl.desc;
  }

  else {
    ui->pl.sort = COL_SORT[col];
    ui->pl.desc = col != COL_PID && col != COL_USER && col != COL_CMD;
  }

  ctui_wm_top_plist_build(&ui->pl, &ui->t);
  ctui_wm_top_table_sync(ui);
  return 1;
}

void ctui_wm_top_table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TOP_UI *ui = TOP_UI_OF(self, table_w);
  (void)comp;
  const CTUI_WM_TOP_RECT *rect = &ui->box[CTUI_WM_TOP_BOX_PROCS];
  int filter = ui->filtering || ui->pl.filter[0];

  self->x = rect->col + 2;
  self->y = rect->row + 1;
  self->w = rect->cols > 4 ? rect->cols - 4 : 0;
  self->h = rect->rows > 2 + filter ? rect->rows - 2 - filter : 0;
  pick_columns(ui, self->w);
  ctui_wm_top_table_sync(ui);
}

void ctui_wm_top_table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TOP_UI *ui = TOP_UI_OF(self, table_w);
  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  ctui_table_render(self, comp);
  ui->pl.selected = ui->table.selected;
}
