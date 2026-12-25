#ifndef CTUI_WM_MAIL_ACCOUNTS_H
#define CTUI_WM_MAIL_ACCOUNTS_H

#include "prefs.h"

/* Thunderbird's mail accounts, from its prefs (HISTORY.md session 91 has
 * the keys): mail.accountmanager.accounts in order, each account's
 * incoming server (mail.server.X) and its first identity's address, name
 * and outgoing server (mail.smtpserver.X, else mail.smtp.defaultserver).
 * Local Folders (type "none") is left out. */

typedef enum {
  CTUI_WM_MAIL_TLS_NONE,
  CTUI_WM_MAIL_TLS_STARTTLS,
  CTUI_WM_MAIL_TLS_ON, /* from the first byte (993, 465) */
} CTUI_WM_MAIL_TLS;

typedef enum {
  CTUI_WM_MAIL_AUTH_PASSWORD, /* Thunderbird's authMethod 2, 3 (the default)
                               * and 4 (CRAM-MD5: a password too) */
  CTUI_WM_MAIL_AUTH_OAUTH2,   /* 10 */
  CTUI_WM_MAIL_AUTH_NONE,     /* 1 */
  CTUI_WM_MAIL_AUTH_OTHER,    /* GSSAPI, NTLM, a client certificate */
} CTUI_WM_MAIL_AUTH;

typedef struct {
  char type[16]; /* "imap", "pop3", "smtp"; "" = none set */
  char host[256];
  int port;
  CTUI_WM_MAIL_TLS tls;
  CTUI_WM_MAIL_AUTH auth;
  int method; /* Thunderbird's authMethod as it was */
  char user[320];
} CTUI_WM_MAIL_SERVER;

typedef struct {
  char id[64];    /* "account1" */
  char name[256]; /* what Thunderbird shows for it */
  char email[320];
  char full_name[256];
  CTUI_WM_MAIL_SERVER in;   /* imap (pop3 is listed, not supported) */
  CTUI_WM_MAIL_SERVER smtp; /* type "" when it has none */
  int fcc;                  /* a sent mail's copy kept (the identity's
                             * "fcc", true unless set false) */
  char fcc_folder[512];     /* where: the mailbox from its fcc_folder URI
                             * ("imap://u@host/Sent" -> "Sent"); "" = the
                             * account's \Sent folder */
} CTUI_WM_MAIL_ACCOUNT;

/* p's accounts, malloc'd into *out, count in *count: 0, or -1 out of memory */
int ctui_wm_mail_accounts(const CTUI_WM_PREFS *prefs,
                          CTUI_WM_MAIL_ACCOUNT **out, int *count);

const char *ctui_wm_mail_tls_name(CTUI_WM_MAIL_TLS mail_tls);
const char *ctui_wm_mail_auth_name(CTUI_WM_MAIL_AUTH mail_auth);

#endif
