/* ctui-top's big graph: one of the boxes' graphs (a click on it) in a 95
 * window of its own, its whole history across it (8 minutes at 2 s),
 * the scale at the left, the time under it; the pointer reads it as it
 * does the small ones. Esc closes. */
#define _GNU_SOURCE
#include "top_internal.h"

#include <stdio.h>
#include <string.h>

int g_big_open;
static CTUI_WM_TOP_G_KIND g_kind;
static int g_index;
static CTUI_DRAWN_LIVE g_lv;
static unsigned char g_rx_big[CTUI_WM_TOP_HIST], g_tx_big[CTUI_WM_TOP_HIST];
/* the window's cells, the last render's (a click outside closes it) */
static int g_row, g_col, g_rows, g_cols;

static const CTUI_STYLE *st(void) { return &g_sh.style; }

void ctui_wm_top_big_open(const CTUI_WM_TOP_GRAPH *g) {
  g_big_open = 1;
  g_kind = g->kind;
  g_index = g->index;
}

void ctui_wm_top_big_close(void) {
  g_big_open = 0;
  ctui_drawn_live_free(&g_lv);
}

int ctui_wm_top_big_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_ENTER ||
      (kp->type == CTUI_KEY_CHAR && kp->ch == 'q')) {
    ctui_wm_top_big_close();
  }
  return 1;
}

int ctui_wm_top_big_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  if (m->action == CTUI_MOUSE_PRESS &&
      (m->row < g_row || m->row >= g_row + g_rows || m->col < g_col ||
       m->col >= g_col + g_cols)) {
    ctui_wm_top_big_close();
    return 1;
  }
  return 0;
}

/* the graph's samples (v2 NULL: one line), how many; NULL when the
 * graph isn't there any more (a core gone, no card) */
static const unsigned char *samples(const unsigned char **v2, int *count,
                                    double *scale) {
  const CTUI_WM_TOP_RING *a = NULL, *b = NULL;
  *v2 = NULL;
  *scale = 0;
  switch (g_kind) {
  case CTUI_WM_TOP_G_CPU:
    a = &g_cpu_hist;
    b = &g_cpu_kern;
    break;
  case CTUI_WM_TOP_G_CORE:
    a = g_index < g_core_hist_n ? &g_core_hist[g_index] : NULL;
    break;
  case CTUI_WM_TOP_G_MEM:
    a = &g_mem_hist;
    break;
  case CTUI_WM_TOP_G_GPU:
    a = g_gpu < g_t.gpus.n ? &g_gpu_hist : NULL;
    b = &g_gpu_mem_hist;
    break;
  case CTUI_WM_TOP_G_NET:
    *scale = ctui_wm_top_scale(&g_rx, &g_tx, CTUI_WM_TOP_HIST, 1024, g_rx_big,
                               g_tx_big, count);
    *v2 = g_tx_big;
    return g_rx_big;
  }
  if (!a) {
    return NULL;
  }
  *count = a->count;
  if (b && b->count == a->count) {
    *v2 = b->v;
  }
  return a->v;
}

static void title(char *out, size_t cap) {
  switch (g_kind) {
  case CTUI_WM_TOP_G_CPU:
    snprintf(out, cap, "CPU \xe2\x80\x94 History");
    break;
  case CTUI_WM_TOP_G_CORE:
    snprintf(out, cap, "CPU %d \xe2\x80\x94 History", g_index);
    break;
  case CTUI_WM_TOP_G_MEM:
    snprintf(out, cap, "Memory \xe2\x80\x94 History");
    break;
  case CTUI_WM_TOP_G_GPU:
    snprintf(out, cap, "%s \xe2\x80\x94 History",
             g_gpu < g_t.gpus.n ? g_t.gpus.gpu[g_gpu].name : "GPU");
    break;
  case CTUI_WM_TOP_G_NET:
    snprintf(out, cap, "Network \xe2\x80\x94 %s", g_net[0] ? g_net : "none");
    break;
  }
}

/* a scale mark: "100 %" or a rate ("1.0M/s") at pct of the scale */
static void mark(double scale, int pct, char *out, size_t cap) {
  if (g_kind != CTUI_WM_TOP_G_NET) {
    snprintf(out, cap, "%d %%", pct);
    return;
  }
  char b[16];
  ctui_wm_top_bytes(scale * pct / 100, b, sizeof b);
  snprintf(out, cap, pct ? "%s/s" : "0", b);
}

void ctui_wm_top_big_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!g_big_open) {
    return;
  }
  int w = self->w - 8 < 120 ? self->w - 8 : 120;
  int h = self->h - 6 < 30 ? self->h - 6 : 30;
  if (w < 40 || h < 10) {
    return;
  }
  int row = (self->h - h) / 2, col = (self->w - w) / 2;
  g_row = self->y + row;
  g_col = self->x + col;
  g_rows = h;
  g_cols = w;
  char t[160];
  title(t, sizeof t);
  ctui_wm_appshell_box(&g_sh, self, comp, row, col, w, h, t, "Esc close");
  const unsigned char *v2;
  int count = 0;
  double scale;
  const unsigned char *v = samples(&v2, &count, &scale);
  if (!v) {
    ctui_widget_puts_cut(self, comp, row + 2, col + 3, "It's gone.", w - 6,
                         st()->fg, st()->bg);
    return;
  }
  /* the scale's column, the graph, the time under it */
  char m[32];
  int sw = 0;
  for (int pct = 0; pct <= 100; pct += 50) {
    mark(scale, pct, m, sizeof m);
    int mw = ctui_utf8_width(m);
    sw = mw > sw ? mw : sw;
  }
  int gr = row + 2, gc = col + 3 + sw + 1, gw = w - 6 - sw - 1, gh = h - 6;
  for (int pct = 0; pct <= 100; pct += 50) {
    mark(scale, pct, m, sizeof m);
    int r = gr + (gh - 1) - (gh - 1) * pct / 100;
    ctui_widget_puts_cut(self, comp, r, gc - 1 - ctui_utf8_width(m), m, sw,
                         st()->dim_fg, st()->bg);
  }
  CTUI_WM_TOP_GRAPH what = {
      .kind = g_kind, .index = g_index, .span = CTUI_WM_TOP_HIST, .big = 1};
  ctui_wm_top_graph(self, comp, &g_lv, &what, gr, gc, gw, gh, v, v2, count);
  /* how far back its left edge reaches: as many as fit, at most all */
  const CTUI_WM_TOP_GRAPH *g = g_graphs.n ? &g_graphs.g[g_graphs.n - 1] : NULL;
  int fit = g && g->big && g->drawn ? CTUI_WM_TOP_HIST : gw;
  char ago[32], now[] = "now";
  ctui_wm_top_ago((count < fit ? count : fit) - 1, g_every_ms, ago, sizeof ago);
  ctui_widget_puts_cut(self, comp, gr + gh, gc, ago, gw, st()->dim_fg,
                       st()->bg);
  ctui_widget_puts_cut(self, comp, gr + gh, gc + gw - 3, now, 3, st()->dim_fg,
                       st()->bg);
}
