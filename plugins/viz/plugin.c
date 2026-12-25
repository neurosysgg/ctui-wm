/* The visualizer plugin's vtable (plugin.h): `"widget": "viz"`. Kept
 * apart from the rest of plugins/viz/ so the tests can link those sources
 * without it. */

#include "viz.h"

#include "base/plugin.h"

static int viz_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("viz"),
    .init = viz_init,
    .widget = ctui_wm_viz_build,
};
