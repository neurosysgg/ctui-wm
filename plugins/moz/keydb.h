#ifndef CTUI_WM_MOZ_KEYDB_H
#define CTUI_WM_MOZ_KEYDB_H

#include <stddef.h>

/* The `moz` plugin's slot (base/plugin.h says what each does): a profile's
 * key4.db through NSS, read-only, in its own NSS context (so it doesn't
 * disturb anything else in the process using NSS), and the SDR
 * decryption logins.json's values use. */
int ctui_wm_moz_keydb_open(const char *dir, char *err, size_t err_cap);
int ctui_wm_moz_keydb_unlock(const char *password, char *err, size_t err_cap);
char *ctui_wm_moz_keydb_decrypt(const char *enc, char *err, size_t err_cap);
void ctui_wm_moz_keydb_close(void);

#endif
