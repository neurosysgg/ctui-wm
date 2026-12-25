#include "graphs.h"

#include "look/control.h"

#include <stdio.h>

void ctui_wm_top_graphs_add(CTUI_WM_TOP_GRAPH_SET *set,
                            const CTUI_WM_TOP_GRAPH *graph) {
  if (set->n < CTUI_WM_TOP_GRAPHS) {
    set->g[set->n++] = *graph;
  }
}

const CTUI_WM_TOP_GRAPH *ctui_wm_top_graphs_at(const CTUI_WM_TOP_GRAPH_SET *set,
                                               int row, int col, int big_only) {
  for (int i = set->n - 1; i >= 0; i--) {
    const CTUI_WM_TOP_GRAPH *graph = &set->g[i];
    if ((!big_only || graph->big) && row >= graph->row &&
        row < graph->row + graph->rows && col >= graph->col &&
        col < graph->col + graph->cols) {
      return graph;
    }
  }

  return NULL;
}

int ctui_wm_top_graph_sample(const CTUI_WM_TOP_GRAPH *graph, int col, int px,
                             int cell_w, int cell_h) {
  if (!graph->drawn || cell_w <= 0 || cell_h <= 0) {
    /* text: a column per sample, the newest at the right */
    int i = graph->count - graph->cols + (col - graph->col);
    return i >= 0 && i < graph->count ? i : -1;
  }

  int x = px >= 0 ? px - graph->col * cell_w
                  : (col - graph->col) * cell_w + cell_w / 2;
  CTUI_LOOK_CONTROL control = {
      .kind = CTUI_LOOK_CTL_GRAPH, .count = graph->count, .span = graph->span};
  return ctui_look_graph_at(&control, graph->cols * cell_w,
                            graph->rows * cell_h, x);
}

void ctui_wm_top_ago(int back, int every_ms, char *out, size_t cap) {
  long secs = (long)back * every_ms / 1000;
  if (back <= 0) {
    snprintf(out, cap, "now");
  }

  else if (secs < 60) {
    snprintf(out, cap, "%ld s ago", secs);
  }

  else {
    snprintf(out, cap, "%ld:%02ld ago", secs / 60, secs % 60);
  }
}
