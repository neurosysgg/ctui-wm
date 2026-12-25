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

/* the lines between the boxes the user drags (ctui-mus's splitters) */
enum {
  CTUI_WM_TOP_SEAM_BAND,  /* the CPU and GPU above, the rest below */
  CTUI_WM_TOP_SEAM_GPU,   /* the CPU | the GPU */
  CTUI_WM_TOP_SEAM_LEFT,  /* memory, disks, network | the processes */
  CTUI_WM_TOP_SEAM_MEM,   /* the memory above the disks (or the network) */
  CTUI_WM_TOP_SEAM_DISKS, /* the disks above the network */
  CTUI_WM_TOP_SEAMS,
};

/* where the seams were dragged to, in thousandths of what they divide (the
 * band of the rows, the GPU's and the left side's of the columns, memory
 * and disks of the rows below the band), so a resize keeps the
 * proportions; 0 = btop's place. Kept for the session. */
typedef struct {
  int at[CTUI_WM_TOP_SEAMS];
} CTUI_WM_TOP_SIZES;

/* the boxes over rows x cols cells; ndisks how many disks there are (the
 * disks' box is no taller than they need, unless dragged); the caller
 * leaves the GPU's bit out of shown when there's no card; sizes NULL:
 * none dragged. A dragged seam still leaves each side a box. */
void ctui_wm_top_layout(int rows, int cols, unsigned shown, int ndisks,
                        const CTUI_WM_TOP_SIZES *sizes,
                        CTUI_WM_TOP_RECT out[CTUI_WM_TOP_BOXES]);

/* the seam whose edge cells (the box's border either side of it) hold
 * row, col in a layout b: its CTUI_WM_TOP_SEAM_*, or -1 */
int ctui_wm_top_seam_at(const CTUI_WM_TOP_RECT boxes[CTUI_WM_TOP_BOXES],
                        int row, int col);

/* the seam's line (the first row or column past it) in b: -1 if it's not
 * there */
int ctui_wm_top_seam_line(const CTUI_WM_TOP_RECT boxes[CTUI_WM_TOP_BOXES],
                          int seam);

/* seam moved so its line is at line (in the rows x cols b was laid out
 * over): sizes->at[seam] set to it (the layout clamps it) */
void ctui_wm_top_seam_drag(CTUI_WM_TOP_SIZES *sizes,
                           const CTUI_WM_TOP_RECT boxes[CTUI_WM_TOP_BOXES],
                           int rows, int cols, int seam, int line);

#endif
