#ifndef CTUI_WM_MOZ_PASS_H
#define CTUI_WM_MOZ_PASS_H

#include "logins.h"

#include "base/plugin.h"

#include <stddef.h>

/* The `pass` slot over a Firefox-based browser's profile (base/plugin.h
 * says what each does): its logins.json read, and again once Sync or the
 * browser replaces it, matched to a page's form the way Firefox does,
 * user names and passwords decrypted through keydb.h only when asked
 * for. HTTP auth logins (httpRealm) and the browser's own (chrome://) are
 * left out: only a form's. */
int ctui_wm_moz_pass_open(const char *source, char *err, size_t err_cap);
int ctui_wm_moz_pass_count(const char *origin);
int ctui_wm_moz_pass_find(const char *origin, const char *action,
                          CTUI_WM_PASS_LOGIN **out, int *count, char *err,
                          size_t err_cap);
void ctui_wm_moz_pass_logins_free(CTUI_WM_PASS_LOGIN *login, int count);
int ctui_wm_moz_pass_unlock(const char *password, char *err, size_t err_cap);
char *ctui_wm_moz_pass_secret(const char *id, char *err, size_t err_cap);
void ctui_wm_moz_pass_close(void);

/* how `login` fits a form on a page at origin posting to action (an
 * origin; NULL: not checked): 2 its own site's, 1 an http login on the
 * same host's https page (Firefox's scheme upgrade, never the other
 * way), 0 not at all (another site or port, the action's origin not the
 * saved one's, an HTTP auth login). Origins compare without case and
 * default ports; a saved action that isn't an origin ("",
 * "javascript:") takes any. */
int ctui_wm_moz_pass_match(const CTUI_WM_MOZ_LOGIN *login, const char *origin,
                           const char *action);

#endif
