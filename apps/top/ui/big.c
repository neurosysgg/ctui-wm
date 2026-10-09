/* ctui-top's big graph: one of the boxes' graphs (a click on it) in a 95
 * window of its own, its whole history across it (8 minutes at 2 s),
 * the scale at the left, the time under it; the pointer reads it as it
 * does the small ones. Esc closes. */
#define _GNU_SOURCE
#include "top_internal.h"

#include <stdio.h>
#include <string.h>

static const CTUI_STYLE *st(TOP_UI *ui) { return &ui->sh.style; }

void ctui_wm_top_big_open(TOP_UI *ui, const CTUI_WM_TOP_GRAPH *g) {
  ui->big.open = 1;
  ui->big.kind = g->kind;
  ui->big.index = g->index;
}

void ctui_wm_top_big_close(TOP_UI *ui) {
  ui->big.open = 0;
  ctui_drawn_live_free(&ui->big.lv);
}

int ctui_wm_top_big_key(TOP_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_ENTER ||
      (kp->type == CTUI_KEY_CHAR && kp->ch == 'q')) {
    ctui_wm_top_big_close(ui);
  }
  return 1;
}

int ctui_wm_top_big_mouse(TOP_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  if (m->action == CTUI_MOUSE_PRESS &&
      (m->row < ui->big.row || m->row >= ui->big.row + ui->big.rows ||
       m->col < ui->big.col || m->col >= ui->big.col + ui->big.cols)) {
    ctui_wm_top_big_close(ui);
    return 1;
  }
  return 0;
}

/* the graph's samples (v2 NULL: one line), how many; NULL when the
 * graph isn't there any more (a core gone, no card) */
static const unsigned char *samples(TOP_UI *ui, const unsigned char **v2,
                                    int *count, double *scale) {
  const CTUI_WM_TOP_RING *a = NULL, *b = NULL;
  *v2 = NULL;
  *scale = 0;
  switch (ui->big.kind) {
  case CTUI_WM_TOP_G_CPU:
    a = &ui->cpu_hist;
    b = &ui->cpu_kern;
    break;
  case CTUI_WM_TOP_G_CORE:
    a = ui->big.index < ui->core_hist_n ? &ui->core_hist[ui->big.index] : NULL;
    break;
  case CTUI_WM_TOP_G_MEM:
    a = &ui->mem_hist;
    break;
  case CTUI_WM_TOP_G_GPU:
    a = ui->gpu < ui->t.gpus.n ? &ui->gpu_hist : NULL;
    b = &ui->gpu_mem_hist;
    break;
  case CTUI_WM_TOP_G_NET:
    *scale = ctui_wm_top_scale(&ui->rx, &ui->tx, CTUI_WM_TOP_HIST, 1024,
                               ui->big.rx, ui->big.tx, count);
    *v2 = ui->big.tx;
    return ui->big.rx;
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

static void title(TOP_UI *ui, char *out, size_t cap) {
  switch (ui->big.kind) {
  case CTUI_WM_TOP_G_CPU:
    snprintf(out, cap, "CPU \xe2\x80\x94 History");
    break;
  case CTUI_WM_TOP_G_CORE:
    snprintf(out, cap, "CPU %d \xe2\x80\x94 History", ui->big.index);
    break;
  case CTUI_WM_TOP_G_MEM:
    snprintf(out, cap, "Memory \xe2\x80\x94 History");
    break;
  case CTUI_WM_TOP_G_GPU:
    snprintf(out, cap, "%s \xe2\x80\x94 History",
             ui->gpu < ui->t.gpus.n ? ui->t.gpus.gpu[ui->gpu].name : "GPU");
    break;
  case CTUI_WM_TOP_G_NET:
    snprintf(out, cap, "Network \xe2\x80\x94 %s",
             ui->net[0] ? ui->net : "none");
    break;
  }
}

/* a scale mark: "100 %" or a rate ("1.0M/s") at pct of the scale */
static void mark(TOP_UI *ui, double scale, int pct, char *out, size_t cap) {
  if (ui->big.kind != CTUI_WM_TOP_G_NET) {
    snprintf(out, cap, "%d %%", pct);
    return;
  }
  char b[16];
  ctui_wm_top_bytes(scale * pct / 100, b, sizeof b);
  snprintf(out, cap, pct ? "%s/s" : "0", b);
}

void ctui_wm_top_big_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TOP_UI *ui = self->widget_data;
  if (!ui->big.open) {
    return;
  }
  int w = self->w - 8 < 120 ? self->w - 8 : 120;
  int h = self->h - 6 < 30 ? self->h - 6 : 30;
  if (w < 40 || h < 10) {
    return;
  }
  int row = (self->h - h) / 2, col = (self->w - w) / 2;
  ui->big.row = self->y + row;
  ui->big.col = self->x + col;
  ui->big.rows = h;
  ui->big.cols = w;
  char t[160];
  title(ui, t, sizeof t);
  ctui_wm_appshell_box(&ui->sh, self, comp, row, col, w, h, t, "Esc close");
  const unsigned char *v2;
  int count = 0;
  double scale;
  const unsigned char *v = samples(ui, &v2, &count, &scale);
  if (!v) {
    ctui_widget_puts_cut(self, comp, row + 2, col + 3, "It's gone.", w - 6,
                         st(ui)->fg, st(ui)->bg);
    return;
  }
  /* the scale's column, the graph, the time under it */
  char m[32];
  int sw = 0;
  for (int pct = 0; pct <= 100; pct += 50) {
    mark(ui, scale, pct, m, sizeof m);
    int mw = ctui_utf8_width(m);
    sw = mw > sw ? mw : sw;
  }
  int gr = row + 2, gc = col + 3 + sw + 1, gw = w - 6 - sw - 1, gh = h - 6;
  for (int pct = 0; pct <= 100; pct += 50) {
    mark(ui, scale, pct, m, sizeof m);
    int r = gr + (gh - 1) - (gh - 1) * pct / 100;
    ctui_widget_puts_cut(self, comp, r, gc - 1 - ctui_utf8_width(m), m, sw,
                         st(ui)->dim_fg, st(ui)->bg);
  }
  CTUI_WM_TOP_GRAPH what = {.kind = ui->big.kind,
                            .index = ui->big.index,
                            .span = CTUI_WM_TOP_HIST,
                            .big = 1};
  ctui_wm_top_graph(ui, self, comp, &ui->big.lv, &what, gr, gc, gw, gh, v, v2,
                    count);
  /* how far back its left edge reaches: as many as fit, at most all */
  const CTUI_WM_TOP_GRAPH *g =
      ui->graphs.n ? &ui->graphs.g[ui->graphs.n - 1] : NULL;
  int fit = g && g->big && g->drawn ? CTUI_WM_TOP_HIST : gw;
  char ago[32], now[] = "now";
  ctui_wm_top_ago((count < fit ? count : fit) - 1, ui->every_ms, ago,
                  sizeof ago);
  ctui_widget_puts_cut(self, comp, gr + gh, gc, ago, gw, st(ui)->dim_fg,
                       st(ui)->bg);
  ctui_widget_puts_cut(self, comp, gr + gh, gc + gw - 3, now, 3, st(ui)->dim_fg,
                       st(ui)->bg);
}
