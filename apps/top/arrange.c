/* ctui-top's boxes over the screen (btop's arrangement). */
#include "arrange.h"

#include <string.h>

/* the memory box beside the network: its meter, graph and numbers */
#define MEM_ROWS 8
#define MIN_ROWS 3 /* a box's edges and a line */

static int min2(int a, int b) { return a < b ? a : b; }
static int max2(int a, int b) { return a > b ? a : b; }

static void box(CTUI_WM_TOP_RECT *rect, int row, int col, int rows, int cols) {
  if (rows >= MIN_ROWS && cols >= 8) {
    *rect = (CTUI_WM_TOP_RECT){row, col, rows, cols};
  }
}

/* the seam's dragged place over total cells, within [lo, hi]; def when
 * it isn't dragged or there's no room to choose */
static int dragged(const CTUI_WM_TOP_SIZES *sizes, int seam, int total, int lo,
                   int hi, int def) {
  if (!sizes || !sizes->at[seam] || lo > hi) {
    return def;
  }

  int value = (sizes->at[seam] * total + 500) / 1000;
  return value < lo ? lo : value > hi ? hi : value;
}

void ctui_wm_top_layout(int rows, int cols, unsigned shown, int ndisks,
                        const CTUI_WM_TOP_SIZES *sizes,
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
    top = dragged(sizes, CTUI_WM_TOP_SEAM_BAND, rows, MIN_ROWS, rows - MIN_ROWS,
                  top);
  }

  int cpu_cols = !cpu ? 0 : !gpu ? cols : cols * 2 / 3;
  if (cpu && gpu) {
    cpu_cols =
        dragged(sizes, CTUI_WM_TOP_SEAM_GPU, cols, 8, cols - 8, cpu_cols);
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
    left = dragged(sizes, CTUI_WM_TOP_SEAM_LEFT, cols, 8, cols - 8, left);
  }

  if (procs) {
    box(&out[CTUI_WM_TOP_BOX_PROCS], top, left, h, cols - left);
  }

  if (!left) {
    return;
  }

  int mem_h = 0;
  int disks_h = 0;

  if (mem) {
    int disks_want = 2 + max2(ndisks, 1);
    if (net) {
      mem_h = dragged(sizes, CTUI_WM_TOP_SEAM_MEM, h, MIN_ROWS,
                      h - 2 * MIN_ROWS, min2(MEM_ROWS, h / 3));
      disks_h =
          dragged(sizes, CTUI_WM_TOP_SEAM_DISKS, h, MIN_ROWS,
                  h - mem_h - MIN_ROWS, min2(disks_want, (h - mem_h) / 2));
    }

    else {
      /* the memory's graph takes what the disks don't need */
      disks_h = min2(disks_want, h / 2);
      mem_h = dragged(sizes, CTUI_WM_TOP_SEAM_MEM, h, MIN_ROWS, h - MIN_ROWS,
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

static int end_row(const CTUI_WM_TOP_RECT *rect) {
  return rect->row + rect->rows;
}

int ctui_wm_top_seam_line(const CTUI_WM_TOP_RECT boxes[CTUI_WM_TOP_BOXES],
                          int seam) {
  const CTUI_WM_TOP_RECT *cpu = &boxes[CTUI_WM_TOP_BOX_CPU];
  const CTUI_WM_TOP_RECT *gpu = &boxes[CTUI_WM_TOP_BOX_GPU];
  const CTUI_WM_TOP_RECT *mem = &boxes[CTUI_WM_TOP_BOX_MEM];
  const CTUI_WM_TOP_RECT *disks_box = &boxes[CTUI_WM_TOP_BOX_DISKS];
  const CTUI_WM_TOP_RECT *net = &boxes[CTUI_WM_TOP_BOX_NET];
  const CTUI_WM_TOP_RECT *procs_box = &boxes[CTUI_WM_TOP_BOX_PROCS];
  int band = cpu->rows ? cpu->rows : gpu->rows;
  int left = mem->rows || disks_box->rows || net->rows;

  switch (seam) {
  case CTUI_WM_TOP_SEAM_BAND:
    return band && (left || procs_box->rows) ? band : -1;
  case CTUI_WM_TOP_SEAM_GPU:
    return cpu->rows && gpu->rows ? gpu->col : -1;
  case CTUI_WM_TOP_SEAM_LEFT:
    return left && procs_box->rows ? procs_box->col : -1;
  case CTUI_WM_TOP_SEAM_MEM:
    return mem->rows && (disks_box->rows || net->rows) ? end_row(mem) : -1;
  case CTUI_WM_TOP_SEAM_DISKS:
    return disks_box->rows && net->rows ? end_row(disks_box) : -1;
  default:
    return -1;
  }
}

int ctui_wm_top_seam_at(const CTUI_WM_TOP_RECT boxes[CTUI_WM_TOP_BOXES],
                        int row, int col) {
  /* the left side's width, the band's height: where a seam runs */
  int line_w = 0;
  for (int i = CTUI_WM_TOP_BOX_MEM; i <= CTUI_WM_TOP_BOX_NET; i++) {
    line_w = boxes[i].rows ? boxes[i].cols : line_w;
  }

  const CTUI_WM_TOP_RECT *procs_box = &boxes[CTUI_WM_TOP_BOX_PROCS];
  int band = boxes[CTUI_WM_TOP_BOX_CPU].rows ? boxes[CTUI_WM_TOP_BOX_CPU].rows
                                             : boxes[CTUI_WM_TOP_BOX_GPU].rows;

  for (int seam_at = 0; seam_at < CTUI_WM_TOP_SEAMS; seam_at++) {
    int at = ctui_wm_top_seam_line(boxes, seam_at);
    if (at < 0) {
      continue;
    }

    int across =
        seam_at == CTUI_WM_TOP_SEAM_GPU || seam_at == CTUI_WM_TOP_SEAM_LEFT;
    int on = across ? col == at - 1 || col == at : row == at - 1 || row == at;
    int span = seam_at == CTUI_WM_TOP_SEAM_BAND  ? 1
               : seam_at == CTUI_WM_TOP_SEAM_GPU ? row < band
               : seam_at == CTUI_WM_TOP_SEAM_LEFT
                   ? row >= procs_box->row && row < end_row(procs_box)
                   : col < line_w;

    if (on && span) {
      return seam_at;
    }
  }

  return -1;
}

void ctui_wm_top_seam_drag(CTUI_WM_TOP_SIZES *sizes,
                           const CTUI_WM_TOP_RECT boxes[CTUI_WM_TOP_BOXES],
                           int rows, int cols, int seam, int line) {
  if (seam < 0 || seam >= CTUI_WM_TOP_SEAMS) {
    return;
  }

  /* what the seam divides: from where, over how many cells */
  int from = 0;
  int total = rows;

  if (seam == CTUI_WM_TOP_SEAM_GPU || seam == CTUI_WM_TOP_SEAM_LEFT) {
    total = cols;
  }

  else if (seam == CTUI_WM_TOP_SEAM_MEM) {
    from = boxes[CTUI_WM_TOP_BOX_MEM].row;
    total = rows - from;
  }

  else if (seam == CTUI_WM_TOP_SEAM_DISKS) {
    from = boxes[CTUI_WM_TOP_BOX_DISKS].row;
    total = rows - boxes[CTUI_WM_TOP_BOX_MEM].row;
  }

  if (total <= 0) {
    return;
  }

  int value = ((line - from) * 1000 + total / 2) / total;
  sizes->at[seam] = value < 1 ? 1 : value > 999 ? 999 : value;
}
