#ifndef CTUI_WM_MOZ_LOGINS_H
#define CTUI_WM_MOZ_LOGINS_H

#include <stddef.h>

/* A Mozilla profile's logins.json: where each saved login is for, its
 * user name and password still encrypted (the `moz` plugin's decrypt(),
 * base/plugin.h). What's where (Thunderbird, HISTORY.md session 91): a
 * mail server's password under "imap://HOST" / "smtp://HOST" (realm the
 * same), an OAuth2 refresh token under "oauth://ISSUER" with the scopes
 * it was granted as the realm; the user name tells same-host accounts
 * apart. */
typedef struct {
  char *origin;   /* "hostname" */
  char *realm;    /* "httpRealm", else "formSubmitURL", else "" */
  char *enc_user; /* base64 */
  char *enc_pass;
  /* a browser's (the `pass` slot's): the form's action ("formSubmitURL",
   * an origin; NULL for an HTTP auth login, which has httpRealm instead),
   * the form's fields' names when it was saved ("" unknown), the login's
   * own id ("guid", else "id"'s number, else ""), when it was last used
   * (Unix ms, 0 never) */
  char *action;
  char *user_field, *pass_field;
  char *guid;
  long long used;
} CTUI_WM_MOZ_LOGIN;

/* logins.json's text into *out (count in *total; entries without an origin
 * or their encrypted fields left out): 0, or -1 with why in err */
int ctui_wm_moz_logins_parse(const char *json, CTUI_WM_MOZ_LOGIN **out,
                             int *total, char *err, size_t err_cap);
void ctui_wm_moz_logins_free(CTUI_WM_MOZ_LOGIN *login, int count);

/* whether realm, a space-separated scope list, holds scope */
int ctui_wm_moz_realm_has(const char *realm, const char *scope);

#endif
