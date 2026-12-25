#ifndef CTUI_WM_TOP_PROCINFO_H
#define CTUI_WM_TOP_PROCINFO_H

#include "sys/collect.h"

/* What ctui-top's Properties window shows of a process beyond its row,
 * read when it opens (and each tick while it's open): where it runs, when
 * it started, its memory's high-water marks, its I/O counts. Another
 * user's exe, folder and I/O aren't readable: "" and -1. */
typedef struct {
  char exe[512]; /* "" unknown; " (deleted)" kept: an upgraded binary */
  char cwd[512];
  char unit[128]; /* its cgroup's last part (kitty-1-2.scope, sshd.service) */
  long long started;                           /* unix time; 0 unknown */
  long long vm_size, vm_peak, vm_hwm, vm_swap; /* bytes; -1 unknown */
  long long rchar, wchar, syscr, syscw;        /* /proc/PID/io; -1 unknown */
  int fds;                                     /* open files; -1 unknown */
  int nice;                                    /* as read now */
} CTUI_WM_TOP_DETAILS;

/* p's details into `details` (`top_state` for its root and clock); 0, or -1
 * if it's gone */
int ctui_wm_top_details(const CTUI_WM_TOP *top_state,
                        const CTUI_WM_TOP_PROC *proc,
                        CTUI_WM_TOP_DETAILS *details);
/* /proc/PID/cgroup's text into the unit's name (the last part of the
 * cgroup v2 line, else of the first line) */
void ctui_wm_top_cgroup_unit(const char *text, char *out, size_t cap);

#endif
