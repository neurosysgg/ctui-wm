/* ctui-top ("ctop"): a resource monitor in the terminal (notes/ctop.md),
 * btop's boxes in the look: CPU, memory and disks, the network as NT
 * Task Manager's graphs and meters, the processes as a table whose cursor
 * stays on its process. `dump` prints one tick of the collectors (to
 * check them against ps, free and btop). The screen's other files are
 * beside this one, sharing its state through top_internal.h. */
#define _GNU_SOURCE
#include "top_internal.h"

#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app;
static CTUI_SCREEN *g_screen;
static CTUI_WM_CONFIG *g_cfg;
CTUI_WM_TOP g_t;
CTUI_WM_TOP_PLIST g_pl;
unsigned g_shown = CTUI_WM_TOP_SHOW_ALL;
int g_every_ms = 2000;
char g_net[32];
CTUI_WM_TOP_RECT g_box[CTUI_WM_TOP_BOXES];
CTUI_WM_TOP_RING g_cpu_hist, g_cpu_kern, g_mem_hist;
CTUI_WM_TOP_RING *g_core_hist;
int g_core_hist_n;
CTUI_WM_TOP_RATES g_rx, g_tx;
int g_gpu;
CTUI_WM_TOP_RING g_gpu_hist, g_gpu_mem_hist;
CTUI_TIMER *g_tick;
CTUI_WIDGET g_boxes_w, g_table_w, g_status_w, g_props_w, g_big_w, g_menu_w,
    g_dlg_w;

static long long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-top [--config=PATH] [--every=MS] [--root=DIR]\n"
             "       ctui-top dump [--root=DIR] [--every=MS] [--procs=N]\n"
             "A resource monitor: CPU, memory, disks, network, processes.\n"
             "--every: the tick (the config's \"top\": {\"every_ms\"}, else "
             "2000);\n--root: read /proc and /sys under DIR (a fixture); dump: "
             "one tick as text.\n");
}

/* the user names, looked up once per uid */
static struct {
  unsigned uid;
  char name[32];
} g_users[64];
static int g_nusers;

const char *ctui_wm_top_user(unsigned uid, void *ctx) {
  (void)ctx;
  for (int i = 0; i < g_nusers; i++) {
    if (g_users[i].uid == uid) {
      return g_users[i].name;
    }
  }
  static char scratch[32];
  char *out = g_nusers < 64 ? g_users[g_nusers].name : scratch;
  const struct passwd *pw = getpwuid(uid);
  if (pw) {
    snprintf(out, 32, "%s", pw->pw_name);
  } else {
    snprintf(out, 32, "%u", uid);
  }
  if (g_nusers < 64) {
    g_users[g_nusers++].uid = uid;
  }
  return out;
}

const CTUI_WM_TOP_NET *ctui_wm_top_net_shown(void) {
  for (int i = 0; i < g_t.nnets; i++) {
    if (!strcmp(g_t.nets[i].name, g_net)) {
      return &g_t.nets[i];
    }
  }
  return NULL;
}

/* the busiest interface that's up and not lo, until one is picked */
static void pick_net(void) {
  if (ctui_wm_top_net_shown()) {
    return;
  }
  const CTUI_WM_TOP_NET *best = ctui_wm_top_busiest_net(&g_t);
  snprintf(g_net, sizeof g_net, "%s", best ? best->name : "");
  g_rx.count = g_tx.count = 0;
}

static void push_history(void) {
  const CTUI_WM_TOP_CPUS *c = &g_t.cpu;
  ctui_wm_top_ring_push(&g_cpu_hist, c->total.pct);
  ctui_wm_top_ring_push(&g_cpu_kern, c->total.system_pct);
  if (g_core_hist_n != c->ncores) {
    free(g_core_hist);
    g_core_hist =
        calloc((size_t)(c->ncores ? c->ncores : 1), sizeof *g_core_hist);
    g_core_hist_n = g_core_hist ? c->ncores : 0;
  }
  for (int i = 0; i < g_core_hist_n; i++) {
    ctui_wm_top_ring_push(&g_core_hist[i], c->cores[i].pct);
  }
  if (g_t.mem.ok && g_t.mem.total) {
    ctui_wm_top_ring_push(&g_mem_hist,
                          (double)g_t.mem.used * 100.0 / (double)g_t.mem.total);
  }
  if (g_gpu >= g_t.gpus.n) {
    g_gpu = 0;
  }
  if (g_gpu < g_t.gpus.n) {
    ctui_wm_top_ring_push(&g_gpu_hist, g_t.gpus.gpu[g_gpu].load);
    ctui_wm_top_ring_push(&g_gpu_mem_hist, g_t.gpus.gpu[g_gpu].mem_load);
  }
  pick_net();
  const CTUI_WM_TOP_NET *n = ctui_wm_top_net_shown();
  if (n) {
    ctui_wm_top_rates_push(&g_rx, n->rx_rate);
    ctui_wm_top_rates_push(&g_tx, n->tx_rate);
  }
}

void ctui_wm_top_tick_now(void) {
  ctui_wm_top_sample(&g_t, mono_ms());
  push_history();
  ctui_wm_top_plist_build(&g_pl, &g_t);
  ctui_wm_top_table_sync();
  ctui_wm_top_props_tick();
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  int disks = g_t.ndisks, gpus = g_t.gpus.n;
  ctui_wm_top_tick_now();
  if (disks != g_t.ndisks || !gpus != !g_t.gpus.n) {
    ctui_wm_top_relayout();
  }
  return 1;
}

static void full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

static void boxes_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows > 1 ? comp->rows - 1 : 0;
  unsigned shown =
      g_t.gpus.n ? g_shown : g_shown & ~(1u << CTUI_WM_TOP_BOX_GPU);
  ctui_wm_top_layout(self->h, self->w, shown, g_t.ndisks, g_box);
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_top_relayout(void) {
  ctui_app_resize(&g_app, g_screen, g_app.comp->rows, g_app.comp->cols);
}

/* the config's "top" */
static void configure(void) {
  const CTUI_JSON *top = g_cfg ? g_cfg->top : NULL;
  const CTUI_JSON *every = ctui_json_get(top, "every_ms");
  if (every && every->type == CTUI_JSON_NUMBER) {
    g_every_ms = (int)every->number;
  }
  const CTUI_JSON *boxes = ctui_json_get(top, "boxes");
  if (boxes && boxes->type == CTUI_JSON_ARRAY) {
    static const char *const names[] = {"cpu", "mem", "net", "procs", "gpu"};
    static const int bits[] = {CTUI_WM_TOP_BOX_CPU, CTUI_WM_TOP_BOX_MEM,
                               CTUI_WM_TOP_BOX_NET, CTUI_WM_TOP_BOX_PROCS,
                               CTUI_WM_TOP_BOX_GPU};
    g_shown = 0;
    for (int i = 0; i < boxes->count; i++) {
      const char *n = ctui_json_str(&boxes->items[i], "");
      for (int k = 0; k < 5; k++) {
        if (!strcmp(n, names[k])) {
          g_shown |= 1u << bits[k];
        }
      }
    }
  }
  int sort =
      ctui_wm_top_sort_parse(ctui_json_str(ctui_json_get(top, "sort"), NULL));
  if (sort >= 0) {
    g_pl.sort = sort;
    g_pl.desc = sort != CTUI_WM_TOP_SORT_PID && sort != CTUI_WM_TOP_SORT_USER &&
                sort != CTUI_WM_TOP_SORT_NAME;
  }
}

static const char *human(unsigned long long b, char *buf, size_t cap) {
  static const char *const units[] = {"B", "K", "M", "G", "T", "P"};
  double v = (double)b;
  int u = 0;
  while (v >= 1024 && u < 5) {
    v /= 1024;
    u++;
  }
  snprintf(buf, cap, u ? "%.1f%s" : "%.0f%s", v, units[u]);
  return buf;
}

static int busier(const void *a, const void *b) {
  const CTUI_WM_TOP_PROC *x = *(CTUI_WM_TOP_PROC *const *)a,
                         *y = *(CTUI_WM_TOP_PROC *const *)b;
  if (x->cpu != y->cpu) {
    return x->cpu < y->cpu ? 1 : -1;
  }
  return (x->rss < y->rss) - (x->rss > y->rss);
}

static void dump(const CTUI_WM_TOP *t, int nprocs) {
  const CTUI_WM_TOP_CPUS *c = &t->cpu;
  char a[16], b[16], d[16];
  printf("cpu %5.1f%% (user %.1f, system %.1f, iowait %.1f)", c->total.pct,
         c->total.user_pct, c->total.system_pct, c->total.iowait_pct);
  if (c->package_c > -273) {
    printf("  %s %.1f°C", c->chip, c->package_c);
  }
  printf("  load %.2f %.2f %.2f  up %.0fs\n", c->load[0], c->load[1],
         c->load[2], c->uptime_s);
  if (c->psi_cpu >= 0) {
    printf("pressure (some, 10 s): cpu %.2f memory %.2f io %.2f\n", c->psi_cpu,
           c->psi_mem, c->psi_io);
  }
  for (int i = 0; i < c->ncores; i++) {
    const CTUI_WM_TOP_CPU *k = &c->cores[i];
    if (!k->online) {
      printf("  cpu%-3d offline\n", i);
      continue;
    }
    printf("  cpu%-3d %5.1f%% %5d MHz", i, k->pct, k->freq_mhz);
    if (k->temp_c > -273) {
      printf(" %5.1f°C%s", k->temp_c, k->sensor >= 0 ? "" : " (package)");
    }
    printf("\n");
  }
  for (int i = 0; i < c->nsensors; i++) {
    printf("  sensor %-10s %.1f°C\n", c->sensors[i].label,
           c->sensors[i].temp_c);
  }
  const CTUI_WM_TOP_MEM *m = &t->mem;
  char e[16], f[16], g[16];
  printf("mem total %s used %s available %s cache %s buffers %s free %s\n",
         human(m->total, a, sizeof a), human(m->used, b, sizeof b),
         human(m->available, d, sizeof d), human(m->cache, e, sizeof e),
         human(m->buffers, f, sizeof f), human(m->free, g, sizeof g));
  printf("swap total %s free %s", human(m->swap_total, a, sizeof a),
         human(m->swap_free, b, sizeof b));
  if (m->zram_orig) {
    printf("  zram %s in %s", human(m->zram_orig, a, sizeof a),
           human(m->zram_used, b, sizeof b));
  }
  printf("\n");
  for (int i = 0; i < t->ndisks; i++) {
    const CTUI_WM_TOP_DISK *k = &t->disks[i];
    printf("disk %-20s %-6s %-10s size %s free %s avail %s  r %s/s w %s/s "
           "busy %.0f%%\n",
           k->path, k->fstype, k->block, human(k->size, a, sizeof a),
           human(k->free, b, sizeof b), human(k->avail, d, sizeof d),
           human(k->read_rate > 0 ? (unsigned long long)k->read_rate : 0, e,
                 sizeof e),
           human(k->write_rate > 0 ? (unsigned long long)k->write_rate : 0, f,
                 sizeof f),
           k->busy_pct);
  }
  for (int i = 0; i < t->nnets; i++) {
    const CTUI_WM_TOP_NET *k = &t->nets[i];
    printf(
        "net %-12s %-4s rx %s (%s/s) tx %s (%s/s)\n", k->name,
        k->up ? "up" : "down", human(k->rx, a, sizeof a),
        human(k->rx_rate > 0 ? (unsigned long long)k->rx_rate : 0, b, sizeof b),
        human(k->tx, d, sizeof d),
        human(k->tx_rate > 0 ? (unsigned long long)k->tx_rate : 0, e,
              sizeof e));
  }
  for (int i = 0; i < t->gpus.n; i++) {
    const CTUI_WM_TOP_GPU *g = &t->gpus.gpu[i];
    printf("gpu %s (%s): load %.0f%% memctl %.0f%% vram %s/%s %.0f°C "
           "%.1f/%.0f W %d/%d MHz fan %d%%\n",
           g->name, g->kind, g->load, g->mem_load,
           human(g->vram_used > 0 ? (unsigned long long)g->vram_used : 0, a,
                 sizeof a),
           human(g->vram_total > 0 ? (unsigned long long)g->vram_total : 0, b,
                 sizeof b),
           g->temp_c, g->power_w, g->power_limit_w, g->clock_mhz,
           g->mem_clock_mhz, g->fan_pct);
  }
  if (t->gpus.n) {
    printf("on a gpu:");
    for (int i = 0; i < t->gpus.nprocs; i++) {
      const CTUI_WM_TOP_GPU_PROC *gp = &t->gpus.procs[i];
      const CTUI_WM_TOP_PROC *p = ctui_wm_top_proc(t, gp->pid);
      printf(" %s(%d)%s", p ? p->comm : "?", gp->pid,
             gp->vram >= 0 ? human((unsigned long long)gp->vram, a, sizeof a)
                           : "");
    }
    printf("\n");
  }
  printf("procs %d, running %d\n", t->nprocs, t->procs_running);
  const CTUI_WM_TOP_PROC **v = malloc((size_t)(t->nprocs + 1) * sizeof *v);
  if (!v) {
    return;
  }
  for (int i = 0; i < t->nprocs; i++) {
    v[i] = &t->procs[i];
  }
  qsort(v, (size_t)t->nprocs, sizeof *v, busier);
  printf("%7s %-10s %c %5s %4s %3s %8s %8s %s\n", "PID", "USER", 'S', "CPU%",
         "THR", "NI", "RSS", "IO/s", "COMMAND");
  for (int i = 0; i < t->nprocs && i < nprocs; i++) {
    const CTUI_WM_TOP_PROC *p = v[i];
    char io[16] = "-";
    if (p->io_read_rate >= 0) {
      human((unsigned long long)(p->io_read_rate + p->io_write_rate), io,
            sizeof io);
    }
    printf("%7d %-10.10s %c %5.1f %4d %3d %8s %8s %s\n", p->pid,
           ctui_wm_top_user(p->uid, NULL), p->state, p->cpu, p->threads,
           p->nice, human(p->rss, b, sizeof b), io,
           p->cmdline[0] ? p->cmdline : p->comm);
  }
  free(v);
}

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "top", &argc, argv) != 0) {
    return 2;
  }
  const char *root = "";
  int every = -1, nprocs = 20, dump_cmd = 0;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if (!strcmp(a, "dump")) {
      dump_cmd = 1;
    } else if (!strncmp(a, "--root=", 7)) {
      root = a + 7;
    } else if (!strncmp(a, "--every=", 8)) {
      every = atoi(a + 8);
    } else if (!strncmp(a, "--procs=", 8)) {
      nprocs = atoi(a + 8);
    } else {
      usage(stderr);
      return 2;
    }
  }
  ctui_wm_top_init(&g_t, root);
  if (dump_cmd) {
    ctui_wm_top_sample(&g_t, mono_ms());
    int ms = every >= 0 ? every : 1000;
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000};
    nanosleep(&ts, NULL);
    long long t0 = mono_ms();
    ctui_wm_top_sample(&g_t, mono_ms());
    long long took = mono_ms() - t0;
    dump(&g_t, nprocs);
    printf("(one tick read in %lld ms)\n", took);
    ctui_wm_top_free(&g_t);
    return 0;
  }
  char err[512] = "";
  g_cfg = ctui_wm_config_load(g_sh.config, err, sizeof err);
  ctui_wm_top_plist_init(&g_pl, getuid(), ctui_wm_top_user, NULL);
  configure();
  if (every > 0) {
    g_every_ms = every;
  }
  g_every_ms = g_every_ms < TOP_MIN_EVERY   ? TOP_MIN_EVERY
               : g_every_ms > TOP_MAX_EVERY ? TOP_MAX_EVERY
                                            : g_every_ms;

  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-top: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  g_screen = screen;

  /* a first tick to have something, a short second for the rates */
  ctui_wm_top_sample(&g_t, mono_ms());
  struct timespec ts = {0, 250 * 1000000L};
  nanosleep(&ts, NULL);

  g_boxes_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_top_boxes_render,
                               boxes_layout);
  g_table_w = ctui_widget_make(0, 0, 0, 0, &g_table, ctui_wm_top_table_render,
                               ctui_wm_top_table_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_top_status_render,
                                status_layout);
  g_big_w =
      ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_top_big_render, full_layout);
  g_props_w =
      ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_top_props_render, full_layout);
  g_menu_w = ctui_widget_make(0, 0, 0, 0, &g_menu, ctui_wm_top_menu_render,
                              full_layout);
  g_dlg_w =
      ctui_widget_make(0, 0, 0, 0, &g_dlg, ctui_wm_top_dlg_render, full_layout);
  ctui_wm_top_table_setup();
  ctui_wm_top_tick_now();
  /* the boxes first: their layout places the table */
  /* the windows, the status line (after the big graph: it reads what the
   * pointer is over), then the menu, then a question over all */
  CTUI_WIDGET *widgets[] = {&g_boxes_w,  &g_table_w, &g_props_w, &g_big_w,
                            &g_status_w, &g_menu_w,  &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 7, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-top: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_boxes_w);
  ctui_wm_appshell_title("System Monitor");
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_boxes_w,
                      ctui_wm_top_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_boxes_w,
                      ctui_wm_top_on_mouse);
  g_tick = ctui_timer_register(g_every_ms, &g_boxes_w, on_tick);
  /* a graph's value under the pointer: every motion, in pixels */
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  ctui_mouse_pixels_enable();

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_top_props_close();
  ctui_wm_top_big_close();
  ctui_wm_top_boxes_free();
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_top_plist_free(&g_pl);
  free(g_core_hist);
  ctui_wm_top_free(&g_t);
  ctui_wm_config_free(g_cfg);
  return 0;
}

void ctui_wm_top_next_gpu(void) {
  if (g_t.gpus.n > 1) {
    g_gpu = (g_gpu + 1) % g_t.gpus.n;
    g_gpu_hist.count = g_gpu_mem_hist.count = 0; /* its history starts now */
  }
}

void ctui_wm_top_every(int ms) {
  g_every_ms = ms < TOP_MIN_EVERY   ? TOP_MIN_EVERY
               : ms > TOP_MAX_EVERY ? TOP_MAX_EVERY
                                    : ms;
  ctui_timer_cancel(g_tick);
  g_tick = ctui_timer_register(g_every_ms, &g_boxes_w, on_tick);
}
