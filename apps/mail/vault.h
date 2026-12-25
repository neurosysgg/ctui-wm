#ifndef CTUI_WM_MAIL_VAULT_H
#define CTUI_WM_MAIL_VAULT_H

#include "accounts.h"

#include "base/plugin.h"
#include "logins.h" /* plugins/moz's */

#include <stddef.h>

/* The accounts' secrets, borrowed from Thunderbird's profile (read-only;
 * PLAN.md "ctui-mail"): its logins.json read, the user names decrypted to
 * tell logins apart, a password or refresh token decrypted only when
 * asked for. The key database through the `moz` plugin's ops (the tests
 * pass plugins/moz's functions directly). */
typedef struct {
  const CTUI_WM_MOZ_OPS *ops;
  char profile[4096];
  CTUI_WM_MOZ_LOGIN *logins;
  char **users; /* decrypted; NULL where it didn't */
  int n;
} CTUI_WM_MAIL_VAULT;

/* Thunderbird's profile (~/.thunderbird, else the flatpak's) into out: 0,
 * or -1 with why in err */
int ctui_wm_mail_thunderbird(char *out, size_t cap, char *err, size_t err_cap);

/* the profile's key database opened, its logins read: 0; 1 when a primary
 * password is needed (password NULL; ask for it, call again); -1 with why
 * in err (a wrong password included) */
int ctui_wm_mail_vault_open(CTUI_WM_MAIL_VAULT *vault,
                            const CTUI_WM_MOZ_OPS *ops, const char *profile,
                            const char *password, char *err, size_t err_cap);
void ctui_wm_mail_vault_close(CTUI_WM_MAIL_VAULT *vault);

/* the login holding server s's secret: its password under "TYPE://HOST",
 * or with OAuth2 the refresh token under "oauth://ISSUER" granted s's
 * scope; the user s's. Its index, or -1 */
int ctui_wm_mail_vault_find(const CTUI_WM_MAIL_VAULT *vault,
                            const CTUI_WM_MAIL_SERVER *server);

/* login i's secret: a new string (explicit_bzero() it before free()), or
 * NULL with why in err */
char *ctui_wm_mail_vault_secret(const CTUI_WM_MAIL_VAULT *vault, int i,
                                char *err, size_t err_cap);

#endif
