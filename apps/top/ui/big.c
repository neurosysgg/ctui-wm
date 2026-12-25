/* ctui-top's big graph: one of the boxes' graphs (a click on it) in a 95
 * window of its own, its whole history across it (8 minutes at 2 s),
 * the scale at the left, the time under it; the pointer reads it as it
 * does the small ones. Esc closes. */
#define _GNU_SOURCE
#include "top_internal.h"

#include <stdio.h>
#include <string.h>

static const CTUI_STYLE *st(TOP_UI *ui) { return &ui->sh.style; }

void ctui_wm_top_big_open(TOP_UI *ui, const CTUI_WM_TOP_GRAPH *graph) {
  ui->big.open = 1;
  ui->big.kind = graph->kind;
  ui->big.index = graph->index;
}

void ctui_wm_top_big_close(TOP_UI *ui) {
  ui->big.open = 0;
  ctui_drawn_live_free(&ui->big.lv);
}

int ctui_wm_top_big_key(TOP_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_ESC || keypress->type == CTUI_KEY_ENTER ||
      (keypress->type == CTUI_KEY_CHAR && keypress->ch == 'q')) {
    ctui_wm_top_big_close(ui);
  }

  return 1;
}

int ctui_wm_top_big_mouse(TOP_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (mouse->action == CTUI_MOUSE_PRESS &&
      (mouse->row < ui->big.row || mouse->row >= ui->big.row + ui->big.rows ||
       mouse->col < ui->big.col || mouse->col >= ui->big.col + ui->big.cols)) {
    ctui_wm_top_big_close(ui);
    return 1;
  }

  return 0;
}

/* the graph's samples (`second_out` NULL: one line), how many; NULL when the
 * graph isn't there any more (a core gone, no card) */
static const unsigned char *samples(TOP_UI *ui,
                                    const unsigned char **second_out,
                                    int *count, double *scale) {
  const CTUI_WM_TOP_RING *a = NULL;
  const CTUI_WM_TOP_RING *b = NULL;

  *second_out = NULL;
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
    *second_out = ui->big.tx;
    return ui->big.rx;
  }

  if (!a) {
    return NULL;
  }

  *count = a->count;
  if (b && b->count == a->count) {
    *second_out = b->v;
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

  char buf[16];
  ctui_wm_top_bytes(scale * pct / 100, buf, sizeof buf);
  snprintf(out, cap, pct ? "%s/s" : "0", buf);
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

  int row = (self->h - h) / 2;
  int col = (self->w - w) / 2;

  ui->big.row = self->y + row;
  ui->big.col = self->x + col;
  ui->big.rows = h;
  ui->big.cols = w;
  char text[160];

  title(ui, text, sizeof text);
  ctui_wm_appshell_box(&ui->sh, self, comp, row, col, w, h, text, "Esc close");
  const unsigned char *second;
  int count = 0;
  double scale;
  const unsigned char *value = samples(ui, &second, &count, &scale);

  if (!value) {
    ctui_widget_puts_cut(self, comp, row + 2, col + 3, "It's gone.", w - 6,
                         st(ui)->fg, st(ui)->bg);
    return;
  }

  /* the scale's column, the graph, the time under it */
  char msg[32];
  int shown_w = 0;

  for (int pct = 0; pct <= 100; pct += 50) {
    mark(ui, scale, pct, msg, sizeof msg);
    int width = ctui_utf8_width(msg);

    shown_w = width > shown_w ? width : shown_w;
  }

  int graph_row = row + 2;
  int graph_col = col + 3 + shown_w + 1;
  int gw = w - 6 - shown_w - 1;
  int gh = h - 6;

  for (int pct = 0; pct <= 100; pct += 50) {
    mark(ui, scale, pct, msg, sizeof msg);
    int row_at = graph_row + (gh - 1) - (gh - 1) * pct / 100;

    ctui_widget_puts_cut(self, comp, row_at,
                         graph_col - 1 - ctui_utf8_width(msg), msg, shown_w,
                         st(ui)->dim_fg, st(ui)->bg);
  }

  CTUI_WM_TOP_GRAPH what = {.kind = ui->big.kind,
                            .index = ui->big.index,
                            .span = CTUI_WM_TOP_HIST,
                            .big = 1};
  ctui_wm_top_graph(ui, self, comp, &ui->big.lv, &what, graph_row, graph_col,
                    gw, gh, value, second, count);
  /* how far back its left edge reaches: as many as fit, at most all */
  const CTUI_WM_TOP_GRAPH *graph =
      ui->graphs.n ? &ui->graphs.g[ui->graphs.n - 1] : NULL;
  int fit = graph && graph->big && graph->drawn ? CTUI_WM_TOP_HIST : gw;
  char ago[32];
  char now[] = "now";

  ctui_wm_top_ago((count < fit ? count : fit) - 1, ui->every_ms, ago,
                  sizeof ago);
  ctui_widget_puts_cut(self, comp, graph_row + gh, graph_col, ago, gw,
                       st(ui)->dim_fg, st(ui)->bg);
  ctui_widget_puts_cut(self, comp, graph_row + gh, graph_col + gw - 3, now, 3,
                       st(ui)->dim_fg, st(ui)->bg);
}
