#ifndef CTUI_WM_TOP_COLLECT_H
#define CTUI_WM_TOP_COLLECT_H

#include "sys/gpu.h"

#include <stddef.h>
#include <sys/statvfs.h>

/* The machine's numbers (notes/ctop.md c0), ctui-top's and the sysmon
 * widget's (src/sys/ since c5): read from /proc and /sys again each tick
 * and turned into rates against the tick before. (-Isrc puts this
 * directory before libc's <sys/...>: never a file named like one of
 * those here.) Everything is read under `root` ("" = the real one), so
 * the tests point it at a fixture tree (tests/data/proc/). Plain files,
 * parsed by hand: no libraries. */

/* one CPU line of /proc/stat (the total, or a core) */
typedef struct {
  /* the counters, in clock ticks; guest time is already in user/nice */
  unsigned long long user, nice, system, idle, iowait, irq, softirq, steal;
  /* over the last tick, 0-100; -1 before there's a tick to compare */
  double pct, user_pct, system_pct, iowait_pct;
  int online;    /* has a line in /proc/stat */
  int freq_mhz;  /* scaling_cur_freq, 0 = unknown */
  double temp_c; /* its core's sensor, or the package's; < -273 = none */
  int sensor;    /* its core's index in CTUI_WM_TOP_CPUS.sensors, -1 */
} CTUI_WM_TOP_CPU;

/* one sensor of the CPU's hwmon chip (k10temp's Tctl, coretemp's
 * "Core 3", ...) */
typedef struct {
  char label[32];
  int input;     /* N of its tempN_input */
  int core;      /* coretemp's "Core K": K, else -1 */
  double temp_c; /* < -273 = unreadable this tick */
} CTUI_WM_TOP_SENSOR;

#define CTUI_WM_TOP_SENSORS 32

typedef struct {
  CTUI_WM_TOP_CPU total;
  CTUI_WM_TOP_CPU *cores; /* cpu0..cpuN-1 (offline ones: online 0) */
  int ncores;
  char chip[32];    /* the hwmon chip read for temperatures, "" = none */
  double package_c; /* Tctl / "Package id 0" / the first one; < -273 none */
  CTUI_WM_TOP_SENSOR sensors[CTUI_WM_TOP_SENSORS];
  int nsensors;
  double load[3]; /* /proc/loadavg */
  double uptime_s;
  /* PSI's "some avg10" (/proc/pressure/{cpu,memory,io}); -1 = none */
  double psi_cpu, psi_mem, psi_io;
} CTUI_WM_TOP_CPUS;

/* /proc/meminfo, in bytes */
typedef struct {
  unsigned long long total, free, available, buffers, cached, sreclaimable,
      shmem, swap_total, swap_free, swap_cached;
  unsigned long long used;      /* total less available */
  unsigned long long cache;     /* cached + sreclaimable - shmem (htop's) */
  unsigned long long zram_orig; /* what zram holds, uncompressed */
  unsigned long long zram_used; /* what that costs (mem_used_total) */
  int ok;
} CTUI_WM_TOP_MEM;

/* a mounted filesystem with a device under it */
typedef struct {
  char dev[128];  /* /dev/nvme0n1p2 as mounted */
  char block[64]; /* its /proc/diskstats name (nvme0n1p2, dm-0), "" */
  char path[256]; /* the mount point */
  char fstype[32];
  unsigned long long size, free, avail; /* statvfs, bytes; avail = a user's */
  unsigned long long read_bytes, write_bytes; /* so far (diskstats) */
  unsigned long long io_ms;                   /* time spent doing I/O */
  double read_rate, write_rate;               /* bytes/s; -1 = first tick */
  double busy_pct;                            /* io_ms over the tick */
  int stat_ok;                                /* found in diskstats */
} CTUI_WM_TOP_DISK;

/* a network interface (/proc/net/dev) */
typedef struct {
  char name[32];
  unsigned long long rx, tx; /* bytes so far */
  double rx_rate, tx_rate;   /* bytes/s; -1 = first tick */
  int up;                    /* operstate "up" (or "unknown": lo, tun) */
} CTUI_WM_TOP_NET;

/* a process */
typedef struct {
  int pid, ppid;
  unsigned uid; /* the real one (status) */
  char state;   /* R S D Z T t I ... */
  int nice, threads;
  int kthread;                 /* a kernel thread (PF_KTHREAD) */
  unsigned long long start;    /* clock ticks after boot: pid + start = it */
  unsigned long long ticks;    /* utime + stime */
  long long run_ns;            /* CPU time from its clock; -1 = none */
  unsigned long long rss;      /* bytes */
  long long io_read, io_write; /* bytes so far; -1 = not ours to read */
  double cpu;                  /* % of one core over the tick; -1 = new */
  int on_gpu;                  /* a GPU's driver lists it */
  long long gpu_mem;           /* its VRAM; -1 unknown (or not on one) */
  double io_read_rate, io_write_rate; /* bytes/s; -1 = new or unreadable */
  char comm[64];
  char *cmdline; /* args joined by spaces; "" for kernel threads, zombies */
} CTUI_WM_TOP_PROC;

typedef struct {
  char root[256]; /* every path read is root + "/proc/..." */
  long clk_tck;   /* sysconf's, or the fixture's */
  long page_size;
  /* statvfs, or a fake for the tests */
  int (*statfs)(const char *path, struct statvfs *fs_info);

  long long now_ms, prev_ms; /* the sample's time, the one before */
  int samples;

  CTUI_WM_TOP_CPUS cpu;
  CTUI_WM_TOP_MEM mem;
  CTUI_WM_TOP_DISK *disks;
  int ndisks;
  CTUI_WM_TOP_NET *nets;
  int nnets;
  CTUI_WM_TOP_PROC *procs; /* sorted by pid */
  int nprocs;
  int procs_running; /* in state R */
  CTUI_WM_TOP_GPUS gpus;
  int no_gpu;        /* don't look for GPUs (a test of the rest) */
  int hwmon_scanned; /* the CPU chip is looked up once */
  char hwmon_dir[512];
} CTUI_WM_TOP;

/* root NULL or "" = the real machine */
void ctui_wm_top_init(CTUI_WM_TOP *top_state, const char *root);
void ctui_wm_top_free(CTUI_WM_TOP *top_state);

/* everything read again; now_ms is a monotonic clock (the rates are per
 * second of it). The first sample has no rates yet (-1). */
void ctui_wm_top_sample(CTUI_WM_TOP *top_state, long long now_ms);

/* the boxes one by one (ctui_wm_top_sample calls them all) */
void ctui_wm_top_sample_cpu(CTUI_WM_TOP *top_state);
void ctui_wm_top_sample_mem(CTUI_WM_TOP *top_state);
void ctui_wm_top_sample_disks(CTUI_WM_TOP *top_state, double dt_s);
void ctui_wm_top_sample_nets(CTUI_WM_TOP *top_state, double dt_s);
void ctui_wm_top_sample_procs(CTUI_WM_TOP *top_state, double dt_s);
/* the GPUs, their processes marked (after sample_procs) */
void ctui_wm_top_sample_gpus(CTUI_WM_TOP *top_state);

/* the busiest interface (bytes so far) that's up and not lo, else the
 * first; NULL with none */
const CTUI_WM_TOP_NET *ctui_wm_top_busiest_net(const CTUI_WM_TOP *top_state);

/* the process with this pid, or NULL (a binary search) */
const CTUI_WM_TOP_PROC *ctui_wm_top_proc(const CTUI_WM_TOP *top_state, int pid);

/* the parsers, pure (the tests feed them text) */

/* one "cpu"/"cpuN" line: the core's number (-1 for the total), or -2
 * when it isn't one */
int ctui_wm_top_parse_cpu_line(const char *line, CTUI_WM_TOP_CPU *cpu);
/* the percentages of cur over prev (cur->pct and the rest); a field
 * going backwards counts as no time; nothing when either is offline */
void ctui_wm_top_cpu_rate(const CTUI_WM_TOP_CPU *prev, CTUI_WM_TOP_CPU *cur);
/* /proc/meminfo's text into `mem` (used and cache worked out) */
int ctui_wm_top_parse_meminfo(const char *text, CTUI_WM_TOP_MEM *mem);
/* /proc/PID/stat into `proc` (pid, comm, state, ppid, ticks, nice, threads,
 * start, kthread): 0, or -1 when it doesn't parse */
int ctui_wm_top_parse_pid_stat(const char *text, CTUI_WM_TOP_PROC *proc);
/* a mount path's octal escapes (\040 a space) decoded in place */
void ctui_wm_top_unescape(char *text);
/* whether fstype is a filesystem worth showing (ext4, btrfs, vfat, ...) */
int ctui_wm_top_real_fs(const char *fstype);
/* rate of a counter: (cur - prev) / dt, 0 when it went backwards */
double ctui_wm_top_rate(unsigned long long prev, unsigned long long cur,
                        double dt_s);

/* a whole small file under root into buf: its length, or -1 (errno) */
long ctui_wm_top_read(const CTUI_WM_TOP *top_state, const char *path, char *buf,
                      size_t cap);

#endif
