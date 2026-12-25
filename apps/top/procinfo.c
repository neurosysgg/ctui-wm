/* ctui-top's Properties: a process's details beyond its row. */
#define _GNU_SOURCE
#include "procinfo.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void ctui_wm_top_cgroup_unit(const char *text, char *out, size_t cap) {
  out[0] = '\0';
  const char *line = strstr(text, "0::");
  line = line && (line == text || line[-1] == '\n') ? line + 3 : text;
  const char *end = strchr(line, '\n');
  size_t len = end ? (size_t)(end - line) : strlen(line);
  const char *slash = NULL;

  for (size_t i = 0; i < len; i++) {
    if (line[i] == '/') {
      slash = line + i;
    }
  }

  const char *from = slash ? slash + 1 : line;
  len -= (size_t)(from - line);

  if (len >= cap) {
    len = cap - 1;
  }

  memcpy(out, from, len);
  out[len] = '\0';
}

static long long kb(const char *text, const char *key) {
  const char *str = strstr(text, key);
  return str ? strtoll(str + strlen(key), NULL, 10) * 1024 : -1;
}

static long long field(const char *text, const char *key) {
  const char *str = strstr(text, key);
  return str ? strtoll(str + strlen(key), NULL, 10) : -1;
}

static void link_of(const CTUI_WM_TOP *top_state, int pid, const char *what,
                    char *out, size_t cap) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/proc/%d/%s", top_state->root, pid, what);
  ssize_t got = readlink(path, out, cap - 1);

  out[got > 0 ? got : 0] = '\0';
}

int ctui_wm_top_details(const CTUI_WM_TOP *top_state,
                        const CTUI_WM_TOP_PROC *proc,
                        CTUI_WM_TOP_DETAILS *details) {
  memset(details, 0, sizeof *details);
  details->vm_size = details->vm_peak = details->vm_hwm = details->vm_swap = -1;
  details->rchar = details->wchar = details->syscr = details->syscw = -1;
  details->fds = -1;
  details->nice = proc->nice;
  char path[128];
  char buf[8192];
  snprintf(path, sizeof path, "/proc/%d/stat", proc->pid);
  CTUI_WM_TOP_PROC now = {0};

  if (ctui_wm_top_read(top_state, path, buf, sizeof buf) <= 0 ||
      ctui_wm_top_parse_pid_stat(buf, &now) != 0 || now.start != proc->start) {
    return -1;
  }

  details->nice = now.nice;
  link_of(top_state, proc->pid, "exe", details->exe, sizeof details->exe);
  link_of(top_state, proc->pid, "cwd", details->cwd, sizeof details->cwd);

  if (ctui_wm_top_read(top_state, "/proc/stat", buf, sizeof buf) > 0) {
    long long btime = field(buf, "\nbtime ");
    if (btime > 0 && top_state->clk_tck > 0) {
      details->started =
          btime +
          (long long)(proc->start / (unsigned long long)top_state->clk_tck);
    }
  }

  snprintf(path, sizeof path, "/proc/%d/status", proc->pid);
  if (ctui_wm_top_read(top_state, path, buf, sizeof buf) > 0) {
    details->vm_size = kb(buf, "\nVmSize:");
    details->vm_peak = kb(buf, "\nVmPeak:");
    details->vm_hwm = kb(buf, "\nVmHWM:");
    details->vm_swap = kb(buf, "\nVmSwap:");
  }

  snprintf(path, sizeof path, "/proc/%d/io", proc->pid);
  if (ctui_wm_top_read(top_state, path, buf, sizeof buf) > 0) {
    details->rchar = field(buf, "rchar: ");
    details->wchar = field(buf, "wchar: ");
    details->syscr = field(buf, "syscr: ");
    details->syscw = field(buf, "syscw: ");
  }

  snprintf(path, sizeof path, "/proc/%d/cgroup", proc->pid);
  if (ctui_wm_top_read(top_state, path, buf, sizeof buf) > 0) {
    ctui_wm_top_cgroup_unit(buf, details->unit, sizeof details->unit);
  }

  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s/proc/%d/fd", top_state->root, proc->pid);
  DIR *fd = opendir(dir);

  if (fd) {
    details->fds = 0;
    const struct dirent *entry;

    while ((entry = readdir(fd))) {
      details->fds += entry->d_name[0] != '.';
    }

    closedir(fd);
  }

  return 0;
}
