/* The main loop's stall reporter. systemd's watchdog kills a supervisor
 * whose loop hasn't come round in 30 s (WatchdogSec=), with SIGTERM: no
 * core, no stack (SIGABRT would go to the whole cgroup, every kitty and
 * shell). Session 334 lost the desktop to it three times, the log silent
 * each time. So a thread watches the loop's heartbeat, and once it's
 * stall_ms old (15 s live) says -- once a stall, to the log and to stderr (the
 * journal's timestamp) -- where the loop is: the phase it marked last,
 * the syscall it's in and its arguments (/proc/self/task/TID/syscall: a
 * process may read its own, where yama keeps others out), the fd's
 * target when the first argument is one, and the kernel's wait channel.
 * Linux /proc only, glibc or musl alike. */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static _Atomic long beat_ms;
static _Atomic(const char *) phase = "start";
static pid_t main_tid;
static long stall_ms;

static long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

void ctui_wm_super_stall_beat(void) {
  atomic_store_explicit(&beat_ms, mono_ms(), memory_order_relaxed);
}

void ctui_wm_super_stall_stop(void) {
  atomic_store_explicit(&beat_ms, 0, memory_order_relaxed);
}

void ctui_wm_super_stall_phase(const char *what) {
  atomic_store_explicit(&phase, what, memory_order_relaxed);
}

/* a /proc file's first line into buf, its newline dropped ("" when it
 * can't be read) */
static void read_line(const char *path, char *buf, size_t cap) {
  buf[0] = '\0';
  FILE *file = fopen(path, "r");

  if (!file) {
    return;
  }

  if (fgets(buf, (int)cap, file)) {
    buf[strcspn(buf, "\n")] = '\0';
  }

  fclose(file);
}

/* what the main thread is in, once: the report's line */
static void report(long stuck_ms) {
  char path[64];
  char sys[256];
  char wchan[64];
  char target[256] = "";

  snprintf(path, sizeof path, "/proc/self/task/%d/syscall", (int)main_tid);
  read_line(path, sys, sizeof sys);
  snprintf(path, sizeof path, "/proc/self/task/%d/wchan", (int)main_tid);
  read_line(path, wchan, sizeof wchan);
  /* "NR ARG1 ARG2 ... SP PC": the first argument, if it's an fd */
  long new_row = -1;
  unsigned long a1 = 0;

  if (sscanf(sys, "%ld %lx", &new_row, &a1) == 2 && a1 < 65536) {
    char link[64];
    snprintf(link, sizeof link, "/proc/self/fd/%lu", a1);
    ssize_t got = readlink(link, target, sizeof target - 1);

    target[got > 0 ? got : 0] = '\0';
  }

  const char *phase_name = atomic_load_explicit(&phase, memory_order_relaxed);
  char line[768];

  snprintf(line, sizeof line,
           "[CTUI_WM:SUPER] - the main loop stuck %.1f s in \"%s\": syscall "
           "%s%s%s, wchan %s\n",
           (double)stuck_ms / 1000, phase_name ? phase_name : "?",
           sys[0] ? sys : "?", target[0] ? " -> " : "", target,
           wchan[0] ? wchan : "?");
  ctui_logf(E_ERR, "%s", line);
  fputs(line + 18, stderr); /* the journal has the tag's place */
  fflush(stderr);
}

static void *watch(void *arg) {
  (void)arg;
  long reported = 0; /* the heartbeat a report was for */

  for (;;) {
    struct timespec now = {.tv_nsec = 100 * 1000000L};
    nanosleep(&now, NULL);
    long beat = atomic_load_explicit(&beat_ms, memory_order_relaxed);
    long stuck = mono_ms() - beat;

    if (beat && stuck >= stall_ms && beat != reported) {
      reported = beat;
      report(stuck);
    }
  }

  return NULL;
}

void ctui_wm_super_stall_start(long limit_ms) {
  static int started;
  if (started) {
    return;
  }

  started = 1;
  stall_ms = limit_ms;
  main_tid = (pid_t)syscall(SYS_gettid);
  ctui_wm_super_stall_beat();
  pthread_t thread;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&at, 64 * 1024);

  if (pthread_create(&thread, &at, watch, NULL) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SUPER] - no stall reporter (no thread)\n");
  }

  pthread_attr_destroy(&at);
}
