/* ctui-git's commit graph: see graph.h */
#define _GNU_SOURCE

#include "graph.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a lane's part in the row being laid out */
enum { K_NONE, K_END, K_TEE, K_DOWN };

static int lane_alloc(CTUI_WM_GIT_GRAPH *g) {
  for (int i = 0; i < g->count; i++) {
    if (!g->lanes[i].want[0] && g->lanes[i].freed_row != g->row) {
      return i;
    }
  }
  if (g->count == g->cap) {
    int cap = g->cap ? g->cap * 2 : 8;
    CTUI_WM_GIT_LANE *l = realloc(g->lanes, cap * sizeof *l);
    if (!l) {
      return -1;
    }
    g->lanes = l;
    g->cap = cap;
  }
  CTUI_WM_GIT_LANE *l = &g->lanes[g->count];
  l->want[0] = '\0';
  l->freed_row = -1;
  l->color = 0;
  return g->count++;
}

static unsigned char color_next(CTUI_WM_GIT_GRAPH *g) {
  g->next_color = g->next_color % CTUI_WM_GIT_COLORS + 1;
  return g->next_color;
}

static void want(CTUI_WM_GIT_LANE *l, const char *hash) {
  snprintf(l->want, sizeof l->want, "%s", hash);
}

static int find(const CTUI_WM_GIT_GRAPH *g, const char *hash) {
  for (int i = 0; i < g->count; i++) {
    if (g->lanes[i].want[0] && !strncmp(g->lanes[i].want, hash,
                                        CTUI_WM_GIT_HASH - 1)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_git_graph_add(CTUI_WM_GIT_GRAPH *g, const char *hash,
                          const char *const *parents, int parent_count,
                          CTUI_WM_GIT_GCELL **cells, int *n, int *col_out) {
  *cells = NULL;
  *n = 0;
  int col = find(g, hash);
  if (col < 0) {
    col = lane_alloc(g);
    if (col < 0) {
      return -1;
    }
    g->lanes[col].color = color_next(g);
  }
  /* every lane may take part: at most the lanes now + one per parent */
  int room = g->count + parent_count + 1;
  unsigned char *kind = calloc(room, 2);
  if (!kind) {
    return -1;
  }
  unsigned char *kcolor = kind + room;
  int hi = col, lo = col;
  for (int i = 0; i < g->count; i++) {
    if (i != col && g->lanes[i].want[0] &&
        !strncmp(g->lanes[i].want, hash, CTUI_WM_GIT_HASH - 1)) {
      kind[i] = K_END;
      kcolor[i] = g->lanes[i].color;
      g->lanes[i].want[0] = '\0';
      g->lanes[i].freed_row = g->row;
      lo = i < lo ? i : lo;
      hi = i > hi ? i : hi;
    }
  }
  unsigned char col_color = g->lanes[col].color;
  if (parent_count > 0) {
    want(&g->lanes[col], parents[0]);
  } else {
    g->lanes[col].want[0] = '\0';
    g->lanes[col].freed_row = g->row;
  }
  for (int p = 1; p < parent_count; p++) {
    int k = find(g, parents[p]);
    if (k == col) {
      continue; /* the same parent twice */
    }
    int kd = K_TEE;
    if (k < 0) {
      k = lane_alloc(g);
      if (k < 0) {
        free(kind);
        return -1;
      }
      want(&g->lanes[k], parents[p]);
      g->lanes[k].color = color_next(g);
      kd = K_DOWN;
    }
    kind[k] = kd;
    kcolor[k] = g->lanes[k].color;
    lo = k < lo ? k : lo;
    hi = k > hi ? k : hi;
  }
  int count = hi + 1;
  for (int i = count; i < g->count; i++) {
    if (g->lanes[i].want[0]) {
      count = i + 1;
    }
  }
  CTUI_WM_GIT_GCELL *c = calloc(count, sizeof *c);
  if (!c) {
    free(kind);
    return -1;
  }
  for (int i = 0; i < count; i++) {
    int right = i > col;
    if (i == col) {
      c[i].glyph = CTUI_WM_GIT_G_COMMIT;
      c[i].color = col_color;
    } else if (kind[i] == K_END) {
      c[i].glyph = right ? CTUI_WM_GIT_G_UP_LEFT : CTUI_WM_GIT_G_UP_RIGHT;
      c[i].color = kcolor[i];
    } else if (kind[i] == K_TEE) {
      c[i].glyph = right ? CTUI_WM_GIT_G_TEE_LEFT : CTUI_WM_GIT_G_TEE_RIGHT;
      c[i].color = kcolor[i];
    } else if (kind[i] == K_DOWN) {
      c[i].glyph = right ? CTUI_WM_GIT_G_DOWN_LEFT
                         : CTUI_WM_GIT_G_DOWN_RIGHT;
      c[i].color = kcolor[i];
    } else if (g->lanes[i].want[0]) {
      c[i].glyph = i > lo && i < hi ? CTUI_WM_GIT_G_CROSS
                                    : CTUI_WM_GIT_G_VERT;
      c[i].color = g->lanes[i].color;
    }
    if (i < lo || i >= hi) {
      continue;
    }
    /* the gap i..i+1 belongs to the line from the next lane outwards */
    unsigned char fc = col_color;
    if (i >= col) {
      for (int j = i + 1; j <= hi; j++) {
        if (kind[j]) {
          fc = kcolor[j];
          break;
        }
      }
    } else {
      for (int j = i; j >= lo; j--) {
        if (kind[j]) {
          fc = kcolor[j];
          break;
        }
      }
    }
    c[i].fill = CTUI_WM_GIT_G_HORIZ;
    c[i].fill_color = fc;
    if (i != col && !c[i].glyph) {
      c[i].glyph = CTUI_WM_GIT_G_HORIZ;
      c[i].color = fc;
    }
  }
  free(kind);
  while (g->count > 0 && !g->lanes[g->count - 1].want[0]) {
    g->count--;
  }
  g->row++;
  *cells = c;
  *n = count;
  *col_out = col;
  return 0;
}

void ctui_wm_git_graph_free(CTUI_WM_GIT_GRAPH *g) {
  free(g->lanes);
  *g = (CTUI_WM_GIT_GRAPH){0};
}
