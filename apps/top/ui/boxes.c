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
                 int col, int max_w, const char *s, unsigned char fg) {
  if (max_w > 0) {
    ctui_widget_puts_cut(self, comp, row, col, s, max_w, fg, st(ui)->bg);
  }
}

/* r's box titled title, its cells cleared: sunken in the look, each its
 * own well; the inside into in */
static void group(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  const CTUI_WM_TOP_RECT *r, const char *title,
                  CTUI_WM_TOP_RECT *in) {
  const CTUI_STYLE *s = st(ui);
  int tw = ctui_utf8_width(title) + 2;
  if (tw > r->cols - 4) {
    tw = r->cols - 4;
  }
  int drawn = ctui_wm_appshell_sunken(self, r->row, r->col, r->cols, r->rows);
  for (int y = 0; y < r->rows; y++) {
    for (int x = 0; x < r->cols; x++) {
      int top = y == 0, bot = y == r->rows - 1, lft = x == 0,
          rgt = x == r->cols - 1;
      uint32_t ch = drawn        ? ' '
                    : top && lft ? 0x250c /* ┌ */
                    : top && rgt ? 0x2510
                    : bot && lft ? 0x2514
                    : bot && rgt ? 0x2518
                    : top || bot ? 0x2500
                    : lft || rgt ? 0x2502
                                 : ' ';
      ctui_widget_putc(self, comp, r->row + y, r->col + x, ch, s->dim_fg,
                       s->bg);
    }
  }
  if (tw > 0) {
    char t[256];
    snprintf(t, sizeof t, " %s ", title);
    ctui_widget_puts_cut(self, comp, r->row, r->col + 1, t, tw, s->title_fg,
                         s->bg);
  }
  *in = (CTUI_WM_TOP_RECT){r->row + 1, r->col + 2, r->rows - 2, r->cols - 4};
}

/* the last count samples as columns of eighths, the newest at the right */
static void text_graph(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       int row, int col, int cols, int rows,
                       const unsigned char *v, int count, unsigned char fg) {
  for (int x = 0; x < cols; x++) {
    int i = count - cols + x;
    int eighths = i >= 0 ? (v[i] * rows * 8 + 50) / 100 : 0;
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
                       CTUI_DRAWN_LIVE *lv, const CTUI_WM_TOP_GRAPH *what,
                       int row, int col, int cols, int rows,
                       const unsigned char *v, const unsigned char *v2,
                       int count) {
  if (cols < 2 || rows < 1) {
    return;
  }
  /* where the pointer can find it */
  CTUI_WM_TOP_GRAPH g = *what;
  g.row = self->y + row;
  g.col = self->x + col;
  g.cols = cols;
  g.rows = rows;
  g.count = count;
  g.drawn = 0;
  if (ctui_drawn_on()) {
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_GRAPH,
                           .flags = CTUI_LOOK_CTL_BARE,
                           .span = what->span,
                           .samples = v,
                           .samples2 = v2,
                           .count = count};
    unsigned id = ctui_drawn_live_id(lv, &c, ctui_drawn_look(), cols, rows);
    if (id) {
      ctui_drawn_put(self, comp, row, col, id, cols, rows, st(ui)->bg);
      g.drawn = 1;
    }
  }
  if (!g.drawn) {
    text_graph(ui, self, comp, row, col, cols, rows, v, count,
               CTUI_COLOR_GREEN);
  }
  ctui_wm_top_graphs_add(&ui->graphs, &g);
}

/* a Task Manager graph of kind (a core's: index) over cols x rows cells:
 * v green, v2 (or NULL) red */
static void graph(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  CTUI_DRAWN_LIVE *lv, CTUI_WM_TOP_G_KIND kind, int index,
                  int row, int col, int cols, int rows, const unsigned char *v,
                  const unsigned char *v2, int count) {
  CTUI_WM_TOP_GRAPH what = {.kind = kind, .index = index};
  ctui_wm_top_graph(ui, self, comp, lv, &what, row, col, cols, rows, v, v2,
                    count);
}

/* Task Manager's usage meter, upright, over cols x rows cells */
static void meter(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                  int col, int cols, int rows, double pct) {
  int v = pct < 0 ? 0 : pct > 100 ? 100 : (int)(pct + 0.5);
  if (ctui_drawn_on()) {
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_METER, .value = v, .max = 100};
    unsigned id = ctui_drawn_id(&c, ctui_drawn_look(), cols, rows);
    if (id) {
      ctui_drawn_put(self, comp, row, col, id, cols, rows, st(ui)->bg);
      return;
    }
  }
  const unsigned char one[1] = {(unsigned char)v};
  for (int x = 0; x < cols; x++) {
    text_graph(ui, self, comp, row, col + x, 1, rows, one, 1, CTUI_COLOR_GREEN);
  }
}

/* a used-of bar (a disk's), cols cells */
static void level(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                  int col, int cols, int pct) {
  CTUI_CONTROL c = {.kind = CTUI_CONTROL_PROGRESS, .value = pct, .max = 100};
  if (ctui_wm_appshell_control(&ui->sh, self, comp, row, col, cols, &c,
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
  } else {
    snprintf(buf, cap, "%.0f %%", pct);
  }
  return buf;
}

/* the cores' graphs: a grid as square as their room allows */
static void cores(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  const CTUI_WM_TOP_RECT *r) {
  const CTUI_WM_TOP_CPUS *c = &ui->t.cpu;
  int n = c->ncores;
  if (n <= 0 || r->cols < 8 || r->rows < 2) {
    return;
  }
  if (ui->lv.core_n != n) {
    for (int i = 0; i < ui->lv.core_n; i++) {
      ctui_drawn_live_free(&ui->lv.core[i]);
    }
    free(ui->lv.core);
    ui->lv.core = calloc((size_t)n, sizeof *ui->lv.core);
    ui->lv.core_n = ui->lv.core ? n : 0;
  }
  /* the fewest columns that give each a label and two graph rows */
  int gc = 1;
  while (gc < n && ((n + gc - 1) / gc) * 3 > r->rows) {
    gc++;
  }
  while (gc > 1 && r->cols / gc < 10) {
    gc--;
  }
  int gr = (n + gc - 1) / gc, cw = r->cols / gc, ch = r->rows / gr;
  if (ch < 2) {
    ch = 2;
  }
  for (int i = 0; i < n; i++) {
    int row = r->row + (i / gc) * ch, col = r->col + (i % gc) * cw;
    if (row + 1 >= r->row + r->rows) {
      break;
    }
    const CTUI_WM_TOP_CPU *k = &c->cores[i];
    char label[48];
    if (!k->online) {
      snprintf(label, sizeof label, "%d off", i);
    } else if (k->freq_mhz > 0 && cw - 1 >= 13) {
      snprintf(label, sizeof label, "%-2d %3.0f%% %.1fG", i,
               k->pct < 0 ? 0 : k->pct, k->freq_mhz / 1000.0);
    } else {
      snprintf(label, sizeof label, "%-2d %3.0f%%", i, k->pct < 0 ? 0 : k->pct);
    }
    text(ui, self, comp, row, col, cw - 1, label, st(ui)->fg);
    if (i < ui->core_hist_n) {
      graph(ui, self, comp, &ui->lv.core[i], CTUI_WM_TOP_G_CORE, i, row + 1,
            col, cw - 1, ch - 1, ui->core_hist[i].v, NULL,
            ui->core_hist[i].count);
    }
  }
}

static void cpu_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_TOP_RECT *r) {
  const CTUI_WM_TOP_CPUS *c = &ui->t.cpu;
  char title[256], up[32], p[16];
  ctui_wm_top_uptime(c->uptime_s, up, sizeof up);
  int o = snprintf(title, sizeof title, "CPU \xe2\x80\x94 %s",
                   pct_text(c->total.pct, p, sizeof p));
  if (c->package_c > -273) {
    o += snprintf(title + o, sizeof title - (size_t)o,
                  " \xc2\xb7 %.0f \xc2\xb0"
                  "C",
                  c->package_c);
  }
  o += snprintf(title + o, sizeof title - (size_t)o,
                " \xc2\xb7 load %.2f %.2f %.2f \xc2\xb7 up %s", c->load[0],
                c->load[1], c->load[2], up);
  /* PSI's some avg10 (cpu / memory / io) while it fits whole: the first
   * thing to go when the box narrows */
  if (c->psi_cpu >= 0) {
    char psi[96], m[16] = "-", io[16] = "-";
    if (c->psi_mem >= 0) {
      snprintf(m, sizeof m, "%.1f", c->psi_mem);
    }
    if (c->psi_io >= 0) {
      snprintf(io, sizeof io, "%.1f", c->psi_io);
    }
    snprintf(psi, sizeof psi, " \xc2\xb7 pressure %.1f / %s / %s", c->psi_cpu,
             m, io);
    if (ctui_utf8_width(title) + ctui_utf8_width(psi) + 2 <= r->cols - 4) {
      snprintf(title + o, sizeof title - (size_t)o, "%s", psi);
    }
  }
  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, r, title, &in);
  if (in.rows < 2 || in.cols < 10) {
    return;
  }
  /* the usage meter and its number under it; the total's history beside
   * it, the cores' in a grid at the right */
  int mw = in.cols >= 60 ? 6 : 4;
  text(ui, self, comp, in.row, in.col, mw + 2, "Usage", st(ui)->dim_fg);
  meter(ui, self, comp, in.row + 1, in.col, mw, in.rows - 2, c->total.pct);
  text(ui, self, comp, in.row + in.rows - 1, in.col, mw + 2,
       pct_text(c->total.pct, p, sizeof p), st(ui)->fg);
  int gx = in.col + mw + 2;
  int rest = in.col + in.cols - gx;
  int gw = c->ncores > 1 ? rest * 2 / 5 : rest;
  char head[96];
  snprintf(head, sizeof head,
           "History \xc2\xb7 user %.0f %% \xc2\xb7 kernel "
           "%.0f %%",
           c->total.user_pct < 0 ? 0 : c->total.user_pct,
           c->total.system_pct < 0 ? 0 : c->total.system_pct);
  text(ui, self, comp, in.row, gx, gw, head, st(ui)->dim_fg);
  graph(ui, self, comp, &ui->lv.cpu, CTUI_WM_TOP_G_CPU, 0, in.row + 1, gx, gw,
        in.rows - 1, ui->cpu_hist.v,
        ui->cpu_kern.count == ui->cpu_hist.count ? ui->cpu_kern.v : NULL,
        ui->cpu_hist.count);
  if (c->ncores > 1) {
    CTUI_WM_TOP_RECT cr = {in.row, gx + gw + 2, in.rows, rest - gw - 2};
    cores(ui, self, comp, &cr);
  }
}

static void gpu_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_TOP_RECT *r) {
  if (ui->gpu >= ui->t.gpus.n) {
    return;
  }
  const CTUI_WM_TOP_GPU *g = &ui->t.gpus.gpu[ui->gpu];
  char title[192], p[16];
  int o = snprintf(title, sizeof title, "GPU \xe2\x80\x94 %s", g->name);
  if (g->temp_c > -273) {
    o += snprintf(title + o, sizeof title - (size_t)o,
                  " \xc2\xb7 %.0f \xc2\xb0"
                  "C",
                  g->temp_c);
  }
  if (ui->t.gpus.n > 1) {
    snprintf(title + o, sizeof title - (size_t)o, " \xc2\xb7 %d/%d (g)",
             ui->gpu + 1, ui->t.gpus.n);
  }
  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, r, title, &in);
  if (in.rows < 2 || in.cols < 12) {
    return;
  }
  /* the usage meter; the history (load green, memory controller red);
   * the numbers at the right */
  int mw = in.cols >= 40 ? 6 : 4;
  text(ui, self, comp, in.row, in.col, mw + 2, "Usage", st(ui)->dim_fg);
  meter(ui, self, comp, in.row + 1, in.col, mw, in.rows - 2, g->load);
  text(ui, self, comp, in.row + in.rows - 1, in.col, mw + 2,
       pct_text(g->load, p, sizeof p), st(ui)->fg);
  int nw = in.cols >= 40 ? 20 : 0;
  int gx = in.col + mw + 2, gw = in.col + in.cols - gx - (nw ? nw + 2 : 0);
  if (gw >= 6) {
    char head[64];
    snprintf(head, sizeof head, "History \xc2\xb7 memory controller %.0f %%",
             g->mem_load < 0 ? 0 : g->mem_load);
    text(ui, self, comp, in.row, gx, gw, head, st(ui)->dim_fg);
    graph(ui, self, comp, &ui->lv.gpu, CTUI_WM_TOP_G_GPU, 0, in.row + 1, gx, gw,
          in.rows - 1, ui->gpu_hist.v,
          ui->gpu_mem_hist.count == ui->gpu_hist.count ? ui->gpu_mem_hist.v
                                                       : NULL,
          ui->gpu_hist.count);
  }
  if (!nw) {
    return;
  }
  int nx = in.col + in.cols - nw, row = in.row;
  char line[64], a[16], b[16];
  if (g->vram_total > 0) {
    ctui_wm_top_bytes((double)g->vram_used, a, sizeof a);
    ctui_wm_top_bytes((double)g->vram_total, b, sizeof b);
    snprintf(line, sizeof line, "VRAM %s of %s", a, b);
    text(ui, self, comp, row++, nx, nw, line, st(ui)->title_fg);
    if (row < in.row + in.rows) {
      level(ui, self, comp, row++, nx, nw,
            (int)(g->vram_used * 100 / g->vram_total));
    }
  }
  if (g->power_w >= 0 && row < in.row + in.rows) {
    if (g->power_limit_w > 0) {
      snprintf(line, sizeof line, "Power  %.0f of %.0f W", g->power_w,
               g->power_limit_w);
    } else {
      snprintf(line, sizeof line, "Power  %.0f W", g->power_w);
    }
    text(ui, self, comp, row++, nx, nw, line, st(ui)->fg);
  }
  if (g->clock_mhz > 0 && row < in.row + in.rows) {
    snprintf(line, sizeof line, "Clock  %d MHz", g->clock_mhz);
    text(ui, self, comp, row++, nx, nw, line, st(ui)->fg);
  }
  if (g->mem_clock_mhz > 0 && row < in.row + in.rows) {
    snprintf(line, sizeof line, "Memory %d MHz", g->mem_clock_mhz);
    text(ui, self, comp, row++, nx, nw, line, st(ui)->fg);
  }
  if (g->fan_pct >= 0 && row < in.row + in.rows) {
    snprintf(line, sizeof line, "Fan    %d %%", g->fan_pct);
    text(ui, self, comp, row++, nx, nw, line, st(ui)->fg);
  }
  int on = 0;
  for (int i = 0; i < ui->t.gpus.nprocs; i++) {
    on += ctui_wm_top_proc(&ui->t, ui->t.gpus.procs[i].pid) != NULL;
  }
  if (row < in.row + in.rows) {
    snprintf(line, sizeof line, "%d process%s on it", on, on == 1 ? "" : "es");
    text(ui, self, comp, row, nx, nw, line, st(ui)->dim_fg);
  }
}

static void mem_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_TOP_RECT *r) {
  const CTUI_WM_TOP_MEM *m = &ui->t.mem;
  char title[128], a[16], b[16];
  ctui_wm_top_bytes((double)m->used, a, sizeof a);
  ctui_wm_top_bytes((double)m->total, b, sizeof b);
  snprintf(title, sizeof title, "Memory \xe2\x80\x94 %s of %s", a, b);
  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, r, title, &in);
  if (in.rows < 1 || in.cols < 10 || !m->ok) {
    return;
  }
  double pct = m->total ? (double)m->used * 100.0 / (double)m->total : 0;
  /* the numbers at the right, the meter and the history before them */
  struct {
    const char *name;
    unsigned long long v;
  } rows[] = {{"Used", m->used},
              {"Available", m->available},
              {"Cache", m->cache},
              {"Free", m->free},
              {"Swap", m->swap_total - m->swap_free},
              {"zram", m->zram_used}};
  int nrows = (int)(sizeof rows / sizeof *rows) - (m->zram_orig ? 0 : 1);
  int nw = in.cols >= 40 ? 19 : in.cols;
  int nx = in.col + in.cols - nw;
  for (int i = 0; i < nrows && i < in.rows; i++) {
    char line[48], v[16];
    ctui_wm_top_bytes((double)rows[i].v, v, sizeof v);
    if (i == 4 && m->swap_total) {
      char t[16];
      ctui_wm_top_bytes((double)m->swap_total, t, sizeof t);
      snprintf(line, sizeof line, "%-9s %s/%s", rows[i].name, v, t);
    } else {
      snprintf(line, sizeof line, "%-9s %7s", rows[i].name, v);
    }
    text(ui, self, comp, in.row + i, nx, nw, line,
         i ? st(ui)->fg : st(ui)->title_fg);
  }
  int room = nx - in.col - 2;
  if (room < 8 || in.rows < 2) {
    return;
  }
  int mw = 4;
  meter(ui, self, comp, in.row, in.col, mw, in.rows - 1, pct);
  char p[16];
  text(ui, self, comp, in.row + in.rows - 1, in.col, mw + 2,
       pct_text(pct, p, sizeof p), st(ui)->fg);
  if (room - mw - 2 >= 4) {
    graph(ui, self, comp, &ui->lv.mem, CTUI_WM_TOP_G_MEM, 0, in.row,
          in.col + mw + 2, room - mw - 2, in.rows, ui->mem_hist.v, NULL,
          ui->mem_hist.count);
  }
}

static void disks_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                      const CTUI_WM_TOP_RECT *r) {
  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, r, "Disks", &in);
  if (in.cols < 12) {
    return;
  }
  /* path, a used bar, used/size, the rates */
  int pw = in.cols >= 60 ? 16 : 10, rw = in.cols >= 60 ? 22 : 0,
      uw = in.cols >= 44 ? 11 : 0;
  int bw = in.cols - pw - 1 - uw - rw - (uw ? 1 : 0) - (rw ? 1 : 0);
  for (int i = 0; i < ui->t.ndisks && i < in.rows; i++) {
    const CTUI_WM_TOP_DISK *d = &ui->t.disks[i];
    int row = in.row + i, x = in.col;
    int len = (int)strlen(d->path);
    char tail[64] = "";
    if (len > pw) { /* the end says more than the start: …/nvme */
      snprintf(tail, sizeof tail, "\xe2\x80\xa6%s", d->path + len - (pw - 1));
    }
    text(ui, self, comp, row, x, pw, len > pw ? tail : d->path, st(ui)->fg);
    x += pw + 1;
    unsigned long long used = d->size > d->free ? d->size - d->free : 0;
    int pct = d->size ? (int)(used * 100 / d->size) : 0;
    if (bw >= 4) {
      level(ui, self, comp, row, x, bw, pct);
      x += bw + 1;
    }
    char a[16], b[16], line[64];
    if (uw) {
      ctui_wm_top_bytes((double)used, a, sizeof a);
      ctui_wm_top_bytes((double)d->size, b, sizeof b);
      snprintf(line, sizeof line, "%5s/%-5s", a, b);
      text(ui, self, comp, row, x, uw, line, st(ui)->fg);
      x += uw + 1;
    }
    if (rw && d->read_rate >= 0) {
      ctui_wm_top_bytes(d->read_rate, a, sizeof a);
      ctui_wm_top_bytes(d->write_rate, b, sizeof b);
      snprintf(line, sizeof line, "read %s/s \xc2\xb7 write %s/s", a, b);
      text(ui, self, comp, row, x, rw, line, st(ui)->dim_fg);
    }
  }
}

static void net_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_TOP_RECT *r) {
  const CTUI_WM_TOP_NET *n = ctui_wm_top_net_shown(ui);
  char title[96];
  snprintf(title, sizeof title, "Network \xe2\x80\x94 %s%s",
           n ? n->name : "none",
           ui->t.nnets > 1 ? "  \xe2\x97\x82 \xe2\x96\xb8" : "");
  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, r, title, &in);
  if (!n || in.rows < 1 || in.cols < 10) {
    return;
  }
  /* the numbers under the graph: received in its green, sent in red */
  char a[16], b[16], line[96];
  int lines = in.rows >= 4 ? 2 : 1;
  int shown = 0;
  double scale = ctui_wm_top_scale(&ui->rx, &ui->tx, in.cols * 2, 1024,
                                   ui->lv.rx_pct, ui->lv.tx_pct, &shown);
  int gh = in.rows - lines;
  if (gh >= 1) {
    graph(ui, self, comp, &ui->lv.net, CTUI_WM_TOP_G_NET, 0, in.row, in.col,
          in.cols, gh, ui->lv.rx_pct, ui->lv.tx_pct, shown);
  }
  ctui_wm_top_bytes(n->rx_rate > 0 ? n->rx_rate : 0, a, sizeof a);
  ctui_wm_top_bytes((double)n->rx, b, sizeof b);
  snprintf(line, sizeof line, "\xe2\x96\xbc %s/s received (%s)", a, b);
  int row = in.row + in.rows - lines;
  text(ui, self, comp, row, in.col, in.cols / 2, line, CTUI_COLOR_GREEN);
  ctui_wm_top_bytes(n->tx_rate > 0 ? n->tx_rate : 0, a, sizeof a);
  ctui_wm_top_bytes((double)n->tx, b, sizeof b);
  snprintf(line, sizeof line, "\xe2\x96\xb2 %s/s sent (%s)", a, b);
  if (lines == 2) {
    text(ui, self, comp, row + 1, in.col, in.cols, line, CTUI_COLOR_RED);
    ctui_wm_top_bytes(scale, a, sizeof a);
    snprintf(line, sizeof line, "scale %s/s", a);
    text(ui, self, comp, row, in.col + in.cols - 14, 14, line, st(ui)->dim_fg);
  } else {
    text(ui, self, comp, row, in.col + in.cols / 2, in.cols - in.cols / 2, line,
         CTUI_COLOR_RED);
  }
}

static void procs_box(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                      const CTUI_WM_TOP_RECT *r) {
  char title[256];
  int o = snprintf(title, sizeof title,
                   "Processes \xe2\x80\x94 %d, %d running \xc2\xb7 by %s %s",
                   ui->t.nprocs, ui->t.procs_running,
                   ctui_wm_top_sort_name(ui->pl.sort),
                   ui->pl.desc ? "\xe2\x96\xbc" : "\xe2\x96\xb2");
  if (ui->pl.own_only) {
    o += snprintf(title + o, sizeof title - (size_t)o, " \xc2\xb7 yours");
  }
  if (ui->pl.filter[0] || ui->filtering) {
    snprintf(title + o, sizeof title - (size_t)o, " \xc2\xb7 %d shown",
             ui->pl.count);
  }
  CTUI_WM_TOP_RECT in;
  group(ui, self, comp, r, title, &in);
  /* the filter's line at the bottom inside, while there's one */
  if ((ui->filtering || ui->pl.filter[0]) && in.rows > 2) {
    int row = in.row + in.rows - 1;
    text(ui, self, comp, row, in.col, 8, "Filter:", st(ui)->dim_fg);
    CTUI_CONTROL f = {.kind = CTUI_CONTROL_FIELD, .focused = ui->filtering};
    ctui_style_control(st(ui), self, comp, row, in.col + 8, in.cols - 8, &f,
                       st(ui)->bg);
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
