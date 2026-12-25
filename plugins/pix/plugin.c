/* The pix plugin's vtable (plugin.h's `image` and `pix` slots): ctui-rs's
 * libctuirs_pix.a (lightcraft's Rust codecs, ../ctui-rs; notes/rust-bridge.md)
 * behind the C side's table. Built only when ctui-rs is there (the
 * Makefile's CTUI_RS_DIR); nothing else links it, so its Rust stays in the
 * processes that load it (ctui-web once img doesn't know a picture,
 * ctui-files' thumbnail child). */

#include "base/plugin.h"

#include "ctuirs/pix.h"

#include <string.h>

/* pix.h's names as the image slot's letters (img's where they're shared) */
static int pix_kind(const void *data, size_t len) {
  static const struct {
    const char *name;
    int kind;
  } KINDS[] = {{"png", 'p'},  {"jpeg", 'j'}, {"gif", 'g'},
               {"webp", 'w'}, {"tiff", 't'}, {"bmp", 'b'},
               {"psd", 'd'},  {"jxl", 'x'},  {"raw", 'r'}};
  const char *key = ctuirs_pix_kind(data, len);

  for (size_t i = 0; key && i < sizeof KINDS / sizeof *KINDS; i++) {
    if (!strcmp(key, KINDS[i].name)) {
      return KINDS[i].kind;
    }
  }

  return 0;
}

static int pix_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static const CTUI_WM_IMAGE_OPS IMAGE = {
    .kind = pix_kind,
    .decode = ctuirs_pix_decode,
};

static const CTUI_WM_PIX_OPS PIX = {
    .thumb = ctuirs_pix_thumb,
    .png = ctuirs_pix_png,
    .meta_json = ctuirs_pix_meta_json,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("pix"),
    .init = pix_init,
    .image = &IMAGE,
    .pix = &PIX,
};
