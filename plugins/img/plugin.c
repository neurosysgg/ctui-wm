/* The image plugin's vtable (plugin.h): ctui-web decodes a page's
 * pictures through it (imgdec.h), so libpng, libjpeg-turbo, giflib and
 * libwebp(demux) are only loaded once a page with images is drawn in the look.
 * Kept apart from imgdec.c so the tests can link that without it. */

#include "imgdec.h"

#include "base/plugin.h"

static int img_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static const CTUI_WM_IMAGE_OPS OPS = {
    .kind = ctui_wm_imgdec_kind,
    .decode = ctui_wm_imgdec_decode,
    .frames = ctui_wm_imgdec_frames,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("img"),
    .init = img_init,
    .image = &OPS,
};
