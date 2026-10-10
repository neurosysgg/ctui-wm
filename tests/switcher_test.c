/* super_switcher.c: when the Alt+Tab switcher's popup comes up -- after
 * "wm" "switcher" "delay" ms of a switch, 120 by default. */
/* mkstemps() is POSIX, not C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static CTUI_WM_CONFIG *load(const char *json) {
  char path[] = "/tmp/ctui-wm-switcher-XXXXXX.json";
  int fd = mkstemps(path, 5);
  if (fd < 0) {
    return NULL;
  }
  FILE *f = fdopen(fd, "w");
  if (f) {
    fputs(json, f);
    fclose(f);
  } else {
    CTUI_TEST_ASSERT(0, "can't write %s", path);
  }
  char err[512] = "";
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(path, err, sizeof err);
  if (!cfg) {
    printf("config: %s\n", err);
  }
  unlink(path);
  return cfg;
}

int main(void) {
  ctui_log_init(E_ALL);
  static SUPER sv;
  sv.cfg = load("{\"screens\": {}}");
  CTUI_TEST_ASSERT(sv.cfg != NULL, "a config without \"wm\"");
  CTUI_TEST_ASSERT(ctui_wm_super_switcher_next_ms(&sv, 1000) == -1,
                   "no switch: nothing to wait for");
  sv.sw.since = 1000;
  CTUI_TEST_ASSERT(ctui_wm_super_switcher_next_ms(&sv, 1000) == 120 &&
                       ctui_wm_super_switcher_next_ms(&sv, 1100) == 20 &&
                       ctui_wm_super_switcher_next_ms(&sv, 1500) == 0,
                   "the default: the popup 120 ms into a switch");
  ctui_wm_config_free(sv.cfg);

  sv.cfg = load("{\"screens\": {}, \"wm\": {\"switcher\": {\"delay\": 40}}}");
  CTUI_TEST_ASSERT(sv.cfg && ctui_wm_super_switcher_next_ms(&sv, 1010) == 30,
                   "\"delay\": 40 ms");
  sv.sw.launched_at = 1040;
  CTUI_TEST_ASSERT(ctui_wm_super_switcher_next_ms(&sv, 1050) == -1,
                   "launched: once per switch");
  ctui_wm_config_free(sv.cfg);

  sv.sw.launched_at = 0;
  sv.cfg = load("{\"screens\": {}, \"wm\": {\"switcher\": {\"delay\": 0}}}");
  CTUI_TEST_ASSERT(sv.cfg && ctui_wm_super_switcher_next_ms(&sv, 1000) == 0,
                   "\"delay\": 0 -- at once");
  ctui_wm_config_free(sv.cfg);
  return ctui_test_summary();
}
