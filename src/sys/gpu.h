#ifndef CTUI_WM_TOP_GPU_H
#define CTUI_WM_TOP_GPU_H

#include <stddef.h>

/* ctui-top's GPUs: NVIDIA's through NVML (dlopen'd at run time, no
 * build-time link: no card, no library, no box), AMD's through amdgpu's
 * sysfs files. Each card's load, memory, temperature, power, clocks and
 * fan, and which processes are on it (with their VRAM where the driver
 * says). Intel's need perf events: not read. */

typedef struct {
  char name[96];
  char kind[8];                    /* "nvidia", "amdgpu" */
  double load;                     /* % busy; -1 unknown */
  double mem_load;                 /* % of the memory controller busy; -1 */
  long long vram_used, vram_total; /* bytes; -1 */
  double temp_c;                   /* < -273 unknown */
  double power_w, power_limit_w;   /* -1 */
  int clock_mhz, mem_clock_mhz;    /* 0 unknown */
  int fan_pct;                     /* -1 */
} CTUI_WM_TOP_GPU;

/* a process on a GPU */
typedef struct {
  int pid;
  long long vram; /* bytes; -1 when the driver doesn't say */
} CTUI_WM_TOP_GPU_PROC;

/* NVML's few types, as its header has them */
typedef void *CTUI_WM_TOP_NVML_DEV;
typedef struct {
  unsigned int gpu, memory;
} CTUI_WM_TOP_NVML_UTIL;
typedef struct {
  unsigned long long total, free, used;
} CTUI_WM_TOP_NVML_MEM;
typedef struct { /* nvmlMemory_v2_t: reserved apart from used */
  unsigned int version;
  unsigned long long total, reserved, free, used;
} CTUI_WM_TOP_NVML_MEM2;
typedef struct { /* nvmlProcessInfo_t (v2 and v3) */
  unsigned int pid;
  unsigned long long used;
  unsigned int gpu_instance, compute_instance;
} CTUI_WM_TOP_NVML_PROC;

/* the NVML calls used, each returning nvmlReturn_t (0 = success); a NULL
 * one isn't there (an old driver) */
typedef struct {
  int (*init)(void);
  int (*shutdown)(void);
  int (*count)(unsigned int *count);
  int (*handle)(unsigned int index, CTUI_WM_TOP_NVML_DEV *gpu);
  int (*name)(CTUI_WM_TOP_NVML_DEV gpu, char *out, unsigned int len);
  int (*util)(CTUI_WM_TOP_NVML_DEV gpu, CTUI_WM_TOP_NVML_UTIL *util_info);
  int (*mem)(CTUI_WM_TOP_NVML_DEV gpu, CTUI_WM_TOP_NVML_MEM *mem_info);
  int (*mem2)(CTUI_WM_TOP_NVML_DEV gpu, CTUI_WM_TOP_NVML_MEM2 *mem_info);
  int (*temp)(CTUI_WM_TOP_NVML_DEV gpu, int sensor, unsigned int *celsius);
  int (*power)(CTUI_WM_TOP_NVML_DEV gpu, unsigned int *milliwatts);
  int (*limit)(CTUI_WM_TOP_NVML_DEV gpu, unsigned int *milliwatts);
  int (*clock)(CTUI_WM_TOP_NVML_DEV gpu, int type, unsigned int *mhz);
  int (*fan)(CTUI_WM_TOP_NVML_DEV gpu, unsigned int *percent);
  int (*gprocs)(CTUI_WM_TOP_NVML_DEV gpu, unsigned int *count,
                CTUI_WM_TOP_NVML_PROC *out);
  int (*cprocs)(CTUI_WM_TOP_NVML_DEV gpu, unsigned int *count,
                CTUI_WM_TOP_NVML_PROC *out);
} CTUI_WM_TOP_NVML;

#define CTUI_WM_TOP_GPU_MAX 8
#define CTUI_WM_TOP_GPU_PROCS 256

typedef struct {
  CTUI_WM_TOP_GPU gpu[CTUI_WM_TOP_GPU_MAX];
  int n;
  CTUI_WM_TOP_GPU_PROC procs[CTUI_WM_TOP_GPU_PROCS]; /* every card's */
  int nprocs;
  /* NVML: the library's calls once loaded (or a test's), its handles */
  const CTUI_WM_TOP_NVML *nvml;
  CTUI_WM_TOP_NVML loaded; /* what dlsym found (nvml points here) */
  void *lib;
  int nvml_tried, nvml_ok;
  CTUI_WM_TOP_NVML_DEV dev[CTUI_WM_TOP_GPU_MAX];
  int ndev;
  char amd[CTUI_WM_TOP_GPU_MAX][64]; /* amdgpu cards' device dirs */
  char amd_hwmon[CTUI_WM_TOP_GPU_MAX][96];
  int namd, amd_scanned;
} CTUI_WM_TOP_GPUS;

/* every card read again; root as the collector's ("" the machine, where
 * NVML is loaded the first time unless gpus->nvml was set) */
void ctui_wm_top_gpus_sample(CTUI_WM_TOP_GPUS *gpus, const char *root);
/* NVML unloaded */
void ctui_wm_top_gpus_free(CTUI_WM_TOP_GPUS *gpus);
/* the pid's entry, or NULL (not on a GPU) */
const CTUI_WM_TOP_GPU_PROC *ctui_wm_top_gpu_proc(const CTUI_WM_TOP_GPUS *gpus,
                                                 int pid);

#endif
