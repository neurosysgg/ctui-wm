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

int ctui_wm_top_parse_pid_stat(const char *text, CTUI_WM_TOP_PROC *proc) {
  /* "pid (comm) state ...": comm may hold spaces and parens, so it ends
   * at the last ')' */
  const char *open = strchr(text, '(');
  const char *close = strrchr(text, ')');

  if (!open || !close || close < open || close[1] != ' ') {
    return -1;
  }

  proc->pid = atoi(text);
  size_t len = (size_t)(close - open - 1);

  if (len >= sizeof proc->comm) {
    len = sizeof proc->comm - 1;
  }

  memcpy(proc->comm, open + 1, len);
  proc->comm[len] = '\0';
  char state;
  int ppid;
  unsigned flags;
  unsigned long long utime;
  unsigned long long stime;
  unsigned long long start;
  long nice;
  long threads;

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

  proc->state = state;
  proc->ppid = ppid;
  proc->kthread = (flags & KTHREAD_FLAG) != 0;
  proc->ticks = utime + stime;
  proc->nice = (int)nice;
  proc->threads = (int)threads;
  proc->start = start;

  return proc->pid > 0 ? 0 : -1;
}

static int cmp_int(const void *a, const void *b) {
  int x = *(const int *)a;
  int y = *(const int *)b;
  return (x > y) - (x < y);
}

/* the pids under /proc, sorted */
static int *list_pids(const CTUI_WM_TOP *top_state, int *count) {
  char dir[512];
  snprintf(dir, sizeof dir, "%s/proc", top_state->root);
  DIR *folder = opendir(dir);

  *count = 0;
  if (!folder) {
    return NULL;
  }

  int cap = 512;
  int total = 0;
  int *pids = malloc((size_t)cap * sizeof *pids);
  const struct dirent *entry;

  while (pids && (entry = readdir(folder))) {
    char *end;
    long pid = strtol(entry->d_name, &end, 10);

    if (*end || pid <= 0 || entry->d_name[0] < '0' || entry->d_name[0] > '9') {
      continue;
    }

    if (total == cap) {
      int *grown = realloc(pids, (size_t)cap * 2 * sizeof *pids);
      if (!grown) {
        break;
      }

      pids = grown;
      cap *= 2;
    }

    pids[total++] = (int)pid;
  }

  closedir(folder);
  if (pids) {
    qsort(pids, (size_t)total, sizeof *pids, cmp_int);
  }

  *count = pids ? total : 0;
  return pids;
}

/* cmdline's NUL-separated args joined by spaces */
static char *read_cmdline(const CTUI_WM_TOP *top_state, int pid) {
  char path[64];
  char buf[4096];
  snprintf(path, sizeof path, "/proc/%d/cmdline", pid);
  long count = ctui_wm_top_read(top_state, path, buf, sizeof buf);

  if (count < 0) {
    count = 0;
  }

  while (count > 0 && buf[count - 1] == '\0') {
    count--;
  }

  for (long i = 0; i < count; i++) {
    if (buf[i] == '\0' || buf[i] == '\n') {
      buf[i] = ' ';
    }
  }

  buf[count] = '\0';
  return strdup(buf);
}

static unsigned read_uid(const CTUI_WM_TOP *top_state, int pid) {
  char path[64];
  char buf[2048];

  snprintf(path, sizeof path, "/proc/%d/status", pid);
  if (ctui_wm_top_read(top_state, path, buf, sizeof buf) <= 0) {
    return (unsigned)-1;
  }

  const char *url = strstr(buf, "\nUid:");
  return url ? (unsigned)strtoul(url + 5, NULL, 10) : (unsigned)-1;
}

static void read_io(const CTUI_WM_TOP *top_state, CTUI_WM_TOP_PROC *proc) {
  char path[64];
  char buf[512];

  proc->io_read = proc->io_write = -1;
  snprintf(path, sizeof path, "/proc/%d/io", proc->pid);

  if (ctui_wm_top_read(top_state, path, buf, sizeof buf) <= 0) {
    return; /* EACCES: another user's */
  }

  const char *rest = strstr(buf, "read_bytes:");
  const char *w = strstr(buf, "\nwrite_bytes:");

  if (rest && w) {
    proc->io_read = strtoll(rest + 11, NULL, 10);
    proc->io_write = strtoll(w + 13, NULL, 10);
  }
}

/* the process's CPU time in ns, read off its POSIX CPU clock: every
 * thread's runtime, the exited ones' too (the scheduler's sum, kept in
 * ns). stat's utime + stime are USER_HZ ticks, 10 ms: over a 2 s sample
 * a process moved in 0.5 % steps, and most of an idle desktop sat on
 * exactly 0.5 %. -1 = no clock: gone, or a fixture's root (its pids
 * aren't this machine's). Any process's clock reads without privilege
 * (pid_for_clock() only asks that the pid leads a thread group). */
static long long run_ns(const CTUI_WM_TOP *top_state, int pid) {
  if (top_state->root[0]) {
    return -1;
  }

  /* clock_getcpuclockid()'s id without its clock_getres() check: the
   * kernel's MAKE_PROCESS_CPUCLOCK(pid, CPUCLOCK_SCHED), ABI since 2.6 */
  clockid_t id = (clockid_t)((~(unsigned)pid << 3) | 2u);
  struct timespec now;

  if (clock_gettime(id, &now) != 0) {
    return -1;
  }

  return (long long)now.tv_sec * 1000000000LL + now.tv_nsec;
}

void ctui_wm_top_sample_procs(CTUI_WM_TOP *top_state, double dt_s) {
  int npids;
  int *pids = list_pids(top_state, &npids);
  CTUI_WM_TOP_PROC *top_proc =
      calloc((size_t)(npids ? npids : 1), sizeof *top_proc);

  if (!pids || !top_proc) {
    free(pids);
    free(top_proc);
    return; /* keep the last list rather than none */
  }

  int count = 0;
  int slot = 0;
  int running = 0;
  double tick_s = dt_s * (double)top_state->clk_tck;

  for (int i = 0; i < npids; i++) {
    CTUI_WM_TOP_PROC *proc = &top_proc[count];
    memset(proc, 0, sizeof *proc); /* what a vanished pid left */
    proc->gpu_mem = -1;
    char path[64];
    char buf[1024];

    snprintf(path, sizeof path, "/proc/%d/stat", pids[i]);
    if (ctui_wm_top_read(top_state, path, buf, sizeof buf) <= 0 ||
        ctui_wm_top_parse_pid_stat(buf, proc) != 0) {
      continue; /* gone between readdir and open */
    }

    while (slot < top_state->nprocs && top_state->procs[slot].pid < proc->pid) {
      slot++;
    }

    CTUI_WM_TOP_PROC *old = slot < top_state->nprocs &&
                                    top_state->procs[slot].pid == proc->pid &&
                                    top_state->procs[slot].start == proc->start
                                ? &top_state->procs[slot]
                                : NULL;
    if (old) {
      proc->uid = old->uid;
      if (!strcmp(old->comm, proc->comm)) {
        proc->cmdline = old->cmdline; /* taken over */
        old->cmdline = NULL;
      }
    }

    else {
      proc->uid = read_uid(top_state, proc->pid);
    }

    if (!proc->cmdline) {
      proc->cmdline = read_cmdline(top_state, proc->pid);
    }

    snprintf(path, sizeof path, "/proc/%d/statm", proc->pid);
    unsigned long long size;
    unsigned long long resident;

    if (ctui_wm_top_read(top_state, path, buf, sizeof buf) > 0 &&
        sscanf(buf, "%llu %llu", &size, &resident) == 2) {
      proc->rss = resident * (unsigned long long)top_state->page_size;
    }

    read_io(top_state, proc);
    proc->run_ns = run_ns(top_state, proc->pid);
    proc->cpu = proc->io_read_rate = proc->io_write_rate = -1;

    if (old && tick_s > 0) {
      if (proc->run_ns >= 0 && old->run_ns >= 0) {
        proc->cpu = proc->run_ns >= old->run_ns
                        ? (double)(proc->run_ns - old->run_ns) / 1e7 / dt_s
                        : 0;
      }

      else {
        proc->cpu = proc->ticks >= old->ticks
                        ? (double)(proc->ticks - old->ticks) * 100.0 / tick_s
                        : 0;
      }

      if (proc->io_read >= 0 && old->io_read >= 0) {
        proc->io_read_rate =
            ctui_wm_top_rate((unsigned long long)old->io_read,
                             (unsigned long long)proc->io_read, dt_s);
        proc->io_write_rate =
            ctui_wm_top_rate((unsigned long long)old->io_write,
                             (unsigned long long)proc->io_write, dt_s);
      }
    }

    running += proc->state == 'R';
    count++;
  }

  free(pids);
  for (int i = 0; i < top_state->nprocs; i++) {
    free(top_state->procs[i].cmdline);
  }

  free(top_state->procs);
  top_state->procs = top_proc;
  top_state->nprocs = count;
  top_state->procs_running = running;
}

const CTUI_WM_TOP_PROC *ctui_wm_top_proc(const CTUI_WM_TOP *top_state,
                                         int pid) {
  int lo = 0;
  int hi = top_state->nprocs - 1;

  while (lo <= hi) {
    int mid = lo + (hi - lo) / 2;
    if (top_state->procs[mid].pid == pid) {
      return &top_state->procs[mid];
    }

    if (top_state->procs[mid].pid < pid) {
      lo = mid + 1;
    }

    else {
      hi = mid - 1;
    }
  }

  return NULL;
}
