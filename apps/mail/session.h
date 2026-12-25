#ifndef CTUI_WM_MAIL_SESSION_H
#define CTUI_WM_MAIL_SESSION_H

#include "check.h"
#include "folders.h"
#include "imapc.h"
#include "msg.h"

#include <pthread.h>

/* One account's connection for the reader (PLAN.md "ctui-mail", b1): a
 * thread of its own takes the reader's requests in order -- the folders
 * (then each one's counts, while nothing else is asked), a folder opened,
 * a stretch of its list, a message's structure, its sections, a flag
 * changed -- and answers each with an event. Logged in on the first
 * request; a connection that broke is made again and the request tried
 * once more. A request naming another mailbox than the selected one
 * selects it first (a search goes through several); once nothing is
 * asked, the reader's folder (OPEN's) is selected again and an OPENED
 * (reopened) says so. While nothing is asked and a folder is open, it
 * IDLEs (NOOP
 * every poll_ms where the server can't), so mail arriving, leaving or
 * changing flags elsewhere shows as a CHANGED event. The UI never blocks:
 * events come on the session's thread (copy or take what's kept). */

enum {
  CTUI_WM_MAIL_REQ_FOLDERS,   /* LIST, then STATUS of each folder */
  CTUI_WM_MAIL_REQ_OPEN,      /* SELECT mailbox, resynced from what the
                               * reader knows; count its unseen */
  CTUI_WM_MAIL_REQ_SUMMARIES, /* the list lines of set's UIDs */
  CTUI_WM_MAIL_REQ_HEAD,      /* uid's headers and parts */
  CTUI_WM_MAIL_REQ_SECTIONS,  /* uid's secs, at most max bytes each */
  CTUI_WM_MAIL_REQ_STORE,     /* uid's flags: add or take off */
  CTUI_WM_MAIL_REQ_APPEND,    /* data kept in mailbox with flags */
  CTUI_WM_MAIL_REQ_SEARCH,    /* the query in set searched in each mailbox
                               * data names (NUL after each, len bytes), the
                               * newest max hits' lines of each */
  CTUI_WM_MAIL_REQ_MOVE,      /* set's UIDs of mailbox moved to dest */
  CTUI_WM_MAIL_REQ_EXPUNGE,   /* set's UIDs of mailbox removed for good */
};

#define CTUI_WM_MAIL_SECS 8

typedef struct CTUI_WM_MAIL_REQ CTUI_WM_MAIL_REQ;
struct CTUI_WM_MAIL_REQ {
  int kind;
  int id; /* the caller's, echoed in the answer */
  char mailbox[512];
  unsigned uid;
  int add;
  char flags[64];
  char dest[512]; /* MOVE's */
  char secs[CTUI_WM_MAIL_SECS][64];
  int nsecs;
  long long max;
  /* OPEN: what the reader knows of the mailbox (hcache.h's; validity -1:
   * nothing), its UIDs ascending and, in set, those it has lines for (the
   * flags asked where the server can't say what changed) */
  long long validity, modseq, uidnext;
  unsigned *uids; /* malloc'd: the session's once asked */
  int nuids;
  char *set;  /* malloc'd, the session's; SUMMARIES, STORE (NULL: uid),
               * MOVE, EXPUNGE: the UIDs ("4:9,12"); SEARCH: the query */
  char *data; /* malloc'd, the session's; APPEND: the message (len bytes) */
  size_t len;
  CTUI_WM_MAIL_REQ *next;
};

enum {
  CTUI_WM_MAIL_EV_STATE,     /* online (1) or not: err says why */
  CTUI_WM_MAIL_EV_FOLDERS,   /* folders[0..n) */
  CTUI_WM_MAIL_EV_STATUS,    /* mailbox's messages and unseen */
  CTUI_WM_MAIL_EV_OPENED,    /* mailbox selected: messages, unseen,
                              * uidvalidity, modseq, uidnext, every UID in
                              * it (uids), the known ones' flags changed
                              * (sums: uid + flags), fresh if what was
                              * known no longer holds. Reopened after a
                              * reconnect: only the counts (ask OPEN again) */
  CTUI_WM_MAIL_EV_SUMMARIES, /* sums[0..n) */
  CTUI_WM_MAIL_EV_HEAD,      /* head */
  CTUI_WM_MAIL_EV_SECTIONS,  /* secs[0..n): the request's, in its order */
  CTUI_WM_MAIL_EV_STORED,    /* uid's flags changed */
  CTUI_WM_MAIL_EV_APPENDED,  /* the message is in mailbox */
  CTUI_WM_MAIL_EV_CHANGED,   /* the open folder changed on the server:
                              * messages (-1: as it was), expunged (a
                              * message left), flags[0..n) updates */
  CTUI_WM_MAIL_EV_SEARCHED,  /* one mailbox searched: messages = its hits,
                              * sums[0..n) the newest's lines, err a
                              * failure there; done: the last (no mailbox) */
  CTUI_WM_MAIL_EV_MOVED,     /* moved; where the server said (COPYUID): the
                              * source UIDs in uids, the new ones in dst
                              * (nuids each), dest's uidvalidity */
  CTUI_WM_MAIL_EV_EXPUNGED,  /* removed for good */
  CTUI_WM_MAIL_EV_ERROR,     /* the request failed: err */
};

typedef struct {
  int kind;
  int account; /* the session's index */
  int id, req; /* the request's id and kind (not for STATE, CHANGED) */
  int online;
  char mailbox[512];
  unsigned uid;
  long long messages, unseen, uidvalidity;
  int reopened;
  CTUI_WM_MAIL_FOLDER *folders; /* malloc'd: the receiver's */
  CTUI_WM_MAIL_SUMMARY *sums;   /* malloc'd; CHANGED: seq, uid (0 if not
                                 * said), flags only; OPENED: uid, flags */
  int n;
  unsigned *uids; /* OPENED: malloc'd, ascending; MOVED: the sources */
  unsigned *dst;  /* MOVED: malloc'd */
  int nuids;
  int done; /* SEARCHED: the last one */
  long long modseq, uidnext;
  int fresh;
  int expunged;
  CTUI_WM_MAIL_HEAD head;           /* the receiver's */
  CTUI_BUF secs[CTUI_WM_MAIL_SECS]; /* the receiver's */
  char err[512];
} CTUI_WM_MAIL_EV;

/* what an event still holds, freed (what the receiver took: set to NULL) */
void ctui_wm_mail_ev_free(CTUI_WM_MAIL_EV *event);

/* called on the session's thread; `event` is malloc'd and the receiver's (free
 * it with ctui_wm_mail_ev_free() and free()) */
typedef void (*CTUI_WM_MAIL_SESSION_FN)(CTUI_WM_MAIL_EV *event, void *userdata);

typedef struct {
  /* set by the caller before init */
  const CTUI_WM_MAIL_ACCOUNT *a;
  int index;
  const char *secret, *scope;       /* as ctui_wm_mail_login() takes them */
  const CTUI_WM_MAIL_OAUTH *oauth;  /* NULL: by host */
  int timeout_ms, idle_ms, poll_ms; /* 0: the default */
  CTUI_WM_MAIL_SESSION_FN report;
  void *ud;
  /* its own */
  pthread_mutex_t lock;
  CTUI_WM_MAIL_REQ *head, *tail;
  int quit;
  int busy; /* asked, or working (connecting, counts): until it idles */
  int wake[2];
} CTUI_WM_MAIL_SESSION;

/* the queue and the wake pipe made, defaults filled: 0, or -1 */
int ctui_wm_mail_session_init(CTUI_WM_MAIL_SESSION *session);
/* `req` (copied; its uids, set and data become the session's, freed even on
 * a failure) queued: 0, or -1 without memory */
int ctui_wm_mail_session_ask(CTUI_WM_MAIL_SESSION *session,
                             const CTUI_WM_MAIL_REQ *req);
/* 1 while something is asked or being done (connecting, folders' counts
 * in the background), 0 once the thread waits with nothing to do: what a
 * test waits out (the reader's ui/busy) */
int ctui_wm_mail_session_busy(CTUI_WM_MAIL_SESSION *session);
/* the queue emptied (what's asked no longer matters: another folder) */
void ctui_wm_mail_session_forget(CTUI_WM_MAIL_SESSION *session);
/* the thread told to stop (join it after) */
void ctui_wm_mail_session_stop(CTUI_WM_MAIL_SESSION *session);
/* the thread's body (arg: the session) */
void *ctui_wm_mail_session_run(void *arg);
/* the queue and the pipe freed (after the thread is joined) */
void ctui_wm_mail_session_free(CTUI_WM_MAIL_SESSION *session);

#endif
