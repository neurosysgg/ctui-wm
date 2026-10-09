#ifndef CTUI_WM_TOP_ACT_H
#define CTUI_WM_TOP_ACT_H

#include "sys/collect.h"

#include <stddef.h>

/* ctui-top's actions on a process: a signal, a priority. Each is aimed at
 * the process the row showed -- its pid and its start time -- so a pid
 * reused meanwhile isn't hit: the start time is checked again through a
 * pidfd, which then carries the signal (pidfd_open + pidfd_send_signal,
 * Linux 5.3); without pidfds, the check right before kill(). Results are
 * 0 or an errno, said in words by ctui_wm_top_act_error(). */

/* Task Manager's priorities as nice values */
enum {
  CTUI_WM_TOP_PRIO_HIGH = -10,
  CTUI_WM_TOP_PRIO_ABOVE = -5,
  CTUI_WM_TOP_PRIO_NORMAL = 0,
  CTUI_WM_TOP_PRIO_BELOW = 5,
  CTUI_WM_TOP_PRIO_LOW = 19,
};

/* sig to the process pid that started at start (clock ticks after boot,
 * as /proc/PID/stat's); root: where /proc is ("" the real one) */
int ctui_wm_top_signal(const char *root, int pid, unsigned long long start,
                       int sig);
/* every thread of it to nice value nice (setpriority on the pid alone
 * moves only its main thread) */
int ctui_wm_top_renice(const char *root, int pid, unsigned long long start,
                       int nice);
/* the lowest nice value this user may lower a process to (RLIMIT_NICE;
 * root -20; 20: none -- raising the value, a lower priority, is always
 * allowed) */
int ctui_wm_top_nice_floor(void);
/* the priority's name for a nice value ("Below Normal": the nearest) */
const char *ctui_wm_top_prio_name(int nice);
/* err in words for a message ("not yours", "already gone") */
const char *ctui_wm_top_act_error(int err);

#endif
