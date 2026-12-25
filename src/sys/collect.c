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

void ctui_wm_top_init(CTUI_WM_TOP *top_state, const char *root) {
  memset(top_state, 0, sizeof *top_state);
  snprintf(top_state->root, sizeof top_state->root, "%s", root ? root : "");
  top_state->clk_tck = sysconf(_SC_CLK_TCK);
  top_state->page_size = sysconf(_SC_PAGESIZE);

  if (top_state->clk_tck <= 0) {
    top_state->clk_tck = 100;
  }

  if (top_state->page_size <= 0) {
    top_state->page_size = 4096;
  }

  top_state->statfs = statvfs;
}

void ctui_wm_top_free(CTUI_WM_TOP *top_state) {
  ctui_wm_top_gpus_free(&top_state->gpus);
  free(top_state->cpu.cores);
  free(top_state->disks);
  free(top_state->nets);

  for (int i = 0; i < top_state->nprocs; i++) {
    free(top_state->procs[i].cmdline);
  }

  free(top_state->procs);
  memset(top_state, 0, sizeof *top_state);
}

long ctui_wm_top_read(const CTUI_WM_TOP *top_state, const char *path, char *buf,
                      size_t cap) {
  char full[1024];
  snprintf(full, sizeof full, "%s%s", top_state->root, path);
  int fd = open(full, O_RDONLY | O_CLOEXEC);

  if (fd < 0) {
    return -1;
  }

  size_t len = 0;
  while (len + 1 < cap) {
    ssize_t got = read(fd, buf + len, cap - 1 - len);
    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got <= 0) {
      if (got < 0) {
        int saved_errno = errno;
        close(fd);
        errno = saved_errno;

        return -1;
      }

      break;
    }

    len += (size_t)got;
  }

  close(fd);
  buf[len] = '\0';
  return (long)len;
}

double ctui_wm_top_rate(unsigned long long prev, unsigned long long cur,
                        double dt_s) {
  if (dt_s <= 0 || cur < prev) {
    return 0;
  }

  return (double)(cur - prev) / dt_s;
}

void ctui_wm_top_sample(CTUI_WM_TOP *top_state, long long now_ms) {
  top_state->prev_ms = top_state->now_ms;
  top_state->now_ms = now_ms;
  /* the first sample has nothing to compare against: dt 0 = no rates */
  double dt_s =
      top_state->samples ? (double)(now_ms - top_state->prev_ms) / 1000.0 : 0;

  ctui_wm_top_sample_cpu(top_state);
  ctui_wm_top_sample_mem(top_state);
  ctui_wm_top_sample_disks(top_state, dt_s);
  ctui_wm_top_sample_nets(top_state, dt_s);
  ctui_wm_top_sample_procs(top_state, dt_s);
  ctui_wm_top_sample_gpus(top_state);
  top_state->samples++;
}

/* memory */

static unsigned long long kb_field(const char *text, const char *key) {
  size_t len = strlen(key);
  for (const char *str = text; str && *str;) {
    if (!strncmp(str, key, len) && str[len] == ':') {
      return strtoull(str + len + 1, NULL, 10) * 1024;
    }

    str = strchr(str, '\n');
    str = str ? str + 1 : NULL;
  }

  return 0;
}

int ctui_wm_top_parse_meminfo(const char *text, CTUI_WM_TOP_MEM *mem) {
  unsigned long long zram_orig = mem->zram_orig;
  unsigned long long zram_used = mem->zram_used;

  memset(mem, 0, sizeof *mem);
  mem->zram_orig = zram_orig;
  mem->zram_used = zram_used;
  mem->total = kb_field(text, "MemTotal");

  if (!mem->total) {
    return -1;
  }

  mem->free = kb_field(text, "MemFree");
  mem->available = kb_field(text, "MemAvailable");

  if (!strstr(text, "MemAvailable:")) {
    mem->available = mem->free; /* before 3.14: a guess on the low side */
  }

  mem->buffers = kb_field(text, "Buffers");
  mem->cached = kb_field(text, "Cached");
  mem->sreclaimable = kb_field(text, "SReclaimable");
  mem->shmem = kb_field(text, "Shmem");
  mem->swap_total = kb_field(text, "SwapTotal");
  mem->swap_free = kb_field(text, "SwapFree");
  mem->swap_cached = kb_field(text, "SwapCached");

  if (mem->available > mem->total) {
    mem->available = mem->total;
  }

  mem->used = mem->total - mem->available;
  unsigned long long cached = mem->cached + mem->sreclaimable;

  mem->cache = cached > mem->shmem ? cached - mem->shmem : 0;
  if (mem->swap_free > mem->swap_total) {
    mem->swap_free = mem->swap_total;
  }

  mem->ok = 1;
  return 0;
}

/* what zram holds and costs, summed over /sys/block/zram* */
static void zram(CTUI_WM_TOP *top_state) {
  top_state->mem.zram_orig = top_state->mem.zram_used = 0;
  for (int i = 0; i < 16; i++) {
    char path[64];
    char buf[256];

    snprintf(path, sizeof path, "/sys/block/zram%d/mm_stat", i);
    if (ctui_wm_top_read(top_state, path, buf, sizeof buf) < 0) {
      if (i > 0) {
        break;
      }

      continue;
    }

    unsigned long long orig = 0;
    unsigned long long compr = 0;
    unsigned long long used = 0;

    if (sscanf(buf, "%llu %llu %llu", &orig, &compr, &used) == 3) {
      top_state->mem.zram_orig += orig;
      top_state->mem.zram_used += used;
    }
  }
}

void ctui_wm_top_sample_mem(CTUI_WM_TOP *top_state) {
  char buf[8192];
  zram(top_state);

  if (ctui_wm_top_read(top_state, "/proc/meminfo", buf, sizeof buf) < 0 ||
      ctui_wm_top_parse_meminfo(buf, &top_state->mem) != 0) {
    top_state->mem.ok = 0;
  }
}

/* the network */

static const CTUI_WM_TOP_NET *find_net(const CTUI_WM_TOP_NET *net, int count,
                                       const char *name) {
  for (int i = 0; i < count; i++) {
    if (!strcmp(net[i].name, name)) {
      return &net[i];
    }
  }

  return NULL;
}

void ctui_wm_top_sample_nets(CTUI_WM_TOP *top_state, double dt_s) {
  char buf[16384];
  if (ctui_wm_top_read(top_state, "/proc/net/dev", buf, sizeof buf) < 0) {
    free(top_state->nets);
    top_state->nets = NULL;
    top_state->nnets = 0;

    return;
  }

  int cap = 8;
  int count = 0;
  CTUI_WM_TOP_NET *net = calloc((size_t)cap, sizeof *net);

  /* two header lines, then "  name: rx_bytes packets ... tx_bytes ..." */
  for (char *line = buf, *next; net && line && *line; line = next) {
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

    unsigned long long nums[9];
    if (sscanf(colon + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu",
               &nums[0], &nums[1], &nums[2], &nums[3], &nums[4], &nums[5],
               &nums[6], &nums[7], &nums[8]) != 9) {
      continue;
    }

    if (count == cap) {
      CTUI_WM_TOP_NET *top_net = realloc(net, (size_t)cap * 2 * sizeof *net);
      if (!top_net) {
        break;
      }

      net = top_net;
      cap *= 2;
    }

    CTUI_WM_TOP_NET *new_net = &net[count++];
    memset(new_net, 0, sizeof *new_net);
    snprintf(new_net->name, sizeof new_net->name, "%s", line);
    new_net->rx = nums[0];
    new_net->tx = nums[8];
    new_net->rx_rate = new_net->tx_rate = -1;
    const CTUI_WM_TOP_NET *prev_net =
        find_net(top_state->nets, top_state->nnets, new_net->name);

    if (prev_net && dt_s > 0) {
      new_net->rx_rate = ctui_wm_top_rate(prev_net->rx, new_net->rx, dt_s);
      new_net->tx_rate = ctui_wm_top_rate(prev_net->tx, new_net->tx, dt_s);
    }

    char path[128];
    char st[32];

    snprintf(path, sizeof path, "/sys/class/net/%s/operstate", new_net->name);
    if (ctui_wm_top_read(top_state, path, st, sizeof st) > 0) {
      new_net->up = !strncmp(st, "up", 2) || !strncmp(st, "unknown", 7);
    }
  }

  free(top_state->nets);
  top_state->nets = net;
  top_state->nnets = net ? count : 0;
}

const CTUI_WM_TOP_NET *ctui_wm_top_busiest_net(const CTUI_WM_TOP *top_state) {
  const CTUI_WM_TOP_NET *best = NULL;
  for (int i = 0; i < top_state->nnets; i++) {
    const CTUI_WM_TOP_NET *net = &top_state->nets[i];
    if (strcmp(net->name, "lo") != 0 && net->up &&
        (!best || net->rx + net->tx > best->rx + best->tx)) {
      best = net;
    }
  }

  return best ? best : top_state->nnets ? &top_state->nets[0] : NULL;
}

/* the GPUs */

void ctui_wm_top_sample_gpus(CTUI_WM_TOP *top_state) {
  if (top_state->no_gpu) {
    return;
  }

  ctui_wm_top_gpus_sample(&top_state->gpus, top_state->root);
  for (int i = 0; i < top_state->nprocs; i++) {
    const CTUI_WM_TOP_GPU_PROC *proc =
        ctui_wm_top_gpu_proc(&top_state->gpus, top_state->procs[i].pid);
    top_state->procs[i].on_gpu = proc != NULL;
    top_state->procs[i].gpu_mem = proc ? proc->vram : -1;
  }
}
