/* Fake plugins for plugin_test's plugins using plugins: one source, a
 * plugin per -DFAKE_NAME (build/bin/fakeplug/NAME.so). Each records what
 * bind() handed it and whether that came before init, for the suite to read
 * with dlsym():
 *   chain_a uses chain_b (required) and absent (optional, never built);
 *   chain_b uses chain_c; chain_c uses nothing;
 *   needs_gone uses gone (required, never built); deep_fail uses needs_gone;
 *   cyc_a uses cyc_b, which uses cyc_a. */
#include "base/plugin.h"

#include <stddef.h>

#if defined(FAKE_chain_a)
#define NAME "chain_a"
static const CTUI_WM_PLUGIN_USE g_uses[] = {
    {"chain_b", 1}, {"absent", 0}, {NULL, 0}};
#elif defined(FAKE_chain_b)
#define NAME "chain_b"
static const CTUI_WM_PLUGIN_USE g_uses[] = {{"chain_c", 1}, {NULL, 0}};
#elif defined(FAKE_chain_c)
#define NAME "chain_c"
#define NO_USES
#elif defined(FAKE_needs_gone)
#define NAME "needs_gone"
static const CTUI_WM_PLUGIN_USE g_uses[] = {{"gone", 1}, {NULL, 0}};
#elif defined(FAKE_deep_fail)
#define NAME "deep_fail"
static const CTUI_WM_PLUGIN_USE g_uses[] = {{"needs_gone", 1}, {NULL, 0}};
#elif defined(FAKE_cyc_a)
#define NAME "cyc_a"
static const CTUI_WM_PLUGIN_USE g_uses[] = {{"cyc_b", 0}, {NULL, 0}};
#elif defined(FAKE_cyc_b)
#define NAME "cyc_b"
static const CTUI_WM_PLUGIN_USE g_uses[] = {{"cyc_a", 1}, {NULL, 0}};
#else
#error "which fake plugin? -DFAKE_NAME"
#endif

/* what the suite reads */
const CTUI_WM_PLUGIN *fake_bound[4];
int fake_binds, fake_inits, fake_bound_first;

static int fake_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  fake_inits++;
  return 0;
}

#ifndef NO_USES
static void fake_bind(const CTUI_WM_PLUGIN *const *used) {
  for (int i = 0; g_uses[i].name && i < 4; i++) {
    fake_bound[i] = used[i];
  }

  fake_binds++;
  fake_bound_first = fake_inits == 0;
}
#endif

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER(NAME),
    .init = fake_init,
#ifndef NO_USES
    .uses = g_uses,
    .bind = fake_bind,
#endif
};
