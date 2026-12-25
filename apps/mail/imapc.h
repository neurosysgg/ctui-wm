#ifndef CTUI_WM_MAIL_IMAPC_H
#define CTUI_WM_MAIL_IMAPC_H

#include "accounts.h"
#include "folders.h"
#include "imap.h"
#include "msg.h"
#include "query.h"

#include "conn.h" /* plugins/net's */

#include "json/buf.h"

#include <stddef.h>

/* An IMAP session over plugins/net's connection: blocking, every
 * exchange under its own deadline (the caller runs it on a thread of its
 * own). Commands are tagged a1, a2, ...; untagged responses that come
 * with one go to the session's callback. Nothing secret is logged (only
 * command names). */

typedef struct CTUI_WM_IMAPC CTUI_WM_IMAPC;
typedef void (*CTUI_WM_IMAPC_UNTAGGED)(CTUI_WM_IMAPC *imap,
                                       const CTUI_WM_IMAP_RESP *resp,
                                       void *userdata);

struct CTUI_WM_IMAPC {
  CSERVE_CONN *conn;
  char host[256];
  unsigned tag;
  int timeout_ms;
  char caps[2048]; /* " CAP1 CAP2 ", upper-cased (has() looks in it) */
  CTUI_BUF in;     /* the response being read */
  CTUI_WM_IMAPC_UNTAGGED untagged;
  void *ud;
  char idle_tag[16]; /* while idling: IDLE's tag */
  int qresync;       /* ENABLE QRESYNC went through */
  /* the last COPYUID a response carried (RFC 4315): the destination's
   * UIDVALIDITY (-1 none), the source's and the copies' UIDs as sets */
  long long copy_validity;
  CTUI_BUF copy_src, copy_dst;
};

/* connected to host:port (TLS from the start, or after STARTTLS), its
 * greeting read, its capabilities known: 0, or -1 with why in err */
int ctui_wm_imapc_open(CTUI_WM_IMAPC *imap, const char *host, int port,
                       CTUI_WM_MAIL_TLS tls, int timeout_ms, char *err,
                       size_t err_cap);
/* whether the server said it can cap ("IDLE", "AUTH=XOAUTH2") */
int ctui_wm_imapc_has(const CTUI_WM_IMAPC *imap, const char *cap);
/* logged in: OAuth2 with an access token (XOAUTH2), a password with
 * AUTHENTICATE PLAIN, else LOGIN. 0, or -1 with why in err (the server's
 * words) */
int ctui_wm_imapc_login(CTUI_WM_IMAPC *imap, CTUI_WM_MAIL_AUTH auth,
                        const char *user, const char *secret, char *err,
                        size_t err_cap);
/* a command (printf-style, without the tag; quote strings with
 * imap.h's quote), its responses read up to its tagged one: 0 for OK, -1
 * with why in err */
int ctui_wm_imapc_cmd(CTUI_WM_IMAPC *imap, char *err, size_t err_cap,
                      const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

typedef struct {
  long long messages, unseen, uidnext, uidvalidity; /* -1: not sent */
  long long modseq; /* HIGHESTMODSEQ (RFC 7162): -1 not sent, 0 NOMODSEQ */
} CTUI_WM_IMAPC_STATUS;
/* STATUS of a mailbox: 0, or -1 with why in err */
int ctui_wm_imapc_status(CTUI_WM_IMAPC *imap, const char *mailbox,
                         CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap);

/* EXAMINE (read-only: nothing is marked seen) of a mailbox: 0 with its
 * message count, UIDNEXT and UIDVALIDITY in st (unseen -1), or -1 */
int ctui_wm_imapc_examine(CTUI_WM_IMAPC *imap, const char *mailbox,
                          CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap);

/* UID SEARCH with criteria ("UNSEEN"; RETURN (ALL) where the server has
 * ESEARCH, the answer then a set): 0 with the UIDs ascending in *uids
 * (malloc'd, NULL if none) and their count in *count, or -1 */
int ctui_wm_imapc_search(CTUI_WM_IMAPC *imap, const char *criteria,
                         unsigned **uids, int *count, char *err,
                         size_t err_cap);

/* UID SEARCH of a query (query.h: its strings quoted, or as literals
 * with CHARSET UTF-8 where they're 8-bit), else as search() */
int ctui_wm_imapc_search_q(CTUI_WM_IMAPC *imap, const CTUI_WM_QUERY *query,
                           unsigned **uids, int *count, char *err,
                           size_t err_cap);

typedef struct {
  unsigned uid;
  char from[256];    /* the sender's name, else its address; UTF-8 */
  char subject[512]; /* UTF-8, encoded words decoded */
} CTUI_WM_IMAPC_ENVELOPE;
/* the envelopes of `count` UIDs (UID FETCH ... ENVELOPE) into out (room for
 * `count`), in the server's order: 0 with how many came in *got, or -1 */
int ctui_wm_imapc_envelopes(CTUI_WM_IMAPC *imap, const unsigned *uids,
                            int count, CTUI_WM_IMAPC_ENVELOPE *out, int *got,
                            char *err, size_t err_cap);

/* --- the reader's --- */

/* the account's folders (LIST "" "*", with RETURN (SPECIAL-USE) where the
 * server has it) in the reader's order (folders.h), malloc'd into *out:
 * 0, or -1 */
int ctui_wm_imapc_list(CTUI_WM_IMAPC *imap, CTUI_WM_MAIL_FOLDER **out,
                       int *count, char *err, size_t err_cap);

/* SELECT (read-write) of a mailbox: 0 with its message count, UIDNEXT and
 * UIDVALIDITY in st (unseen -1), or -1 */
int ctui_wm_imapc_select(CTUI_WM_IMAPC *imap, const char *mailbox,
                         CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap);

/* the most UIDs a server's set or SEARCH may name (a folder's worth) */
#define CTUI_WM_IMAPC_MAX_UIDS (4 << 20)

/* ENABLE QRESYNC (RFC 7162; CONDSTORE with it) where the server has it:
 * imap->qresync set on success. 0 (also when it hasn't), or -1 */
int ctui_wm_imapc_enable_qresync(CTUI_WM_IMAPC *imap, char *err,
                                 size_t err_cap);

/* what a resync learns, handed over as it comes */
typedef struct {
  /* a FETCH with a UID and FLAGS */
  void (*flags)(unsigned uid, unsigned flags, void *userdata);
  /* VANISHED (EARLIER): uids[0..n) ascending, gone since then */
  void (*vanished)(const unsigned *uids, int count, void *userdata);
  void *ud;
} CTUI_WM_IMAPC_SYNC;

/* SELECT, asking what changed since modseq where the server can: with
 * QRESYNC enabled and validity the mailbox's (both > 0), SELECT ...
 * (QRESYNC (validity modseq)) -- the expunged UIDs and changed flags come
 * during it, to `callbacks`; else (CONDSTORE) where it has CONDSTORE, so st's
 * modseq comes; else a plain SELECT. `callbacks` may be NULL. 0, or -1 */
int ctui_wm_imapc_select_since(CTUI_WM_IMAPC *imap, const char *mailbox,
                               long long validity, long long modseq,
                               CTUI_WM_IMAPC_STATUS *st,
                               const CTUI_WM_IMAPC_SYNC *callbacks, char *err,
                               size_t err_cap);

/* the flags of the messages in set (UIDs; "1:*" all), each to callbacks->flags:
 * UID FETCH set (UID FLAGS), with (CHANGEDSINCE since) when since > 0
 * (CONDSTORE: only those changed after it). 0, or -1 */
int ctui_wm_imapc_flags(CTUI_WM_IMAPC *imap, const char *set, long long since,
                        const CTUI_WM_IMAPC_SYNC *callbacks, char *err,
                        size_t err_cap);

/* the list lines of the messages in set (UIDs, "4:9,12"): UID FETCH ...
 * (UID FLAGS ENVELOPE INTERNALDATE RFC822.SIZE), each handed to fn as it
 * comes. 0, or -1 */
typedef void (*CTUI_WM_IMAPC_SUMMARY_FN)(const CTUI_WM_MAIL_SUMMARY *summary,
                                         void *userdata);
int ctui_wm_imapc_summaries(CTUI_WM_IMAPC *imap, const char *set,
                            CTUI_WM_IMAPC_SUMMARY_FN fn, void *ctx, char *err,
                            size_t err_cap);

/* a message's headers and parts (UID FETCH uid (UID ENVELOPE INTERNALDATE
 * BODYSTRUCTURE)) into h: 0, or -1 (gone: "no such message") */
int ctui_wm_imapc_head(CTUI_WM_IMAPC *imap, unsigned uid, CTUI_WM_MAIL_HEAD *h,
                       char *err, size_t err_cap);

/* `count` sections of a message (BODY.PEEK[sec], so nothing is marked seen; at
 * most max bytes of each, 0 = all) as sent (still encoded) into out[0..count):
 * 0, or -1. A section the server didn't send stays empty. */
int ctui_wm_imapc_sections(CTUI_WM_IMAPC *imap, unsigned uid,
                           const char *const *secs, int count, long long max,
                           CTUI_BUF *out, char *err, size_t err_cap);

/* flags (\Seen, as the server takes them) added (add 1) or taken off a message:
 * UID STORE uid +FLAGS.SILENT (...). 0, or -1 */
int ctui_wm_imapc_store(CTUI_WM_IMAPC *imap, unsigned uid, int add,
                        const char *flags, char *err, size_t err_cap);

/* the same for the messages in set (UIDs): 0, or -1 */
int ctui_wm_imapc_store_set(CTUI_WM_IMAPC *imap, const char *set, int add,
                            const char *flags, char *err, size_t err_cap);

/* where moved messages went (COPYUID): the destination's UIDVALIDITY and
 * the new UID of each source UID (both ascending by source); n 0 when the
 * server didn't say (no UIDPLUS) */
typedef struct {
  long long validity;
  unsigned *src, *dst; /* malloc'd */
  int n;
} CTUI_WM_IMAPC_COPYUID;
void ctui_wm_imapc_copyuid_free(CTUI_WM_IMAPC_COPYUID *copyuid);

/* the messages in set (UIDs) of the selected mailbox moved to dest: UID
 * MOVE (RFC 6851), else UID COPY + \Deleted + UID EXPUNGE (UIDPLUS), else
 * a plain EXPUNGE (which takes every \Deleted message along). 0 with `copyuid`
 * filled (`copyuid` may be NULL), or -1 */
int ctui_wm_imapc_move(CTUI_WM_IMAPC *imap, const char *set, const char *dest,
                       CTUI_WM_IMAPC_COPYUID *copyuid, char *err,
                       size_t err_cap);

/* the messages in set removed for good: \Deleted, then UID EXPUNGE set
 * (UIDPLUS), else EXPUNGE. 0, or -1 */
int ctui_wm_imapc_expunge(CTUI_WM_IMAPC *imap, const char *set, char *err,
                          size_t err_cap);

/* msg (`text_len` bytes, NUL-terminated, no NUL in it) kept in mailbox with
 * flags ("\\Seen"): APPEND with a literal. 0, or -1 */
int ctui_wm_imapc_append(CTUI_WM_IMAPC *imap, const char *mailbox,
                         const char *flags, const char *msg, size_t text_len,
                         char *err, size_t err_cap);

/* IDLE (RFC 2177) on the selected mailbox: begin sends it and waits for
 * the server's "+"; wait blocks until the server says something about the
 * mailbox (1: EXISTS, EXPUNGE, FETCH, ... -- already handed to the
 * callback; its keepalive "* OK" doesn't count), wake_fd (-1: none) turns
 * readable (2), or until (a cserve_net_now() time) passes (0); -1 with
 * why in err (the connection dropped, a BYE). done sends DONE and reads
 * up to IDLE's tagged answer (the rest of what came, to the callback). */
int ctui_wm_imapc_idle_begin(CTUI_WM_IMAPC *imap, char *err, size_t err_cap);
int ctui_wm_imapc_idle_wait(CTUI_WM_IMAPC *imap, int wake_fd, long until,
                            char *err, size_t err_cap);
int ctui_wm_imapc_idle_done(CTUI_WM_IMAPC *imap, char *err, size_t err_cap);

/* LOGOUT (briefly waited for), then closed; `imap` zeroed */
void ctui_wm_imapc_close(CTUI_WM_IMAPC *imap);

/* the next whole response (literals inline) into imap->in: 0, or -1 with why
 * in err */
int ctui_wm_imapc_read(CTUI_WM_IMAPC *imap, char *err, size_t err_cap);

#endif
