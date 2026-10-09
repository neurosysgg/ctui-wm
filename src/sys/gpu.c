/* ctui-top's GPUs: NVML (dlopen'd) and amdgpu's sysfs. */
#define _GNU_SOURCE
#include "sys/gpu.h"

#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NVML_TEMP_GPU 0
#define NVML_CLOCK_GRAPHICS 0
#define NVML_CLOCK_MEM 2
#define NVML_NOT_AVAILABLE 0xffffffffffffffffull

static CTUI_WM_TOP_NVML g_nvml; /* what dlsym found */

/* one symbol of the first name the library has */
static void *sym(void *lib, const char *a, const char *b) {
  void *f = dlsym(lib, a);
  return f || !b ? f : dlsym(lib, b);
}

static int load_nvml(CTUI_WM_TOP_GPUS *g) {
  g->lib = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!g->lib) {
    return -1;
  }
  /* function pointers out of void *: POSIX allows it, ISO C doesn't say */
#define SYM(field, a, b) *(void **)&g_nvml.field = sym(g->lib, a, b)
  SYM(init, "nvmlInit_v2", "nvmlInit");
  SYM(shutdown, "nvmlShutdown", NULL);
  SYM(count, "nvmlDeviceGetCount_v2", "nvmlDeviceGetCount");
  SYM(handle, "nvmlDeviceGetHandleByIndex_v2", "nvmlDeviceGetHandleByIndex");
  SYM(name, "nvmlDeviceGetName", NULL);
  SYM(util, "nvmlDeviceGetUtilizationRates", NULL);
  SYM(mem, "nvmlDeviceGetMemoryInfo", NULL);
  SYM(mem2, "nvmlDeviceGetMemoryInfo_v2", NULL);
  SYM(temp, "nvmlDeviceGetTemperature", NULL);
  SYM(power, "nvmlDeviceGetPowerUsage", NULL);
  SYM(limit, "nvmlDeviceGetEnforcedPowerLimit", NULL);
  SYM(clock, "nvmlDeviceGetClockInfo", NULL);
  SYM(fan, "nvmlDeviceGetFanSpeed", NULL);
  /* v3 and v2 share the struct; v1's is shorter: not used */
  SYM(gprocs, "nvmlDeviceGetGraphicsRunningProcesses_v3",
      "nvmlDeviceGetGraphicsRunningProcesses_v2");
  SYM(cprocs, "nvmlDeviceGetComputeRunningProcesses_v3",
      "nvmlDeviceGetComputeRunningProcesses_v2");
#undef SYM
  if (!g_nvml.init || !g_nvml.count || !g_nvml.handle) {
    dlclose(g->lib);
    g->lib = NULL;
    return -1;
  }
  g->nvml = &g_nvml;
  return 0;
}

static void add_proc(CTUI_WM_TOP_GPUS *g, unsigned int pid,
                     unsigned long long used) {
  long long vram = used == NVML_NOT_AVAILABLE ? -1 : (long long)used;
  for (int i = 0; i < g->nprocs; i++) {
    if (g->procs[i].pid == (int)pid) {
      if (vram >= 0) { /* on two cards, or graphics and compute */
        g->procs[i].vram =
            g->procs[i].vram < 0 ? vram : g->procs[i].vram + vram;
      }
      return;
    }
  }
  if (g->nprocs < CTUI_WM_TOP_GPU_PROCS) {
    g->procs[g->nprocs++] = (CTUI_WM_TOP_GPU_PROC){(int)pid, vram};
  }
}

static void nvml_procs(CTUI_WM_TOP_GPUS *g, CTUI_WM_TOP_NVML_DEV d,
                       int (*list)(CTUI_WM_TOP_NVML_DEV, unsigned int *,
                                   CTUI_WM_TOP_NVML_PROC *)) {
  CTUI_WM_TOP_NVML_PROC v[128];
  unsigned int n = 128;
  if (list && list(d, &n, v) == 0) {
    for (unsigned int i = 0; i < n && i < 128; i++) {
      add_proc(g, v[i].pid, v[i].used);
    }
  }
}

static void nvml_sample(CTUI_WM_TOP_GPUS *g) {
  const CTUI_WM_TOP_NVML *f = g->nvml;
  if (!g->nvml_ok) {
    unsigned int n = 0;
    if (f->init() != 0 || f->count(&n) != 0) {
      return;
    }
    g->ndev = 0;
    for (unsigned int i = 0; i < n && g->ndev < CTUI_WM_TOP_GPU_MAX; i++) {
      if (f->handle(i, &g->dev[g->ndev]) == 0) {
        g->ndev++;
      }
    }
    g->nvml_ok = 1;
  }
  for (int i = 0; i < g->ndev && g->n < CTUI_WM_TOP_GPU_MAX; i++) {
    CTUI_WM_TOP_NVML_DEV d = g->dev[i];
    CTUI_WM_TOP_GPU *c = &g->gpu[g->n++];
    *c = (CTUI_WM_TOP_GPU){.load = -1,
                           .mem_load = -1,
                           .vram_used = -1,
                           .vram_total = -1,
                           .temp_c = -300,
                           .power_w = -1,
                           .power_limit_w = -1,
                           .fan_pct = -1};
    snprintf(c->kind, sizeof c->kind, "nvidia");
    if (!f->name || f->name(d, c->name, sizeof c->name) != 0) {
      snprintf(c->name, sizeof c->name, "NVIDIA GPU %d", i);
    }
    CTUI_WM_TOP_NVML_UTIL u;
    if (f->util && f->util(d, &u) == 0) {
      c->load = u.gpu;
      c->mem_load = u.memory;
    }
    /* v2 as nvidia-smi: the driver's reserved part isn't "used" */
    CTUI_WM_TOP_NVML_MEM2 m2 = {.version = (unsigned int)sizeof m2 | 2u << 24};
    CTUI_WM_TOP_NVML_MEM m;
    if (f->mem2 && f->mem2(d, &m2) == 0) {
      c->vram_used = (long long)m2.used;
      c->vram_total = (long long)m2.total;
    } else if (f->mem && f->mem(d, &m) == 0) {
      c->vram_used = (long long)m.used;
      c->vram_total = (long long)m.total;
    }
    unsigned int v;
    if (f->temp && f->temp(d, NVML_TEMP_GPU, &v) == 0) {
      c->temp_c = v;
    }
    if (f->power && f->power(d, &v) == 0) {
      c->power_w = v / 1000.0;
    }
    if (f->limit && f->limit(d, &v) == 0) {
      c->power_limit_w = v / 1000.0;
    }
    if (f->clock && f->clock(d, NVML_CLOCK_GRAPHICS, &v) == 0) {
      c->clock_mhz = (int)v;
    }
    if (f->clock && f->clock(d, NVML_CLOCK_MEM, &v) == 0) {
      c->mem_clock_mhz = (int)v;
    }
    if (f->fan && f->fan(d, &v) == 0) {
      c->fan_pct = (int)v;
    }
    nvml_procs(g, d, f->gprocs);
    nvml_procs(g, d, f->cprocs);
  }
}

static long long num(const char *root, const char *dir, const char *file) {
  char path[512], buf[64];
  snprintf(path, sizeof path, "%s%s/%s", root, dir, file);
  FILE *f = fopen(path, "r");
  if (!f) {
    return -1;
  }
  long long v = fgets(buf, sizeof buf, f) ? strtoll(buf, NULL, 10) : -1;
  fclose(f);
  return v;
}

/* the amdgpu cards under /sys/class/drm, once */
static void amd_scan(CTUI_WM_TOP_GPUS *g, const char *root) {
  g->amd_scanned = 1;
  g->namd = 0;
  char dir[512];
  snprintf(dir, sizeof dir, "%s/sys/class/drm", root);
  DIR *d = opendir(dir);
  const struct dirent *e;
  while (d && (e = readdir(d)) && g->namd < CTUI_WM_TOP_GPU_MAX) {
    /* cardN itself, not its connectors (card1-DP-1) */
    if (strncmp(e->d_name, "card", 4) != 0 || strchr(e->d_name, '-')) {
      continue;
    }
    char dev[64], path[640], drv[256] = "";
    snprintf(dev, sizeof dev, "/sys/class/drm/%s/device", e->d_name);
    snprintf(path, sizeof path, "%s%s/driver", root, dev);
    ssize_t n = readlink(path, drv, sizeof drv - 1);
    drv[n > 0 ? n : 0] = '\0';
    const char *base = strrchr(drv, '/');
    if (strcmp(base ? base + 1 : drv, "amdgpu") != 0 &&
        num(root, dev, "gpu_busy_percent") < 0) {
      continue;
    }
    int k = g->namd++;
    snprintf(g->amd[k], sizeof g->amd[k], "%s", dev);
    g->amd_hwmon[k][0] = '\0';
    snprintf(path, sizeof path, "%s%s/hwmon", root, dev);
    DIR *h = opendir(path);
    const struct dirent *he;
    while (h && (he = readdir(h))) {
      if (!strncmp(he->d_name, "hwmon", 5)) {
        snprintf(g->amd_hwmon[k], sizeof g->amd_hwmon[k], "%s/hwmon/%s", dev,
                 he->d_name);
        break;
      }
    }
    if (h) {
      closedir(h);
    }
  }
  if (d) {
    closedir(d);
  }
}

static void amd_sample(CTUI_WM_TOP_GPUS *g, const char *root) {
  if (!g->amd_scanned) {
    amd_scan(g, root);
  }
  for (int i = 0; i < g->namd && g->n < CTUI_WM_TOP_GPU_MAX; i++) {
    const char *dev = g->amd[i], *hw = g->amd_hwmon[i];
    CTUI_WM_TOP_GPU *c = &g->gpu[g->n++];
    *c = (CTUI_WM_TOP_GPU){.temp_c = -300, .fan_pct = -1};
    snprintf(c->kind, sizeof c->kind, "amdgpu");
    char path[512], name[96] = "";
    snprintf(path, sizeof path, "%s%s/product_name", root, dev);
    FILE *f = fopen(path, "r");
    if (f && fgets(name, sizeof name, f)) {
      name[strcspn(name, "\n")] = '\0';
    }
    if (f) {
      fclose(f);
    }
    snprintf(c->name, sizeof c->name, "%s", name[0] ? name : "AMD GPU");
    c->load = (double)num(root, dev, "gpu_busy_percent");
    c->mem_load = (double)num(root, dev, "mem_busy_percent");
    c->vram_used = num(root, dev, "mem_info_vram_used");
    c->vram_total = num(root, dev, "mem_info_vram_total");
    if (hw[0]) {
      long long v;
      if ((v = num(root, hw, "temp1_input")) >= 0) {
        c->temp_c = v / 1000.0;
      }
      v = num(root, hw, "power1_average");
      if (v < 0) {
        v = num(root, hw, "power1_input");
      }
      c->power_w = v >= 0 ? v / 1e6 : -1;
      v = num(root, hw, "power1_cap");
      c->power_limit_w = v >= 0 ? v / 1e6 : -1;
      if ((v = num(root, hw, "freq1_input")) > 0) {
        c->clock_mhz = (int)(v / 1000000);
      }
      if ((v = num(root, hw, "freq2_input")) > 0) {
        c->mem_clock_mhz = (int)(v / 1000000);
      }
      long long pwm = num(root, hw, "pwm1");
      c->fan_pct = pwm >= 0 ? (int)(pwm * 100 / 255) : -1;
    } else {
      c->power_w = c->power_limit_w = -1;
    }
  }
}

void ctui_wm_top_gpus_sample(CTUI_WM_TOP_GPUS *g, const char *root) {
  root = root ? root : "";
  g->n = 0;
  g->nprocs = 0;
  if (!g->nvml && !g->nvml_tried && !root[0]) {
    g->nvml_tried = 1;
    load_nvml(g);
  }
  if (g->nvml) {
    nvml_sample(g);
  }
  amd_sample(g, root);
}

void ctui_wm_top_gpus_free(CTUI_WM_TOP_GPUS *g) {
  if (g->nvml_ok && g->nvml && g->nvml->shutdown) {
    g->nvml->shutdown();
  }
  if (g->lib) {
    dlclose(g->lib);
  }
  g->lib = NULL;
  g->nvml = NULL;
  g->nvml_ok = 0;
}

const CTUI_WM_TOP_GPU_PROC *ctui_wm_top_gpu_proc(const CTUI_WM_TOP_GPUS *g,
                                                 int pid) {
  for (int i = 0; i < g->nprocs; i++) {
    if (g->procs[i].pid == pid) {
      return &g->procs[i];
    }
  }
  return NULL;
}
