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

void ctui_wm_top_layout(int rows, int cols, unsigned shown, int ndisks,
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
  int cpu_cols = !cpu ? 0 : !gpu ? cols : cols * 2 / 3;
  if (cpu) {
    box(&out[CTUI_WM_TOP_BOX_CPU], 0, 0, top, cpu_cols);
  }
  if (gpu) {
    box(&out[CTUI_WM_TOP_BOX_GPU], 0, cpu_cols, top, cols - cpu_cols);
  }
  int h = rows - top;
  int left = !(mem || net) ? 0 : !procs ? cols : max2(30, cols * 42 / 100);
  left = min2(left, cols);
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
      mem_h = min2(MEM_ROWS, h / 3);
      disks_h = min2(disks_want, (h - mem_h) / 2);
    } else { /* the memory's graph takes what the disks don't need */
      disks_h = min2(disks_want, h / 2);
      mem_h = h - disks_h;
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
