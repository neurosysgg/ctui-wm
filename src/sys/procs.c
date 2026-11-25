/* ctui-top's processes: /proc/PID/{stat,statm,io} each tick, status and
 * cmdline once per process (pid + start time: a reused pid is a new one;
 * cmdline again after an exec, which changes comm). */
#define _GNU_SOURCE
#include "sys/collect.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* PF_KTHREAD, in stat's flags */
#define KTHREAD_FLAG 0x00200000u

int ctui_wm_top_parse_pid_stat(const char *text, CTUI_WM_TOP_PROC *p) {
  /* "pid (comm) state ...": comm may hold spaces and parens, so it ends
   * at the last ')' */
  const char *open = strchr(text, '(');
  const char *close = strrchr(text, ')');
  if (!open || !close || close < open || close[1] != ' ') {
    return -1;
  }
  p->pid = atoi(text);
  size_t len = (size_t)(close - open - 1);
  if (len >= sizeof p->comm) {
    len = sizeof p->comm - 1;
  }
  memcpy(p->comm, open + 1, len);
  p->comm[len] = '\0';
  char state;
  int ppid;
  unsigned flags;
  unsigned long long utime, stime, start;
  long nice, threads;
  /* fields 3 on: state ppid pgrp session tty tpgid flags minflt cminflt
   * majflt cmajflt utime stime cutime cstime priority nice threads
   * itrealvalue starttime */
  if (sscanf(close + 2,
             "%c %d %*d %*d %*d %*d %u %*u %*u %*u %*u %llu %llu %*d %*d "
             "%*d %ld %ld %*d %llu",
             &state, &ppid, &flags, &utime, &stime, &nice, &threads,
             &start) != 8) {
    return -1;
  }
  p->state = state;
  p->ppid = ppid;
  p->kthread = (flags & KTHREAD_FLAG) != 0;
  p->ticks = utime + stime;
  p->nice = (int)nice;
  p->threads = (int)threads;
  p->start = start;
  return p->pid > 0 ? 0 : -1;
}

static int cmp_int(const void *a, const void *b) {
  int x = *(const int *)a, y = *(const int *)b;
  return (x > y) - (x < y);
}

/* the pids under /proc, sorted */
static int *list_pids(const CTUI_WM_TOP *t, int *count) {
  char dir[512];
  snprintf(dir, sizeof dir, "%s/proc", t->root);
  DIR *d = opendir(dir);
  *count = 0;
  if (!d) {
    return NULL;
  }
  int cap = 512, n = 0;
  int *v = malloc((size_t)cap * sizeof *v);
  const struct dirent *e;
  while (v && (e = readdir(d))) {
    char *end;
    long pid = strtol(e->d_name, &end, 10);
    if (*end || pid <= 0 || e->d_name[0] < '0' || e->d_name[0] > '9') {
      continue;
    }
    if (n == cap) {
      int *g = realloc(v, (size_t)cap * 2 * sizeof *v);
      if (!g) {
        break;
      }
      v = g;
      cap *= 2;
    }
    v[n++] = (int)pid;
  }
  closedir(d);
  if (v) {
    qsort(v, (size_t)n, sizeof *v, cmp_int);
  }
  *count = v ? n : 0;
  return v;
}

/* cmdline's NUL-separated args joined by spaces */
static char *read_cmdline(const CTUI_WM_TOP *t, int pid) {
  char path[64], buf[4096];
  snprintf(path, sizeof path, "/proc/%d/cmdline", pid);
  long n = ctui_wm_top_read(t, path, buf, sizeof buf);
  if (n < 0) {
    n = 0;
  }
  while (n > 0 && buf[n - 1] == '\0') {
    n--;
  }
  for (long i = 0; i < n; i++) {
    if (buf[i] == '\0' || buf[i] == '\n') {
      buf[i] = ' ';
    }
  }
  buf[n] = '\0';
  return strdup(buf);
}

static unsigned read_uid(const CTUI_WM_TOP *t, int pid) {
  char path[64], buf[2048];
  snprintf(path, sizeof path, "/proc/%d/status", pid);
  if (ctui_wm_top_read(t, path, buf, sizeof buf) <= 0) {
    return (unsigned)-1;
  }
  const char *u = strstr(buf, "\nUid:");
  return u ? (unsigned)strtoul(u + 5, NULL, 10) : (unsigned)-1;
}

static void read_io(const CTUI_WM_TOP *t, CTUI_WM_TOP_PROC *p) {
  char path[64], buf[512];
  p->io_read = p->io_write = -1;
  snprintf(path, sizeof path, "/proc/%d/io", p->pid);
  if (ctui_wm_top_read(t, path, buf, sizeof buf) <= 0) {
    return; /* EACCES: another user's */
  }
  const char *r = strstr(buf, "read_bytes:");
  const char *w = strstr(buf, "\nwrite_bytes:");
  if (r && w) {
    p->io_read = strtoll(r + 11, NULL, 10);
    p->io_write = strtoll(w + 13, NULL, 10);
  }
}

/* the process's CPU time in ns, read off its POSIX CPU clock: every
 * thread's runtime, the exited ones' too (the scheduler's sum, kept in
 * ns). stat's utime + stime are USER_HZ ticks, 10 ms: over a 2 s sample
 * a process moved in 0.5 % steps, and most of an idle desktop sat on
 * exactly 0.5 %. -1 = no clock: gone, or a fixture's root (its pids
 * aren't this machine's). Any process's clock reads without privilege
 * (pid_for_clock() only asks that the pid leads a thread group). */
static long long run_ns(const CTUI_WM_TOP *t, int pid) {
  if (t->root[0]) {
    return -1;
  }
  /* clock_getcpuclockid()'s id without its clock_getres() check: the
   * kernel's MAKE_PROCESS_CPUCLOCK(pid, CPUCLOCK_SCHED), ABI since 2.6 */
  clockid_t id = (clockid_t)((~(unsigned)pid << 3) | 2u);
  struct timespec ts;
  if (clock_gettime(id, &ts) != 0) {
    return -1;
  }
  return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

void ctui_wm_top_sample_procs(CTUI_WM_TOP *t, double dt_s) {
  int npids;
  int *pids = list_pids(t, &npids);
  CTUI_WM_TOP_PROC *v = calloc((size_t)(npids ? npids : 1), sizeof *v);
  if (!pids || !v) {
    free(pids);
    free(v);
    return; /* keep the last list rather than none */
  }
  int n = 0, k = 0, running = 0;
  double tick_s = dt_s * (double)t->clk_tck;
  for (int i = 0; i < npids; i++) {
    CTUI_WM_TOP_PROC *p = &v[n];
    memset(p, 0, sizeof *p); /* what a vanished pid left */
    p->gpu_mem = -1;
    char path[64], buf[1024];
    snprintf(path, sizeof path, "/proc/%d/stat", pids[i]);
    if (ctui_wm_top_read(t, path, buf, sizeof buf) <= 0 ||
        ctui_wm_top_parse_pid_stat(buf, p) != 0) {
      continue; /* gone between readdir and open */
    }
    while (k < t->nprocs && t->procs[k].pid < p->pid) {
      k++;
    }
    CTUI_WM_TOP_PROC *old = k < t->nprocs && t->procs[k].pid == p->pid &&
                                    t->procs[k].start == p->start
                                ? &t->procs[k]
                                : NULL;
    if (old) {
      p->uid = old->uid;
      if (!strcmp(old->comm, p->comm)) {
        p->cmdline = old->cmdline; /* taken over */
        old->cmdline = NULL;
      }
    } else {
      p->uid = read_uid(t, p->pid);
    }
    if (!p->cmdline) {
      p->cmdline = read_cmdline(t, p->pid);
    }
    snprintf(path, sizeof path, "/proc/%d/statm", p->pid);
    unsigned long long size, resident;
    if (ctui_wm_top_read(t, path, buf, sizeof buf) > 0 &&
        sscanf(buf, "%llu %llu", &size, &resident) == 2) {
      p->rss = resident * (unsigned long long)t->page_size;
    }
    read_io(t, p);
    p->run_ns = run_ns(t, p->pid);
    p->cpu = p->io_read_rate = p->io_write_rate = -1;
    if (old && tick_s > 0) {
      if (p->run_ns >= 0 && old->run_ns >= 0) {
        p->cpu = p->run_ns >= old->run_ns
                     ? (double)(p->run_ns - old->run_ns) / 1e7 / dt_s
                     : 0;
      } else {
        p->cpu = p->ticks >= old->ticks
                     ? (double)(p->ticks - old->ticks) * 100.0 / tick_s
                     : 0;
      }
      if (p->io_read >= 0 && old->io_read >= 0) {
        p->io_read_rate =
            ctui_wm_top_rate((unsigned long long)old->io_read,
                             (unsigned long long)p->io_read, dt_s);
        p->io_write_rate =
            ctui_wm_top_rate((unsigned long long)old->io_write,
                             (unsigned long long)p->io_write, dt_s);
      }
    }
    running += p->state == 'R';
    n++;
  }
  free(pids);
  for (int i = 0; i < t->nprocs; i++) {
    free(t->procs[i].cmdline);
  }
  free(t->procs);
  t->procs = v;
  t->nprocs = n;
  t->procs_running = running;
}

const CTUI_WM_TOP_PROC *ctui_wm_top_proc(const CTUI_WM_TOP *t, int pid) {
  int lo = 0, hi = t->nprocs - 1;
  while (lo <= hi) {
    int mid = lo + (hi - lo) / 2;
    if (t->procs[mid].pid == pid) {
      return &t->procs[mid];
    }
    if (t->procs[mid].pid < pid) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  return NULL;
}
