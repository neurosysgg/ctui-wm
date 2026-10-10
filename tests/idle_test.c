/* Idle handling (idle.c) without a compositor or logind: what may go
 * ahead under which blocks, the "idle" config, and the locker (run once,
 * reaped; our own one's ready pipe, run again when it dies while locked,
 * but not forever). logind's side against tools/logind_fake.py on a
 * private bus (tests/bus_fake.h); the timeouts and monitors off against a
 * headless sway (see HISTORY.md). */
/* mkdtemp */
#define _GNU_SOURCE

#include "base/config.h"
#include "services/idle.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char g_dir[] = "/tmp/ctui-wm-idle-XXXXXX";

static void test_allowed(void) {
  CTUI_TEST_ASSERT(ctui_wm_idle_allowed(CTUI_WM_IDLE_LOCK, NULL, 0) &&
                       ctui_wm_idle_allowed(CTUI_WM_IDLE_SUSPEND, "", 0),
                   "nothing blocking: everything goes");
  CTUI_TEST_ASSERT(!ctui_wm_idle_allowed(CTUI_WM_IDLE_LOCK, NULL, 1) &&
                       !ctui_wm_idle_allowed(CTUI_WM_IDLE_SUSPEND, NULL, 1),
                   "the user's own block holds everything");
  CTUI_TEST_ASSERT(
      !ctui_wm_idle_allowed(CTUI_WM_IDLE_LOCK, "sleep:idle", 0) &&
          !ctui_wm_idle_allowed(CTUI_WM_IDLE_SCREEN_OFF, "idle", 0) &&
          !ctui_wm_idle_allowed(CTUI_WM_IDLE_SUSPEND, "sleep:idle", 0),
      "logind's idle block holds locking and the monitors, sleep suspend");
  CTUI_TEST_ASSERT(
      ctui_wm_idle_allowed(CTUI_WM_IDLE_LOCK, "sleep:handle-lid-switch", 0) &&
          !ctui_wm_idle_allowed(CTUI_WM_IDLE_SUSPEND, "sleep:handle-lid-switch",
                                0),
      "a sleep block alone still lets the screen lock");
  CTUI_TEST_ASSERT(
      ctui_wm_idle_allowed(CTUI_WM_IDLE_LOCK, "shutdown:idleness", 0),
      "whole words only");
}

static CTUI_WM_CONFIG *load(const char *json, char *err, size_t cap) {
  char path[64];
  snprintf(path, sizeof path, "%s/config.json", g_dir);
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(json, f);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
  return ctui_wm_config_load(path, err, cap);
}

static void test_config(void) {
  char err[512] = "";
  CTUI_WM_CONFIG *cfg = load("{\"screens\": {}}", err, sizeof err);
  CTUI_TEST_ASSERT(cfg && !cfg->idle.enabled, "absent: off");
  ctui_wm_config_free(cfg);
  cfg = load("{\"screens\": {}, \"idle\": {}}", err, sizeof err);
  CTUI_TEST_ASSERT(cfg && cfg->idle.enabled && cfg->idle.lock_s == 300 &&
                       cfg->idle.screen_off_s == 600 &&
                       cfg->idle.suspend_s == 0 &&
                       cfg->idle.lock_before_sleep && !cfg->idle.lock_command,
                   "{}: lock at 5 min, monitors off at 10, no suspend, "
                   "our own locker");
  ctui_wm_config_free(cfg);
  cfg = load("{\"screens\": {}, \"idle\": {\"lock\": 0, \"suspend\": 1800,"
             " \"lock_command\": [\"hyprlock\"], \"lock_before_sleep\": "
             "false}}",
             err, sizeof err);
  CTUI_TEST_ASSERT(cfg && cfg->idle.lock_s == 0 &&
                       cfg->idle.suspend_s == 1800 &&
                       !cfg->idle.lock_before_sleep &&
                       strcmp(cfg->idle.lock_command[0], "hyprlock") == 0 &&
                       !cfg->idle.lock_command[1],
                   "each key taken");
  ctui_wm_config_free(cfg);
  cfg = load("{\"screens\": {}, \"idle\": {\"lock\": -5}}", err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "\"lock\" is in seconds"),
                   "a negative timeout is an error: %s", err);
  cfg = load("{\"screens\": {}, \"idle\": {\"lock_command\": \"swaylock\"}}",
             err, sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "must be a list"),
                   "a locker as a string is an error: %s", err);
}

static void test_locker(void) {
  char flag[128];
  snprintf(flag, sizeof flag, "%s/locked", g_dir);
  char script[256];
  snprintf(script, sizeof script, "echo x >> %s", flag);
  const char *argv[] = {"sh", "-c", script, NULL};
  CTUI_WM_IDLE w = {.lock_command = argv, .delay_fd = -1};
  CTUI_TEST_ASSERT(ctui_wm_idle_lock(&w) == 0 && w.lock_pid > 0,
                   "the locker runs");
  pid_t first = w.lock_pid;
  CTUI_TEST_ASSERT(ctui_wm_idle_lock(&w) == 0 && w.lock_pid == first,
                   "not twice while it runs");
  int status = 0;
  waitpid(first, &status, 0);
  CTUI_TEST_ASSERT(!ctui_wm_idle_reaped(&w, first + 100000, 0) &&
                       ctui_wm_idle_reaped(&w, first, status) &&
                       w.lock_pid == 0,
                   "its exit is recognised, others' aren't");
  FILE *f = fopen(flag, "r");
  char line[8] = "";
  CTUI_TEST_ASSERT(f && fgets(line, sizeof line, f) && strcmp(line, "x\n") == 0,
                   "it ran its command once");
  if (f) {
    fclose(f);
  }
  unlink(flag);
  const char *none[] = {NULL};
  w.lock_command = none;
  CTUI_TEST_ASSERT(ctui_wm_idle_lock(&w) == -1,
                   "no command and no binary of our own: -1");
  CTUI_TEST_ASSERT(ctui_wm_idle_next_ms(&w, 0) == -1,
                   "no sleep pending: no deadline");
}

/* stands in for `ctui-wm lock`: says it locked (unless $3 is "never"),
 * leaves its args in a file, exits with $2 */
static void fake_locker(const char *path, const char *args) {
  FILE *f = fopen(path, "w");
  if (f) {
    fprintf(f,
            "#!/bin/sh\n"
            "echo \"$@\" > %s\n"
            "for a; do case $a in --ready-fd=*) fd=${a#--ready-fd=};; esac; "
            "done\n"
            "[ \"$LOCKER_MODE\" = never ] || eval \"echo >&$fd\"\n"
            "exit ${LOCKER_EXIT:-0}\n",
            args);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
  chmod(path, 0755);
}

/* runs the lock, waits for the fake to exit, lets idle see the pipe and
 * the exit */
static int run_fake(CTUI_WM_IDLE *w, int *status) {
  if (ctui_wm_idle_lock(w) != 0) {
    return -1;
  }
  pid_t pid = w->lock_pid;
  waitpid(pid, status, 0);
  ctui_wm_idle_tick(w, ctui_wm_idle_now_ms());
  return pid;
}

static void test_own_locker(void) {
  char exe[128], args[128];
  snprintf(exe, sizeof exe, "%s/ctui-wm", g_dir);
  snprintf(args, sizeof args, "%s/args", g_dir);
  fake_locker(exe, args);
  CTUI_WM_IDLE w = {.self_exe = exe,
                    .config_path = "/my/config.json",
                    .delay_fd = -1,
                    .ready_fd = -1};
  int status = 0;
  setenv("LOCKER_EXIT", "0", 1);
  pid_t pid = run_fake(&w, &status);
  char line[256] = "";
  FILE *f = fopen(args, "r");
  if (f) {
    fgets(line, sizeof line, f);
    fclose(f);
  }
  CTUI_TEST_ASSERT(pid > 0 && w.own &&
                       strncmp(line,
                               "lock --config=/my/config.json "
                               "--ready-fd=",
                               38) == 0,
                   "no command: `ctui-wm lock` with the config and a ready "
                   "fd (%s)",
                   line);
  CTUI_TEST_ASSERT(w.lock_ready && w.ready_fd < 0,
                   "its ready pipe says locked");
  CTUI_TEST_ASSERT(ctui_wm_idle_reaped(&w, pid, status) && w.lock_pid == 0,
                   "exit 0: unlocked, nothing runs again");

  CTUI_TEST_ASSERT(ctui_wm_idle_next_ms(&w, 0) == -1, "nothing to watch");
  ctui_wm_idle_lock(&w);
  CTUI_TEST_ASSERT(ctui_wm_idle_next_ms(&w, 0) == 100,
                   "while it hasn't locked, the pipe is looked at");
  waitpid(w.lock_pid, &status, 0);
  ctui_wm_idle_reaped(&w, w.lock_pid, status);

  /* died after locking: again at once, three times in ten seconds */
  setenv("LOCKER_EXIT", "1", 1);
  pid = run_fake(&w, &status);
  CTUI_TEST_ASSERT(ctui_wm_idle_reaped(&w, pid, status) && w.lock_pid > 0 &&
                       w.lock_pid != pid,
                   "dead while locked: run again");
  int again = 1;
  for (int i = 0; i < 5 && w.lock_pid > 0; i++) {
    pid = w.lock_pid;
    waitpid(pid, &status, 0);
    ctui_wm_idle_tick(&w, ctui_wm_idle_now_ms());
    ctui_wm_idle_reaped(&w, pid, status);
    again += w.lock_pid > 0;
  }
  CTUI_TEST_ASSERT(again == CTUI_WM_IDLE_RESTARTS && w.lock_pid == 0,
                   "... but only %d times in a row (%d)", CTUI_WM_IDLE_RESTARTS,
                   again);

  /* a reload (close + open) while locked: the locker is still watched,
   * and run again if it dies */
  memset(w.restarts, 0, sizeof w.restarts);
  ctui_wm_idle_lock(&w);
  pid = w.lock_pid;
  waitpid(pid, &status, 0);
  ctui_wm_idle_tick(&w, ctui_wm_idle_now_ms());
  const char *wl = getenv("WAYLAND_DISPLAY");
  char *wl_was = wl ? strdup(wl) : NULL;
  unsetenv("WAYLAND_DISPLAY"); /* no compositor, no bus: open fails */
  CTUI_WM_IDLE_CFG cfg = {0};
  ctui_wm_idle_close(&w);
  ctui_wm_idle_open(&w, &cfg, NULL);
  if (wl_was) {
    setenv("WAYLAND_DISPLAY", wl_was, 1);
    free(wl_was);
  }
  CTUI_TEST_ASSERT(w.lock_pid == pid && ctui_wm_idle_reaped(&w, pid, status) &&
                       w.lock_pid > 0 && w.lock_pid != pid,
                   "a locker from before a reload dying while locked: run "
                   "again");
  while (w.lock_pid > 0) { /* until the restart limit */
    pid = w.lock_pid;
    waitpid(pid, &status, 0);
    ctui_wm_idle_tick(&w, ctui_wm_idle_now_ms());
    ctui_wm_idle_reaped(&w, pid, status);
  }
  ctui_wm_idle_close(&w);

  /* never locked (no PAM service, KWin): not run again */
  memset(w.restarts, 0, sizeof w.restarts);
  setenv("LOCKER_MODE", "never", 1);
  setenv("LOCKER_EXIT", "2", 1);
  pid = run_fake(&w, &status);
  CTUI_TEST_ASSERT(!w.lock_ready && ctui_wm_idle_reaped(&w, pid, status) &&
                       w.lock_pid == 0,
                   "gave up without locking: left alone");
  unsetenv("LOCKER_MODE");
  unsetenv("LOCKER_EXIT");
  unlink(exe);
  unlink(args);
}

/* logind's side: the delay held, sleep let go once the locker forked or
 * after the wait, Lock locking */
static int has_delay(void *arg) {
  CTUI_WM_IDLE *w = arg;
  return w->delay_fd >= 0;
}

static int locker_up(void *arg) {
  CTUI_WM_IDLE *w = arg;
  return w->lock_pid > 0;
}

static void test_logind(void) {
  BUS_FAKE f;
  if (bus_fake_open(&f) != 0) {
    return;
  }
  CTUI_TEST_ASSERT(bus_fake_run(&f, "logind", "org.freedesktop.login1", NULL) ==
                       0,
                   "the fake logind is up");
  const char *wl = getenv("WAYLAND_DISPLAY");
  char *wl_was = wl ? strdup(wl) : NULL;
  unsetenv("WAYLAND_DISPLAY"); /* logind's side only */
  const char *forks[] = {"true", NULL};
  CTUI_WM_IDLE_CFG cfg = {
      .enabled = 1, .lock_command = forks, .lock_before_sleep = 1};
  CTUI_WM_IDLE w = {.delay_fd = -1};
  CTUI_TEST_ASSERT(ctui_wm_idle_open(&w, &cfg, f.bus) == 0,
                   "open without a compositor: logind's side only");
  CTUI_TEST_ASSERT(
      bus_fake_until(&f, has_delay, &w, 3000) &&
          bus_fake_logged(&f, "logind", "Inhibit sleep ctui-wm", 3000) &&
          bus_fake_logged(&f, "logind", "'Locking the screen first') delay",
                          3000),
      "a delay inhibitor held");

  bus_fake_signal(&f, "logind", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&f, locker_up, &w, 3000),
                   "going to sleep: the locker runs");
  int status = 0;
  pid_t pid = w.lock_pid;
  waitpid(pid, &status, 0);
  CTUI_TEST_ASSERT(ctui_wm_idle_reaped(&w, pid, status) && w.delay_fd < 0,
                   "it forked (exit 0): the delay let go");
  CTUI_TEST_ASSERT(
      bus_fake_logged(&f, "logind", "0 delay(s) still held", 6000) &&
          bus_fake_logged(&f, "logind", "PrepareForSleep False", 3000) &&
          bus_fake_until(&f, has_delay, &w, 3000),
      "sleep went on; back from it, held again");

  /* a locker that doesn't fork: sleep waits for it at most so long */
  ctui_wm_idle_close(&w);
  const char *stays[] = {"sleep", "30", NULL};
  cfg.lock_command = stays;
  ctui_wm_idle_open(&w, &cfg, f.bus);
  bus_fake_until(&f, has_delay, &w, 3000);
  bus_fake_signal(&f, "logind", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&f, locker_up, &w, 3000) && w.release_at &&
                       w.delay_fd >= 0,
                   "the locker runs, the delay still held");
  long now = ctui_wm_idle_now_ms();
  long next = ctui_wm_idle_next_ms(&w, now);
  CTUI_TEST_ASSERT(next > 0 && next <= CTUI_WM_IDLE_LOCK_WAIT_MS,
                   "let go within the wait (%ld ms)", next);
  ctui_wm_idle_tick(&w, now + next);
  CTUI_TEST_ASSERT(w.delay_fd < 0 && !w.release_at,
                   "the wait over: let go anyway");
  CTUI_TEST_ASSERT(bus_fake_logged(&f, "logind", "0 delay(s) still held", 6000),
                   "and sleep went on");
  pid = w.lock_pid;
  if (pid > 0) { /* never kill(0): the whole process group */
    kill(pid, SIGTERM);
    waitpid(pid, &status, 0);
    ctui_wm_idle_reaped(&w, pid, status);
  }

  /* the session's Lock signal, when we're in a session at all */
  bus_fake_settle(&f, 100);
  if (w.session_path) {
    bus_fake_signal(&f, "logind", SIGHUP);
    CTUI_TEST_ASSERT(bus_fake_until(&f, locker_up, &w, 3000),
                     "`loginctl lock-session`: the locker runs");
    pid = w.lock_pid;
    if (pid > 0) {
      kill(pid, SIGTERM);
      waitpid(pid, &status, 0);
      ctui_wm_idle_reaped(&w, pid, status);
    }
  }
  ctui_wm_idle_close(&w);
  CTUI_TEST_ASSERT(w.delay_fd < 0 && !w.bus, "closed: nothing held");
  if (wl_was) {
    setenv("WAYLAND_DISPLAY", wl_was, 1);
    free(wl_was);
  }
  bus_fake_close(&f);
}

int main(void) {
  ctui_log_init(E_ALL);
  if (!mkdtemp(g_dir)) {
    perror("mkdtemp");
    return 1;
  }
  test_allowed();
  test_config();
  test_locker();
  test_own_locker();
  test_logind();
  char path[64];
  snprintf(path, sizeof path, "%s/config.json", g_dir);
  unlink(path);
  rmdir(g_dir);
  return ctui_test_summary();
}
