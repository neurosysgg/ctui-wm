#include "graphs.h"

#include "look/control.h"

#include <stdio.h>

void ctui_wm_top_graphs_add(CTUI_WM_TOP_GRAPH_SET *s,
                            const CTUI_WM_TOP_GRAPH *g) {
  if (s->n < CTUI_WM_TOP_GRAPHS) {
    s->g[s->n++] = *g;
  }
}

const CTUI_WM_TOP_GRAPH *ctui_wm_top_graphs_at(const CTUI_WM_TOP_GRAPH_SET *s,
                                               int row, int col, int big_only) {
  for (int i = s->n - 1; i >= 0; i--) {
    const CTUI_WM_TOP_GRAPH *g = &s->g[i];
    if ((!big_only || g->big) && row >= g->row && row < g->row + g->rows &&
        col >= g->col && col < g->col + g->cols) {
      return g;
    }
  }
  return NULL;
}

int ctui_wm_top_graph_sample(const CTUI_WM_TOP_GRAPH *g, int col, int px,
                             int cw, int ch) {
  if (!g->drawn || cw <= 0 || ch <= 0) {
    /* text: a column per sample, the newest at the right */
    int i = g->count - g->cols + (col - g->col);
    return i >= 0 && i < g->count ? i : -1;
  }
  int x = px >= 0 ? px - g->col * cw : (col - g->col) * cw + cw / 2;
  CTUI_LOOK_CONTROL c = {
      .kind = CTUI_LOOK_CTL_GRAPH, .count = g->count, .span = g->span};
  return ctui_look_graph_at(&c, g->cols * cw, g->rows * ch, x);
}

void ctui_wm_top_ago(int back, int every_ms, char *out, size_t cap) {
  long s = (long)back * every_ms / 1000;
  if (back <= 0) {
    snprintf(out, cap, "now");
  } else if (s < 60) {
    snprintf(out, cap, "%ld s ago", s);
  } else {
    snprintf(out, cap, "%ld:%02ld ago", s / 60, s % 60);
  }
}
