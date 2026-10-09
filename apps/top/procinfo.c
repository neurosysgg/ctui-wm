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
  const char *s = strstr(text, key);
  return s ? strtoll(s + strlen(key), NULL, 10) * 1024 : -1;
}

static long long field(const char *text, const char *key) {
  const char *s = strstr(text, key);
  return s ? strtoll(s + strlen(key), NULL, 10) : -1;
}

static void link_of(const CTUI_WM_TOP *t, int pid, const char *what, char *out,
                    size_t cap) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/proc/%d/%s", t->root, pid, what);
  ssize_t n = readlink(path, out, cap - 1);
  out[n > 0 ? n : 0] = '\0';
}

int ctui_wm_top_details(const CTUI_WM_TOP *t, const CTUI_WM_TOP_PROC *p,
                        CTUI_WM_TOP_DETAILS *d) {
  memset(d, 0, sizeof *d);
  d->vm_size = d->vm_peak = d->vm_hwm = d->vm_swap = -1;
  d->rchar = d->wchar = d->syscr = d->syscw = -1;
  d->fds = -1;
  d->nice = p->nice;
  char path[128], buf[8192];
  snprintf(path, sizeof path, "/proc/%d/stat", p->pid);
  CTUI_WM_TOP_PROC now = {0};
  if (ctui_wm_top_read(t, path, buf, sizeof buf) <= 0 ||
      ctui_wm_top_parse_pid_stat(buf, &now) != 0 || now.start != p->start) {
    return -1;
  }
  d->nice = now.nice;
  link_of(t, p->pid, "exe", d->exe, sizeof d->exe);
  link_of(t, p->pid, "cwd", d->cwd, sizeof d->cwd);
  if (ctui_wm_top_read(t, "/proc/stat", buf, sizeof buf) > 0) {
    long long btime = field(buf, "\nbtime ");
    if (btime > 0 && t->clk_tck > 0) {
      d->started =
          btime + (long long)(p->start / (unsigned long long)t->clk_tck);
    }
  }
  snprintf(path, sizeof path, "/proc/%d/status", p->pid);
  if (ctui_wm_top_read(t, path, buf, sizeof buf) > 0) {
    d->vm_size = kb(buf, "\nVmSize:");
    d->vm_peak = kb(buf, "\nVmPeak:");
    d->vm_hwm = kb(buf, "\nVmHWM:");
    d->vm_swap = kb(buf, "\nVmSwap:");
  }
  snprintf(path, sizeof path, "/proc/%d/io", p->pid);
  if (ctui_wm_top_read(t, path, buf, sizeof buf) > 0) {
    d->rchar = field(buf, "rchar: ");
    d->wchar = field(buf, "wchar: ");
    d->syscr = field(buf, "syscr: ");
    d->syscw = field(buf, "syscw: ");
  }
  snprintf(path, sizeof path, "/proc/%d/cgroup", p->pid);
  if (ctui_wm_top_read(t, path, buf, sizeof buf) > 0) {
    ctui_wm_top_cgroup_unit(buf, d->unit, sizeof d->unit);
  }
  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s/proc/%d/fd", t->root, p->pid);
  DIR *fd = opendir(dir);
  if (fd) {
    d->fds = 0;
    const struct dirent *e;
    while ((e = readdir(fd))) {
      d->fds += e->d_name[0] != '.';
    }
    closedir(fd);
  }
  return 0;
}
