/* ctui-top's collectors: the shared part (reading under the root, the
 * tick), memory and the network. The CPU is cpu.c, disks disk.c,
 * processes procs.c. */
#define _GNU_SOURCE
#include "sys/collect.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void ctui_wm_top_init(CTUI_WM_TOP *t, const char *root) {
  memset(t, 0, sizeof *t);
  snprintf(t->root, sizeof t->root, "%s", root ? root : "");
  t->clk_tck = sysconf(_SC_CLK_TCK);
  t->page_size = sysconf(_SC_PAGESIZE);
  if (t->clk_tck <= 0) {
    t->clk_tck = 100;
  }
  if (t->page_size <= 0) {
    t->page_size = 4096;
  }
  t->statfs = statvfs;
}

void ctui_wm_top_free(CTUI_WM_TOP *t) {
  ctui_wm_top_gpus_free(&t->gpus);
  free(t->cpu.cores);
  free(t->disks);
  free(t->nets);
  for (int i = 0; i < t->nprocs; i++) {
    free(t->procs[i].cmdline);
  }
  free(t->procs);
  memset(t, 0, sizeof *t);
}

long ctui_wm_top_read(const CTUI_WM_TOP *t, const char *path, char *buf,
                      size_t cap) {
  char full[1024];
  snprintf(full, sizeof full, "%s%s", t->root, path);
  int fd = open(full, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return -1;
  }
  size_t n = 0;
  while (n + 1 < cap) {
    ssize_t r = read(fd, buf + n, cap - 1 - n);
    if (r < 0 && errno == EINTR) {
      continue;
    }
    if (r <= 0) {
      if (r < 0) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
      }
      break;
    }
    n += (size_t)r;
  }
  close(fd);
  buf[n] = '\0';
  return (long)n;
}

double ctui_wm_top_rate(unsigned long long prev, unsigned long long cur,
                        double dt_s) {
  if (dt_s <= 0 || cur < prev) {
    return 0;
  }
  return (double)(cur - prev) / dt_s;
}

void ctui_wm_top_sample(CTUI_WM_TOP *t, long long now_ms) {
  t->prev_ms = t->now_ms;
  t->now_ms = now_ms;
  /* the first sample has nothing to compare against: dt 0 = no rates */
  double dt_s = t->samples ? (double)(now_ms - t->prev_ms) / 1000.0 : 0;
  ctui_wm_top_sample_cpu(t);
  ctui_wm_top_sample_mem(t);
  ctui_wm_top_sample_disks(t, dt_s);
  ctui_wm_top_sample_nets(t, dt_s);
  ctui_wm_top_sample_procs(t, dt_s);
  ctui_wm_top_sample_gpus(t);
  t->samples++;
}

/* memory */

static unsigned long long kb_field(const char *text, const char *key) {
  size_t kl = strlen(key);
  for (const char *s = text; s && *s;) {
    if (!strncmp(s, key, kl) && s[kl] == ':') {
      return strtoull(s + kl + 1, NULL, 10) * 1024;
    }
    s = strchr(s, '\n');
    s = s ? s + 1 : NULL;
  }
  return 0;
}

int ctui_wm_top_parse_meminfo(const char *text, CTUI_WM_TOP_MEM *m) {
  unsigned long long zo = m->zram_orig, zu = m->zram_used;
  memset(m, 0, sizeof *m);
  m->zram_orig = zo;
  m->zram_used = zu;
  m->total = kb_field(text, "MemTotal");
  if (!m->total) {
    return -1;
  }
  m->free = kb_field(text, "MemFree");
  m->available = kb_field(text, "MemAvailable");
  if (!strstr(text, "MemAvailable:")) {
    m->available = m->free; /* before 3.14: a guess on the low side */
  }
  m->buffers = kb_field(text, "Buffers");
  m->cached = kb_field(text, "Cached");
  m->sreclaimable = kb_field(text, "SReclaimable");
  m->shmem = kb_field(text, "Shmem");
  m->swap_total = kb_field(text, "SwapTotal");
  m->swap_free = kb_field(text, "SwapFree");
  m->swap_cached = kb_field(text, "SwapCached");
  if (m->available > m->total) {
    m->available = m->total;
  }
  m->used = m->total - m->available;
  unsigned long long c = m->cached + m->sreclaimable;
  m->cache = c > m->shmem ? c - m->shmem : 0;
  if (m->swap_free > m->swap_total) {
    m->swap_free = m->swap_total;
  }
  m->ok = 1;
  return 0;
}

/* what zram holds and costs, summed over /sys/block/zram* */
static void zram(CTUI_WM_TOP *t) {
  t->mem.zram_orig = t->mem.zram_used = 0;
  for (int i = 0; i < 16; i++) {
    char path[64], buf[256];
    snprintf(path, sizeof path, "/sys/block/zram%d/mm_stat", i);
    if (ctui_wm_top_read(t, path, buf, sizeof buf) < 0) {
      if (i > 0) {
        break;
      }
      continue;
    }
    unsigned long long orig = 0, compr = 0, used = 0;
    if (sscanf(buf, "%llu %llu %llu", &orig, &compr, &used) == 3) {
      t->mem.zram_orig += orig;
      t->mem.zram_used += used;
    }
  }
}

void ctui_wm_top_sample_mem(CTUI_WM_TOP *t) {
  char buf[8192];
  zram(t);
  if (ctui_wm_top_read(t, "/proc/meminfo", buf, sizeof buf) < 0 ||
      ctui_wm_top_parse_meminfo(buf, &t->mem) != 0) {
    t->mem.ok = 0;
  }
}

/* the network */

static const CTUI_WM_TOP_NET *find_net(const CTUI_WM_TOP_NET *v, int n,
                                       const char *name) {
  for (int i = 0; i < n; i++) {
    if (!strcmp(v[i].name, name)) {
      return &v[i];
    }
  }
  return NULL;
}

void ctui_wm_top_sample_nets(CTUI_WM_TOP *t, double dt_s) {
  char buf[16384];
  if (ctui_wm_top_read(t, "/proc/net/dev", buf, sizeof buf) < 0) {
    free(t->nets);
    t->nets = NULL;
    t->nnets = 0;
    return;
  }
  int cap = 8, n = 0;
  CTUI_WM_TOP_NET *v = calloc((size_t)cap, sizeof *v);
  /* two header lines, then "  name: rx_bytes packets ... tx_bytes ..." */
  for (char *line = buf, *next; v && line && *line; line = next) {
    next = strchr(line, '\n');
    if (next) {
      *next++ = '\0';
    }
    char *colon = strchr(line, ':');
    if (!colon) {
      continue;
    }
    *colon = '\0';
    while (*line == ' ') {
      line++;
    }
    unsigned long long f[9];
    if (sscanf(colon + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu", &f[0],
               &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7], &f[8]) != 9) {
      continue;
    }
    if (n == cap) {
      CTUI_WM_TOP_NET *g = realloc(v, (size_t)cap * 2 * sizeof *v);
      if (!g) {
        break;
      }
      v = g;
      cap *= 2;
    }
    CTUI_WM_TOP_NET *e = &v[n++];
    memset(e, 0, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", line);
    e->rx = f[0];
    e->tx = f[8];
    e->rx_rate = e->tx_rate = -1;
    const CTUI_WM_TOP_NET *p = find_net(t->nets, t->nnets, e->name);
    if (p && dt_s > 0) {
      e->rx_rate = ctui_wm_top_rate(p->rx, e->rx, dt_s);
      e->tx_rate = ctui_wm_top_rate(p->tx, e->tx, dt_s);
    }
    char path[128], st[32];
    snprintf(path, sizeof path, "/sys/class/net/%s/operstate", e->name);
    if (ctui_wm_top_read(t, path, st, sizeof st) > 0) {
      e->up = !strncmp(st, "up", 2) || !strncmp(st, "unknown", 7);
    }
  }
  free(t->nets);
  t->nets = v;
  t->nnets = v ? n : 0;
}

const CTUI_WM_TOP_NET *ctui_wm_top_busiest_net(const CTUI_WM_TOP *t) {
  const CTUI_WM_TOP_NET *best = NULL;
  for (int i = 0; i < t->nnets; i++) {
    const CTUI_WM_TOP_NET *n = &t->nets[i];
    if (strcmp(n->name, "lo") != 0 && n->up &&
        (!best || n->rx + n->tx > best->rx + best->tx)) {
      best = n;
    }
  }
  return best ? best : t->nnets ? &t->nets[0] : NULL;
}

/* the GPUs */

void ctui_wm_top_sample_gpus(CTUI_WM_TOP *t) {
  if (t->no_gpu) {
    return;
  }
  ctui_wm_top_gpus_sample(&t->gpus, t->root);
  for (int i = 0; i < t->nprocs; i++) {
    const CTUI_WM_TOP_GPU_PROC *g =
        ctui_wm_top_gpu_proc(&t->gpus, t->procs[i].pid);
    t->procs[i].on_gpu = g != NULL;
    t->procs[i].gpu_mem = g ? g->vram : -1;
  }
}
