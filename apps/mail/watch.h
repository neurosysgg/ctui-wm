#ifndef CTUI_WM_MAIL_WATCH_H
#define CTUI_WM_MAIL_WATCH_H

#include "check.h"
#include "imapc.h"

/* One account's INBOX watched (`ctui-mail watch`, PLAN.md "ctui-mail" a3):
 * a thread of its own logs in, reads the unseen UIDs, then IDLEs (a poll
 * every poll_ms where the server can't), re-IDLEs every idle_ms (RFC 2177:
 * servers drop at 29 min) and looks again after every change. New mail =
 * an unseen UID above every UID seen before -- nothing at the first
 * look, but mail that came while it was reconnecting counts. Errors
 * reconnect after a backoff doubling up to backoff_max_ms (reset by a
 * session that lasted a minute). The UI pokes it through a pipe: quit,
 * check now, reconnect now (after a resume). */

enum {
  CTUI_WM_MAIL_WATCH_COUNTS,  /* logged in, looked: unseen, messages */
  CTUI_WM_MAIL_WATCH_NEW,     /* new mail: mail[0..n_mail), `fresh` in all */
  CTUI_WM_MAIL_WATCH_ERROR,   /* err; the next try in retry_ms */
  CTUI_WM_MAIL_WATCH_STOPPED, /* the thread is done */
};

#define CTUI_WM_MAIL_WATCH_SHOWN 5 /* envelopes a NEW event carries */

typedef struct {
  int kind;
  int account; /* the watch's index */
  long long unseen, messages;
  int idle; /* COUNTS: the server pushes (IDLE); 0 = polled */
  int fresh, n_mail;
  CTUI_WM_IMAPC_ENVELOPE mail[CTUI_WM_MAIL_WATCH_SHOWN]; /* newest first */
  char err[512];
  int retry_ms;
} CTUI_WM_MAIL_WATCH_EVENT;

/* called on the watch's thread: copy what's kept */
typedef void (*CTUI_WM_MAIL_WATCH_FN)(const CTUI_WM_MAIL_WATCH_EVENT *e,
                                      void *ud);

typedef struct {
  /* set by the caller before init */
  const CTUI_WM_MAIL_ACCOUNT *a;
  int index;
  const char *secret, *scope;      /* as ctui_wm_mail_login() takes them */
  const CTUI_WM_MAIL_OAUTH *oauth; /* NULL: by host */
  int timeout_ms, idle_ms, poll_ms, backoff_ms, backoff_max_ms; /* 0: the
                                                                   default */
  CTUI_WM_MAIL_WATCH_FN report;
  void *ud;
  /* its own */
  int wake[2];
} CTUI_WM_MAIL_WATCH;

/* the poke pipe made, defaults filled: 0, or -1 */
int ctui_wm_mail_watch_init(CTUI_WM_MAIL_WATCH *w);
/* 'q' quit, 'c' check now, 'r' reconnect now */
void ctui_wm_mail_watch_poke(CTUI_WM_MAIL_WATCH *w, char what);
/* the thread's body (arg: the watch); returns after 'q' */
void *ctui_wm_mail_watch_run(void *arg);
/* the pipe closed (after the thread is joined) */
void ctui_wm_mail_watch_free(CTUI_WM_MAIL_WATCH *w);

#endif
