/* The SVG plugin's vtable (plugin.h): ctui-web draws a page's SVG
 * pictures through it (svgdec.h), so librsvg (cairo, glib, pango) is
 * only loaded once a page has one. Kept apart from svgdec.c so the tests
 * can link that without it. */

#include "svgdec.h"

#include "base/plugin.h"

static int svg_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  ctui_wm_svgdec_quiet();
  return 0;
}

static const CTUI_WM_IMAGE_OPS OPS = {
    .decode = ctui_wm_svgdec_decode,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("svg"),
    .init = svg_init,
    .image = &OPS,
};
