/* ctui-top's boxes over the screen (btop's arrangement). */
#include "arrange.h"

#include <string.h>

/* the memory box beside the network: its meter, graph and numbers */
#define MEM_ROWS 8
#define MIN_ROWS 3 /* a box's edges and a line */

static int min2(int a, int b) { return a < b ? a : b; }
static int max2(int a, int b) { return a > b ? a : b; }

static void box(CTUI_WM_TOP_RECT *r, int row, int col, int rows, int cols) {
  if (rows >= MIN_ROWS && cols >= 8) {
    *r = (CTUI_WM_TOP_RECT){row, col, rows, cols};
  }
}

/* the seam's dragged place over total cells, within [lo, hi]; def when
 * it isn't dragged or there's no room to choose */
static int dragged(const CTUI_WM_TOP_SIZES *sz, int seam, int total, int lo,
                   int hi, int def) {
  if (!sz || !sz->at[seam] || lo > hi) {
    return def;
  }
  int v = (sz->at[seam] * total + 500) / 1000;
  return v < lo ? lo : v > hi ? hi : v;
}

void ctui_wm_top_layout(int rows, int cols, unsigned shown, int ndisks,
                        const CTUI_WM_TOP_SIZES *sz,
                        CTUI_WM_TOP_RECT out[CTUI_WM_TOP_BOXES]) {
  memset(out, 0, sizeof *out * CTUI_WM_TOP_BOXES);
  int cpu = !!(shown & 1u << CTUI_WM_TOP_BOX_CPU);
  int gpu = !!(shown & 1u << CTUI_WM_TOP_BOX_GPU);
  int mem = !!(shown & 1u << CTUI_WM_TOP_BOX_MEM);
  int net = !!(shown & 1u << CTUI_WM_TOP_BOX_NET);
  int procs = !!(shown & 1u << CTUI_WM_TOP_BOX_PROCS);
  int below = mem || net || procs;
  int band = cpu || gpu;
  int top = !band ? 0 : !below ? rows : min2(max2(8, rows * 35 / 100), rows);
  if (band && below) {
    top = dragged(sz, CTUI_WM_TOP_SEAM_BAND, rows, MIN_ROWS, rows - MIN_ROWS,
                  top);
  }
  int cpu_cols = !cpu ? 0 : !gpu ? cols : cols * 2 / 3;
  if (cpu && gpu) {
    cpu_cols = dragged(sz, CTUI_WM_TOP_SEAM_GPU, cols, 8, cols - 8, cpu_cols);
  }
  if (cpu) {
    box(&out[CTUI_WM_TOP_BOX_CPU], 0, 0, top, cpu_cols);
  }
  if (gpu) {
    box(&out[CTUI_WM_TOP_BOX_GPU], 0, cpu_cols, top, cols - cpu_cols);
  }
  int h = rows - top;
  int left = !(mem || net) ? 0 : !procs ? cols : max2(30, cols * 42 / 100);
  left = min2(left, cols);
  if ((mem || net) && procs) {
    left = dragged(sz, CTUI_WM_TOP_SEAM_LEFT, cols, 8, cols - 8, left);
  }
  if (procs) {
    box(&out[CTUI_WM_TOP_BOX_PROCS], top, left, h, cols - left);
  }
  if (!left) {
    return;
  }
  int mem_h = 0, disks_h = 0;
  if (mem) {
    int disks_want = 2 + max2(ndisks, 1);
    if (net) {
      mem_h = dragged(sz, CTUI_WM_TOP_SEAM_MEM, h, MIN_ROWS, h - 2 * MIN_ROWS,
                      min2(MEM_ROWS, h / 3));
      disks_h =
          dragged(sz, CTUI_WM_TOP_SEAM_DISKS, h, MIN_ROWS, h - mem_h - MIN_ROWS,
                  min2(disks_want, (h - mem_h) / 2));
    } else { /* the memory's graph takes what the disks don't need */
      disks_h = min2(disks_want, h / 2);
      mem_h = dragged(sz, CTUI_WM_TOP_SEAM_MEM, h, MIN_ROWS, h - MIN_ROWS,
                      h - disks_h);
      disks_h = h - mem_h;
    }
    if (mem_h < MIN_ROWS) {
      mem_h = 0;
    }
    if (disks_h < MIN_ROWS) {
      disks_h = 0;
    }
    if (!net && !disks_h) {
      mem_h = h;
    }
    box(&out[CTUI_WM_TOP_BOX_MEM], top, 0, mem_h, left);
    box(&out[CTUI_WM_TOP_BOX_DISKS], top + mem_h, 0, disks_h, left);
  }
  if (net) {
    int used = mem_h + disks_h;
    box(&out[CTUI_WM_TOP_BOX_NET], top + used, 0, h - used, left);
  }
}

static int end_row(const CTUI_WM_TOP_RECT *r) { return r->row + r->rows; }

int ctui_wm_top_seam_line(const CTUI_WM_TOP_RECT b[CTUI_WM_TOP_BOXES],
                          int seam) {
  const CTUI_WM_TOP_RECT *cpu = &b[CTUI_WM_TOP_BOX_CPU],
                         *gpu = &b[CTUI_WM_TOP_BOX_GPU],
                         *mem = &b[CTUI_WM_TOP_BOX_MEM],
                         *dk = &b[CTUI_WM_TOP_BOX_DISKS],
                         *net = &b[CTUI_WM_TOP_BOX_NET],
                         *pr = &b[CTUI_WM_TOP_BOX_PROCS];
  int band = cpu->rows ? cpu->rows : gpu->rows;
  int left = mem->rows || dk->rows || net->rows;
  switch (seam) {
  case CTUI_WM_TOP_SEAM_BAND:
    return band && (left || pr->rows) ? band : -1;
  case CTUI_WM_TOP_SEAM_GPU:
    return cpu->rows && gpu->rows ? gpu->col : -1;
  case CTUI_WM_TOP_SEAM_LEFT:
    return left && pr->rows ? pr->col : -1;
  case CTUI_WM_TOP_SEAM_MEM:
    return mem->rows && (dk->rows || net->rows) ? end_row(mem) : -1;
  case CTUI_WM_TOP_SEAM_DISKS:
    return dk->rows && net->rows ? end_row(dk) : -1;
  default:
    return -1;
  }
}

int ctui_wm_top_seam_at(const CTUI_WM_TOP_RECT b[CTUI_WM_TOP_BOXES], int row,
                        int col) {
  /* the left side's width, the band's height: where a seam runs */
  int lw = 0;
  for (int i = CTUI_WM_TOP_BOX_MEM; i <= CTUI_WM_TOP_BOX_NET; i++) {
    lw = b[i].rows ? b[i].cols : lw;
  }
  const CTUI_WM_TOP_RECT *pr = &b[CTUI_WM_TOP_BOX_PROCS];
  int band = b[CTUI_WM_TOP_BOX_CPU].rows ? b[CTUI_WM_TOP_BOX_CPU].rows
                                         : b[CTUI_WM_TOP_BOX_GPU].rows;
  for (int s = 0; s < CTUI_WM_TOP_SEAMS; s++) {
    int at = ctui_wm_top_seam_line(b, s);
    if (at < 0) {
      continue;
    }
    int across = s == CTUI_WM_TOP_SEAM_GPU || s == CTUI_WM_TOP_SEAM_LEFT;
    int on = across ? col == at - 1 || col == at : row == at - 1 || row == at;
    int span = s == CTUI_WM_TOP_SEAM_BAND  ? 1
               : s == CTUI_WM_TOP_SEAM_GPU ? row < band
               : s == CTUI_WM_TOP_SEAM_LEFT
                   ? row >= pr->row && row < end_row(pr)
                   : col < lw;
    if (on && span) {
      return s;
    }
  }
  return -1;
}

void ctui_wm_top_seam_drag(CTUI_WM_TOP_SIZES *sz,
                           const CTUI_WM_TOP_RECT b[CTUI_WM_TOP_BOXES],
                           int rows, int cols, int seam, int line) {
  if (seam < 0 || seam >= CTUI_WM_TOP_SEAMS) {
    return;
  }
  /* what the seam divides: from where, over how many cells */
  int from = 0, total = rows;
  if (seam == CTUI_WM_TOP_SEAM_GPU || seam == CTUI_WM_TOP_SEAM_LEFT) {
    total = cols;
  } else if (seam == CTUI_WM_TOP_SEAM_MEM) {
    from = b[CTUI_WM_TOP_BOX_MEM].row;
    total = rows - from;
  } else if (seam == CTUI_WM_TOP_SEAM_DISKS) {
    from = b[CTUI_WM_TOP_BOX_DISKS].row;
    total = rows - b[CTUI_WM_TOP_BOX_MEM].row;
  }
  if (total <= 0) {
    return;
  }
  int v = ((line - from) * 1000 + total / 2) / total;
  sz->at[seam] = v < 1 ? 1 : v > 999 ? 999 : v;
}
