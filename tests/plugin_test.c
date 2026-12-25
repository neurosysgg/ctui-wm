/* The plugin loader (plugin.c): what the validator refuses (another ABI,
 * another CTUI_WM_CONFIG, a wrong name, no init, too small to be a
 * plugin), a plugin built with fewer slots (the rest read as NULL), and
 * loading the real plugins/lock.so: found through CTUI_WM_PLUGIN_PATH,
 * its lock slot there, loaded once, a missing plugin said so; and
 * plugins/viz.so's widget slot. Plugins using plugins against fakes
 * (tests/plugins/fake.c): a chain loaded depth first and bound before
 * init, a missing optional one bound as NULL, a missing required one and a
 * cycle failing with the chain in the message and leaving no record,
 * `uses` without `bind`. (Whether a .so leaves the address space on
 * dlclose() is glibc's business: these stay, so it isn't asserted.) */
/* setenv(), dlopen() are POSIX, not C11 */
#define _GNU_SOURCE

#include "base/plugin.h"

#include "ctui.h"
#include "ctui_test.h"

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

static int ok_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static int check(CTUI_WM_PLUGIN plugin, const char *name, const char *want) {
  char err[256] = "";
  int rc = ctui_wm_plugin_validate(&plugin, plugin.size, name, err, sizeof err);
  return want ? rc == -1 && strstr(err, want) : rc == 0;
}

static void test_validate(void) {
  CTUI_WM_PLUGIN good = {CTUI_WM_PLUGIN_HEADER("x"), .init = ok_init};
  CTUI_TEST_ASSERT(check(good, "x", NULL), "a plugin with init passes");
  CTUI_WM_PLUGIN plugin = good;

  plugin.abi++;
  CTUI_TEST_ASSERT(check(plugin, "x", "ABI"), "another ABI is refused");
  plugin = good;
  plugin.config_size--;
  CTUI_TEST_ASSERT(check(plugin, "x", "another ctui-wm"),
                   "another CTUI_WM_CONFIG is refused");
  CTUI_TEST_ASSERT(check(good, "y", "calls itself"),
                   "a plugin under another name is refused");
  plugin = good;
  plugin.init = NULL;
  CTUI_TEST_ASSERT(check(plugin, "x", "no init"), "init is required");
  plugin = good;
  plugin.size = 8;
  CTUI_TEST_ASSERT(check(plugin, "x", "not a ctui-wm plugin"),
                   "too small to hold the header");
  static const CTUI_WM_PLUGIN_USE uses[] = {{"y", 1}, {NULL, 0}};

  plugin = good;
  plugin.uses = uses;
  CTUI_TEST_ASSERT(check(plugin, "x", "no bind"),
                   "uses without bind is refused");
  plugin = good;
  plugin.size = offsetof(CTUI_WM_PLUGIN, fini);
  CTUI_TEST_ASSERT(check(plugin, "x", NULL),
                   "an older plugin without the later slots passes");
}

static void test_load(void) {
  char err[512] = "";
  setenv("CTUI_WM_PLUGIN_PATH", "/nonexistent:plugins", 1);
  static CTUI_WM_CONFIG config;
  const CTUI_WM_PLUGIN *lock =
      ctui_wm_plugin_load("lock", &config, err, sizeof err);

  CTUI_TEST_ASSERT(lock && strcmp(lock->name, "lock") == 0 && lock->lock &&
                       lock->init,
                   "plugins/lock.so loads, with its lock slot (%s)", err);
  CTUI_TEST_ASSERT(lock && !lock->fini, "a slot it leaves out is NULL");
  CTUI_TEST_ASSERT(ctui_wm_plugin_load("lock", &config, err, sizeof err) ==
                       lock,
                   "loaded once");
  CTUI_TEST_ASSERT(!ctui_wm_plugin_load("nope", &config, err, sizeof err) &&
                       strstr(err, "no nope.so"),
                   "a missing plugin: %s", err);
  const CTUI_WM_PLUGIN *viz =
      ctui_wm_plugin_load("viz", &config, err, sizeof err);

  CTUI_TEST_ASSERT(viz && viz->widget && !viz->lock,
                   "plugins/viz.so loads, with its widget slot (%s)", err);
  ctui_wm_plugin_unload_all();
  CTUI_TEST_ASSERT(ctui_wm_plugin_load("lock", &config, err, sizeof err) !=
                       NULL,
                   "loads again after unloading");
  ctui_wm_plugin_unload_all();
}

/* a fake's export, read from its already loaded .so */
static void *fake_sym(const char *name, const char *sym) {
  char path[256];
  snprintf(path, sizeof path, "build/bin/fakeplug/%s.so", name);
  void *h = dlopen(path, RTLD_NOW | RTLD_NOLOAD);

  if (!h) {
    return NULL;
  }

  void *ptr = dlsym(h, sym);
  dlclose(h); /* NOLOAD took a reference of its own */
  return ptr;
}

static int fake_int(const char *name, const char *sym) {
  int *int_at = fake_sym(name, sym);
  return int_at ? *int_at : -1;
}

static void test_uses(void) {
  char err[512] = "";
  setenv("CTUI_WM_PLUGIN_PATH", "build/bin/fakeplug", 1);
  static CTUI_WM_CONFIG config;
  const CTUI_WM_PLUGIN *a =
      ctui_wm_plugin_load("chain_a", &config, err, sizeof err);
  CTUI_TEST_ASSERT(a && strcmp(a->name, "chain_a") == 0, "a chain loads (%s)",
                   err);
  const CTUI_WM_PLUGIN *b =
      ctui_wm_plugin_load("chain_b", &config, err, sizeof err);
  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load("chain_c", &config, err, sizeof err);
  const CTUI_WM_PLUGIN **ab = fake_sym("chain_a", "fake_bound");
  const CTUI_WM_PLUGIN **bound_at = fake_sym("chain_b", "fake_bound");

  CTUI_TEST_ASSERT(ab && ab[0] == b && !ab[1],
                   "bound what it uses, an optional one missing as NULL");
  CTUI_TEST_ASSERT(bound_at && bound_at[0] == plugin,
                   "its used plugin got its own");
  CTUI_TEST_ASSERT(fake_int("chain_a", "fake_binds") == 1 &&
                       fake_int("chain_a", "fake_bound_first") == 1 &&
                       fake_int("chain_a", "fake_inits") == 1,
                   "bound once, before its init");
  CTUI_TEST_ASSERT(fake_int("chain_c", "fake_inits") == 1 &&
                       fake_int("chain_b", "fake_inits") == 1,
                   "each used plugin loaded and inited once");

  CTUI_TEST_ASSERT(
      !ctui_wm_plugin_load("needs_gone", &config, err, sizeof err) &&
          strcmp(err, "needs_gone -> gone: no gone.so (make "
                      "install?)") == 0,
      "a missing required one: %s", err);
  CTUI_TEST_ASSERT(
      !ctui_wm_plugin_load("deep_fail", &config, err, sizeof err) &&
          strstr(err, "deep_fail -> needs_gone -> gone: no"),
      "the whole chain said: %s", err);
  CTUI_TEST_ASSERT(!ctui_wm_plugin_load("cyc_a", &config, err, sizeof err) &&
                       strcmp(err, "cyc_a -> cyc_b -> cyc_a: a cycle") == 0,
                   "a cycle, even through an optional use: %s", err);
  CTUI_TEST_ASSERT(
      !ctui_wm_plugin_load("needs_gone", &config, err, sizeof err) &&
          strstr(err, "needs_gone -> gone"),
      "a failed load leaves no record: it fails again the same");
  ctui_wm_plugin_unload_all();
  a = ctui_wm_plugin_load("chain_a", &config, err, sizeof err);
  b = ctui_wm_plugin_load("chain_b", &config, err, sizeof err);
  ab = fake_sym("chain_a", "fake_bound");
  CTUI_TEST_ASSERT(a && b && ab && ab[0] == b,
                   "after unloading, a chain loads and binds again (%s)", err);
  ctui_wm_plugin_unload_all();
}

int main(void) {
  ctui_log_init(E_ALL);
  test_validate();
  test_load();
  test_uses();

  return ctui_test_summary();
}
