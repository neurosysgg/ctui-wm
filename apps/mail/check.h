#ifndef CTUI_WM_MAIL_CHECK_H
#define CTUI_WM_MAIL_CHECK_H

#include "accounts.h"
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

/* a's incoming server with secret (its password, or with OAuth2 the
 * refresh token saved with scope, refreshed through o: NULL looks it up
 * by host) into out */
void ctui_wm_mail_check(const CTUI_WM_MAIL_ACCOUNT *a, const char *secret,
                        const char *scope, const CTUI_WM_MAIL_OAUTH *o,
                        int timeout_ms, CTUI_WM_MAIL_CHECK *out);

#endif
