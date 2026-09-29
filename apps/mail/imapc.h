#ifndef CTUI_WM_MAIL_IMAPC_H
#define CTUI_WM_MAIL_IMAPC_H

#include "accounts.h"
#include "imap.h"

#include "conn.h" /* plugins/net's */

#include "base/json.h"

#include <stddef.h>

/* An IMAP session over plugins/net's connection: blocking, every
 * exchange under its own deadline (the caller runs it on a thread of its
 * own). Commands are tagged a1, a2, ...; untagged responses that come
 * with one go to the session's callback. Nothing secret is logged (only
 * command names). */

typedef struct CTUI_WM_IMAPC CTUI_WM_IMAPC;
typedef void (*CTUI_WM_IMAPC_UNTAGGED)(CTUI_WM_IMAPC *s,
                                       const CTUI_WM_IMAP_RESP *r, void *ud);

struct CTUI_WM_IMAPC {
  CTUI_WM_CONN *conn;
  char host[256];
  unsigned tag;
  int timeout_ms;
  char caps[2048]; /* " CAP1 CAP2 ", upper-cased (has() looks in it) */
  CTUI_WM_BUF in;  /* the response being read */
  CTUI_WM_IMAPC_UNTAGGED untagged;
  void *ud;
};

/* connected to host:port (TLS from the start, or after STARTTLS), its
 * greeting read, its capabilities known: 0, or -1 with why in err */
int ctui_wm_imapc_open(CTUI_WM_IMAPC *s, const char *host, int port,
                       CTUI_WM_MAIL_TLS tls, int timeout_ms, char *err,
                       size_t err_cap);
/* whether the server said it can cap ("IDLE", "AUTH=XOAUTH2") */
int ctui_wm_imapc_has(const CTUI_WM_IMAPC *s, const char *cap);
/* logged in: OAuth2 with an access token (XOAUTH2), a password with
 * AUTHENTICATE PLAIN, else LOGIN. 0, or -1 with why in err (the server's
 * words) */
int ctui_wm_imapc_login(CTUI_WM_IMAPC *s, CTUI_WM_MAIL_AUTH auth,
                        const char *user, const char *secret, char *err,
                        size_t err_cap);
/* a command (printf-style, without the tag; quote strings with
 * imap.h's quote), its responses read up to its tagged one: 0 for OK, -1
 * with why in err */
int ctui_wm_imapc_cmd(CTUI_WM_IMAPC *s, char *err, size_t err_cap,
                      const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

typedef struct {
  long long messages, unseen, uidnext, uidvalidity; /* -1: not sent */
} CTUI_WM_IMAPC_STATUS;
/* STATUS of a mailbox: 0, or -1 with why in err */
int ctui_wm_imapc_status(CTUI_WM_IMAPC *s, const char *mailbox,
                         CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap);

/* LOGOUT (briefly waited for), then closed; s zeroed */
void ctui_wm_imapc_close(CTUI_WM_IMAPC *s);

/* the next whole response (literals inline) into s->in: 0, or -1 with why
 * in err */
int ctui_wm_imapc_read(CTUI_WM_IMAPC *s, char *err, size_t err_cap);

#endif
