/* The plugin loader (plugin.c): what the validator refuses (another ABI,
 * another CTUI_WM_CONFIG, a wrong name, no init, too small to be a
 * plugin), a plugin built with fewer slots (the rest read as NULL), and
 * loading the real plugins/lock.so: found through CTUI_WM_PLUGIN_PATH,
 * its lock slot there, loaded once, a missing plugin said so; and
 * plugins/viz.so's widget slot. */
/* setenv() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/plugin.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

static int ok_init(const CTUI_WM_CONFIG *cfg) {
  (void)cfg;
  return 0;
}

static int check(CTUI_WM_PLUGIN p, const char *name, const char *want) {
  char err[256] = "";
  int rc = ctui_wm_plugin_validate(&p, p.size, name, err, sizeof err);
  return want ? rc == -1 && strstr(err, want) : rc == 0;
}

static void test_validate(void) {
  CTUI_WM_PLUGIN good = {CTUI_WM_PLUGIN_HEADER("x"), .init = ok_init};
  CTUI_TEST_ASSERT(check(good, "x", NULL), "a plugin with init passes");
  CTUI_WM_PLUGIN p = good;
  p.abi++;
  CTUI_TEST_ASSERT(check(p, "x", "ABI"), "another ABI is refused");
  p = good;
  p.config_size--;
  CTUI_TEST_ASSERT(check(p, "x", "another ctui-wm"),
                   "another CTUI_WM_CONFIG is refused");
  CTUI_TEST_ASSERT(check(good, "y", "calls itself"),
                   "a plugin under another name is refused");
  p = good;
  p.init = NULL;
  CTUI_TEST_ASSERT(check(p, "x", "no init"), "init is required");
  p = good;
  p.size = 8;
  CTUI_TEST_ASSERT(check(p, "x", "not a ctui-wm plugin"),
                   "too small to hold the header");
  p = good;
  p.size = offsetof(CTUI_WM_PLUGIN, fini);
  CTUI_TEST_ASSERT(check(p, "x", NULL),
                   "an older plugin without the later slots passes");
}

static void test_load(void) {
  char err[512] = "";
  setenv("CTUI_WM_PLUGIN_PATH", "/nonexistent:plugins", 1);
  static CTUI_WM_CONFIG cfg;
  const CTUI_WM_PLUGIN *lock = ctui_wm_plugin_load("lock", &cfg, err,
                                                   sizeof err);
  CTUI_TEST_ASSERT(lock && strcmp(lock->name, "lock") == 0 && lock->lock &&
                       lock->init,
                   "plugins/lock.so loads, with its lock slot (%s)", err);
  CTUI_TEST_ASSERT(lock && !lock->fini, "a slot it leaves out is NULL");
  CTUI_TEST_ASSERT(ctui_wm_plugin_load("lock", &cfg, err, sizeof err) == lock,
                   "loaded once");
  CTUI_TEST_ASSERT(!ctui_wm_plugin_load("nope", &cfg, err, sizeof err) &&
                       strstr(err, "no nope.so"),
                   "a missing plugin: %s", err);
  const CTUI_WM_PLUGIN *viz = ctui_wm_plugin_load("viz", &cfg, err,
                                                  sizeof err);
  CTUI_TEST_ASSERT(viz && viz->widget && !viz->lock,
                   "plugins/viz.so loads, with its widget slot (%s)", err);
  ctui_wm_plugin_unload_all();
  CTUI_TEST_ASSERT(ctui_wm_plugin_load("lock", &cfg, err, sizeof err) != NULL,
                   "loads again after unloading");
  ctui_wm_plugin_unload_all();
}

int main(void) {
  ctui_log_init(E_ALL);
  test_validate();
  test_load();
  return ctui_test_summary();
}
