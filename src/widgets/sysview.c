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
static int wants(const CTUI_WM_SYSVIEW *sv, CTUI_WM_SYSVIEW_KIND k) {
  for (int i = 0; i < sv->nshow; i++) {
    if (sv->show[i] == k) {
      return 1;
    }
  }
  return 0;
}

int ctui_wm_sysview_shows(const CTUI_WM_SYSVIEW *sv, CTUI_WM_SYSVIEW_KIND k) {
  return wants(sv, k) && (k != CTUI_WM_SYSVIEW_GPU || sv->t.gpus.n > 0);
}

void ctui_wm_sysview_start(CTUI_WM_SYSVIEW *sv, const char *root) {
  ctui_wm_top_init(&sv->t, root);
  sv->t.no_gpu = !wants(sv, CTUI_WM_SYSVIEW_GPU);
}

static const CTUI_WM_TOP_NET *net_shown(const CTUI_WM_SYSVIEW *sv) {
  for (int i = 0; i < sv->t.nnets; i++) {
    if (!strcmp(sv->t.nets[i].name, sv->net)) {
      return &sv->t.nets[i];
    }
  }
  return NULL;
}

void ctui_wm_sysview_tick(CTUI_WM_SYSVIEW *sv, long long now_ms) {
  CTUI_WM_TOP *t = &sv->t;
  t->prev_ms = t->now_ms;
  t->now_ms = now_ms;
  double dt_s = t->samples ? (double)(now_ms - t->prev_ms) / 1000.0 : 0;
  if (wants(sv, CTUI_WM_SYSVIEW_CPU)) {
    ctui_wm_top_sample_cpu(t);
    ctui_wm_top_ring_push(&sv->cpu, t->cpu.total.pct);
    ctui_wm_top_ring_push(&sv->kern, t->cpu.total.system_pct);
  }
  if (wants(sv, CTUI_WM_SYSVIEW_MEM)) {
    ctui_wm_top_sample_mem(t);
    if (t->mem.ok && t->mem.total) {
      ctui_wm_top_ring_push(&sv->mem,
                            (double)t->mem.used * 100.0 / (double)t->mem.total);
    }
  }
  if (wants(sv, CTUI_WM_SYSVIEW_NET)) {
    ctui_wm_top_sample_nets(t, dt_s);
    if (!net_shown(sv)) {
      /* the busiest, until it goes away */
      const CTUI_WM_TOP_NET *n = ctui_wm_top_busiest_net(t);
      snprintf(sv->net, sizeof sv->net, "%s", n ? n->name : "");
      sv->rx.count = sv->tx.count = 0;
    }
    const CTUI_WM_TOP_NET *n = net_shown(sv);
    if (n) {
      ctui_wm_top_rates_push(&sv->rx, n->rx_rate);
      ctui_wm_top_rates_push(&sv->tx, n->tx_rate);
    }
  }
  if (wants(sv, CTUI_WM_SYSVIEW_GPU)) {
    ctui_wm_top_sample_gpus(t);
    if (t->gpus.n > 0) {
      ctui_wm_top_ring_push(&sv->gpu, t->gpus.gpu[0].load);
      ctui_wm_top_ring_push(&sv->gpu_mem, t->gpus.gpu[0].mem_load);
    }
  }
  t->samples++;
}

/* kind k's percentage now, -1 when unknown (not for the network) */
static double pct_now(const CTUI_WM_SYSVIEW *sv, CTUI_WM_SYSVIEW_KIND k) {
  const CTUI_WM_TOP *t = &sv->t;
  switch (k) {
  case CTUI_WM_SYSVIEW_CPU:
    return t->cpu.total.pct;
  case CTUI_WM_SYSVIEW_MEM:
    return t->mem.ok && t->mem.total
               ? (double)t->mem.used * 100.0 / (double)t->mem.total
               : -1;
  case CTUI_WM_SYSVIEW_GPU:
    return t->gpus.n > 0 ? t->gpus.gpu[0].load : -1;
  default:
    return -1;
  }
}

/* "▼ 1.2M ▲ 30K" (per second), or "-" before the first rates */
static void rates_text(const CTUI_WM_SYSVIEW *sv, char *out, size_t cap) {
  const CTUI_WM_TOP_NET *n = net_shown(sv);
  if (!n || n->rx_rate < 0) {
    snprintf(out, cap, "-");
    return;
  }
  char a[16], b[16];
  ctui_wm_top_bytes(n->rx_rate, a, sizeof a);
  ctui_wm_top_bytes(n->tx_rate < 0 ? 0 : n->tx_rate, b, sizeof b);
  snprintf(out, cap, "\xe2\x96\xbc %s \xe2\x96\xb2 %s", a, b);
}

/* the last count samples as columns of eighths, the newest at the right
 * (no look, or outside kitty) */
static void text_graph(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                       int col, int cols, int rows, const unsigned char *v,
                       int count, unsigned char fg, unsigned char dim,
                       unsigned char bg) {
  for (int x = 0; x < cols; x++) {
    int i = count - cols + x;
    int eighths = i >= 0 ? (v[i] * rows * 8 + 50) / 100 : 0;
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
static void level(CTUI_WM_SYSVIEW *sv, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  int row, int col, int cols, double pct) {
  int v = pct < 0 ? 0 : pct > 100 ? 100 : (int)(pct + 0.5);
  CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_LEVEL, .value = v, .max = 100};
  if (ctui_drawn_or_text(self, comp, row, col, &c, cols, NULL, cols, sv->fg,
                         sv->bg)) {
    return;
  }
  int eighths = (v * cols * 8 + 50) / 100;
  for (int x = 0; x < cols; x++) {
    int here = eighths - x * 8;
    uint32_t ch = here >= 8  ? 0x2588 /* █ */
                  : here > 0 ? 0x2590 - (uint32_t)here
                             : 0x2591; /* ▏..▉ ░ */
    ctui_widget_putc(self, comp, row, col + x, ch,
                     here > 0 ? (v >= 90 ? CTUI_COLOR_RED : CTUI_COLOR_GREEN)
                              : sv->dim_fg,
                     sv->bg);
  }
}

/* kind k as a labelled meter (the network: its rates) over cols cells */
static void meter_item(CTUI_WM_SYSVIEW *sv, CTUI_WIDGET *self,
                       CTUI_COMPOSITOR *comp, int row, int col, int cols,
                       CTUI_WM_SYSVIEW_KIND k) {
  int lw = ctui_widget_puts_cut(self, comp, row, col, SHORT[k], cols,
                                sv->dim_fg, sv->bg);
  col += lw + 1;
  cols -= lw + 1;
  if (cols <= 0) {
    return;
  }
  char text[64];
  if (k == CTUI_WM_SYSVIEW_NET) {
    rates_text(sv, text, sizeof text);
    ctui_widget_puts_cut(self, comp, row, col, text, cols, sv->fg, sv->bg);
    return;
  }
  double pct = pct_now(sv, k);
  if (pct < 0) {
    snprintf(text, sizeof text, "   -");
  } else {
    snprintf(text, sizeof text, "%3.0f%%", pct);
  }
  int tw = (int)strlen(text);
  int mw = cols - tw - 1;
  if (mw >= 3) {
    level(sv, self, comp, row, col, mw, pct);
    col += mw + 1;
    cols -= mw + 1;
  }
  ctui_widget_puts_cut(self, comp, row, col, text, cols, sv->fg, sv->bg);
}

/* the heading over kind k's graph */
static void heading(const CTUI_WM_SYSVIEW *sv, CTUI_WM_SYSVIEW_KIND k,
                    char *out, size_t cap) {
  const CTUI_WM_TOP *t = &sv->t;
  char p[16], a[16], b[16];
  double pct = pct_now(sv, k);
  if (pct < 0) {
    snprintf(p, sizeof p, "-");
  } else {
    snprintf(p, sizeof p, "%.0f %%", pct);
  }
  switch (k) {
  case CTUI_WM_SYSVIEW_CPU:
    if (t->cpu.package_c > -273) {
      snprintf(out, cap,
               "CPU %s \xc2\xb7 %.0f \xc2\xb0"
               "C",
               p, t->cpu.package_c);
    } else {
      snprintf(out, cap, "CPU %s", p);
    }
    break;
  case CTUI_WM_SYSVIEW_MEM:
    ctui_wm_top_bytes((double)t->mem.used, a, sizeof a);
    ctui_wm_top_bytes((double)t->mem.total, b, sizeof b);
    snprintf(out, cap, "Memory %s \xc2\xb7 %s of %s", p, a, b);
    break;
  case CTUI_WM_SYSVIEW_GPU: {
    const CTUI_WM_TOP_GPU *g = &t->gpus.gpu[0];
    if (g->temp_c > -273) {
      snprintf(out, cap,
               "GPU %s \xc2\xb7 %.0f \xc2\xb0"
               "C",
               p, g->temp_c);
    } else {
      snprintf(out, cap, "GPU %s", p);
    }
    break;
  }
  default: {
    char r[64];
    rates_text(sv, r, sizeof r);
    snprintf(out, cap, "%s %s", sv->net[0] ? sv->net : "Network", r);
    break;
  }
  }
}

/* kind k as a heading and a Task Manager graph under it */
static void graph_item(CTUI_WM_SYSVIEW *sv, CTUI_WIDGET *self,
                       CTUI_COMPOSITOR *comp, int row, int cols, int rows,
                       CTUI_WM_SYSVIEW_KIND k) {
  char head[128];
  heading(sv, k, head, sizeof head);
  ctui_widget_puts_cut(self, comp, row, 0, head, cols, sv->fg, sv->bg);
  int gh = rows - 1;
  /* two samples a cell, as ctui-top's */
  int n = cols * 2;
  const unsigned char *v = NULL, *v2 = NULL;
  int count = 0;
  const CTUI_WM_TOP_RING *a = NULL, *b = NULL;
  if (k == CTUI_WM_SYSVIEW_NET) {
    ctui_wm_top_scale(&sv->rx, &sv->tx, n, 1024, sv->rx_pct, sv->tx_pct,
                      &count);
    v = sv->rx_pct;
    v2 = sv->tx_pct;
  } else {
    a = k == CTUI_WM_SYSVIEW_CPU   ? &sv->cpu
        : k == CTUI_WM_SYSVIEW_MEM ? &sv->mem
                                   : &sv->gpu;
    b = k == CTUI_WM_SYSVIEW_CPU   ? &sv->kern
        : k == CTUI_WM_SYSVIEW_GPU ? &sv->gpu_mem
                                   : NULL;
    count = a->count < n ? a->count : n;
    v = a->v + (a->count - count);
    if (b && b->count == a->count) {
      v2 = b->v + (b->count - count);
    }
  }
  if (gh < 1 || cols < 2) {
    return;
  }
  if (ctui_drawn_on()) {
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_GRAPH,
                           .samples = v,
                           .samples2 = v2,
                           .count = count};
    unsigned id =
        ctui_drawn_live_id(&sv->live[k], &c, ctui_drawn_look(), cols, gh);
    if (id) {
      ctui_drawn_put(self, comp, row + 1, 0, id, cols, gh, sv->bg);
      return;
    }
  }
  text_graph(self, comp, row + 1, 0, cols, gh, v, count, CTUI_COLOR_GREEN,
             sv->dim_fg, sv->bg);
}

void ctui_wm_sysview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_SYSVIEW *sv = self->widget_data;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  CTUI_WM_SYSVIEW_KIND k[CTUI_WM_SYSVIEW_KINDS];
  int n = 0;
  for (int i = 0; i < sv->nshow; i++) {
    if (ctui_wm_sysview_shows(sv, sv->show[i])) {
      k[n++] = sv->show[i];
    }
  }
  if (n == 0) {
    return;
  }
  /* a heading and two graph rows each: graphs; a row each: meters
   * stacked; else meters side by side on the middle row */
  sv->graphs = self->h >= 3 * n;
  if (sv->graphs) {
    int rows = self->h / n;
    for (int i = 0; i < n; i++) {
      int r = i == n - 1 ? self->h - rows * i : rows;
      /* a blank row between them where there's room */
      graph_item(sv, self, comp, rows * i, self->w,
                 i < n - 1 && r >= 5 ? r - 1 : r, k[i]);
    }
  } else if (self->h >= n && n > 1) {
    for (int i = 0; i < n; i++) {
      meter_item(sv, self, comp, i, 0, self->w, k[i]);
    }
  } else {
    /* side by side, two columns apart, a meter no wider than
     * CTUI_WM_SYSVIEW_METER_MAX: a wide bar leaves the rest blank */
    int each = (self->w + 2) / n - 2;
    if (each > CTUI_WM_SYSVIEW_METER_MAX) {
      each = CTUI_WM_SYSVIEW_METER_MAX;
    }
    for (int i = 0, col = 0; i < n && col < self->w; i++) {
      int cols = i == n - 1 ? self->w - col : each;
      meter_item(sv, self, comp, (self->h - 1) / 2, col, cols, k[i]);
      col += each + 2;
    }
  }
}

int ctui_wm_sysview_click(char *out, size_t cap) {
  const char *home = getenv("HOME");
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"app\",\"action\":\"tab\",\"cwd\":");
  ctui_json_quote(&b, home && home[0] == '/' ? home : "/");
  ctui_buf_printf(&b, ",\"argv\":[\"ctui-top\"]}");
  return ctui_buf_move(&b, out, cap);
}

static long long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (ctui_widget_contains(self, m->row, m->col)) {
    ctui_pointer_shape("pointer"); /* a click opens ctui-top */
  }
  if (!ctui_widget_contains(self, m->row, m->col) ||
      m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 0;
  }
  char cmd[4200];
  if (ctui_wm_sysview_click(cmd, sizeof cmd) &&
      ctui_wm_hub_tell(ctui_wm_hub_socket(), cmd) != 0) {
    ctui_log(E_WRN, "[CTUI_WM:SYSMON] - can't open ctui-top: no supervisor\n");
  }
  return 0;
}

static int handle_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  ctui_wm_sysview_tick(self->widget_data, mono_ms());
  return 1;
}

/* the second sample soon after the first (rates need two), then the
 * timer at "every" */
static int handle_first(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_SYSVIEW *sv = self->widget_data;
  handle_tick(self, ev);
  ctui_timer_cancel(sv->first);
  sv->first = NULL;
  ctui_timer_register(sv->every_ms, self, handle_tick);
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
  CTUI_WM_SYSVIEW *sv = self->widget_data;
  if (g_nviews < (int)(sizeof g_views / sizeof *g_views)) {
    if (!g_nviews) {
      atexit(free_views);
    }
    g_views[g_nviews++] = sv;
  }
  ctui_wm_sysview_start(sv, NULL);
  ctui_wm_sysview_tick(sv, mono_ms());
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand over it */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  sv->first = ctui_timer_register(sv->every_ms < 1000 ? sv->every_ms : 1000,
                                  self, handle_first);
}
