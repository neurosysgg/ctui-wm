/* The meta plugin's vtable (plugin.h's `meta` slot): what a file says
 * about itself, for ctui-files' search, columns and preview. It uses pix
 * (optional: built with ctui-rs) for a photo's EXIF. Kept apart from the
 * readers so the tests and the fuzzers link those without it. */

#include "meta.h"

#include "base/plugin.h"

#include <sys/stat.h>

static int meta_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static const CTUI_WM_PLUGIN_USE USES[] = {{"pix", 0}, {NULL, 0}};

static void meta_bind(const CTUI_WM_PLUGIN *const *used) {
  ctui_wm_meta_pix = used[0] ? used[0]->pix : NULL;
}

static int meta_read(int fd, const char *name, const char *mime, int flags,
                     CTUI_WM_META_REC **out, char *err, size_t err_cap) {
  struct stat file_info;
  META_SRC source = {
      fd, NULL, fstat(fd, &file_info) == 0 ? (long long)file_info.st_size : 0};
  META_REC *record = NULL;
  int rc =
      ctui_wm_meta_read_src(&source, name, mime, flags, &record, err, err_cap);

  *out = record ? &record->pub : NULL;
  return rc;
}

static const CTUI_WM_META_OPS OPS = {
    .fields = ctui_wm_meta_fields,
    .help = ctui_wm_meta_help,
    .nfields = META_NFIELDS,
    .kind = ctui_wm_meta_kind,
    .read = meta_read,
    .free = ctui_wm_meta_free,
    .version = META_VERSION,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("meta"),
    .init = meta_init,
    .uses = USES,
    .bind = meta_bind,
    .meta = &OPS,
};
