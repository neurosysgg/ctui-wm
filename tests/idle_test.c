/* Idle handling (idle.c) without a compositor or logind: what may go
 * ahead under which blocks, the "idle" config, and the locker (run once,
 * reaped). The timeouts, monitors off, suspend and logind's signals run
 * against a headless sway and tools/logind_fake.py (see PLAN.md). */
/* mkdtemp */
#define _GNU_SOURCE

#include "config.h"
#include "idle.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
          !ctui_wm_idle_allowed(CTUI_WM_IDLE_SUSPEND,
                                "sleep:handle-lid-switch", 0),
      "a sleep block alone still lets the screen lock");
  CTUI_TEST_ASSERT(
      ctui_wm_idle_allowed(CTUI_WM_IDLE_LOCK, "shutdown:idleness", 0),
      "whole words only");
}

static CTUI_WM_CONFIG *load(const char *json, char *err, size_t cap) {
  char path[64];
  snprintf(path, sizeof path, "%s/config.json", g_dir);
  FILE *f = fopen(path, "w");
  fputs(json, f);
  fclose(f);
  return ctui_wm_config_load(path, err, cap);
}

static void test_config(void) {
  char err[512];
  CTUI_WM_CONFIG *cfg = load("{\"screens\": {}}", err, sizeof err);
  CTUI_TEST_ASSERT(cfg && !cfg->idle.enabled, "absent: off");
  ctui_wm_config_free(cfg);
  cfg = load("{\"screens\": {}, \"idle\": {}}", err, sizeof err);
  CTUI_TEST_ASSERT(cfg && cfg->idle.enabled && cfg->idle.lock_s == 300 &&
                       cfg->idle.screen_off_s == 600 &&
                       cfg->idle.suspend_s == 0 &&
                       cfg->idle.lock_before_sleep &&
                       strcmp(cfg->idle.lock_command[0], "swaylock") == 0 &&
                       strcmp(cfg->idle.lock_command[1], "-f") == 0 &&
                       !cfg->idle.lock_command[2],
                   "{}: lock at 5 min, monitors off at 10, no suspend, "
                   "swaylock -f");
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
  int status;
  waitpid(first, &status, 0);
  CTUI_TEST_ASSERT(!ctui_wm_idle_reaped(&w, first + 100000) &&
                       ctui_wm_idle_reaped(&w, first) && w.lock_pid == 0,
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
  CTUI_TEST_ASSERT(ctui_wm_idle_lock(&w) == -1, "no locker: -1");
  CTUI_TEST_ASSERT(ctui_wm_idle_next_ms(&w, 0) == -1,
                   "no sleep pending: no deadline");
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
  char path[64];
  snprintf(path, sizeof path, "%s/config.json", g_dir);
  unlink(path);
  rmdir(g_dir);
  return ctui_test_summary();
}
