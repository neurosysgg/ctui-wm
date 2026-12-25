/* The river plugin's vtable (plugin.h): ctui-wm as river's window
 * manager, `ctui-wm wm`. Kept apart from the rest of plugins/river/ so the
 * tests can link those sources without it. */

#include "rwm.h"

#include "base/plugin.h"

static int river_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("river"),
    .init = river_init,
    .wm = ctui_wm_rwm_main,
};
