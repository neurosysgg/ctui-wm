#ifndef CTUI_WM_MAIL_UI_LOAD_H
#define CTUI_WM_MAIL_UI_LOAD_H

#include "accounts.h"
#include "vault.h"

#include <stddef.h>

/* What every ctui-mail command starts from: Thunderbird's profile, its
 * accounts, its logins opened (NSS: this thread only). */

typedef struct {
  char profile[4096];
  CTUI_WM_MAIL_ACCOUNT *acc;
  int n;
  CTUI_WM_MAIL_VAULT v;
  int have_vault;
} CTUI_WM_MAIL_UI;

/* the profile (profile_arg, else Thunderbird's default) read, its logins
 * opened -- a primary password asked for on the terminal, if there is one
 * (without a terminal: none, so no vault): 0 (have_vault says whether the
 * secrets can be read), or -1 (said on stderr) */
int ctui_wm_mail_ui_load(CTUI_WM_MAIL_UI *ui, const char *profile_arg);
void ctui_wm_mail_ui_unload(CTUI_WM_MAIL_UI *ui);
/* the logins closed and NSS unloaded (the accounts stay): once every
 * secret needed is read */
void ctui_wm_mail_ui_close_vault(CTUI_WM_MAIL_UI *ui);

/* a's incoming server's secret decrypted (a new string: explicit_bzero()
 * it), with the realm it was saved under (an OAuth2 token's scope) into
 * scope; or NULL with why in err */
char *ctui_wm_mail_ui_secret(const CTUI_WM_MAIL_UI *ui,
                             const CTUI_WM_MAIL_ACCOUNT *account, char *scope,
                             size_t scope_cap, char *err, size_t err_cap);
/* the same for any of its servers (the outgoing one: sending) */
char *ctui_wm_mail_ui_server_secret(const CTUI_WM_MAIL_UI *ui,
                                    const CTUI_WM_MAIL_SERVER *server,
                                    char *scope, size_t scope_cap, char *err,
                                    size_t err_cap);

#endif
