/* The archive plugin's vtable (plugin.h): ctui-files' archive view reads
 * archives through it (arcread.h), so libarchive (and what it pulls in:
 * libcrypto, libxml2, ICU) is only loaded once an archive is opened. Kept
 * apart from arcread.c so the tests can link that without it. */

#include "arcread.h"

#include "base/plugin.h"

static int archive_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static const CTUI_WM_ARCHIVE_OPS OPS = {
    .list = ctui_wm_archive_list,
    .list_free = ctui_wm_archive_list_free,
    .extract = ctui_wm_archive_extract,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("archive"),
    .init = archive_init,
    .archive = &OPS,
};
