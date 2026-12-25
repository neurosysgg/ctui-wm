#ifndef CTUI_WM_MAIL_SEND_H
#define CTUI_WM_MAIL_SEND_H

#include "accounts.h"
#include "compose.h"
#include "oauth.h"

#include <stddef.h>

/* One mail sent through its account's outgoing server: with OAuth2 an
 * access token fetched for it first, then connected, logged in, MAIL /
 * RCPT / DATA, QUIT. Blocking (ctui-mail's compose screen runs it on a
 * thread of its own). */
typedef struct {
  /* set by the caller */
  const CTUI_WM_MAIL_ACCOUNT *a;
  const char *secret, *scope;      /* the outgoing server's, as the vault has
                                    * them (a password, or a refresh token and
                                    * the scope it was saved with) */
  const CTUI_WM_MAIL_OAUTH *oauth; /* NULL: by the server's host */
  int timeout_ms;                  /* 0: 30 s */
  const CTUI_WM_MAIL_BUILT *b;
  /* what came of it */
  int ok;
  char err[512];
  char reply[256]; /* the server's last words ("2.0.0 Ok: queued as 7") */
  long ms;
} CTUI_WM_MAIL_SEND;

void ctui_wm_mail_send(CTUI_WM_MAIL_SEND *mail_send);

#endif
