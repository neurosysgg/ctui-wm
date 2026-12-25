/* The lock plugin's vtable (plugin.h): the lock screen, `ctui-wm lock`.
 * Kept apart from the rest of plugins/lock/ so the tests can link those
 * sources without it. */

#include "lock.h"

#include "base/plugin.h"

static int lock_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("lock"),
    .init = lock_init,
    .lock = ctui_wm_lock_main,
};
