#ifndef CTUI_WM_TOP_GRAPHS_H
#define CTUI_WM_TOP_GRAPHS_H

#include <stddef.h>

/* ctui-top's graphs under the pointer (notes/ctop.md c5 D): each frame
 * the boxes say where they drew which graph; the pointer's cell (and
 * pixel) then names a graph and the sample under it. */

typedef enum {
  CTUI_WM_TOP_G_CPU,
  CTUI_WM_TOP_G_CORE,
  CTUI_WM_TOP_G_MEM,
  CTUI_WM_TOP_G_NET,
  CTUI_WM_TOP_G_GPU,
} CTUI_WM_TOP_G_KIND;

typedef struct {
  CTUI_WM_TOP_G_KIND kind;
  int index;                /* a core's number */
  int row, col, cols, rows; /* screen cells */
  int count;                /* the samples it was handed */
  int span;                 /* its GRAPH's span (0: the look's spacing) */
  int drawn;                /* in the look (points by pixel), else a
                             * column of text per sample */
  int big;                  /* the big graph's window */
} CTUI_WM_TOP_GRAPH;

#define CTUI_WM_TOP_GRAPHS 80

typedef struct {
  CTUI_WM_TOP_GRAPH g[CTUI_WM_TOP_GRAPHS];
  int n;
} CTUI_WM_TOP_GRAPH_SET;

/* g remembered (the ones past the set's room aren't) */
void ctui_wm_top_graphs_add(CTUI_WM_TOP_GRAPH_SET *s,
                            const CTUI_WM_TOP_GRAPH *g);
/* the graph drawn last over cell (row, col), or NULL; with big_only
 * only the big window's */
const CTUI_WM_TOP_GRAPH *ctui_wm_top_graphs_at(const CTUI_WM_TOP_GRAPH_SET *s,
                                               int row, int col, int big_only);

/* the index of g's sample under the pointer in column col (a cell of
 * g), pixel column px of the window (-1 unknown: the cell's middle),
 * cells cw x ch px (0: unknown, as text); -1 when there's none there */
int ctui_wm_top_graph_sample(const CTUI_WM_TOP_GRAPH *g, int col, int px,
                             int cw, int ch);

/* "now", "18 s ago", "2:04 ago": back samples before the newest, one
 * every every_ms */
void ctui_wm_top_ago(int back, int every_ms, char *out, size_t cap);

#endif
