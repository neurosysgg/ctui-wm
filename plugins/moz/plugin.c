/* The moz plugin's vtable (plugin.h): a Mozilla profile's key database
 * through NSS (keydb.h), so libnss3 and its eight friends are only loaded
 * by what reads saved logins (ctui-mail), a browser's saved logins as a
 * password store (pass.h, ctui-web's login forms), and its bookmarks and
 * history through SQLite (places.h, ctui-web's import). Finding the
 * profile and reading logins.json (profile.h, logins.h) are linked by
 * ctui-mail itself; the places slot hands out profile.h's finder too.
 * Kept apart from keydb.c so the tests can link that without it. */

#include "keydb.h"
#include "pass.h"
#include "placesdb.h"
#include "profile.h"

#include "base/plugin.h"

static int moz_init(const CTUI_WM_CONFIG *config) {
  (void)config;
  return 0;
}

static void moz_fini(void) {
  ctui_wm_moz_pass_close();
  ctui_wm_moz_keydb_close();
}

static const CTUI_WM_MOZ_OPS OPS = {
    .open = ctui_wm_moz_keydb_open,
    .unlock = ctui_wm_moz_keydb_unlock,
    .decrypt = ctui_wm_moz_keydb_decrypt,
    .close = ctui_wm_moz_keydb_close,
};

static const CTUI_WM_PASS_OPS PASS = {
    .open = ctui_wm_moz_pass_open,
    .count = ctui_wm_moz_pass_count,
    .find = ctui_wm_moz_pass_find,
    .logins_free = ctui_wm_moz_pass_logins_free,
    .unlock = ctui_wm_moz_pass_unlock,
    .secret = ctui_wm_moz_pass_secret,
    .close = ctui_wm_moz_pass_close,
};

static const CTUI_WM_PLACES_OPS PLACES = {
    .profile = ctui_wm_moz_profile,
    .bookmarks = ctui_wm_moz_places_bookmarks,
    .marks_free = ctui_wm_moz_places_marks_free,
    .history = ctui_wm_moz_places_history,
    .visits_free = ctui_wm_moz_places_visits_free,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("moz"),
    .init = moz_init,
    .fini = moz_fini,
    .moz = &OPS,
    .places = &PLACES,
    .pass = &PASS,
};
