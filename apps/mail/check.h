#ifndef CTUI_WM_MAIL_CHECK_H
#define CTUI_WM_MAIL_CHECK_H

#include "accounts.h"
#include "imapc.h"
#include "oauth.h"

/* One account's INBOX looked at once (`ctui-mail check`, and what the
 * watcher does at start): logged in -- an OAuth2 refresh token turned into
 * an access token first -- then STATUS INBOX. Blocking: `check` runs one
 * thread per account. */
typedef struct {
  int ok;
  char err[512];
  long long messages, unseen; /* -1: not known */
  int refreshed;              /* OAuth2: an access token was fetched */
  int rotated;                /* ... and a new refresh token came (not kept) */
  long ms;                    /* how long it all took */
} CTUI_WM_MAIL_CHECK;

/* an OAuth2 access token kept between logins (the watcher reconnects
 * with it until it's near its end) */
typedef struct {
  char *access; /* NULL: none yet */
  long until;   /* cserve_net_now() time it runs out */
} CTUI_WM_MAIL_TOKEN;
void ctui_wm_mail_token_clear(CTUI_WM_MAIL_TOKEN *token);

/* a's incoming server, logged into with secret (as below) into `imapc`: with
 * OAuth2, tok's access token while it has 5 minutes left, else a new one
 * (*refreshed, *rotated say so; either may be NULL). 0, or -1 with why in
 * err */
int ctui_wm_mail_login(const CTUI_WM_MAIL_ACCOUNT *account, const char *secret,
                       const char *scope, const CTUI_WM_MAIL_OAUTH *oauth,
                       int timeout_ms, CTUI_WM_MAIL_TOKEN *tok,
                       CTUI_WM_IMAPC *imapc, int *refreshed, int *rotated,
                       char *err, size_t err_cap);

/* a's incoming server with secret (its password, or with OAuth2 the
 * refresh token saved with scope, refreshed through `oauth`: NULL looks it up
 * by host) into out */
void ctui_wm_mail_check(const CTUI_WM_MAIL_ACCOUNT *account, const char *secret,
                        const char *scope, const CTUI_WM_MAIL_OAUTH *oauth,
                        int timeout_ms, CTUI_WM_MAIL_CHECK *out);

#endif
