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

#include "app/hostwin.h"

#ifdef TOP_HOST
#include "base/kittyconf.h"
#include "vk/host.h"
#endif

static long long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void usage(FILE *f) {
  fprintf(f,
          "usage: ctui-top [-w] [--config=PATH] [--every=MS] [--root=DIR]\n"
          "       ctui-top dump [--root=DIR] [--every=MS] [--procs=N]\n"
          "A resource monitor: CPU, memory, disks, network, processes.\n"
          "--every: the tick (the config's \"top\": {\"every_ms\"}, else "
          "2000);\n--root: read /proc and /sys under DIR (a fixture); dump: "
          "one tick as text.\n-w, --window: a window, not the terminal: drawn "
          "by the desktop's ctui-host, else on a GPU device of its own (ctui's "
          "vk/host.h).\n");
}

const char *ctui_wm_top_user(unsigned uid, void *ctx) {
  TOP_UI *ui = ctx;
  for (int i = 0; i < ui->nusers; i++) {
    if (ui->users[i].uid == uid) {
      return ui->users[i].name;
    }
  }
  char *out = ui->nusers < 64 ? ui->users[ui->nusers].name : ui->user_scratch;
  const struct passwd *pw = getpwuid(uid);
  if (pw) {
    snprintf(out, 32, "%s", pw->pw_name);
  } else {
    snprintf(out, 32, "%u", uid);
  }
  if (ui->nusers < 64) {
    ui->users[ui->nusers++].uid = uid;
  }
  return out;
}

const CTUI_WM_TOP_NET *ctui_wm_top_net_shown(TOP_UI *ui) {
  for (int i = 0; i < ui->t.nnets; i++) {
    if (!strcmp(ui->t.nets[i].name, ui->net)) {
      return &ui->t.nets[i];
    }
  }
  return NULL;
}

/* the busiest interface that's up and not lo, until one is picked */
static void pick_net(TOP_UI *ui) {
  if (ctui_wm_top_net_shown(ui)) {
    return;
  }
  const CTUI_WM_TOP_NET *best = ctui_wm_top_busiest_net(&ui->t);
  snprintf(ui->net, sizeof ui->net, "%s", best ? best->name : "");
  ui->rx.count = ui->tx.count = 0;
}

static void push_history(TOP_UI *ui) {
  const CTUI_WM_TOP_CPUS *c = &ui->t.cpu;
  ctui_wm_top_ring_push(&ui->cpu_hist, c->total.pct);
  ctui_wm_top_ring_push(&ui->cpu_kern, c->total.system_pct);
  if (ui->core_hist_n != c->ncores) {
    free(ui->core_hist);
    ui->core_hist =
        calloc((size_t)(c->ncores ? c->ncores : 1), sizeof *ui->core_hist);
    ui->core_hist_n = ui->core_hist ? c->ncores : 0;
  }
  for (int i = 0; i < ui->core_hist_n; i++) {
    ctui_wm_top_ring_push(&ui->core_hist[i], c->cores[i].pct);
  }
  if (ui->t.mem.ok && ui->t.mem.total) {
    ctui_wm_top_ring_push(&ui->mem_hist, (double)ui->t.mem.used * 100.0 /
                                             (double)ui->t.mem.total);
  }
  if (ui->gpu >= ui->t.gpus.n) {
    ui->gpu = 0;
  }
  if (ui->gpu < ui->t.gpus.n) {
    ctui_wm_top_ring_push(&ui->gpu_hist, ui->t.gpus.gpu[ui->gpu].load);
    ctui_wm_top_ring_push(&ui->gpu_mem_hist, ui->t.gpus.gpu[ui->gpu].mem_load);
  }
  pick_net(ui);
  const CTUI_WM_TOP_NET *n = ctui_wm_top_net_shown(ui);
  if (n) {
    ctui_wm_top_rates_push(&ui->rx, n->rx_rate);
    ctui_wm_top_rates_push(&ui->tx, n->tx_rate);
  }
}

void ctui_wm_top_tick_now(TOP_UI *ui) {
  ctui_wm_top_sample(&ui->t, mono_ms());
  push_history(ui);
  ctui_wm_top_plist_build(&ui->pl, &ui->t);
  ctui_wm_top_table_sync(ui);
  ctui_wm_top_props_tick(ui);
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  TOP_UI *ui = self->widget_data;
  (void)ev;
  int disks = ui->t.ndisks, gpus = ui->t.gpus.n;
  ctui_wm_top_tick_now(ui);
  if (disks != ui->t.ndisks || !gpus != !ui->t.gpus.n) {
    ctui_wm_top_relayout(ui);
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
  TOP_UI *ui = self->widget_data;
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows > 1 ? comp->rows - 1 : 0;
  unsigned shown =
      ui->t.gpus.n ? ui->shown : ui->shown & ~(1u << CTUI_WM_TOP_BOX_GPU);
  ctui_wm_top_layout(self->h, self->w, shown, ui->t.ndisks, &ui->sizes,
                     ui->box);
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_top_relayout(TOP_UI *ui) {
  ctui_app_resize(&ui->app, ui->screen, ui->app.comp->rows, ui->app.comp->cols);
}

/* the config's "top" */
static void configure(TOP_UI *ui) {
  const CTUI_JSON *top = ui->cfg ? ui->cfg->top : NULL;
  const CTUI_JSON *every = ctui_json_get(top, "every_ms");
  if (every && every->type == CTUI_JSON_NUMBER) {
    ui->every_ms = (int)every->number;
  }
  const CTUI_JSON *boxes = ctui_json_get(top, "boxes");
  if (boxes && boxes->type == CTUI_JSON_ARRAY) {
    static const char *const names[] = {"cpu", "mem", "net", "procs", "gpu"};
    static const int bits[] = {CTUI_WM_TOP_BOX_CPU, CTUI_WM_TOP_BOX_MEM,
                               CTUI_WM_TOP_BOX_NET, CTUI_WM_TOP_BOX_PROCS,
                               CTUI_WM_TOP_BOX_GPU};
    ui->shown = 0;
    for (int i = 0; i < boxes->count; i++) {
      const char *n = ctui_json_str(&boxes->items[i], "");
      for (int k = 0; k < 5; k++) {
        if (!strcmp(n, names[k])) {
          ui->shown |= 1u << bits[k];
        }
      }
    }
  }
  int sort =
      ctui_wm_top_sort_parse(ctui_json_str(ctui_json_get(top, "sort"), NULL));
  if (sort >= 0) {
    ui->pl.sort = sort;
    ui->pl.desc = sort != CTUI_WM_TOP_SORT_PID &&
                  sort != CTUI_WM_TOP_SORT_USER &&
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
  if (x->rss != y->rss) {
    return (x->rss < y->rss) - (x->rss > y->rss);
  }
  return (x->pid > y->pid) - (x->pid < y->pid);
}

static void dump(TOP_UI *ui, const CTUI_WM_TOP *t, int nprocs) {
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
    const CTUI_WM_TOP_GPU *gpu = &t->gpus.gpu[i];
    printf("gpu %s (%s): load %.0f%% memctl %.0f%% vram %s/%s %.0f°C "
           "%.1f/%.0f W %d/%d MHz fan %d%%\n",
           gpu->name, gpu->kind, gpu->load, gpu->mem_load,
           human(gpu->vram_used > 0 ? (unsigned long long)gpu->vram_used : 0, a,
                 sizeof a),
           human(gpu->vram_total > 0 ? (unsigned long long)gpu->vram_total : 0,
                 b, sizeof b),
           gpu->temp_c, gpu->power_w, gpu->power_limit_w, gpu->clock_mhz,
           gpu->mem_clock_mhz, gpu->fan_pct);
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
           ctui_wm_top_user(p->uid, ui), p->state, p->cpu, p->threads, p->nice,
           human(p->rss, b, sizeof b), io,
           p->cmdline[0] ? p->cmdline : p->comm);
  }
  free(v);
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(TOP_UI *ui) {
  ui->shown = CTUI_WM_TOP_SHOW_ALL;
  ui->every_ms = 2000;
  ui->seam.seam = -1;
  ui->table = (CTUI_TABLE){
      .columns = ui->shown_cols, .header = 1, .sort_col = -1, .ctx = ui};
  ui->filter =
      (CTUI_ENTRY){.buf = ui->filter_buf,
                   .cap = sizeof ui->filter_buf,
                   .placeholder = "a name, part of a command, or a pid"};
  ui->dlg = (CTUI_DIALOG){.progress = -1};
}

int main(int argc, char **argv) {
  static TOP_UI state;
  TOP_UI *ui = &state;
  ui_init(ui);
  if (ctui_wm_appshell_init(&ui->sh, "top", &argc, argv) != 0) {
    return 2;
  }
  const char *root = "";
  int every = -1, nprocs = 20, dump_cmd = 0, window = 0;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if (!strcmp(a, "dump")) {
      dump_cmd = 1;
    } else if (!strcmp(a, "-w") || !strcmp(a, "--window")) {
      window = 1;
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
  ctui_wm_top_init(&ui->t, root);
  if (dump_cmd) {
    ctui_wm_top_sample(&ui->t, mono_ms());
    int ms = every >= 0 ? every : 1000;
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000};
    nanosleep(&ts, NULL);
    long long t0 = mono_ms();
    ctui_wm_top_sample(&ui->t, mono_ms());
    long long took = mono_ms() - t0;
    dump(ui, &ui->t, nprocs);
    printf("(one tick read in %lld ms)\n", took);
    ctui_wm_top_free(&ui->t);
    return 0;
  }
  char err[512] = "";
  ui->cfg = ctui_wm_config_load(ui->sh.config, err, sizeof err);
  ctui_wm_top_plist_init(&ui->pl, getuid(), ctui_wm_top_user, ui);
  configure(ui);
  if (every > 0) {
    ui->every_ms = every;
  }
  ui->every_ms = ui->every_ms < TOP_MIN_EVERY   ? TOP_MIN_EVERY
                 : ui->every_ms > TOP_MAX_EVERY ? TOP_MAX_EVERY
                                                : ui->every_ms;

  int rows, cols;
  CTUI_WM_HOSTWIN *hostwin = NULL;
  char why[256] = "";
#ifdef TOP_HOST
  CTUI_HOST *host = NULL;
#endif
  if (window) {
    /* no terminal: the window is the input and the screen, kitty's image
     * calls (the look's graphs) go to the GPU at exactly the kitty tier.
     * The desktop's ctui-host first (no device of our own), the theme
     * its */
    ctui_log_init(E_WRN | E_ERR);
    hostwin = ctui_wm_hostwin_open("System Monitor", "ctui-top", 1280, 800,
                                   &rows, &cols, why, sizeof why);
    if (hostwin) {
      ui->sh.window = 1;
    }
  }
  if (window && !hostwin) {
#ifdef TOP_HOST
    ctui_logf(E_INF, "[CTUI_WM:TOP] - %s: a device of its own\n", why);
    host = ctui_host_open("System Monitor", "ctui-top", 1280, 800, &rows, &cols,
                          why, sizeof why);
    if (!host) {
      fprintf(stderr, "ctui-top: no window: %s\n", why);
      return 1;
    }
    ctui_gfx_set_mode(CTUI_GFX_KITTY);
    ui->sh.window = 1;
    /* kitty.conf's theme, as the app's colours look in a kitty */
    uint32_t pal[CTUI_WM_KITTY_COLOURS];
    if (ctui_wm_kitty_palette(pal) == 0) {
      ctui_host_set_palette(host, pal);
      ctui_host_set_default(host, pal[CTUI_WM_KITTY_FG], pal[CTUI_WM_KITTY_BG]);
    }
#else
    fprintf(stderr,
            "ctui-top: no window: %s (and built without one of its own: "
            "Vulkan, glslc or xxd were missing)\n",
            why);
    return 2;
#endif
  } else if (!window) {
    /* a ctui-term pane's link when there's one, else the terminal */
    CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
    if (ctui_wm_appshell_start(&ui->sh, E_WRN | E_ERR, &gfx, &rows, &cols) !=
        0) {
      fprintf(stderr, "ctui-top: can't set up the terminal\n");
      return 1;
    }
  }
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  ui->screen = screen;

  /* a first tick to have something, a short second for the rates */
  ctui_wm_top_sample(&ui->t, mono_ms());
  struct timespec ts = {0, 250 * 1000000L};
  nanosleep(&ts, NULL);

  ui->boxes_w =
      ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_top_boxes_render, boxes_layout);
  ui->table_w =
      ctui_widget_make(0, 0, 0, 0, &ui->table, ctui_wm_top_table_render,
                       ctui_wm_top_table_layout);
  ui->status_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_top_status_render,
                                  status_layout);
  ui->big_w =
      ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_top_big_render, full_layout);
  ui->props_w =
      ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_top_props_render, full_layout);
  ui->menu_w = ctui_widget_make(0, 0, 0, 0, &ui->menu, ctui_wm_top_menu_render,
                                full_layout);
  ui->dlg_w = ctui_widget_make(0, 0, 0, 0, &ui->dlg, ctui_wm_top_dlg_render,
                               full_layout);
  ctui_wm_top_table_setup(ui);
  ctui_wm_top_tick_now(ui);
  /* the boxes first: their layout places the table */
  /* the windows, the status line (after the big graph: it reads what the
   * pointer is over), then the menu, then a question over all */
  CTUI_WIDGET *widgets[] = {&ui->boxes_w, &ui->table_w,  &ui->props_w,
                            &ui->big_w,   &ui->status_w, &ui->menu_w,
                            &ui->dlg_w};
  if (ctui_app_init(&ui->app, widgets, 7, rows, cols) != 0) {
    ctui_wm_hostwin_close(hostwin);
#ifdef TOP_HOST
    ctui_host_close(host);
#endif
    ctui_shutdown();
    fprintf(stderr, "ctui-top: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&ui->sh, &ui->app, &ui->boxes_w);
  ctui_wm_appshell_title("System Monitor");
  /* the selectors a test reads (node/ui.h; nothing without ui/) */
  ctui_ui_name(ui->sh.ui, &ui->table, "processes", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->filter, "filter", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->dlg, "dialog", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->menu, "menu", CTUI_UI_RDONLY, NULL, NULL);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->boxes_w,
                      ctui_wm_top_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->boxes_w,
                      ctui_wm_top_on_mouse);
  ui->tick = ctui_timer_register(ui->every_ms, &ui->boxes_w, on_tick);
  /* a graph's value under the pointer: every motion, in pixels */
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY);
  ctui_mouse_pixels_enable();

  if (hostwin) {
    ctui_wm_hostwin_attach(hostwin, screen);
  }
  ctui_wm_appshell_attach(&ui->sh, screen);
#ifdef TOP_HOST
  if (host) {
    ctui_host_attach(host, screen);
  }
#endif
  ctui_app_run(&ui->app, screen, 0);

  ctui_wm_appshell_done(&ui->sh);

  ctui_wm_top_props_close(ui);
  ctui_wm_top_big_close(ui);
  ctui_wm_top_boxes_free(ui);
  ctui_app_free(&ui->app);
  /* the link gives the screen its sink back: before it's freed */
  ctui_wm_hostwin_close(hostwin);
  ctui_wm_appshell_stop(&ui->sh);
  ctui_screen_free(screen);
#ifdef TOP_HOST
  ctui_host_close(host);
#endif
  ctui_shutdown();
  ctui_wm_top_plist_free(&ui->pl);
  free(ui->core_hist);
  ctui_wm_top_free(&ui->t);
  ctui_wm_config_free(ui->cfg);
  return 0;
}

void ctui_wm_top_next_gpu(TOP_UI *ui) {
  if (ui->t.gpus.n > 1) {
    ui->gpu = (ui->gpu + 1) % ui->t.gpus.n;
    ui->gpu_hist.count = ui->gpu_mem_hist.count =
        0; /* its history starts now */
  }
}

void ctui_wm_top_every(TOP_UI *ui, int ms) {
  ui->every_ms = ms < TOP_MIN_EVERY   ? TOP_MIN_EVERY
                 : ms > TOP_MAX_EVERY ? TOP_MAX_EVERY
                                      : ms;
  ctui_timer_cancel(ui->tick);
  ui->tick = ctui_timer_register(ui->every_ms, &ui->boxes_w, on_tick);
}
