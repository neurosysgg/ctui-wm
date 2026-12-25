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

/* one symbol of the first name the library has */
static void *sym(void *lib, const char *newer, const char *older) {
  void *symbol = dlsym(lib, newer);
  return symbol || !older ? symbol : dlsym(lib, older);
}

static int load_nvml(CTUI_WM_TOP_GPUS *gpus) {
  gpus->lib = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!gpus->lib) {
    return -1;
  }
  /* function pointers out of void *: POSIX allows it, ISO C doesn't say */
#define SYM(field, newer, older)                                               \
  *(void **)&gpus->loaded.field = sym(gpus->lib, newer, older)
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
  if (!gpus->loaded.init || !gpus->loaded.count || !gpus->loaded.handle) {
    dlclose(gpus->lib);
    gpus->lib = NULL;
    return -1;
  }

  gpus->nvml = &gpus->loaded;
  return 0;
}

static void add_proc(CTUI_WM_TOP_GPUS *gpus, unsigned int pid,
                     unsigned long long used) {
  long long vram = used == NVML_NOT_AVAILABLE ? -1 : (long long)used;
  for (int i = 0; i < gpus->nprocs; i++) {
    if (gpus->procs[i].pid == (int)pid) {
      if (vram >= 0) {
        /* on two cards, or graphics and compute */
        gpus->procs[i].vram =
            gpus->procs[i].vram < 0 ? vram : gpus->procs[i].vram + vram;
      }

      return;
    }
  }

  if (gpus->nprocs < CTUI_WM_TOP_GPU_PROCS) {
    gpus->procs[gpus->nprocs++] = (CTUI_WM_TOP_GPU_PROC){(int)pid, vram};
  }
}

static void nvml_procs(CTUI_WM_TOP_GPUS *gpus, CTUI_WM_TOP_NVML_DEV gpu,
                       int (*list)(CTUI_WM_TOP_NVML_DEV, unsigned int *,
                                   CTUI_WM_TOP_NVML_PROC *)) {
  CTUI_WM_TOP_NVML_PROC procs[128];
  unsigned int count = 128;

  if (list && list(gpu, &count, procs) == 0) {
    for (unsigned int i = 0; i < count && i < 128; i++) {
      add_proc(gpus, procs[i].pid, procs[i].used);
    }
  }
}

static void nvml_sample(CTUI_WM_TOP_GPUS *gpus) {
  const CTUI_WM_TOP_NVML *top_nvml = gpus->nvml;
  if (!gpus->nvml_ok) {
    unsigned int count = 0;
    if (top_nvml->init() != 0 || top_nvml->count(&count) != 0) {
      return;
    }

    gpus->ndev = 0;
    for (unsigned int i = 0; i < count && gpus->ndev < CTUI_WM_TOP_GPU_MAX;
         i++) {
      if (top_nvml->handle(i, &gpus->dev[gpus->ndev]) == 0) {
        gpus->ndev++;
      }
    }

    gpus->nvml_ok = 1;
  }

  for (int i = 0; i < gpus->ndev && gpus->n < CTUI_WM_TOP_GPU_MAX; i++) {
    CTUI_WM_TOP_NVML_DEV nvml_dev = gpus->dev[i];
    CTUI_WM_TOP_GPU *top_gpu = &gpus->gpu[gpus->n++];

    *top_gpu = (CTUI_WM_TOP_GPU){.load = -1,
                                 .mem_load = -1,
                                 .vram_used = -1,
                                 .vram_total = -1,
                                 .temp_c = -300,
                                 .power_w = -1,
                                 .power_limit_w = -1,
                                 .fan_pct = -1};
    snprintf(top_gpu->kind, sizeof top_gpu->kind, "nvidia");

    if (!top_nvml->name ||
        top_nvml->name(nvml_dev, top_gpu->name, sizeof top_gpu->name) != 0) {
      snprintf(top_gpu->name, sizeof top_gpu->name, "NVIDIA GPU %d", i);
    }

    CTUI_WM_TOP_NVML_UTIL nvml_util;
    if (top_nvml->util && top_nvml->util(nvml_dev, &nvml_util) == 0) {
      top_gpu->load = nvml_util.gpu;
      top_gpu->mem_load = nvml_util.memory;
    }

    /* v2 as nvidia-smi: the driver's reserved part isn't "used" */
    CTUI_WM_TOP_NVML_MEM2 nvml_mem2 = {
        .version = (unsigned int)sizeof nvml_mem2 | 2u << 24};
    CTUI_WM_TOP_NVML_MEM nvml_mem;

    if (top_nvml->mem2 && top_nvml->mem2(nvml_dev, &nvml_mem2) == 0) {
      top_gpu->vram_used = (long long)nvml_mem2.used;
      top_gpu->vram_total = (long long)nvml_mem2.total;
    }

    else if (top_nvml->mem && top_nvml->mem(nvml_dev, &nvml_mem) == 0) {
      top_gpu->vram_used = (long long)nvml_mem.used;
      top_gpu->vram_total = (long long)nvml_mem.total;
    }

    unsigned int value;
    if (top_nvml->temp &&
        top_nvml->temp(nvml_dev, NVML_TEMP_GPU, &value) == 0) {
      top_gpu->temp_c = value;
    }

    if (top_nvml->power && top_nvml->power(nvml_dev, &value) == 0) {
      top_gpu->power_w = value / 1000.0;
    }

    if (top_nvml->limit && top_nvml->limit(nvml_dev, &value) == 0) {
      top_gpu->power_limit_w = value / 1000.0;
    }

    if (top_nvml->clock &&
        top_nvml->clock(nvml_dev, NVML_CLOCK_GRAPHICS, &value) == 0) {
      top_gpu->clock_mhz = (int)value;
    }

    if (top_nvml->clock &&
        top_nvml->clock(nvml_dev, NVML_CLOCK_MEM, &value) == 0) {
      top_gpu->mem_clock_mhz = (int)value;
    }

    if (top_nvml->fan && top_nvml->fan(nvml_dev, &value) == 0) {
      top_gpu->fan_pct = (int)value;
    }

    nvml_procs(gpus, nvml_dev, top_nvml->gprocs);
    nvml_procs(gpus, nvml_dev, top_nvml->cprocs);
  }
}

static long long num(const char *root, const char *dir, const char *file) {
  char path[512];
  char buf[64];
  snprintf(path, sizeof path, "%s%s/%s", root, dir, file);
  FILE *stream = fopen(path, "r");

  if (!stream) {
    return -1;
  }

  long long number =
      fgets(buf, sizeof buf, stream) ? strtoll(buf, NULL, 10) : -1;
  fclose(stream);
  return number;
}

/* the amdgpu cards under /sys/class/drm, once */
static void amd_scan(CTUI_WM_TOP_GPUS *gpus, const char *root) {
  gpus->amd_scanned = 1;
  gpus->namd = 0;
  char dir[512];
  snprintf(dir, sizeof dir, "%s/sys/class/drm", root);
  DIR *folder = opendir(dir);
  const struct dirent *entry;

  while (folder && (entry = readdir(folder)) &&
         gpus->namd < CTUI_WM_TOP_GPU_MAX) {
    /* cardN itself, not its connectors (card1-DP-1) */
    if (strncmp(entry->d_name, "card", 4) != 0 || strchr(entry->d_name, '-')) {
      continue;
    }

    char dev[64];
    char path[640];
    char drv[256] = "";

    snprintf(dev, sizeof dev, "/sys/class/drm/%s/device", entry->d_name);
    snprintf(path, sizeof path, "%s%s/driver", root, dev);
    ssize_t got = readlink(path, drv, sizeof drv - 1);
    drv[got > 0 ? got : 0] = '\0';
    const char *base = strrchr(drv, '/');

    if (strcmp(base ? base + 1 : drv, "amdgpu") != 0 &&
        num(root, dev, "gpu_busy_percent") < 0) {
      continue;
    }

    int slot = gpus->namd++;
    snprintf(gpus->amd[slot], sizeof gpus->amd[slot], "%s", dev);
    gpus->amd_hwmon[slot][0] = '\0';
    snprintf(path, sizeof path, "%s%s/hwmon", root, dev);
    DIR *h = opendir(path);
    const struct dirent *hwmon_entry;

    while (h && (hwmon_entry = readdir(h))) {
      if (!strncmp(hwmon_entry->d_name, "hwmon", 5)) {
        snprintf(gpus->amd_hwmon[slot], sizeof gpus->amd_hwmon[slot],
                 "%s/hwmon/%s", dev, hwmon_entry->d_name);
        break;
      }
    }

    if (h) {
      closedir(h);
    }
  }

  if (folder) {
    closedir(folder);
  }
}

static void amd_sample(CTUI_WM_TOP_GPUS *gpus, const char *root) {
  if (!gpus->amd_scanned) {
    amd_scan(gpus, root);
  }

  for (int i = 0; i < gpus->namd && gpus->n < CTUI_WM_TOP_GPU_MAX; i++) {
    const char *dev = gpus->amd[i];
    const char *hwmon = gpus->amd_hwmon[i];
    CTUI_WM_TOP_GPU *top_gpu = &gpus->gpu[gpus->n++];

    *top_gpu = (CTUI_WM_TOP_GPU){.temp_c = -300, .fan_pct = -1};
    snprintf(top_gpu->kind, sizeof top_gpu->kind, "amdgpu");
    char path[512];
    char name[96] = "";
    snprintf(path, sizeof path, "%s%s/product_name", root, dev);
    FILE *file = fopen(path, "r");

    if (file && fgets(name, sizeof name, file)) {
      name[strcspn(name, "\n")] = '\0';
    }

    if (file) {
      fclose(file);
    }

    snprintf(top_gpu->name, sizeof top_gpu->name, "%s",
             name[0] ? name : "AMD GPU");
    top_gpu->load = (double)num(root, dev, "gpu_busy_percent");
    top_gpu->mem_load = (double)num(root, dev, "mem_busy_percent");
    top_gpu->vram_used = num(root, dev, "mem_info_vram_used");
    top_gpu->vram_total = num(root, dev, "mem_info_vram_total");

    if (hwmon[0]) {
      long long value;
      if ((value = num(root, hwmon, "temp1_input")) >= 0) {
        top_gpu->temp_c = value / 1000.0;
      }

      value = num(root, hwmon, "power1_average");
      if (value < 0) {
        value = num(root, hwmon, "power1_input");
      }

      top_gpu->power_w = value >= 0 ? value / 1e6 : -1;
      value = num(root, hwmon, "power1_cap");
      top_gpu->power_limit_w = value >= 0 ? value / 1e6 : -1;

      if ((value = num(root, hwmon, "freq1_input")) > 0) {
        top_gpu->clock_mhz = (int)(value / 1000000);
      }

      if ((value = num(root, hwmon, "freq2_input")) > 0) {
        top_gpu->mem_clock_mhz = (int)(value / 1000000);
      }

      long long number = num(root, hwmon, "pwm1");
      top_gpu->fan_pct = number >= 0 ? (int)(number * 100 / 255) : -1;
    }

    else {
      top_gpu->power_w = top_gpu->power_limit_w = -1;
    }
  }
}

void ctui_wm_top_gpus_sample(CTUI_WM_TOP_GPUS *gpus, const char *root) {
  root = root ? root : "";
  gpus->n = 0;
  gpus->nprocs = 0;

  if (!gpus->nvml && !gpus->nvml_tried && !root[0]) {
    gpus->nvml_tried = 1;
    load_nvml(gpus);
  }

  if (gpus->nvml) {
    nvml_sample(gpus);
  }

  amd_sample(gpus, root);
}

void ctui_wm_top_gpus_free(CTUI_WM_TOP_GPUS *gpus) {
  if (gpus->nvml_ok && gpus->nvml && gpus->nvml->shutdown) {
    gpus->nvml->shutdown();
  }

  if (gpus->lib) {
    dlclose(gpus->lib);
  }

  gpus->lib = NULL;
  gpus->nvml = NULL;
  gpus->nvml_ok = 0;
}

const CTUI_WM_TOP_GPU_PROC *ctui_wm_top_gpu_proc(const CTUI_WM_TOP_GPUS *gpus,
                                                 int pid) {
  for (int i = 0; i < gpus->nprocs; i++) {
    if (gpus->procs[i].pid == pid) {
      return &gpus->procs[i];
    }
  }

  return NULL;
}
