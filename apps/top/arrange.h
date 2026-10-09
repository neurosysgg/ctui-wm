#ifndef CTUI_WM_TOP_ARRANGE_H
#define CTUI_WM_TOP_ARRANGE_H

/* ctui-top's boxes over the screen, btop's arrangement: the CPU across
 * the top (the GPU beside it, a third), memory, disks and the network
 * stacked on the left below it, the processes on the right. A box toggled off
 * gives its room to the others; one with no room left has rows 0. */

enum {
  CTUI_WM_TOP_BOX_CPU,
  CTUI_WM_TOP_BOX_MEM,
  CTUI_WM_TOP_BOX_DISKS, /* shown with the memory (one key for both) */
  CTUI_WM_TOP_BOX_NET,
  CTUI_WM_TOP_BOX_PROCS,
  CTUI_WM_TOP_BOX_GPU, /* beside the CPU, when there's a card */
  CTUI_WM_TOP_BOXES,
};

/* which are on: 1 << CTUI_WM_TOP_BOX_* */
#define CTUI_WM_TOP_SHOW_ALL                                                   \
  (1u << CTUI_WM_TOP_BOX_CPU | 1u << CTUI_WM_TOP_BOX_MEM |                     \
   1u << CTUI_WM_TOP_BOX_NET | 1u << CTUI_WM_TOP_BOX_PROCS |                   \
   1u << CTUI_WM_TOP_BOX_GPU)

typedef struct {
  int row, col, rows, cols;
} CTUI_WM_TOP_RECT;

/* the boxes over rows x cols cells; ndisks how many disks there are (the
 * disks' box is no taller than they need); the caller leaves the GPU's
 * bit out of shown when there's no card */
void ctui_wm_top_layout(int rows, int cols, unsigned shown, int ndisks,
                        CTUI_WM_TOP_RECT out[CTUI_WM_TOP_BOXES]);

#endif
