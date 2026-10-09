/* ctui-top's actions: a signal or a priority, aimed by pid + start time. */
#define _GNU_SOURCE
#include "act.h"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef SYS_pidfd_open
#define SYS_pidfd_open 434 /* the same on every architecture */
#endif
#ifndef SYS_pidfd_send_signal
#define SYS_pidfd_send_signal 424
#endif

/* whether /proc/PID/stat still names the process that started at start:
 * 0, ESRCH (gone, or another one now) */
static int same(const char *root, int pid, unsigned long long start) {
  char path[512], buf[1024];
  snprintf(path, sizeof path, "%s/proc/%d/stat", root, pid);
  FILE *f = fopen(path, "r");
  size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
  if (f) {
    fclose(f);
  }
  buf[n] = '\0';
  CTUI_WM_TOP_PROC p = {0};
  if (!n || ctui_wm_top_parse_pid_stat(buf, &p) != 0 || p.start != start) {
    return ESRCH;
  }
  return 0;
}

int ctui_wm_top_signal(const char *root, int pid, unsigned long long start,
                       int sig) {
  if (pid <= 1) {
    return EINVAL; /* never init, never a process group */
  }
  root = root ? root : "";
  long fd = root[0] ? -1 : syscall(SYS_pidfd_open, pid, 0);
  if (fd < 0 && errno == ESRCH) {
    return ESRCH;
  }
  /* with a pidfd held the pid can't be reused: what the check sees is
   * what the signal reaches */
  int err = same(root, pid, start);
  if (err) {
    if (fd >= 0) {
      close((int)fd);
    }
    return err;
  }
  long r = fd >= 0 ? syscall(SYS_pidfd_send_signal, (int)fd, sig, NULL, 0)
                   : kill(pid, sig);
  err = r < 0 ? errno : 0;
  if (fd >= 0) {
    close((int)fd);
  }
  return err;
}

int ctui_wm_top_renice(const char *root, int pid, unsigned long long start,
                       int nice) {
  root = root ? root : "";
  int err = same(root, pid, start);
  if (err) {
    return err;
  }
  char path[512];
  snprintf(path, sizeof path, "%s/proc/%d/task", root, pid);
  DIR *d = opendir(path);
  if (!d) {
    return errno == ENOENT ? ESRCH : errno;
  }
  int done = 0;
  err = 0;
  const struct dirent *e;
  while ((e = readdir(d))) {
    int tid = atoi(e->d_name);
    if (tid <= 0) {
      continue;
    }
    if (setpriority(PRIO_PROCESS, (id_t)tid, nice) == 0) {
      done++;
    } else if (errno != ESRCH) { /* a thread that ended meanwhile is fine */
      err = errno;
    }
  }
  closedir(d);
  return err ? err : done ? 0 : ESRCH;
}

int ctui_wm_top_nice_floor(void) {
  if (geteuid() == 0) {
    return -20;
  }
  struct rlimit rl;
  if (getrlimit(RLIMIT_NICE, &rl) != 0) {
    return 20;
  }
  if (rl.rlim_cur == RLIM_INFINITY) {
    return -20;
  }
  /* RLIMIT_NICE's 1-40 stands for nice 19 down to -20; 0 lowers nothing */
  long floor = 20 - (long)rl.rlim_cur;
  return floor > 20 ? 20 : floor < -20 ? -20 : (int)floor;
}

const char *ctui_wm_top_prio_name(int nice) {
  return nice <= -8   ? "High"
         : nice <= -3 ? "Above Normal"
         : nice <= 2  ? "Normal"
         : nice <= 10 ? "Below Normal"
                      : "Low";
}

const char *ctui_wm_top_act_error(int err) {
  switch (err) {
  case 0:
    return "done";
  case EPERM:
    return "not yours to change";
  case EACCES:
    return "a higher priority needs root";
  case ESRCH:
    return "already gone";
  case EINVAL:
    return "not allowed on it";
  default:
    return strerror(err);
  }
}
