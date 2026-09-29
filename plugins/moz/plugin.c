/* The moz plugin's vtable (plugin.h): a Mozilla profile's key database
 * through NSS (keydb.h), so libnss3 and its eight friends are only loaded
 * by what reads saved logins (ctui-mail). Finding the profile and reading
 * logins.json (profile.h, logins.h) are linked by the callers themselves.
 * Kept apart from keydb.c so the tests can link that without it. */

#include "keydb.h"

#include "base/plugin.h"

static int moz_init(const CTUI_WM_CONFIG *cfg) {
  (void)cfg;
  return 0;
}

static void moz_fini(void) { ctui_wm_moz_keydb_close(); }

static const CTUI_WM_MOZ_OPS OPS = {
    .open = ctui_wm_moz_keydb_open,
    .unlock = ctui_wm_moz_keydb_unlock,
    .decrypt = ctui_wm_moz_keydb_decrypt,
    .close = ctui_wm_moz_keydb_close,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("moz"),
    .init = moz_init,
    .fini = moz_fini,
    .moz = &OPS,
};
