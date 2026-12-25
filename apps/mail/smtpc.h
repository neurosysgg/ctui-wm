#ifndef CTUI_WM_MAIL_SMTPC_H
#define CTUI_WM_MAIL_SMTPC_H

#include "accounts.h"
#include "smtp.h"

#include "conn.h" /* plugins/net's */

#include <stddef.h>

/* An SMTP session over plugins/net's connection (RFC 5321, submission
 * RFC 6409): blocking, each exchange under its own deadline (the caller
 * runs it on a thread of its own), like imapc.h. Nothing secret is
 * logged. */

typedef struct {
  CSERVE_CONN *conn;
  char host[256];
  int timeout_ms;
  CTUI_WM_SMTP_CAPS caps;
  CTUI_WM_SMTP_REPLY last; /* the last reply read */
} CTUI_WM_SMTPC;

/* connected to host:port (TLS from the start, or after STARTTLS), greeted,
 * EHLO'd as helo (after TLS again): 0, or -1 with why in err */
int ctui_wm_smtpc_open(CTUI_WM_SMTPC *smtp, const char *host, int port,
                       CTUI_WM_MAIL_TLS tls, const char *helo, int timeout_ms,
                       char *err, size_t err_cap);
/* logged in: OAuth2 with an access token (XOAUTH2), a password with AUTH
 * PLAIN, else LOGIN; none: nothing. 0, or -1 with why in err (the
 * server's words) */
int ctui_wm_smtpc_login(CTUI_WM_SMTPC *smtp, CTUI_WM_MAIL_AUTH auth,
                        const char *user, const char *secret, char *err,
                        size_t err_cap);
/* msg (`text_len` bytes, as compose.h makes it) sent from from to
 * rcpts[0..nrcpt): MAIL (SIZE, SMTPUTF8 and BODY=8BITMIME where wanted and
 * offered), each RCPT, DATA. A recipient refused stops it before DATA (RSET):
 * -1 with the refused ones and why in err, as with any other failure. 0 once
 * the server took it (its words in smtp->last). */
int ctui_wm_smtpc_send(CTUI_WM_SMTPC *smtp, const char *from,
                       const char *const *rcpts, int nrcpt, const char *msg,
                       size_t text_len, char *err, size_t err_cap);
/* QUIT (briefly waited for), then closed; `smtp` zeroed */
void ctui_wm_smtpc_close(CTUI_WM_SMTPC *smtp);

#endif
