#ifndef CTUI_WM_MAIL_IMAPC_H
#define CTUI_WM_MAIL_IMAPC_H

#include "accounts.h"
#include "folders.h"
#include "imap.h"
#include "msg.h"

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
  char idle_tag[16]; /* while idling: IDLE's tag */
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

/* EXAMINE (read-only: nothing is marked seen) of a mailbox: 0 with its
 * message count, UIDNEXT and UIDVALIDITY in st (unseen -1), or -1 */
int ctui_wm_imapc_examine(CTUI_WM_IMAPC *s, const char *mailbox,
                          CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap);

/* UID SEARCH with criteria ("UNSEEN"): 0 with the UIDs ascending in
 * *uids (malloc'd, NULL if none) and their count in *n, or -1 */
int ctui_wm_imapc_search(CTUI_WM_IMAPC *s, const char *criteria,
                         unsigned **uids, int *n, char *err, size_t err_cap);

typedef struct {
  unsigned uid;
  char from[256];    /* the sender's name, else its address; UTF-8 */
  char subject[512]; /* UTF-8, encoded words decoded */
} CTUI_WM_IMAPC_ENVELOPE;
/* the envelopes of n UIDs (UID FETCH ... ENVELOPE) into out (room for
 * n), in the server's order: 0 with how many came in *got, or -1 */
int ctui_wm_imapc_envelopes(CTUI_WM_IMAPC *s, const unsigned *uids, int n,
                            CTUI_WM_IMAPC_ENVELOPE *out, int *got, char *err,
                            size_t err_cap);

/* --- the reader's --- */

/* the account's folders (LIST "" "*", with RETURN (SPECIAL-USE) where the
 * server has it) in the reader's order (folders.h), malloc'd into *out:
 * 0, or -1 */
int ctui_wm_imapc_list(CTUI_WM_IMAPC *s, CTUI_WM_MAIL_FOLDER **out, int *n,
                       char *err, size_t err_cap);

/* SELECT (read-write) of a mailbox: 0 with its message count, UIDNEXT and
 * UIDVALIDITY in st (unseen -1), or -1 */
int ctui_wm_imapc_select(CTUI_WM_IMAPC *s, const char *mailbox,
                         CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap);

/* the list lines of messages from..to (sequence numbers, from <= to):
 * FETCH ... (UID FLAGS ENVELOPE INTERNALDATE RFC822.SIZE), each handed to
 * fn as it comes. 0, or -1 */
typedef void (*CTUI_WM_IMAPC_SUMMARY_FN)(const CTUI_WM_MAIL_SUMMARY *m,
                                         void *ud);
int ctui_wm_imapc_summaries(CTUI_WM_IMAPC *s, unsigned from, unsigned to,
                            CTUI_WM_IMAPC_SUMMARY_FN fn, void *ud, char *err,
                            size_t err_cap);

/* a message's headers and parts (UID FETCH uid (UID ENVELOPE INTERNALDATE
 * BODYSTRUCTURE)) into h: 0, or -1 (gone: "no such message") */
int ctui_wm_imapc_head(CTUI_WM_IMAPC *s, unsigned uid, CTUI_WM_MAIL_HEAD *h,
                       char *err, size_t err_cap);

/* n sections of a message (BODY.PEEK[sec], so nothing is marked seen; at
 * most max bytes of each, 0 = all) as sent (still encoded) into out[0..n):
 * 0, or -1. A section the server didn't send stays empty. */
int ctui_wm_imapc_sections(CTUI_WM_IMAPC *s, unsigned uid,
                           const char *const *secs, int n, long long max,
                           CTUI_WM_BUF *out, char *err, size_t err_cap);

/* flags (\Seen, as the server takes them) added (add 1) or taken off a message:
 * UID STORE uid +FLAGS.SILENT (...). 0, or -1 */
int ctui_wm_imapc_store(CTUI_WM_IMAPC *s, unsigned uid, int add,
                        const char *flags, char *err, size_t err_cap);

/* IDLE (RFC 2177) on the selected mailbox: begin sends it and waits for
 * the server's "+"; wait blocks until the server says something about the
 * mailbox (1: EXISTS, EXPUNGE, FETCH, ... -- already handed to the
 * callback; its keepalive "* OK" doesn't count), wake_fd (-1: none) turns
 * readable (2), or until (a ctui_wm_net_now() time) passes (0); -1 with
 * why in err (the connection dropped, a BYE). done sends DONE and reads
 * up to IDLE's tagged answer (the rest of what came, to the callback). */
int ctui_wm_imapc_idle_begin(CTUI_WM_IMAPC *s, char *err, size_t err_cap);
int ctui_wm_imapc_idle_wait(CTUI_WM_IMAPC *s, int wake_fd, long until,
                            char *err, size_t err_cap);
int ctui_wm_imapc_idle_done(CTUI_WM_IMAPC *s, char *err, size_t err_cap);

/* LOGOUT (briefly waited for), then closed; s zeroed */
void ctui_wm_imapc_close(CTUI_WM_IMAPC *s);

/* the next whole response (literals inline) into s->in: 0, or -1 with why
 * in err */
int ctui_wm_imapc_read(CTUI_WM_IMAPC *s, char *err, size_t err_cap);

#endif
