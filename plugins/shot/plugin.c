/* The screenshot plugin's vtable (plugin.h): `"widget": "shot"`, a
 * shot's popup (shotview.h; shot.h has the whole flow). Kept apart from
 * the rest of plugins/shot/ so the tests can link those sources without
 * it. */

#include "shotview.h"

#include "base/plugin.h"

/* the config init() was given, for the widgets built later (the widget
 * slot takes none) */
static const CTUI_WM_CONFIG *g_cfg;

static int shot_init(const CTUI_WM_CONFIG *config) {
  g_cfg = config;
  return 0;
}

static CTUI_WIDGET *shot_widget(const CTUI_JSON *settings, char *err,
                                size_t cap) {
  return ctui_wm_shotview_build(settings, g_cfg, err, cap);
}

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("shot"),
    .init = shot_init,
    .widget = shot_widget,
};
