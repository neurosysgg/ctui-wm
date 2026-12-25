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

#include "link/hostwin.h"

#ifdef TOP_HOST
#include "base/kittyconf.h"
#include "vk/host.h"
#endif

static long long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void usage(FILE *file) {
  fprintf(file,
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
  const struct passwd *user = getpwuid(uid);

  if (user) {
    snprintf(out, 32, "%s", user->pw_name);
  }

  else {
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
  const CTUI_WM_TOP_CPUS *cpus = &ui->t.cpu;
  ctui_wm_top_ring_push(&ui->cpu_hist, cpus->total.pct);
  ctui_wm_top_ring_push(&ui->cpu_kern, cpus->total.system_pct);

  if (ui->core_hist_n != cpus->ncores) {
    free(ui->core_hist);
    ui->core_hist = calloc((size_t)(cpus->ncores ? cpus->ncores : 1),
                           sizeof *ui->core_hist);
    ui->core_hist_n = ui->core_hist ? cpus->ncores : 0;
  }

  for (int i = 0; i < ui->core_hist_n; i++) {
    ctui_wm_top_ring_push(&ui->core_hist[i], cpus->cores[i].pct);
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
  const CTUI_WM_TOP_NET *net = ctui_wm_top_net_shown(ui);

  if (net) {
    ctui_wm_top_rates_push(&ui->rx, net->rx_rate);
    ctui_wm_top_rates_push(&ui->tx, net->tx_rate);
  }
}

void ctui_wm_top_tick_now(TOP_UI *ui) {
  ctui_wm_top_sample(&ui->t, mono_ms());
  push_history(ui);
  ctui_wm_top_plist_build(&ui->pl, &ui->t);
  ctui_wm_top_table_sync(ui);
  ctui_wm_top_props_tick(ui);
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TOP_UI *ui = self->widget_data;
  (void)event;
  int disks = ui->t.ndisks;
  int gpus = ui->t.gpus.n;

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
      const char *value = ctui_json_str(&boxes->items[i], "");
      for (int k = 0; k < 5; k++) {
        if (!strcmp(value, names[k])) {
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

static const char *human(unsigned long long byte_count, char *buf, size_t cap) {
  static const char *const units[] = {"B", "K", "M", "G", "T", "P"};
  double value = (double)byte_count;
  int unit = 0;

  while (value >= 1024 && unit < 5) {
    value /= 1024;
    unit++;
  }

  snprintf(buf, cap, unit ? "%.1f%s" : "%.0f%s", value, units[unit]);
  return buf;
}

static int busier(const void *a, const void *b) {
  const CTUI_WM_TOP_PROC *x = *(CTUI_WM_TOP_PROC *const *)a;
  const CTUI_WM_TOP_PROC *y = *(CTUI_WM_TOP_PROC *const *)b;

  if (x->cpu != y->cpu) {
    return x->cpu < y->cpu ? 1 : -1;
  }

  if (x->rss != y->rss) {
    return (x->rss < y->rss) - (x->rss > y->rss);
  }

  return (x->pid > y->pid) - (x->pid < y->pid);
}

static void dump(TOP_UI *ui, const CTUI_WM_TOP *top_state, int nprocs) {
  const CTUI_WM_TOP_CPUS *cpus = &top_state->cpu;
  char a[16];
  char b[16];
  char avail_text[16];

  printf("cpu %5.1f%% (user %.1f, system %.1f, iowait %.1f)", cpus->total.pct,
         cpus->total.user_pct, cpus->total.system_pct, cpus->total.iowait_pct);
  if (cpus->package_c > -273) {
    printf("  %s %.1f°C", cpus->chip, cpus->package_c);
  }

  printf("  load %.2f %.2f %.2f  up %.0fs\n", cpus->load[0], cpus->load[1],
         cpus->load[2], cpus->uptime_s);
  if (cpus->psi_cpu >= 0) {
    printf("pressure (some, 10 s): cpu %.2f memory %.2f io %.2f\n",
           cpus->psi_cpu, cpus->psi_mem, cpus->psi_io);
  }

  for (int i = 0; i < cpus->ncores; i++) {
    const CTUI_WM_TOP_CPU *core = &cpus->cores[i];
    if (!core->online) {
      printf("  cpu%-3d offline\n", i);
      continue;
    }

    printf("  cpu%-3d %5.1f%% %5d MHz", i, core->pct, core->freq_mhz);
    if (core->temp_c > -273) {
      printf(" %5.1f°C%s", core->temp_c, core->sensor >= 0 ? "" : " (package)");
    }

    printf("\n");
  }

  for (int i = 0; i < cpus->nsensors; i++) {
    printf("  sensor %-10s %.1f°C\n", cpus->sensors[i].label,
           cpus->sensors[i].temp_c);
  }

  const CTUI_WM_TOP_MEM *top_mem = &top_state->mem;
  char end[16];
  char buffers_text[16];
  char free_text[16];

  printf("mem total %s used %s available %s cache %s buffers %s free %s\n",
         human(top_mem->total, a, sizeof a), human(top_mem->used, b, sizeof b),
         human(top_mem->available, avail_text, sizeof avail_text),
         human(top_mem->cache, end, sizeof end),
         human(top_mem->buffers, buffers_text, sizeof buffers_text),
         human(top_mem->free, free_text, sizeof free_text));
  printf("swap total %s free %s", human(top_mem->swap_total, a, sizeof a),
         human(top_mem->swap_free, b, sizeof b));

  if (top_mem->zram_orig) {
    printf("  zram %s in %s", human(top_mem->zram_orig, a, sizeof a),
           human(top_mem->zram_used, b, sizeof b));
  }

  printf("\n");
  for (int i = 0; i < top_state->ndisks; i++) {
    const CTUI_WM_TOP_DISK *disk = &top_state->disks[i];
    printf(
        "disk %-20s %-6s %-10s size %s free %s avail %s  r %s/s w %s/s "
        "busy %.0f%%\n",
        disk->path, disk->fstype, disk->block, human(disk->size, a, sizeof a),
        human(disk->free, b, sizeof b),
        human(disk->avail, avail_text, sizeof avail_text),
        human(disk->read_rate > 0 ? (unsigned long long)disk->read_rate : 0,
              end, sizeof end),
        human(disk->write_rate > 0 ? (unsigned long long)disk->write_rate : 0,
              buffers_text, sizeof buffers_text),
        disk->busy_pct);
  }

  for (int i = 0; i < top_state->nnets; i++) {
    const CTUI_WM_TOP_NET *net = &top_state->nets[i];
    printf("net %-12s %-4s rx %s (%s/s) tx %s (%s/s)\n", net->name,
           net->up ? "up" : "down", human(net->rx, a, sizeof a),
           human(net->rx_rate > 0 ? (unsigned long long)net->rx_rate : 0, b,
                 sizeof b),
           human(net->tx, avail_text, sizeof avail_text),
           human(net->tx_rate > 0 ? (unsigned long long)net->tx_rate : 0, end,
                 sizeof end));
  }

  for (int i = 0; i < top_state->gpus.n; i++) {
    const CTUI_WM_TOP_GPU *gpu = &top_state->gpus.gpu[i];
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

  if (top_state->gpus.n) {
    printf("on a gpu:");
    for (int i = 0; i < top_state->gpus.nprocs; i++) {
      const CTUI_WM_TOP_GPU_PROC *gpu_proc = &top_state->gpus.procs[i];
      const CTUI_WM_TOP_PROC *proc = ctui_wm_top_proc(top_state, gpu_proc->pid);

      printf(" %s(%d)%s", proc ? proc->comm : "?", gpu_proc->pid,
             gpu_proc->vram >= 0
                 ? human((unsigned long long)gpu_proc->vram, a, sizeof a)
                 : "");
    }

    printf("\n");
  }

  printf("procs %d, running %d\n", top_state->nprocs, top_state->procs_running);
  const CTUI_WM_TOP_PROC **top_proc =
      malloc((size_t)(top_state->nprocs + 1) * sizeof *top_proc);

  if (!top_proc) {
    return;
  }

  for (int i = 0; i < top_state->nprocs; i++) {
    top_proc[i] = &top_state->procs[i];
  }

  qsort(top_proc, (size_t)top_state->nprocs, sizeof *top_proc, busier);
  printf("%7s %-10s %c %5s %4s %3s %8s %8s %s\n", "PID", "USER", 'S', "CPU%",
         "THR", "NI", "RSS", "IO/s", "COMMAND");

  for (int i = 0; i < top_state->nprocs && i < nprocs; i++) {
    const CTUI_WM_TOP_PROC *proc = top_proc[i];
    char io[16] = "-";

    if (proc->io_read_rate >= 0) {
      human((unsigned long long)(proc->io_read_rate + proc->io_write_rate), io,
            sizeof io);
    }

    printf("%7d %-10.10s %c %5.2f %4d %3d %8s %8s %s\n", proc->pid,
           ctui_wm_top_user(proc->uid, ui), proc->state, proc->cpu,
           proc->threads, proc->nice, human(proc->rss, b, sizeof b), io,
           proc->cmdline[0] ? proc->cmdline : proc->comm);
  }

  free(top_proc);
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
  int every = -1;
  int nprocs = 20;
  int dump_cmd = 0;
  int window = 0;

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
      usage(stdout);
      return 0;
    }

    if (!strcmp(arg, "dump")) {
      dump_cmd = 1;
    }

    else if (!strcmp(arg, "-w") || !strcmp(arg, "--window")) {
      window = 1;
    }

    else if (!strncmp(arg, "--root=", 7)) {
      root = arg + 7;
    }

    else if (!strncmp(arg, "--every=", 8)) {
      every = atoi(arg + 8);
    }

    else if (!strncmp(arg, "--procs=", 8)) {
      nprocs = atoi(arg + 8);
    }

    else {
      usage(stderr);
      return 2;
    }
  }

  ctui_wm_top_init(&ui->t, root);
  if (dump_cmd) {
    ctui_wm_top_sample(&ui->t, mono_ms());
    int ms = every >= 0 ? every : 1000;
    struct timespec now = {ms / 1000, (long)(ms % 1000) * 1000000};
    nanosleep(&now, NULL);
    long long started = mono_ms();
    ctui_wm_top_sample(&ui->t, mono_ms());
    long long took = mono_ms() - started;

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

  int rows;
  int cols;
  CTUI_HOSTWIN *hostwin = NULL;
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
    hostwin = ctui_hostwin_open("System Monitor", "ctui-top", 1280, 800, &rows,
                                &cols, why, sizeof why);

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
  }

  else if (!window) {
    /* a ctui-term pane's link when there's one, else the terminal */
    CTUI_GFX_MODE mode = CTUI_GFX_ANSI16;
    if (ctui_wm_appshell_start(&ui->sh, E_WRN | E_ERR, &mode, &rows, &cols) !=
        0) {
      fprintf(stderr, "ctui-top: can't set up the terminal\n");
      return 1;
    }
  }

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  ui->screen = screen;

  /* a first tick to have something, a short second for the rates */
  ctui_wm_top_sample(&ui->t, mono_ms());
  struct timespec now = {0, 250 * 1000000L};

  nanosleep(&now, NULL);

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
    ctui_hostwin_close(hostwin);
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
    ctui_hostwin_attach(hostwin, screen);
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
  ctui_hostwin_close(hostwin);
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
