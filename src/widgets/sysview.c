/* clock_gettime() is POSIX; not C11 */
#define _POSIX_C_SOURCE 200809L
#include "widgets/sysview.h"

#include "base/config.h"
#include "base/hub.h"
#include "json/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *const NAMES[CTUI_WM_SYSVIEW_KINDS] = {"cpu", "mem", "gpu",
                                                         "net"};
/* a meter's label, a graph's heading */
static const char *const SHORT[CTUI_WM_SYSVIEW_KINDS] = {"CPU", "MEM", "GPU",
                                                         "NET"};

CTUI_WM_SYSVIEW ctui_wm_sysview_make(void) {
  return (CTUI_WM_SYSVIEW){
      .show = {CTUI_WM_SYSVIEW_CPU, CTUI_WM_SYSVIEW_MEM},
      .nshow = 2,
      .every_ms = 2000,
      .fg = CTUI_COLOR_DEFAULT,
      .bg = CTUI_COLOR_DEFAULT,
      .dim_fg = CTUI_COLOR_BLUE,
  };
}

int ctui_wm_sysview_kind(const char *name) {
  for (int k = 0; k < CTUI_WM_SYSVIEW_KINDS; k++) {
    if (!strcmp(name, NAMES[k])) {
      return k;
    }
  }

  return -1;
}

/* in "show" */
static int wants(const CTUI_WM_SYSVIEW *view, CTUI_WM_SYSVIEW_KIND kind) {
  for (int i = 0; i < view->nshow; i++) {
    if (view->show[i] == kind) {
      return 1;
    }
  }

  return 0;
}

int ctui_wm_sysview_shows(const CTUI_WM_SYSVIEW *view,
                          CTUI_WM_SYSVIEW_KIND kind) {
  return wants(view, kind) &&
         (kind != CTUI_WM_SYSVIEW_GPU || view->t.gpus.n > 0);
}

void ctui_wm_sysview_start(CTUI_WM_SYSVIEW *view, const char *root) {
  ctui_wm_top_init(&view->t, root);
  view->t.no_gpu = !wants(view, CTUI_WM_SYSVIEW_GPU);
}

static const CTUI_WM_TOP_NET *net_shown(const CTUI_WM_SYSVIEW *view) {
  for (int i = 0; i < view->t.nnets; i++) {
    if (!strcmp(view->t.nets[i].name, view->net)) {
      return &view->t.nets[i];
    }
  }

  return NULL;
}

void ctui_wm_sysview_tick(CTUI_WM_SYSVIEW *view, long long now_ms) {
  CTUI_WM_TOP *top_state = &view->t;
  top_state->prev_ms = top_state->now_ms;
  top_state->now_ms = now_ms;
  double dt_s =
      top_state->samples ? (double)(now_ms - top_state->prev_ms) / 1000.0 : 0;

  if (wants(view, CTUI_WM_SYSVIEW_CPU)) {
    ctui_wm_top_sample_cpu(top_state);
    ctui_wm_top_ring_push(&view->cpu, top_state->cpu.total.pct);
    ctui_wm_top_ring_push(&view->kern, top_state->cpu.total.system_pct);
  }

  if (wants(view, CTUI_WM_SYSVIEW_MEM)) {
    ctui_wm_top_sample_mem(top_state);
    if (top_state->mem.ok && top_state->mem.total) {
      ctui_wm_top_ring_push(&view->mem, (double)top_state->mem.used * 100.0 /
                                            (double)top_state->mem.total);
    }
  }

  if (wants(view, CTUI_WM_SYSVIEW_NET)) {
    ctui_wm_top_sample_nets(top_state, dt_s);
    if (!net_shown(view)) {
      /* the busiest, until it goes away */
      const CTUI_WM_TOP_NET *top_net = ctui_wm_top_busiest_net(top_state);
      snprintf(view->net, sizeof view->net, "%s", top_net ? top_net->name : "");
      view->rx.count = view->tx.count = 0;
    }

    const CTUI_WM_TOP_NET *net = net_shown(view);
    if (net) {
      ctui_wm_top_rates_push(&view->rx, net->rx_rate);
      ctui_wm_top_rates_push(&view->tx, net->tx_rate);
    }
  }

  if (wants(view, CTUI_WM_SYSVIEW_GPU)) {
    ctui_wm_top_sample_gpus(top_state);
    if (top_state->gpus.n > 0) {
      ctui_wm_top_ring_push(&view->gpu, top_state->gpus.gpu[0].load);
      ctui_wm_top_ring_push(&view->gpu_mem, top_state->gpus.gpu[0].mem_load);
    }
  }

  top_state->samples++;
}

/* kind `kind`'s percentage now, -1 when unknown (not for the network) */
static double pct_now(const CTUI_WM_SYSVIEW *view, CTUI_WM_SYSVIEW_KIND kind) {
  const CTUI_WM_TOP *top_state = &view->t;
  switch (kind) {
  case CTUI_WM_SYSVIEW_CPU:
    return top_state->cpu.total.pct;
  case CTUI_WM_SYSVIEW_MEM:
    return top_state->mem.ok && top_state->mem.total
               ? (double)top_state->mem.used * 100.0 /
                     (double)top_state->mem.total
               : -1;
  case CTUI_WM_SYSVIEW_GPU:
    return top_state->gpus.n > 0 ? top_state->gpus.gpu[0].load : -1;
  default:
    return -1;
  }
}

/* "▼ 1.2M ▲ 30K" (per second), or "-" before the first rates */
static void rates_text(const CTUI_WM_SYSVIEW *view, char *out, size_t cap) {
  const CTUI_WM_TOP_NET *net = net_shown(view);
  if (!net || net->rx_rate < 0) {
    snprintf(out, cap, "-");
    return;
  }

  char rx_text[16];
  char tx_text[16];

  ctui_wm_top_bytes(net->rx_rate, rx_text, sizeof rx_text);
  ctui_wm_top_bytes(net->tx_rate < 0 ? 0 : net->tx_rate, tx_text,
                    sizeof tx_text);
  snprintf(out, cap, "\xe2\x96\xbc %s \xe2\x96\xb2 %s", rx_text, tx_text);
}

/* the last count samples as columns of eighths, the newest at the right
 * (no look, or outside kitty) */
static void text_graph(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                       int col, int cols, int rows, const unsigned char *value,
                       int count, unsigned char fg, unsigned char dim,
                       unsigned char bg) {
  for (int x = 0; x < cols; x++) {
    int i = count - cols + x;
    int eighths = i >= 0 ? (value[i] * rows * 8 + 50) / 100 : 0;

    for (int y = 0; y < rows; y++) {
      int here = eighths - (rows - 1 - y) * 8;
      uint32_t ch = here >= 8  ? 0x2588                  /* █ */
                    : here > 0 ? 0x2580 + (uint32_t)here /* ▁..▇ */
                    : y == rows - 1 && i >= 0 ? 0x2581
                                              : ' ';

      ctui_widget_putc(self, comp, row + y, col + x, ch,
                       here > 0 || i >= 0 ? fg : dim, bg);
    }
  }
}

/* a used-of meter over cols cells: the look's LEVEL, else eighths of a
 * block */
static void level(CTUI_WM_SYSVIEW *view, CTUI_WIDGET *self,
                  CTUI_COMPOSITOR *comp, int row, int col, int cols,
                  double pct) {
  int number = pct < 0 ? 0 : pct > 100 ? 100 : (int)(pct + 0.5);
  CTUI_LOOK_CONTROL control = {
      .kind = CTUI_LOOK_CTL_LEVEL, .value = number, .max = 100};

  if (ctui_drawn_or_text(self, comp, row, col, &control, cols, NULL, cols,
                         view->fg, view->bg)) {
    return;
  }

  int eighths = (number * cols * 8 + 50) / 100;
  for (int x = 0; x < cols; x++) {
    int here = eighths - x * 8;
    uint32_t ch = here >= 8  ? 0x2588 /* █ */
                  : here > 0 ? 0x2590 - (uint32_t)here
                             : 0x2591; /* ▏..▉ ░ */

    ctui_widget_putc(self, comp, row, col + x, ch,
                     here > 0
                         ? (number >= 90 ? CTUI_COLOR_RED : CTUI_COLOR_GREEN)
                         : view->dim_fg,
                     view->bg);
  }
}

/* `kind` as a labelled meter (the network: its rates) over cols cells */
static void meter_item(CTUI_WM_SYSVIEW *view, CTUI_WIDGET *self,
                       CTUI_COMPOSITOR *comp, int row, int col, int cols,
                       CTUI_WM_SYSVIEW_KIND kind) {
  int line_w = ctui_widget_puts_cut(self, comp, row, col, SHORT[kind], cols,
                                    view->dim_fg, view->bg);
  col += line_w + 1;
  cols -= line_w + 1;

  if (cols <= 0) {
    return;
  }

  char text[64];
  if (kind == CTUI_WM_SYSVIEW_NET) {
    rates_text(view, text, sizeof text);
    ctui_widget_puts_cut(self, comp, row, col, text, cols, view->fg, view->bg);
    return;
  }

  double pct = pct_now(view, kind);
  if (pct < 0) {
    snprintf(text, sizeof text, "   -");
  }

  else {
    snprintf(text, sizeof text, "%3.0f%%", pct);
  }

  int len = (int)strlen(text);
  int max_w = cols - len - 1;

  if (max_w >= 3) {
    level(view, self, comp, row, col, max_w, pct);
    col += max_w + 1;
    cols -= max_w + 1;
  }

  ctui_widget_puts_cut(self, comp, row, col, text, cols, view->fg, view->bg);
}

/* the heading over kind `kind`'s graph */
static void heading(const CTUI_WM_SYSVIEW *view, CTUI_WM_SYSVIEW_KIND kind,
                    char *out, size_t cap) {
  const CTUI_WM_TOP *top_state = &view->t;
  char path[16];
  char used_text[16];
  char total_text[16];
  double pct = pct_now(view, kind);

  if (pct < 0) {
    snprintf(path, sizeof path, "-");
  }

  else {
    snprintf(path, sizeof path, "%.0f %%", pct);
  }

  switch (kind) {
  case CTUI_WM_SYSVIEW_CPU:
    if (top_state->cpu.package_c > -273) {
      snprintf(out, cap,
               "CPU %s \xc2\xb7 %.0f \xc2\xb0"
               "C",
               path, top_state->cpu.package_c);
    }

    else {
      snprintf(out, cap, "CPU %s", path);
    }

    break;
  case CTUI_WM_SYSVIEW_MEM:
    ctui_wm_top_bytes((double)top_state->mem.used, used_text, sizeof used_text);
    ctui_wm_top_bytes((double)top_state->mem.total, total_text,
                      sizeof total_text);
    snprintf(out, cap, "Memory %s \xc2\xb7 %s of %s", path, used_text,
             total_text);
    break;
  case CTUI_WM_SYSVIEW_GPU: {
    const CTUI_WM_TOP_GPU *top_gpu = &top_state->gpus.gpu[0];
    if (top_gpu->temp_c > -273) {
      snprintf(out, cap,
               "GPU %s \xc2\xb7 %.0f \xc2\xb0"
               "C",
               path, top_gpu->temp_c);
    }

    else {
      snprintf(out, cap, "GPU %s", path);
    }

    break;
  }

  default: {
    char rest[64];
    rates_text(view, rest, sizeof rest);
    snprintf(out, cap, "%s %s", view->net[0] ? view->net : "Network", rest);
    break;
  }
  }
}

/* kind `sysview_kind` as a heading and a Task Manager graph under it */
static void graph_item(CTUI_WM_SYSVIEW *view, CTUI_WIDGET *self,
                       CTUI_COMPOSITOR *comp, int row, int cols, int rows,
                       CTUI_WM_SYSVIEW_KIND sysview_kind) {
  char head[128];
  heading(view, sysview_kind, head, sizeof head);
  ctui_widget_puts_cut(self, comp, row, 0, head, cols, view->fg, view->bg);
  int gh = rows - 1;
  /* two samples a cell, as ctui-top's */
  int total = cols * 2;
  const unsigned char *value = NULL;
  const unsigned char *second = NULL;
  int count = 0;
  const CTUI_WM_TOP_RING *a = NULL;
  const CTUI_WM_TOP_RING *b = NULL;

  if (sysview_kind == CTUI_WM_SYSVIEW_NET) {
    ctui_wm_top_scale(&view->rx, &view->tx, total, 1024, view->rx_pct,
                      view->tx_pct, &count);
    value = view->rx_pct;
    second = view->tx_pct;
  }

  else {
    a = sysview_kind == CTUI_WM_SYSVIEW_CPU   ? &view->cpu
        : sysview_kind == CTUI_WM_SYSVIEW_MEM ? &view->mem
                                              : &view->gpu;
    b = sysview_kind == CTUI_WM_SYSVIEW_CPU   ? &view->kern
        : sysview_kind == CTUI_WM_SYSVIEW_GPU ? &view->gpu_mem
                                              : NULL;
    count = a->count < total ? a->count : total;
    value = a->v + (a->count - count);

    if (b && b->count == a->count) {
      second = b->v + (b->count - count);
    }
  }

  if (gh < 1 || cols < 2) {
    return;
  }

  if (ctui_drawn_on()) {
    CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_GRAPH,
                                 .samples = value,
                                 .samples2 = second,
                                 .count = count};
    unsigned id = ctui_drawn_live_id(&view->live[sysview_kind], &control,
                                     ctui_drawn_look(), cols, gh);

    if (id) {
      ctui_drawn_put(self, comp, row + 1, 0, id, cols, gh, view->bg);
      return;
    }
  }

  text_graph(self, comp, row + 1, 0, cols, gh, value, count, CTUI_COLOR_GREEN,
             view->dim_fg, view->bg);
}

void ctui_wm_sysview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_SYSVIEW *view = self->widget_data;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  CTUI_WM_SYSVIEW_KIND kinds[CTUI_WM_SYSVIEW_KINDS];
  int count = 0;

  for (int i = 0; i < view->nshow; i++) {
    if (ctui_wm_sysview_shows(view, view->show[i])) {
      kinds[count++] = view->show[i];
    }
  }

  if (count == 0) {
    return;
  }

  /* a heading and two graph rows each: graphs; a row each: meters
   * stacked; else meters side by side on the middle row */
  view->graphs = self->h >= 3 * count;
  if (view->graphs) {
    int rows = self->h / count;
    for (int i = 0; i < count; i++) {
      int row_count = i == count - 1 ? self->h - rows * i : rows;
      /* a blank row between them where there's room */
      graph_item(view, self, comp, rows * i, self->w,
                 i < count - 1 && row_count >= 5 ? row_count - 1 : row_count,
                 kinds[i]);
    }
  }

  else if (self->h >= count && count > 1) {
    for (int i = 0; i < count; i++) {
      meter_item(view, self, comp, i, 0, self->w, kinds[i]);
    }
  }

  else {
    /* side by side, two columns apart, a meter no wider than
     * CTUI_WM_SYSVIEW_METER_MAX: a wide bar leaves the rest blank */
    int each = (self->w + 2) / count - 2;
    if (each > CTUI_WM_SYSVIEW_METER_MAX) {
      each = CTUI_WM_SYSVIEW_METER_MAX;
    }

    for (int i = 0, col = 0; i < count && col < self->w; i++) {
      int cols = i == count - 1 ? self->w - col : each;
      meter_item(view, self, comp, (self->h - 1) / 2, col, cols, kinds[i]);
      col += each + 2;
    }
  }
}

int ctui_wm_sysview_click(char *out, size_t cap) {
  const char *home = getenv("HOME");
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "{\"cmd\":\"app\",\"action\":\"tab\",\"cwd\":");
  ctui_json_quote(&buf, home && home[0] == '/' ? home : "/");
  ctui_buf_printf(&buf, ",\"argv\":[\"ctui-top\"]}");

  return ctui_buf_move(&buf, out, cap);
}

static long long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  if (ctui_widget_contains(self, mouse->row, mouse->col)) {
    ctui_pointer_shape("pointer"); /* a click opens ctui-top */
  }

  if (!ctui_widget_contains(self, mouse->row, mouse->col) ||
      mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 0;
  }

  char cmd[4200];
  if (ctui_wm_sysview_click(cmd, sizeof cmd) &&
      ctui_wm_hub_tell(ctui_wm_hub_socket(), cmd) != 0) {
    ctui_log(E_WRN, "[CTUI_WM:SYSMON] - can't open ctui-top: no supervisor\n");
  }

  return 0;
}

static int handle_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  ctui_wm_sysview_tick(self->widget_data, mono_ms());
  return 1;
}

/* the second sample soon after the first (rates need two), then the
 * timer at "every" */
static int handle_first(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_SYSVIEW *view = self->widget_data;
  handle_tick(self, event);
  ctui_timer_cancel(view->first);
  view->first = NULL;
  ctui_timer_register(view->every_ms, self, handle_tick);

  return 1;
}

/* the live images' files go when the zone does (it quits through its
 * loop on SIGTERM): else every restart left a set in the runtime dir.
 * The views a global: atexit()'s function takes no context */
static CTUI_WM_SYSVIEW *g_views[16];
static int g_nviews;

static void free_views(void) {
  for (int i = 0; i < g_nviews; i++) {
    for (int k = 0; k < CTUI_WM_SYSVIEW_KINDS; k++) {
      ctui_drawn_live_free(&g_views[i]->live[k]);
    }
  }
}

void ctui_wm_sysview_setup(CTUI_WIDGET *self) {
  CTUI_WM_SYSVIEW *view = self->widget_data;
  if (g_nviews < (int)(sizeof g_views / sizeof *g_views)) {
    if (!g_nviews) {
      atexit(free_views);
    }

    g_views[g_nviews++] = view;
  }

  ctui_wm_sysview_start(view, NULL);
  ctui_wm_sysview_tick(view, mono_ms());
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand over it */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  view->first = ctui_timer_register(
      view->every_ms < 1000 ? view->every_ms : 1000, self, handle_first);
}
