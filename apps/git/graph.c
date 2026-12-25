/* ctui-git's commit graph: see graph.h */
#define _GNU_SOURCE

#include "graph.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a lane's part in the row being laid out */
enum { K_NONE, K_END, K_TEE, K_DOWN };

static int lane_alloc(CTUI_WM_GIT_GRAPH *graph) {
  for (int i = 0; i < graph->count; i++) {
    if (!graph->lanes[i].want[0] && graph->lanes[i].freed_row != graph->row) {
      return i;
    }
  }

  if (graph->count == graph->cap) {
    int cap = graph->cap ? graph->cap * 2 : 8;
    CTUI_WM_GIT_LANE *lane = realloc(graph->lanes, cap * sizeof *lane);

    if (!lane) {
      return -1;
    }

    graph->lanes = lane;
    graph->cap = cap;
  }

  CTUI_WM_GIT_LANE *git_lane = &graph->lanes[graph->count];
  git_lane->want[0] = '\0';
  git_lane->freed_row = -1;
  git_lane->color = 0;

  return graph->count++;
}

static unsigned char color_next(CTUI_WM_GIT_GRAPH *graph) {
  graph->next_color = graph->next_color % CTUI_WM_GIT_COLORS + 1;
  return graph->next_color;
}

static void want(CTUI_WM_GIT_LANE *lane, const char *hash) {
  snprintf(lane->want, sizeof lane->want, "%s", hash);
}

static int find(const CTUI_WM_GIT_GRAPH *graph, const char *hash) {
  for (int i = 0; i < graph->count; i++) {
    if (graph->lanes[i].want[0] &&
        !strncmp(graph->lanes[i].want, hash, CTUI_WM_GIT_HASH - 1)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_git_graph_add(CTUI_WM_GIT_GRAPH *graph, const char *hash,
                          const char *const *parents, int parent_count,
                          CTUI_WM_GIT_GCELL **cells, int *total, int *col_out) {
  *cells = NULL;
  *total = 0;
  int col = find(graph, hash);

  if (col < 0) {
    col = lane_alloc(graph);
    if (col < 0) {
      return -1;
    }

    graph->lanes[col].color = color_next(graph);
  }

  /* every lane may take part: at most the lanes now + one per parent */
  int room = graph->count + parent_count + 1;
  unsigned char *kind = calloc(room, 2);

  if (!kind) {
    return -1;
  }

  unsigned char *kcolor = kind + room;
  int hi = col;
  int lo = col;

  for (int i = 0; i < graph->count; i++) {
    if (i != col && graph->lanes[i].want[0] &&
        !strncmp(graph->lanes[i].want, hash, CTUI_WM_GIT_HASH - 1)) {
      kind[i] = K_END;
      kcolor[i] = graph->lanes[i].color;
      graph->lanes[i].want[0] = '\0';
      graph->lanes[i].freed_row = graph->row;
      lo = i < lo ? i : lo;
      hi = i > hi ? i : hi;
    }
  }

  unsigned char col_color = graph->lanes[col].color;
  if (parent_count > 0) {
    want(&graph->lanes[col], parents[0]);
  }

  else {
    graph->lanes[col].want[0] = '\0';
    graph->lanes[col].freed_row = graph->row;
  }

  for (int parent = 1; parent < parent_count; parent++) {
    int found = find(graph, parents[parent]);
    if (found == col) {
      continue; /* the same parent twice */
    }

    int cell_kind = K_TEE;
    if (found < 0) {
      found = lane_alloc(graph);
      if (found < 0) {
        free(kind);
        return -1;
      }

      want(&graph->lanes[found], parents[parent]);
      graph->lanes[found].color = color_next(graph);
      cell_kind = K_DOWN;
    }

    kind[found] = cell_kind;
    kcolor[found] = graph->lanes[found].color;
    lo = found < lo ? found : lo;
    hi = found > hi ? found : hi;
  }

  int count = hi + 1;
  for (int i = count; i < graph->count; i++) {
    if (graph->lanes[i].want[0]) {
      count = i + 1;
    }
  }

  CTUI_WM_GIT_GCELL *cell = calloc(count, sizeof *cell);
  if (!cell) {
    free(kind);
    return -1;
  }

  for (int i = 0; i < count; i++) {
    int right = i > col;
    if (i == col) {
      cell[i].glyph = CTUI_WM_GIT_G_COMMIT;
      cell[i].color = col_color;
    }

    else if (kind[i] == K_END) {
      cell[i].glyph = right ? CTUI_WM_GIT_G_UP_LEFT : CTUI_WM_GIT_G_UP_RIGHT;
      cell[i].color = kcolor[i];
    }

    else if (kind[i] == K_TEE) {
      cell[i].glyph = right ? CTUI_WM_GIT_G_TEE_LEFT : CTUI_WM_GIT_G_TEE_RIGHT;
      cell[i].color = kcolor[i];
    }

    else if (kind[i] == K_DOWN) {
      cell[i].glyph =
          right ? CTUI_WM_GIT_G_DOWN_LEFT : CTUI_WM_GIT_G_DOWN_RIGHT;
      cell[i].color = kcolor[i];
    }

    else if (graph->lanes[i].want[0]) {
      cell[i].glyph =
          i > lo && i < hi ? CTUI_WM_GIT_G_CROSS : CTUI_WM_GIT_G_VERT;
      cell[i].color = graph->lanes[i].color;
    }

    if (i < lo || i >= hi) {
      continue;
    }

    /* the gap i..i+1 belongs to the line from the next lane outwards */
    unsigned char colour = col_color;
    if (i >= col) {
      for (int j = i + 1; j <= hi; j++) {
        if (kind[j]) {
          colour = kcolor[j];
          break;
        }
      }
    }

    else {
      for (int j = i; j >= lo; j--) {
        if (kind[j]) {
          colour = kcolor[j];
          break;
        }
      }
    }

    cell[i].fill = CTUI_WM_GIT_G_HORIZ;
    cell[i].fill_color = colour;

    if (i != col && !cell[i].glyph) {
      cell[i].glyph = CTUI_WM_GIT_G_HORIZ;
      cell[i].color = colour;
    }
  }

  free(kind);
  while (graph->count > 0 && !graph->lanes[graph->count - 1].want[0]) {
    graph->count--;
  }

  graph->row++;
  *cells = cell;
  *total = count;
  *col_out = col;

  return 0;
}

void ctui_wm_git_graph_free(CTUI_WM_GIT_GRAPH *graph) {
  free(graph->lanes);
  *graph = (CTUI_WM_GIT_GRAPH){0};
}
