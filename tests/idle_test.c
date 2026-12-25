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
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(json, file);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  return ctui_wm_config_load(path, err, cap);
}

static void test_config(void) {
  char err[512] = "";
  CTUI_WM_CONFIG *config = load("{\"screens\": {}}", err, sizeof err);

  CTUI_TEST_ASSERT(config && !config->idle.enabled, "absent: off");
  ctui_wm_config_free(config);
  config = load("{\"screens\": {}, \"idle\": {}}", err, sizeof err);
  CTUI_TEST_ASSERT(
      config && config->idle.enabled && config->idle.lock_s == 300 &&
          config->idle.screen_off_s == 600 && config->idle.suspend_s == 0 &&
          config->idle.lock_before_sleep && !config->idle.lock_command,
      "{}: lock at 5 min, monitors off at 10, no suspend, "
      "our own locker");
  ctui_wm_config_free(config);
  config = load("{\"screens\": {}, \"idle\": {\"lock\": 0, \"suspend\": 1800,"
                " \"lock_command\": [\"hyprlock\"], \"lock_before_sleep\": "
                "false}}",
                err, sizeof err);
  CTUI_TEST_ASSERT(config && config->idle.lock_s == 0 &&
                       config->idle.suspend_s == 1800 &&
                       !config->idle.lock_before_sleep &&
                       strcmp(config->idle.lock_command[0], "hyprlock") == 0 &&
                       !config->idle.lock_command[1],
                   "each key taken");
  ctui_wm_config_free(config);
  config = load("{\"screens\": {}, \"idle\": {\"lock\": -5}}", err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "\"lock\" is in seconds"),
                   "a negative timeout is an error: %s", err);
  config = load("{\"screens\": {}, \"idle\": {\"lock_command\": \"swaylock\"}}",
                err, sizeof err);
  CTUI_TEST_ASSERT(!config && strstr(err, "must be a list"),
                   "a locker as a string is an error: %s", err);
}

static void test_locker(void) {
  char flag[128];
  snprintf(flag, sizeof flag, "%s/locked", g_dir);
  char script[256];
  snprintf(script, sizeof script, "echo x >> %s", flag);
  const char *argv[] = {"sh", "-c", script, NULL};
  CTUI_WM_IDLE idle = {.lock_command = argv, .delay_fd = -1};
  CTUI_TEST_ASSERT(ctui_wm_idle_lock(&idle) == 0 && idle.lock_pid > 0,
                   "the locker runs");
  pid_t first = idle.lock_pid;
  CTUI_TEST_ASSERT(ctui_wm_idle_lock(&idle) == 0 && idle.lock_pid == first,
                   "not twice while it runs");
  int status = 0;

  waitpid(first, &status, 0);
  CTUI_TEST_ASSERT(!ctui_wm_idle_reaped(&idle, first + 100000, 0) &&
                       ctui_wm_idle_reaped(&idle, first, status) &&
                       idle.lock_pid == 0,
                   "its exit is recognised, others' aren't");
  FILE *file = fopen(flag, "r");
  char line[8] = "";

  CTUI_TEST_ASSERT(file && fgets(line, sizeof line, file) &&
                       strcmp(line, "x\n") == 0,
                   "it ran its command once");
  if (file) {
    fclose(file);
  }

  unlink(flag);
  const char *none[] = {NULL};

  idle.lock_command = none;
  CTUI_TEST_ASSERT(ctui_wm_idle_lock(&idle) == -1,
                   "no command and no binary of our own: -1");
  CTUI_TEST_ASSERT(ctui_wm_idle_next_ms(&idle, 0) == -1,
                   "no sleep pending: no deadline");
}

/* stands in for `ctui-wm lock`: says it locked (unless $3 is "never"),
 * leaves its args in a file, exits with $2 */
static void fake_locker(const char *path, const char *args) {
  FILE *file = fopen(path, "w");
  if (file) {
    fprintf(file,
            "#!/bin/sh\n"
            "echo \"$@\" > %s\n"
            "for a; do case $a in --ready-fd=*) fd=${a#--ready-fd=};; esac; "
            "done\n"
            "[ \"$LOCKER_MODE\" = never ] || eval \"echo >&$fd\"\n"
            "exit ${LOCKER_EXIT:-0}\n",
            args);
    fclose(file);
  }

  else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }

  chmod(path, 0755);
}

/* runs the lock, waits for the fake to exit, lets idle see the pipe and
 * the exit */
static int run_fake(CTUI_WM_IDLE *idle, int *status) {
  if (ctui_wm_idle_lock(idle) != 0) {
    return -1;
  }

  pid_t pid = idle->lock_pid;
  waitpid(pid, status, 0);
  ctui_wm_idle_tick(idle, ctui_wm_idle_now_ms());

  return pid;
}

static void test_own_locker(void) {
  char exe[128];
  char args[128];

  snprintf(exe, sizeof exe, "%s/ctui-wm", g_dir);
  snprintf(args, sizeof args, "%s/args", g_dir);
  fake_locker(exe, args);
  CTUI_WM_IDLE idle = {.self_exe = exe,
                       .config_path = "/my/config.json",
                       .delay_fd = -1,
                       .ready_fd = -1};
  int status = 0;
  setenv("LOCKER_EXIT", "0", 1);
  pid_t pid = run_fake(&idle, &status);
  char line[256] = "";
  FILE *file = fopen(args, "r");

  if (file) {
    fgets(line, sizeof line, file);
    fclose(file);
  }

  CTUI_TEST_ASSERT(pid > 0 && idle.own &&
                       strncmp(line,
                               "lock --config=/my/config.json "
                               "--ready-fd=",
                               38) == 0,
                   "no command: `ctui-wm lock` with the config and a ready "
                   "fd (%s)",
                   line);
  CTUI_TEST_ASSERT(idle.lock_ready && idle.ready_fd < 0,
                   "its ready pipe says locked");
  CTUI_TEST_ASSERT(ctui_wm_idle_reaped(&idle, pid, status) &&
                       idle.lock_pid == 0,
                   "exit 0: unlocked, nothing runs again");

  CTUI_TEST_ASSERT(ctui_wm_idle_next_ms(&idle, 0) == -1, "nothing to watch");
  ctui_wm_idle_lock(&idle);
  CTUI_TEST_ASSERT(ctui_wm_idle_next_ms(&idle, 0) == 100,
                   "while it hasn't locked, the pipe is looked at");
  waitpid(idle.lock_pid, &status, 0);
  ctui_wm_idle_reaped(&idle, idle.lock_pid, status);

  /* died after locking: again at once, three times in ten seconds */
  setenv("LOCKER_EXIT", "1", 1);
  pid = run_fake(&idle, &status);
  CTUI_TEST_ASSERT(ctui_wm_idle_reaped(&idle, pid, status) &&
                       idle.lock_pid > 0 && idle.lock_pid != pid,
                   "dead while locked: run again");
  int again = 1;

  for (int i = 0; i < 5 && idle.lock_pid > 0; i++) {
    pid = idle.lock_pid;
    waitpid(pid, &status, 0);
    ctui_wm_idle_tick(&idle, ctui_wm_idle_now_ms());
    ctui_wm_idle_reaped(&idle, pid, status);
    again += idle.lock_pid > 0;
  }

  CTUI_TEST_ASSERT(again == CTUI_WM_IDLE_RESTARTS && idle.lock_pid == 0,
                   "... but only %d times in a row (%d)", CTUI_WM_IDLE_RESTARTS,
                   again);

  /* a reload (close + open) while locked: the locker is still watched,
   * and run again if it dies */
  memset(idle.restarts, 0, sizeof idle.restarts);
  ctui_wm_idle_lock(&idle);
  pid = idle.lock_pid;
  waitpid(pid, &status, 0);
  ctui_wm_idle_tick(&idle, ctui_wm_idle_now_ms());
  const char *value = getenv("WAYLAND_DISPLAY");
  char *wl_was = value ? strdup(value) : NULL;
  unsetenv("WAYLAND_DISPLAY"); /* no compositor, no bus: open fails */
  CTUI_WM_IDLE_CFG cfg = {0};

  ctui_wm_idle_close(&idle);
  ctui_wm_idle_open(&idle, &cfg, NULL);

  if (wl_was) {
    setenv("WAYLAND_DISPLAY", wl_was, 1);
    free(wl_was);
  }

  CTUI_TEST_ASSERT(idle.lock_pid == pid &&
                       ctui_wm_idle_reaped(&idle, pid, status) &&
                       idle.lock_pid > 0 && idle.lock_pid != pid,
                   "a locker from before a reload dying while locked: run "
                   "again");
  while (idle.lock_pid > 0) {
    /* until the restart limit */
    pid = idle.lock_pid;
    waitpid(pid, &status, 0);
    ctui_wm_idle_tick(&idle, ctui_wm_idle_now_ms());
    ctui_wm_idle_reaped(&idle, pid, status);
  }

  ctui_wm_idle_close(&idle);

  /* never locked (no PAM service, KWin): not run again */
  memset(idle.restarts, 0, sizeof idle.restarts);
  setenv("LOCKER_MODE", "never", 1);
  setenv("LOCKER_EXIT", "2", 1);
  pid = run_fake(&idle, &status);
  CTUI_TEST_ASSERT(!idle.lock_ready &&
                       ctui_wm_idle_reaped(&idle, pid, status) &&
                       idle.lock_pid == 0,
                   "gave up without locking: left alone");
  unsetenv("LOCKER_MODE");
  unsetenv("LOCKER_EXIT");
  unlink(exe);
  unlink(args);
}

/* logind's side: the delay held, sleep let go once the locker forked or
 * after the wait, Lock locking */
static int has_delay(void *arg) {
  CTUI_WM_IDLE *idle = arg;
  return idle->delay_fd >= 0;
}

static int locker_up(void *arg) {
  CTUI_WM_IDLE *idle = arg;
  return idle->lock_pid > 0;
}

static void test_logind(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0) {
    return;
  }

  CTUI_TEST_ASSERT(
      bus_fake_run(&fake, "logind", "org.freedesktop.login1", NULL) == 0,
      "the fake logind is up");
  const char *value = getenv("WAYLAND_DISPLAY");
  char *wl_was = value ? strdup(value) : NULL;
  unsetenv("WAYLAND_DISPLAY"); /* logind's side only */
  const char *forks[] = {"true", NULL};
  CTUI_WM_IDLE_CFG cfg = {
      .enabled = 1, .lock_command = forks, .lock_before_sleep = 1};
  CTUI_WM_IDLE idle = {.delay_fd = -1};

  CTUI_TEST_ASSERT(ctui_wm_idle_open(&idle, &cfg, fake.bus) == 0,
                   "open without a compositor: logind's side only");
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, has_delay, &idle, 3000) &&
          bus_fake_logged(&fake, "logind", "Inhibit sleep ctui-wm", 3000) &&
          bus_fake_logged(&fake, "logind", "'Locking the screen first') delay",
                          3000),
      "a delay inhibitor held");

  bus_fake_signal(&fake, "logind", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, locker_up, &idle, 3000),
                   "going to sleep: the locker runs");
  int status = 0;
  pid_t pid = idle.lock_pid;

  waitpid(pid, &status, 0);
  CTUI_TEST_ASSERT(ctui_wm_idle_reaped(&idle, pid, status) && idle.delay_fd < 0,
                   "it forked (exit 0): the delay let go");
  CTUI_TEST_ASSERT(
      bus_fake_logged(&fake, "logind", "0 delay(s) still held", 6000) &&
          bus_fake_logged(&fake, "logind", "PrepareForSleep False", 3000) &&
          bus_fake_until(&fake, has_delay, &idle, 3000),
      "sleep went on; back from it, held again");

  /* a locker that doesn't fork: sleep waits for it at most so long */
  ctui_wm_idle_close(&idle);
  const char *stays[] = {"sleep", "30", NULL};

  cfg.lock_command = stays;
  ctui_wm_idle_open(&idle, &cfg, fake.bus);
  bus_fake_until(&fake, has_delay, &idle, 3000);
  bus_fake_signal(&fake, "logind", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, locker_up, &idle, 3000) &&
                       idle.release_at && idle.delay_fd >= 0,
                   "the locker runs, the delay still held");
  long now = ctui_wm_idle_now_ms();
  long next = ctui_wm_idle_next_ms(&idle, now);

  CTUI_TEST_ASSERT(next > 0 && next <= CTUI_WM_IDLE_LOCK_WAIT_MS,
                   "let go within the wait (%ld ms)", next);
  ctui_wm_idle_tick(&idle, now + next);
  CTUI_TEST_ASSERT(idle.delay_fd < 0 && !idle.release_at,
                   "the wait over: let go anyway");
  CTUI_TEST_ASSERT(
      bus_fake_logged(&fake, "logind", "0 delay(s) still held", 6000),
      "and sleep went on");
  pid = idle.lock_pid;

  if (pid > 0) {
    /* never kill(0): the whole process group */
    kill(pid, SIGTERM);
    waitpid(pid, &status, 0);
    ctui_wm_idle_reaped(&idle, pid, status);
  }

  /* the session's Lock signal, when we're in a session at all */
  bus_fake_settle(&fake, 100);
  if (idle.session_path) {
    bus_fake_signal(&fake, "logind", SIGHUP);
    CTUI_TEST_ASSERT(bus_fake_until(&fake, locker_up, &idle, 3000),
                     "`loginctl lock-session`: the locker runs");
    pid = idle.lock_pid;

    if (pid > 0) {
      kill(pid, SIGTERM);
      waitpid(pid, &status, 0);
      ctui_wm_idle_reaped(&idle, pid, status);
    }
  }

  ctui_wm_idle_close(&idle);
  CTUI_TEST_ASSERT(idle.delay_fd < 0 && !idle.bus, "closed: nothing held");

  if (wl_was) {
    setenv("WAYLAND_DISPLAY", wl_was, 1);
    free(wl_was);
  }

  bus_fake_close(&fake);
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
