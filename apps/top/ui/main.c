/* ctui-top ("ctop"): a resource monitor in the terminal (notes/ctop.md).
 * c0 is the collectors (collect.h); until the screen comes (c1), `dump`
 * prints one tick of them, to check against ps, free and btop. */
#define _GNU_SOURCE
#include "collect.h"

#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-top dump [--root=DIR] [--every=MS] [--procs=N]\n"
             "  one tick of the collectors as text (the screen comes "
             "later)\n");
}

static long long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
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

static const char *user_name(unsigned uid, char *buf, size_t cap) {
  const struct passwd *pw = getpwuid(uid);
  if (pw) {
    snprintf(buf, cap, "%s", pw->pw_name);
  } else {
    snprintf(buf, cap, "%u", uid);
  }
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
    printf("net %-12s %-4s rx %s (%s/s) tx %s (%s/s)\n", k->name,
           k->up ? "up" : "down", human(k->rx, a, sizeof a),
           human(k->rx_rate > 0 ? (unsigned long long)k->rx_rate : 0, b,
                 sizeof b),
           human(k->tx, d, sizeof d),
           human(k->tx_rate > 0 ? (unsigned long long)k->tx_rate : 0, e,
                 sizeof e));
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
           user_name(p->uid, a, sizeof a), p->state, p->cpu, p->threads,
           p->nice, human(p->rss, b, sizeof b), io,
           p->cmdline[0] ? p->cmdline : p->comm);
  }
  free(v);
}

int main(int argc, char **argv) {
  const char *root = "";
  int every = 1000, nprocs = 20, cmd = 0;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if (!strcmp(a, "dump")) {
      cmd = 1;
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
  if (!cmd || every < 0) {
    usage(stderr);
    return 2;
  }
  CTUI_WM_TOP t;
  ctui_wm_top_init(&t, root);
  ctui_wm_top_sample(&t, mono_ms());
  struct timespec ts = {every / 1000, (long)(every % 1000) * 1000000};
  nanosleep(&ts, NULL);
  long long t0 = mono_ms();
  ctui_wm_top_sample(&t, mono_ms());
  long long took = mono_ms() - t0;
  dump(&t, nprocs);
  printf("(one tick read in %lld ms)\n", took);
  ctui_wm_top_free(&t);
  return 0;
}
