/* ctui-top's boxes: CPU, memory, disks and the network, each a panel
 * sunk into the face (95's client edge, in the look). The graphs are NT
 * Task Manager's: a black well, the green grid and line, kernel time (or
 * what's sent) a red line over it; the usage meters its LED columns.
 * Without a look, or outside kitty: box drawing, block-column graphs, text
 * meters. */
#define _GNU_SOURCE
#include "top_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_top_boxes_free(TOP_UI *ui) {
  ctui_drawn_live_free(&ui->lv.cpu);
  ctui_drawn_live_free(&ui->lv.mem);
  ctui_drawn_live_free(&ui->lv.net);
  ctui_drawn_live_free(&ui->lv.gpu);

  for (int i = 0; i < ui->lv.core_n; i++) {
    ctui_drawn_live_free(&ui->lv.core[i]);
  }

  free(ui->lv.core);
  ui->lv.core = NULL;
  ui->lv.core_n = 0;
}

static const CTUI_STYLE *st(TOP_UI *ui) { return &ui->sh.style; }

static void text(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                 int col, int max_w, const char *text, unsigned char fg) {
  if (max_w > 0) {
    ctui_widget_puts_cut(self, comp, row, col, text, max_w, fg, st(ui)->bg);
  }
}

/* `rect`'s box titled title, its cells cleared: sunken in the look, each its
 * own well; the inside into in */
static void group(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  const CTUI_WM_TOP_RECT *rect, const char *title,
                  CTUI_WM_TOP_RECT *in) {
  const CTUI_STYLE *style = st(ui);
  int text_w = ctui_utf8_width(title) + 2;

  if (text_w > rect->cols - 4) {
    text_w = rect->cols - 4;
  }

  int drawn = ctui_wm_appshell_sunken(self, rect->row, rect->col, rect->cols,
                                      rect->rows);
  for (int y = 0; y < rect->rows; y++) {
    for (int x = 0; x < rect->cols; x++) {
      int top = y == 0;
      int bot = y == rect->rows - 1;
      int lft = x == 0;
      int rgt = x == rect->cols - 1;
      uint32_t ch = drawn        ? ' '
                    : top && lft ? 0x250c /* ┌ */
                    : top && rgt ? 0x2510
                    : bot && lft ? 0x2514
                    : bot && rgt ? 0x2518
                    : top || bot ? 0x2500
                    : lft || rgt ? 0x2502
                                 : ' ';

      ctui_widget_putc(self, comp, rect->row + y, rect->col + x, ch,
                       style->dim_fg, style->bg);
    }
  }

  if (text_w > 0) {
    char title_text[256];
    snprintf(title_text, sizeof title_text, " %s ", title);
    ctui_widget_puts_cut(self, comp, rect->row, rect->col + 1, title_text,
                         text_w, style->title_fg, style->bg);
  }

  *in = (CTUI_WM_TOP_RECT){rect->row + 1, rect->col + 2, rect->rows - 2,
                           rect->cols - 4};
}

/* the last count samples as columns of eighths, the newest at the right */
static void text_graph(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       int row, int col, int cols, int rows,
                       const unsigned char *value, int count,
                       unsigned char fg) {
  for (int x = 0; x < cols; x++) {
    int i = count - cols + x;
    int eighths = i >= 0 ? (value[i] * rows * 8 + 50) / 100 : 0;

    for (int y = 0; y < rows; y++) {
      int here = eighths - (rows - 1 - y) * 8;
      uint32_t ch = here >= 8  ? 0x2588                  /* █ */
                    : here > 0 ? 0x2580 + (uint32_t)here /* ▁..▇ */
                    : y == rows - 1 && i >= 0 ? 0x2581
                                              : ' ';

      ctui_widget_putc(self, comp, row + y, col + x, ch,
                       here > 0 || i >= 0 ? fg : st(ui)->dim_fg, st(ui)->bg);
    }
  }
}

void ctui_wm_top_graph(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_DRAWN_LIVE *live, const CTUI_WM_TOP_GRAPH *what,
                       int row, int col, int cols, int rows,
                       const unsigned char *value, const unsigned char *second,
                       int count) {
  if (cols < 2 || rows < 1) {
    return;
  }

  /* where the pointer can find it */
  CTUI_WM_TOP_GRAPH top_graph = *what;
  top_graph.row = self->y + row;
  top_graph.col = self->x + col;
  top_graph.cols = cols;
  top_graph.rows = rows;
  top_graph.count = count;
  top_graph.drawn = 0;

  if (ctui_drawn_on()) {
    CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_GRAPH,
                                 .flags = CTUI_LOOK_CTL_BARE,
                                 .span = what->span,
                                 .samples = value,
                                 .samples2 = second,
                                 .count = count};
    unsigned id =
        ctui_drawn_live_id(live, &control, ctui_drawn_look(), cols, rows);

    if (id) {
      ctui_drawn_put(self, comp, row, col, id, cols, rows, st(ui)->bg);
      top_graph.drawn = 1;
    }
  }

  if (!top_graph.drawn) {
    text_graph(ui, self, comp, row, col, cols, rows, value, count,
               CTUI_COLOR_GREEN);
  }

  ctui_wm_top_graphs_add(&ui->graphs, &top_graph);
}

/* a Task Manager graph of kind (a core's: index) over cols x rows cells:
 * `value` green, `second` (or NULL) red */
static void graph(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  CTUI_DRAWN_LIVE *live, CTUI_WM_TOP_G_KIND kind, int index,
                  int row, int col, int cols, int rows,
                  const unsigned char *value, const unsigned char *second,
                  int count) {
  CTUI_WM_TOP_GRAPH what = {.kind = kind, .index = index};
  ctui_wm_top_graph(ui, self, comp, live, &what, row, col, cols, rows, value,
                    second, count);
}

/* Task Manager's usage meter, upright, over cols x rows cells */
static void meter(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                  int col, int cols, int rows, double pct) {
  int number = pct < 0 ? 0 : pct > 100 ? 100 : (int)(pct + 0.5);
  if (ctui_drawn_on()) {
    CTUI_LOOK_CONTROL control = {
        .kind = CTUI_LOOK_CTL_METER, .value = number, .max = 100};
    unsigned id = ctui_drawn_id(&control, ctui_drawn_look(), cols, rows);

    if (id) {
      ctui_drawn_put(self, comp, row, col, id, cols, rows, st(ui)->bg);
      return;
    }
  }

  const unsigned char one[1] = {(unsigned char)number};
  for (int x = 0; x < cols; x++) {
    text_graph(ui, self, comp, row, col + x, 1, rows, one, 1, CTUI_COLOR_GREEN);
  }
}

/* a used-of bar (a disk's), cols cells */
static void level(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                  int col, int cols, int pct) {
  CTUI_CONTROL control = {
      .kind = CTUI_CONTROL_PROGRESS, .value = pct, .max = 100};
  if (ctui_wm_appshell_control(&ui->sh, self, comp, row, col, cols, &control,
                               st(ui)->bg)) {
    return;
  }

  int fill = (pct * cols + 50) / 100;
  for (int x = 0; x < cols; x++) {
    ctui_widget_putc(self, comp, row, col + x, x < fill ? 0x2588 : 0x2591,
                     pct >= 90 ? CTUI_COLOR_RED : CTUI_COLOR_CYAN, st(ui)->bg);
  }
}

static const char *pct_text(double pct, char *buf, size_t cap) {
  if (pct < 0) {
    snprintf(buf, cap, "-");
  }

  else {
    snprintf(buf, cap, "%.0f %%", pct);
  }

  return buf;
}

/* the cores' graphs: a grid as square as their room allows */
static void cores(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  const CTUI_WM_TOP_RECT *rect) {
  const CTUI_WM_TOP_CPUS *cpus = &ui->t.cpu;
  int total = cpus->ncores;

  if (total <= 0 || rect->cols < 8 || rect->rows < 2) {
    return;
  }

  if (ui->lv.core_n != total) {
    for (int i = 0; i < ui->lv.core_n; i++) {
      ctui_drawn_live_free(&ui->lv.core[i]);
    }

    free(ui->lv.core);
    ui->lv.core = calloc((size_t)total, sizeof *ui->lv.core);
    ui->lv.core_n = ui->lv.core ? total : 0;
  }

  /* the fewest columns that give each a label and two graph rows */
  int grid_cols = 1;
  while (grid_cols < total &&
         ((total + grid_cols - 1) / grid_cols) * 3 > rect->rows) {
    grid_cols++;
  }

  while (grid_cols > 1 && rect->cols / grid_cols < 10) {
    grid_cols--;
  }

  int grid_rows = (total + grid_cols - 1) / grid_cols;
  int cell_w = rect->cols / grid_cols;
  int cell_h = rect->rows / grid_rows;

  if (cell_h < 2) {
    cell_h = 2;
  }

  for (int i = 0; i < total; i++) {
    int row = rect->row + (i / grid_cols) * cell_h;
    int col = rect->col + (i % grid_cols) * cell_w;

    if (row + 1 >= rect->row + rect->rows) {
      break;
    }

    const CTUI_WM_TOP_CPU *top_cpu = &cpus->cores[i];
    char label[48];

    if (!top_cpu->online) {
      snprintf(label, sizeof label, "%d off", i);
    }

    else if (top_cpu->freq_mhz > 0 && cell_w - 1 >= 13) {
      snprintf(label, sizeof label, "%-2d %3.0f%% %.1fG", i,
               top_cpu->pct < 0 ? 0 : top_cpu->pct, top_cpu->freq_mhz / 1000.0);
    }

    else {
      snprintf(label, sizeof label, "%-2d %3.0f%%", i,
               top_cpu->pct < 0 ? 0 : top_cpu->pct);
    }

    text(ui, self, comp, row, col, cell_w - 1, label, st(ui)->fg);
    if (i < ui->core_hist_n) {
      graph(ui, self, comp, &ui->lv.core[i], CTUI_WM_TOP_G_CORE, i, row + 1,
            col, cell_w - 1, cell_h - 1, ui->core_hist[i].v, NULL,
            ui->core_hist[i].count);
    }
  }
}

static void cpu_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_TOP_RECT *rect) {
  const CTUI_WM_TOP_CPUS *cpus = &ui->t.cpu;
  char title[256];
  char up[32];
  char path[16];
  ctui_wm_top_uptime(cpus->uptime_s, up, sizeof up);
  int written = snprintf(title, sizeof title, "CPU \xe2\x80\x94 %s",
                         pct_text(cpus->total.pct, path, sizeof path));

  if (cpus->package_c > -273) {
    written += snprintf(title + written, sizeof title - (size_t)written,
                        " \xc2\xb7 %.0f \xc2\xb0"
                        "C",
                        cpus->package_c);
  }

  written += snprintf(title + written, sizeof title - (size_t)written,
                      " \xc2\xb7 load %.2f %.2f %.2f \xc2\xb7 up %s",
                      cpus->load[0], cpus->load[1], cpus->load[2], up);
  /* PSI's some avg10 (cpu / memory / io) while it fits whole: the first
   * thing to go when the box narrows */
  if (cpus->psi_cpu >= 0) {
    char psi[96];
    char msg[16] = "-";
    char io[16] = "-";

    if (cpus->psi_mem >= 0) {
      snprintf(msg, sizeof msg, "%.1f", cpus->psi_mem);
    }

    if (cpus->psi_io >= 0) {
      snprintf(io, sizeof io, "%.1f", cpus->psi_io);
    }

    snprintf(psi, sizeof psi, " \xc2\xb7 pressure %.1f / %s / %s",
             cpus->psi_cpu, msg, io);
    if (ctui_utf8_width(title) + ctui_utf8_width(psi) + 2 <= rect->cols - 4) {
      snprintf(title + written, sizeof title - (size_t)written, "%s", psi);
    }
  }

  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, rect, title, &in);

  if (in.rows < 2 || in.cols < 10) {
    return;
  }

  /* the usage meter and its number under it; the total's history beside
   * it, the cores' in a grid at the right */
  int max_w = in.cols >= 60 ? 6 : 4;
  text(ui, self, comp, in.row, in.col, max_w + 2, "Usage", st(ui)->dim_fg);
  meter(ui, self, comp, in.row + 1, in.col, max_w, in.rows - 2,
        cpus->total.pct);
  text(ui, self, comp, in.row + in.rows - 1, in.col, max_w + 2,
       pct_text(cpus->total.pct, path, sizeof path), st(ui)->fg);
  int grid_x = in.col + max_w + 2;
  int rest = in.col + in.cols - grid_x;
  int gw = cpus->ncores > 1 ? rest * 2 / 5 : rest;
  char head[96];

  snprintf(head, sizeof head,
           "History \xc2\xb7 user %.0f %% \xc2\xb7 kernel "
           "%.0f %%",
           cpus->total.user_pct < 0 ? 0 : cpus->total.user_pct,
           cpus->total.system_pct < 0 ? 0 : cpus->total.system_pct);
  text(ui, self, comp, in.row, grid_x, gw, head, st(ui)->dim_fg);
  graph(ui, self, comp, &ui->lv.cpu, CTUI_WM_TOP_G_CPU, 0, in.row + 1, grid_x,
        gw, in.rows - 1, ui->cpu_hist.v,
        ui->cpu_kern.count == ui->cpu_hist.count ? ui->cpu_kern.v : NULL,
        ui->cpu_hist.count);

  if (cpus->ncores > 1) {
    CTUI_WM_TOP_RECT cores_rect = {in.row, grid_x + gw + 2, in.rows,
                                   rest - gw - 2};
    cores(ui, self, comp, &cores_rect);
  }
}

static void gpu_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_TOP_RECT *rect) {
  if (ui->gpu >= ui->t.gpus.n) {
    return;
  }

  const CTUI_WM_TOP_GPU *top_gpu = &ui->t.gpus.gpu[ui->gpu];
  char title[192];
  char path[16];
  int written =
      snprintf(title, sizeof title, "GPU \xe2\x80\x94 %s", top_gpu->name);

  if (top_gpu->temp_c > -273) {
    written += snprintf(title + written, sizeof title - (size_t)written,
                        " \xc2\xb7 %.0f \xc2\xb0"
                        "C",
                        top_gpu->temp_c);
  }

  if (ui->t.gpus.n > 1) {
    snprintf(title + written, sizeof title - (size_t)written,
             " \xc2\xb7 %d/%d (g)", ui->gpu + 1, ui->t.gpus.n);
  }

  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, rect, title, &in);

  if (in.rows < 2 || in.cols < 12) {
    return;
  }

  /* the usage meter; the history (load green, memory controller red);
   * the numbers at the right */
  int max_w = in.cols >= 40 ? 6 : 4;
  text(ui, self, comp, in.row, in.col, max_w + 2, "Usage", st(ui)->dim_fg);
  meter(ui, self, comp, in.row + 1, in.col, max_w, in.rows - 2, top_gpu->load);
  text(ui, self, comp, in.row + in.rows - 1, in.col, max_w + 2,
       pct_text(top_gpu->load, path, sizeof path), st(ui)->fg);
  int new_w = in.cols >= 40 ? 20 : 0;
  int grid_x = in.col + max_w + 2;
  int gw = in.col + in.cols - grid_x - (new_w ? new_w + 2 : 0);

  if (gw >= 6) {
    char head[64];
    snprintf(head, sizeof head, "History \xc2\xb7 memory controller %.0f %%",
             top_gpu->mem_load < 0 ? 0 : top_gpu->mem_load);
    text(ui, self, comp, in.row, grid_x, gw, head, st(ui)->dim_fg);
    graph(ui, self, comp, &ui->lv.gpu, CTUI_WM_TOP_G_GPU, 0, in.row + 1, grid_x,
          gw, in.rows - 1, ui->gpu_hist.v,
          ui->gpu_mem_hist.count == ui->gpu_hist.count ? ui->gpu_mem_hist.v
                                                       : NULL,
          ui->gpu_hist.count);
  }

  if (!new_w) {
    return;
  }

  int next_x = in.col + in.cols - new_w;
  int row = in.row;
  char line[64];
  char used_text[16];
  char total_text[16];

  if (top_gpu->vram_total > 0) {
    ctui_wm_top_bytes((double)top_gpu->vram_used, used_text, sizeof used_text);
    ctui_wm_top_bytes((double)top_gpu->vram_total, total_text,
                      sizeof total_text);
    snprintf(line, sizeof line, "VRAM %s of %s", used_text, total_text);
    text(ui, self, comp, row++, next_x, new_w, line, st(ui)->title_fg);

    if (row < in.row + in.rows) {
      level(ui, self, comp, row++, next_x, new_w,
            (int)(top_gpu->vram_used * 100 / top_gpu->vram_total));
    }
  }

  if (top_gpu->power_w >= 0 && row < in.row + in.rows) {
    if (top_gpu->power_limit_w > 0) {
      snprintf(line, sizeof line, "Power  %.0f of %.0f W", top_gpu->power_w,
               top_gpu->power_limit_w);
    }

    else {
      snprintf(line, sizeof line, "Power  %.0f W", top_gpu->power_w);
    }

    text(ui, self, comp, row++, next_x, new_w, line, st(ui)->fg);
  }

  if (top_gpu->clock_mhz > 0 && row < in.row + in.rows) {
    snprintf(line, sizeof line, "Clock  %d MHz", top_gpu->clock_mhz);
    text(ui, self, comp, row++, next_x, new_w, line, st(ui)->fg);
  }

  if (top_gpu->mem_clock_mhz > 0 && row < in.row + in.rows) {
    snprintf(line, sizeof line, "Memory %d MHz", top_gpu->mem_clock_mhz);
    text(ui, self, comp, row++, next_x, new_w, line, st(ui)->fg);
  }

  if (top_gpu->fan_pct >= 0 && row < in.row + in.rows) {
    snprintf(line, sizeof line, "Fan    %d %%", top_gpu->fan_pct);
    text(ui, self, comp, row++, next_x, new_w, line, st(ui)->fg);
  }

  int on = 0;
  for (int i = 0; i < ui->t.gpus.nprocs; i++) {
    on += ctui_wm_top_proc(&ui->t, ui->t.gpus.procs[i].pid) != NULL;
  }

  if (row < in.row + in.rows) {
    snprintf(line, sizeof line, "%d process%s on it", on, on == 1 ? "" : "es");
    text(ui, self, comp, row, next_x, new_w, line, st(ui)->dim_fg);
  }
}

static void mem_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_TOP_RECT *rect) {
  const CTUI_WM_TOP_MEM *top_mem = &ui->t.mem;
  char title[128];
  char used_text[16];
  char of_text[16];

  ctui_wm_top_bytes((double)top_mem->used, used_text, sizeof used_text);
  ctui_wm_top_bytes((double)top_mem->total, of_text, sizeof of_text);
  snprintf(title, sizeof title, "Memory \xe2\x80\x94 %s of %s", used_text,
           of_text);
  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, rect, title, &in);

  if (in.rows < 1 || in.cols < 10 || !top_mem->ok) {
    return;
  }

  double pct = top_mem->total
                   ? (double)top_mem->used * 100.0 / (double)top_mem->total
                   : 0;
  /* the numbers at the right, the meter and the history before them */
  struct {
    const char *name;
    unsigned long long v;
  } rows[] = {{"Used", top_mem->used},
              {"Available", top_mem->available},
              {"Cache", top_mem->cache},
              {"Free", top_mem->free},
              {"Swap", top_mem->swap_total - top_mem->swap_free},
              {"zram", top_mem->zram_used}};
  int nrows = (int)(sizeof rows / sizeof *rows) - (top_mem->zram_orig ? 0 : 1);
  int new_w = in.cols >= 40 ? 19 : in.cols;
  int next_x = in.col + in.cols - new_w;

  for (int i = 0; i < nrows && i < in.rows; i++) {
    char line[48];
    char value[16];

    ctui_wm_top_bytes((double)rows[i].v, value, sizeof value);
    if (i == 4 && top_mem->swap_total) {
      char total_text[16];
      ctui_wm_top_bytes((double)top_mem->swap_total, total_text,
                        sizeof total_text);
      snprintf(line, sizeof line, "%-9s %s/%s", rows[i].name, value,
               total_text);
    }

    else {
      snprintf(line, sizeof line, "%-9s %7s", rows[i].name, value);
    }

    text(ui, self, comp, in.row + i, next_x, new_w, line,
         i ? st(ui)->fg : st(ui)->title_fg);
  }

  int room = next_x - in.col - 2;
  if (room < 8 || in.rows < 2) {
    return;
  }

  int max_w = 4;
  meter(ui, self, comp, in.row, in.col, max_w, in.rows - 1, pct);
  char path[16];

  text(ui, self, comp, in.row + in.rows - 1, in.col, max_w + 2,
       pct_text(pct, path, sizeof path), st(ui)->fg);
  if (room - max_w - 2 >= 4) {
    graph(ui, self, comp, &ui->lv.mem, CTUI_WM_TOP_G_MEM, 0, in.row,
          in.col + max_w + 2, room - max_w - 2, in.rows, ui->mem_hist.v, NULL,
          ui->mem_hist.count);
  }
}

static void disks_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                      const CTUI_WM_TOP_RECT *rect) {
  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, rect, "Disks", &in);

  if (in.cols < 12) {
    return;
  }

  /* path, a used bar, used/size, the rates */
  int pct_w = in.cols >= 60 ? 16 : 10;
  int right_w = in.cols >= 60 ? 22 : 0;
  int used_w = in.cols >= 44 ? 11 : 0;
  int box_w = in.cols - pct_w - 1 - used_w - right_w - (used_w ? 1 : 0) -
              (right_w ? 1 : 0);

  for (int i = 0; i < ui->t.ndisks && i < in.rows; i++) {
    const CTUI_WM_TOP_DISK *disk = &ui->t.disks[i];
    int row = in.row + i;
    int x = in.col;
    int len = (int)strlen(disk->path);
    char tail[64] = "";

    if (len > pct_w) {
      /* the end says more than the start: …/nvme */
      snprintf(tail, sizeof tail, "\xe2\x80\xa6%s",
               disk->path + len - (pct_w - 1));
    }

    text(ui, self, comp, row, x, pct_w, len > pct_w ? tail : disk->path,
         st(ui)->fg);
    x += pct_w + 1;
    unsigned long long used =
        disk->size > disk->free ? disk->size - disk->free : 0;
    int pct = disk->size ? (int)(used * 100 / disk->size) : 0;

    if (box_w >= 4) {
      level(ui, self, comp, row, x, box_w, pct);
      x += box_w + 1;
    }

    char first_text[16];
    char second_text[16];
    char line[64];

    if (used_w) {
      ctui_wm_top_bytes((double)used, first_text, sizeof first_text);
      ctui_wm_top_bytes((double)disk->size, second_text, sizeof second_text);
      snprintf(line, sizeof line, "%5s/%-5s", first_text, second_text);
      text(ui, self, comp, row, x, used_w, line, st(ui)->fg);
      x += used_w + 1;
    }

    if (right_w && disk->read_rate >= 0) {
      ctui_wm_top_bytes(disk->read_rate, first_text, sizeof first_text);
      ctui_wm_top_bytes(disk->write_rate, second_text, sizeof second_text);
      snprintf(line, sizeof line, "read %s/s \xc2\xb7 write %s/s", first_text,
               second_text);
      text(ui, self, comp, row, x, right_w, line, st(ui)->dim_fg);
    }
  }
}

static void net_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_TOP_RECT *rect) {
  const CTUI_WM_TOP_NET *top_net = ctui_wm_top_net_shown(ui);
  char title[96];
  snprintf(title, sizeof title, "Network \xe2\x80\x94 %s%s",
           top_net ? top_net->name : "none",
           ui->t.nnets > 1 ? "  \xe2\x97\x82 \xe2\x96\xb8" : "");
  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, rect, title, &in);

  if (!top_net || in.rows < 1 || in.cols < 10) {
    return;
  }

  /* the numbers under the graph: received in its green, sent in red */
  char rate_text[16];
  char sum_text[16];
  char line[96];
  int lines = in.rows >= 4 ? 2 : 1;
  int shown = 0;
  double scale = ctui_wm_top_scale(&ui->rx, &ui->tx, in.cols * 2, 1024,
                                   ui->lv.rx_pct, ui->lv.tx_pct, &shown);
  int gh = in.rows - lines;

  if (gh >= 1) {
    graph(ui, self, comp, &ui->lv.net, CTUI_WM_TOP_G_NET, 0, in.row, in.col,
          in.cols, gh, ui->lv.rx_pct, ui->lv.tx_pct, shown);
  }

  ctui_wm_top_bytes(top_net->rx_rate > 0 ? top_net->rx_rate : 0, rate_text,
                    sizeof rate_text);
  ctui_wm_top_bytes((double)top_net->rx, sum_text, sizeof sum_text);
  snprintf(line, sizeof line, "\xe2\x96\xbc %s/s received (%s)", rate_text,
           sum_text);
  int row = in.row + in.rows - lines;

  text(ui, self, comp, row, in.col, in.cols / 2, line, CTUI_COLOR_GREEN);
  ctui_wm_top_bytes(top_net->tx_rate > 0 ? top_net->tx_rate : 0, rate_text,
                    sizeof rate_text);
  ctui_wm_top_bytes((double)top_net->tx, sum_text, sizeof sum_text);
  snprintf(line, sizeof line, "\xe2\x96\xb2 %s/s sent (%s)", rate_text,
           sum_text);

  if (lines == 2) {
    text(ui, self, comp, row + 1, in.col, in.cols, line, CTUI_COLOR_RED);
    ctui_wm_top_bytes(scale, rate_text, sizeof rate_text);
    snprintf(line, sizeof line, "scale %s/s", rate_text);
    text(ui, self, comp, row, in.col + in.cols - 14, 14, line, st(ui)->dim_fg);
  }

  else {
    text(ui, self, comp, row, in.col + in.cols / 2, in.cols - in.cols / 2, line,
         CTUI_COLOR_RED);
  }
}

static void procs_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                      const CTUI_WM_TOP_RECT *rect) {
  char title[256];
  int written = snprintf(
      title, sizeof title,
      "Processes \xe2\x80\x94 %d, %d running \xc2\xb7 by %s %s", ui->t.nprocs,
      ui->t.procs_running, ctui_wm_top_sort_name(ui->pl.sort),
      ui->pl.desc ? "\xe2\x96\xbc" : "\xe2\x96\xb2");

  if (ui->pl.own_only) {
    written += snprintf(title + written, sizeof title - (size_t)written,
                        " \xc2\xb7 yours");
  }

  if (ui->pl.filter[0] || ui->filtering) {
    snprintf(title + written, sizeof title - (size_t)written,
             " \xc2\xb7 %d shown", ui->pl.count);
  }

  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, rect, title, &in);

  /* the filter's line at the bottom inside, while there's one */
  if ((ui->filtering || ui->pl.filter[0]) && in.rows > 2) {
    int row = in.row + in.rows - 1;
    text(ui, self, comp, row, in.col, 8, "Filter:", st(ui)->dim_fg);
    CTUI_CONTROL control = {.kind = CTUI_CONTROL_FIELD,
                            .focused = ui->filtering};

    ctui_style_control(st(ui), self, comp, row, in.col + 8, in.cols - 8,
                       &control, st(ui)->bg);
    ctui_entry_draw(self, comp, row, in.col + 9, in.cols - 10, &ui->filter,
                    ui->filtering);
  }
}

void ctui_wm_top_boxes_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TOP_UI *ui = self->widget_data;
  ui->graphs.n = 0;

  for (int y = 0; y < self->h; y++) {
    for (int x = 0; x < self->w; x++) {
      ctui_widget_putc(self, comp, y, x, ' ', st(ui)->fg, st(ui)->bg);
    }
  }

  if (ui->box[CTUI_WM_TOP_BOX_CPU].rows) {
    cpu_box(ui, self, comp, &ui->box[CTUI_WM_TOP_BOX_CPU]);
  }

  if (ui->box[CTUI_WM_TOP_BOX_GPU].rows) {
    gpu_box(ui, self, comp, &ui->box[CTUI_WM_TOP_BOX_GPU]);
  }

  if (ui->box[CTUI_WM_TOP_BOX_MEM].rows) {
    mem_box(ui, self, comp, &ui->box[CTUI_WM_TOP_BOX_MEM]);
  }

  if (ui->box[CTUI_WM_TOP_BOX_DISKS].rows) {
    disks_box(ui, self, comp, &ui->box[CTUI_WM_TOP_BOX_DISKS]);
  }

  if (ui->box[CTUI_WM_TOP_BOX_NET].rows) {
    net_box(ui, self, comp, &ui->box[CTUI_WM_TOP_BOX_NET]);
  }

  if (ui->box[CTUI_WM_TOP_BOX_PROCS].rows) {
    procs_box(ui, self, comp, &ui->box[CTUI_WM_TOP_BOX_PROCS]);
  }
}
