/* pipe2() */
#define _GNU_SOURCE

#include "session.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void ctui_wm_mail_ev_free(CTUI_WM_MAIL_EV *event) {
  free(event->folders);
  free(event->sums);
  free(event->uids);
  free(event->dst);
  ctui_wm_mail_head_free(&event->head);

  for (int i = 0; i < CTUI_WM_MAIL_SECS; i++) {
    free(event->secs[i].s);
  }

  memset(event, 0, sizeof *event);
}

int ctui_wm_mail_session_init(CTUI_WM_MAIL_SESSION *session) {
  if (!session->timeout_ms) {
    session->timeout_ms = 30000;
  }

  if (!session->idle_ms) {
    session->idle_ms = 25 * 60 * 1000;
  }

  if (!session->poll_ms) {
    session->poll_ms = 60 * 1000;
  }

  session->head = session->tail = NULL;
  session->quit = 0;
  session->busy = 1; /* connecting first */

  if (pipe2(session->wake, O_CLOEXEC | O_NONBLOCK) != 0) {
    return -1;
  }

  pthread_mutex_init(&session->lock, NULL);
  return 0;
}

static void poke(CTUI_WM_MAIL_SESSION *session) {
  (void)!write(session->wake[1], "w", 1);
}

static void req_free(CTUI_WM_MAIL_REQ *request) {
  free(request->uids);
  free(request->set);
  free(request->data);
  free(request);
}

int ctui_wm_mail_session_ask(CTUI_WM_MAIL_SESSION *session,
                             const CTUI_WM_MAIL_REQ *req) {
  CTUI_WM_MAIL_REQ *request = malloc(sizeof *request);
  if (!request) {
    free(req->uids);
    free(req->set);
    free(req->data);

    return -1;
  }

  *request = *req;
  request->next = NULL;
  pthread_mutex_lock(&session->lock);

  if (session->tail) {
    session->tail->next = request;
  }

  else {
    session->head = request;
  }

  session->tail = request;
  session->busy = 1;
  pthread_mutex_unlock(&session->lock);
  poke(session);

  return 0;
}

int ctui_wm_mail_session_busy(CTUI_WM_MAIL_SESSION *session) {
  pthread_mutex_lock(&session->lock);
  int busy = session->busy;

  pthread_mutex_unlock(&session->lock);
  return busy;
}

void ctui_wm_mail_session_forget(CTUI_WM_MAIL_SESSION *session) {
  pthread_mutex_lock(&session->lock);
  CTUI_WM_MAIL_REQ *request = session->head;

  session->head = session->tail = NULL;
  pthread_mutex_unlock(&session->lock);

  while (request) {
    CTUI_WM_MAIL_REQ *next = request->next;
    req_free(request);
    request = next;
  }
}

void ctui_wm_mail_session_stop(CTUI_WM_MAIL_SESSION *session) {
  pthread_mutex_lock(&session->lock);
  session->quit = 1;
  pthread_mutex_unlock(&session->lock);
  poke(session);
}

void ctui_wm_mail_session_free(CTUI_WM_MAIL_SESSION *session) {
  ctui_wm_mail_session_forget(session);
  close(session->wake[0]);
  close(session->wake[1]);
  session->wake[0] = session->wake[1] = -1;
  pthread_mutex_destroy(&session->lock);
}

/* --- the thread --- */

typedef struct {
  CTUI_WM_MAIL_SESSION *s;
  CTUI_WM_IMAPC c;
  int online;
  char offline_why[512]; /* the last STATE reported offline, "" none */
  CTUI_WM_MAIL_TOKEN tok;
  char selected[512]; /* the selected mailbox, "" none */
  char home[512];     /* the reader's open folder (OPEN's), "" none */
  long long validity;
  /* the folders whose counts are still to be asked */
  char (*todo)[512];
  int ntodo, itodo;
  /* changes the server pushed: the count now, messages gone, flags */
  long long messages, exists;
  int expunged;
  CTUI_WM_MAIL_SUMMARY *fl;
  int nfl, capfl;
} W;

static void drain(W *wid) {
  char buf[64];
  while (read(wid->s->wake[0], buf, sizeof buf) > 0) {
  }
}

/* the next request (NULL: none), or quit (-1 in *quit) */
static CTUI_WM_MAIL_REQ *pop(W *wid, int *quit) {
  CTUI_WM_MAIL_SESSION *session = wid->s;
  pthread_mutex_lock(&session->lock);
  *quit = session->quit;
  CTUI_WM_MAIL_REQ *request = session->head;

  if (request && !*quit) {
    session->head = request->next;
    if (!session->head) {
      session->tail = NULL;
    }
  }

  else {
    request = NULL;
  }

  pthread_mutex_unlock(&session->lock);
  return request;
}

static CTUI_WM_MAIL_EV *ev_new(int kind, const CTUI_WM_MAIL_REQ *mail_req) {
  CTUI_WM_MAIL_EV *event = calloc(1, sizeof *event);
  if (event) {
    event->kind = kind;
    event->messages = event->unseen = event->uidvalidity = event->modseq =
        event->uidnext = -1;

    if (mail_req) {
      event->id = mail_req->id;
      event->req = mail_req->kind;
      event->uid = mail_req->uid;
      snprintf(event->mailbox, sizeof event->mailbox, "%s", mail_req->mailbox);
    }
  }

  return event;
}

static void emit(W *wid, CTUI_WM_MAIL_EV *event) {
  if (!event) {
    return;
  }

  event->account = wid->s->index;
  if (wid->s->report) {
    wid->s->report(event, wid->s->ud);
  }

  else {
    ctui_wm_mail_ev_free(event);
    free(event);
  }
}

static void on_untagged(CTUI_WM_IMAPC *imapc, const CTUI_WM_IMAP_RESP *resp,
                        void *ctx) {
  (void)imapc;
  W *wid = ctx;

  if (!wid->selected[0] || strcmp(resp->tag, "*") != 0 || resp->status[0] ||
      resp->data.n < 2) {
    return;
  }

  long long number = ctui_wm_imap_num(&resp->data.items[0]);
  if (ctui_wm_imap_is(&resp->data.items[1], "EXISTS") && number >= 0) {
    wid->exists = number;
  }

  else if (ctui_wm_imap_is(&resp->data.items[1], "EXPUNGE") && number > 0) {
    wid->expunged++;
    if (wid->exists > 0) {
      wid->exists--;
    }
  }

  else if (ctui_wm_imap_is(&resp->data.items[0], "VANISHED") &&
           resp->data.n == 2) {
    /* QRESYNC's EXPUNGE (RFC 7162 3.2.10): UIDs */
    unsigned *uids;
    int uid_count;
    const char *set = ctui_wm_imap_str(&resp->data.items[1]);

    if (set && ctui_wm_imap_set_parse(set, CTUI_WM_IMAPC_MAX_UIDS, &uids,
                                      &uid_count) == 0) {
      free(uids);
      wid->expunged += uid_count;
      wid->exists = wid->exists > uid_count ? wid->exists - uid_count : 0;
    }
  }

  else if (ctui_wm_imap_is(&resp->data.items[1], "FETCH") && number > 0 &&
           resp->data.n >= 3) {
    const CTUI_WM_IMAP_VAL *item = &resp->data.items[2];
    const CTUI_WM_IMAP_VAL *flags = ctui_wm_imap_item(item, "FLAGS");

    if (!flags || number > 0xFFFFFFFFll) {
      return;
    }

    if (wid->nfl == wid->capfl) {
      int cap = wid->capfl ? wid->capfl * 2 : 16;
      CTUI_WM_MAIL_SUMMARY *summary =
          realloc(wid->fl, (size_t)cap * sizeof *summary);

      if (!summary) {
        return;
      }

      wid->fl = summary;
      wid->capfl = cap;
    }

    CTUI_WM_MAIL_SUMMARY *mail_summary = &wid->fl[wid->nfl++];
    memset(mail_summary, 0, sizeof *mail_summary);
    mail_summary->seq = (unsigned)number;
    long long uid = ctui_wm_imap_num(ctui_wm_imap_item(item, "UID"));

    mail_summary->uid = uid > 0 && uid <= 0xFFFFFFFFll ? (unsigned)uid : 0;
    mail_summary->flags = ctui_wm_mail_flags(flags);
  }
}

/* what the server pushed since the last look, as a CHANGED event */
static void changes(W *wid) {
  if (wid->exists == wid->messages && !wid->expunged && !wid->nfl) {
    return;
  }

  CTUI_WM_MAIL_EV *event = ev_new(CTUI_WM_MAIL_EV_CHANGED, NULL);
  if (!event) {
    return;
  }

  snprintf(event->mailbox, sizeof event->mailbox, "%s", wid->selected);
  event->messages = wid->exists != wid->messages ? wid->exists : -1;
  event->expunged = wid->expunged;
  event->sums = wid->fl;
  event->n = wid->nfl;
  wid->fl = NULL;
  wid->nfl = wid->capfl = 0;
  wid->expunged = 0;
  wid->messages = wid->exists;
  emit(wid, event);
}

static void state(W *wid, int online, const char *why) {
  if (online == wid->online && (online || !strcmp(why, wid->offline_why))) {
    return;
  }

  wid->online = online;
  snprintf(wid->offline_why, sizeof wid->offline_why, "%s", online ? "" : why);
  CTUI_WM_MAIL_EV *event = ev_new(CTUI_WM_MAIL_EV_STATE, NULL);

  if (event) {
    event->online = online;
    snprintf(event->err, sizeof event->err, "%s", why);
    emit(wid, event);
  }
}

/* the connection dropped: said, closed (reconnected on the next need) */
static void drop(W *wid, const char *why) {
  ctui_logf(E_WRN, "[CTUI_WM:MAIL] - %s: %s\n", wid->s->a->id, why);
  if (wid->c.conn) {
    ctui_wm_imapc_close(&wid->c);
  }

  state(wid, 0, why);
}

/* whether err is the server refusing a command (the connection is fine)
 * rather than the connection failing */
static int refused(const char *err) {
  return !strncmp(err, "NO ", 3) || !strncmp(err, "BAD ", 4) ||
         !strncmp(err, "no such message", 15) ||
         !strncmp(err, "a bad section", 13) || !strncmp(err, "bad flags", 9);
}

static int count_unseen(W *wid, long long *unseen, char *err, size_t err_cap) {
  unsigned *uids;
  int count;

  if (ctui_wm_imapc_search(&wid->c, "UNSEEN", &uids, &count, err, err_cap) !=
      0) {
    return -1;
  }

  free(uids);
  *unseen = count;
  return 0;
}

/* what a resync collects: flags of known messages, UIDs gone */
typedef struct {
  CTUI_WM_MAIL_SUMMARY *fl;
  int nfl, capfl;
  unsigned *gone;
  int ngone, oom;
} RESYNC;

static void rs_flags(unsigned uid, unsigned flags, void *ctx) {
  RESYNC *y = ctx;
  if (y->nfl == y->capfl) {
    int cap = y->capfl ? y->capfl * 2 : 64;
    CTUI_WM_MAIL_SUMMARY *summary =
        realloc(y->fl, (size_t)cap * sizeof *summary);

    if (!summary) {
      y->oom = 1;
      return;
    }

    y->fl = summary;
    y->capfl = cap;
  }

  CTUI_WM_MAIL_SUMMARY *mail_summary = &y->fl[y->nfl++];
  memset(mail_summary, 0, sizeof *mail_summary);
  mail_summary->uid = uid;
  mail_summary->flags = flags;
}

static void rs_vanished(const unsigned *uids, int count, void *ctx) {
  RESYNC *y = ctx;
  unsigned *grown =
      realloc(y->gone, ((size_t)y->ngone + (size_t)count) * sizeof *grown);

  if (!grown) {
    y->oom = 1;
    return;
  }

  memcpy(grown + y->ngone, uids, (size_t)count * sizeof *grown);
  y->gone = grown;
  y->ngone += count;
}

static int cmp_u(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a;
  unsigned y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}

/* mailbox selected (`wid`'s state follows; `event`, when given, told) */
static void now_open(W *wid, const char *mailbox,
                     const CTUI_WM_IMAPC_STATUS *st, CTUI_WM_MAIL_EV *event) {
  snprintf(wid->selected, sizeof wid->selected, "%s", mailbox);
  wid->messages = wid->exists = st->messages < 0 ? 0 : st->messages;
  wid->expunged = 0;
  wid->nfl = 0;
  wid->validity = st->uidvalidity;

  if (!event) {
    return;
  }

  event->messages = wid->messages;
  event->uidvalidity = st->uidvalidity;
  event->modseq = st->modseq;
  event->uidnext = st->uidnext;
}

/* mailbox selected unless it is already (a request about another
 * mailbox than the open one; "": the selected one): 0, or -1 */
static int ensure(W *wid, const char *mailbox, char *err, size_t err_cap) {
  if (!mailbox[0] || !strcmp(mailbox, wid->selected)) {
    return 0;
  }

  CTUI_WM_IMAPC_STATUS st;
  wid->selected[0] = '\0';

  if (ctui_wm_imapc_select(&wid->c, mailbox, &st, err, err_cap) != 0) {
    return -1;
  }

  now_open(wid, mailbox, &st, NULL);
  return 0;
}

/* SELECT only: after a reconnect (the reader asks OPEN again) */
static int reselect(W *wid, const char *mailbox, CTUI_WM_MAIL_EV *event,
                    char *err, size_t err_cap) {
  CTUI_WM_IMAPC_STATUS st;
  wid->selected[0] = '\0';

  if (ctui_wm_imapc_select(&wid->c, mailbox, &st, err, err_cap) != 0) {
    return -1;
  }

  now_open(wid, mailbox, &st, event);
  return count_unseen(wid, &event->unseen, err, err_cap);
}

/* `req`'s known UIDs less the gone ones, then the new ones (above what was
 * UIDNEXT) asked: 0 with event->uids, or 1 if they don't add up to the count
 * (expunges the server didn't name: ask for every UID), -1 on failure */
static int uids_since(W *wid, const CTUI_WM_MAIL_REQ *req, RESYNC *y,
                      CTUI_WM_MAIL_EV *event, char *err, size_t err_cap) {
  if (y->ngone > 1) {
    qsort(y->gone, (size_t)y->ngone, sizeof *y->gone, cmp_u);
  }

  unsigned *fresh = NULL;
  int nfresh = 0;

  if (event->uidnext < 0 || event->uidnext != req->uidnext) {
    char crit[64];
    snprintf(crit, sizeof crit, "UID %lld:*", req->uidnext);

    if (ctui_wm_imapc_search(&wid->c, crit, &fresh, &nfresh, err, err_cap) !=
        0) {
      return -1;
    }
  }

  long long most = (long long)req->nuids + nfresh;
  unsigned *number = malloc(most ? (size_t)most * sizeof *number : 1);

  if (!number) {
    free(fresh);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  int count = 0;
  int got_count = 0;

  for (int i = 0; i < req->nuids; i++) {
    while (got_count < y->ngone && y->gone[got_count] < req->uids[i]) {
      got_count++;
    }

    if (got_count < y->ngone && y->gone[got_count] == req->uids[i]) {
      continue;
    }

    number[count++] = req->uids[i];
  }

  for (int i = 0; i < nfresh; i++) {
    /* "N:*" names the last message even when it's below N */
    if (fresh[i] >= (unsigned long long)req->uidnext &&
        (!count || fresh[i] > number[count - 1])) {
      number[count++] = fresh[i];
    }
  }

  free(fresh);
  if (count != event->messages) {
    free(number);
    return 1;
  }

  event->uids = number;
  event->nuids = count;
  return 0;
}

/* `req`'s mailbox selected and resynced from what the reader knows (RFC 7162:
 * QRESYNC, else CONDSTORE's CHANGEDSINCE, else the known lines' flags),
 * every UID in it into `event`: 0, or -1 */
static int select_box(W *wid, const CTUI_WM_MAIL_REQ *req,
                      CTUI_WM_MAIL_EV *event, char *err, size_t err_cap) {
  RESYNC y = {0};
  CTUI_WM_IMAPC_SYNC sync_cb = {rs_flags, rs_vanished, &y};
  CTUI_WM_IMAPC_STATUS st;
  wid->selected[0] = '\0';
  int rc = -1;

  if (ctui_wm_imapc_select_since(&wid->c, req->mailbox, req->validity,
                                 req->modseq, &st, &sync_cb, err,
                                 err_cap) != 0) {
    goto out;
  }

  now_open(wid, req->mailbox, &st, event);
  snprintf(wid->home, sizeof wid->home, "%s", req->mailbox);
  int known = req->validity > 0 && req->validity == st.uidvalidity;

  event->fresh = !known;
  if (known && !y.oom) {
    int is_qresync = wid->c.qresync && req->modseq > 0;
    if (!is_qresync && req->set && req->set[0]) {
      /* what changed where the server can say (CONDSTORE), else every
       * known line's flags */
      long long since = st.modseq > 0 && req->modseq > 0 ? req->modseq : 0;
      if (ctui_wm_imapc_flags(&wid->c, req->set, since, &sync_cb, err,
                              err_cap) != 0) {
        goto out;
      }
    }

    if (req->uidnext > 0 && uids_since(wid, req, &y, event, err, err_cap) < 0) {
      goto out;
    }
  }

  if (!event->uids) {
    unsigned *all;
    int count;

    if (ctui_wm_imapc_search(&wid->c, "ALL", &all, &count, err, err_cap) != 0) {
      goto out;
    }

    event->uids = all;
    event->nuids = count;
  }

  if (y.oom) {
    event->fresh = 1; /* what changed isn't all known: the lines go */
  }

  else if (known) {
    event->sums = y.fl;
    event->n = y.nfl;
    y.fl = NULL;
  }

  rc = count_unseen(wid, &event->unseen, err, err_cap);
out:
  free(y.fl);
  free(y.gone);

  return rc;
}

/* logged in (and the open folder opened again): 0, or -1 */
static int connect_(W *wid, char *err, size_t err_cap) {
  if (wid->c.conn) {
    return 0;
  }

  CTUI_WM_MAIL_SESSION *session = wid->s;
  if (ctui_wm_mail_login(session->a, session->secret, session->scope,
                         session->oauth, session->timeout_ms, &wid->tok,
                         &wid->c, NULL, NULL, err, err_cap) != 0) {
    memset(&wid->c, 0, sizeof wid->c);
    state(wid, 0, err);
    return -1;
  }

  cserve_conn_keepalive(wid->c.conn, 60);
  wid->c.untagged = on_untagged;
  wid->c.ud = wid;

  if (ctui_wm_imapc_enable_qresync(&wid->c, err, err_cap) != 0 &&
      !refused(err)) {
    drop(wid, err);
    return -1;
  }

  state(wid, 1, "");
  if (wid->home[0] || wid->selected[0]) {
    char box[512];
    snprintf(box, sizeof box, "%s", wid->home[0] ? wid->home : wid->selected);
    CTUI_WM_MAIL_EV *event = ev_new(CTUI_WM_MAIL_EV_OPENED, NULL);

    if (!event) {
      return 0;
    }

    snprintf(event->mailbox, sizeof event->mailbox, "%s", box);
    event->reopened = 1;

    if (reselect(wid, box, event, err, err_cap) != 0) {
      ctui_wm_mail_ev_free(event);
      free(event);

      if (!refused(err)) {
        drop(wid, err);
        return -1;
      }

      return 0; /* gone meanwhile: the next request says so */
    }

    emit(wid, event);
  }

  return 0;
}

typedef struct {
  CTUI_WM_MAIL_SUMMARY *m;
  int n, cap;
} SUMS;

static void on_summary(const CTUI_WM_MAIL_SUMMARY *summary, void *ctx) {
  SUMS *sums = ctx;
  if (sums->n == sums->cap) {
    int cap = sums->cap ? sums->cap * 2 : 64;
    CTUI_WM_MAIL_SUMMARY *mail_summary =
        realloc(sums->m, (size_t)cap * sizeof *mail_summary);

    if (!mail_summary) {
      return;
    }

    sums->m = mail_summary;
    sums->cap = cap;
  }

  sums->m[sums->n++] = *summary;
}

static void handle(W *wid, const CTUI_WM_MAIL_REQ *req);

/* the requests queued meanwhile handled (a search's turn between its
 * mailboxes): 0, or 1 if a newer search came or the session is to quit
 * (this one ends) */
static int between(W *wid) {
  for (;;) {
    CTUI_WM_MAIL_SESSION *session = wid->s;
    pthread_mutex_lock(&session->lock);

    CTUI_WM_MAIL_REQ *request = session->head;
    if (session->quit ||
        (request && request->kind == CTUI_WM_MAIL_REQ_SEARCH)) {
      pthread_mutex_unlock(&session->lock);
      return 1;
    }

    if (request) {
      session->head = request->next;
      if (!session->head) {
        session->tail = NULL;
      }
    }

    pthread_mutex_unlock(&session->lock);
    if (!request) {
      return 0;
    }

    handle(wid, request);
    req_free(request);
  }
}

/* SEARCH: each mailbox in turn (a failure there said in its event, the
 * connection's ends the search) */
static int search(W *wid, const CTUI_WM_MAIL_REQ *req, char *err,
                  size_t err_cap) {
  if (!req->data || !req->len) {
    return 0; /* nothing to search: it only ended the one before */
  }

  CTUI_WM_QUERY qy;
  if (ctui_wm_mail_query_parse(req->set ? req->set : "", (long long)time(NULL),
                               &qy, err, err_cap) != 0) {
    char why[256];
    snprintf(why, sizeof why, "%s", err);
    snprintf(err, err_cap, "BAD %s", why); /* the connection is fine */

    return -1;
  }

  int rc = 0;
  const char *end = req->data ? req->data + req->len : NULL;

  for (const char *box = req->data; box && box < end; box += strlen(box) + 1) {
    if (between(wid)) {
      break;
    }

    if (!wid->c.conn) {
      snprintf(err, err_cap, "the connection dropped");
      rc = -1;
      break;
    }

    CTUI_WM_MAIL_EV *event = ev_new(CTUI_WM_MAIL_EV_SEARCHED, req);
    if (!event) {
      snprintf(err, err_cap, "out of memory");
      rc = -1;
      break;
    }

    snprintf(event->mailbox, sizeof event->mailbox, "%s", box);
    unsigned *uids = NULL;
    int count = 0;
    char why[512] = "";
    int ok = ensure(wid, box, why, sizeof why) == 0 &&
             ctui_wm_imapc_search_q(&wid->c, &qy, &uids, &count, why,
                                    sizeof why) == 0;

    if (ok) {
      event->messages = count;
      int from = req->max > 0 && count > req->max ? count - (int)req->max : 0;

      if (count > from) {
        CTUI_BUF set = {0};
        ctui_wm_imap_set_of(&set, uids + from, count - from);
        SUMS sums = {0};

        ok = set.s && ctui_wm_imapc_summaries(&wid->c, set.s, on_summary, &sums,
                                              why, sizeof why) == 0;
        free(set.s);
        event->sums = sums.m;
        event->n = sums.n;
      }
    }

    free(uids);
    if (!ok) {
      if (!refused(why)) {
        ctui_wm_mail_ev_free(event);
        free(event);
        snprintf(err, err_cap, "%s", why);
        rc = -1;
        break;
      }

      snprintf(event->err, sizeof event->err, "%s", why);
    }

    emit(wid, event);
  }

  ctui_wm_mail_query_free(&qy);
  return rc;
}

/* one request on the connection into `event`: 0, or -1 */
static int run(W *wid, const CTUI_WM_MAIL_REQ *req, CTUI_WM_MAIL_EV *event,
               char *err, size_t err_cap) {
  if (req->kind != CTUI_WM_MAIL_REQ_FOLDERS &&
      req->kind != CTUI_WM_MAIL_REQ_OPEN &&
      req->kind != CTUI_WM_MAIL_REQ_APPEND &&
      req->kind != CTUI_WM_MAIL_REQ_SEARCH &&
      ensure(wid, req->mailbox, err, err_cap) != 0) {
    return -1;
  }

  switch (req->kind) {
  case CTUI_WM_MAIL_REQ_FOLDERS: {
    event->kind = CTUI_WM_MAIL_EV_FOLDERS;
    if (ctui_wm_imapc_list(&wid->c, &event->folders, &event->n, err, err_cap) !=
        0) {
      return -1;
    }

    free(wid->todo);
    wid->todo = calloc(event->n ? (size_t)event->n : 1, sizeof *wid->todo);
    wid->ntodo = wid->itodo = 0;

    for (int i = 0; wid->todo && i < event->n; i++) {
      if (!event->folders[i].noselect) {
        snprintf(wid->todo[wid->ntodo++], sizeof *wid->todo, "%s",
                 event->folders[i].name);
      }
    }

    return 0;
  }

  case CTUI_WM_MAIL_REQ_OPEN:
    event->kind = CTUI_WM_MAIL_EV_OPENED;
    return select_box(wid, req, event, err, err_cap);
  case CTUI_WM_MAIL_REQ_SUMMARIES: {
    event->kind = CTUI_WM_MAIL_EV_SUMMARIES;
    SUMS sums = {0};

    if (!req->set || !req->set[0]) {
      return 0;
    }

    int rc = ctui_wm_imapc_summaries(&wid->c, req->set, on_summary, &sums, err,
                                     err_cap);
    event->sums = sums.m;
    event->n = sums.n;

    return rc;
  }

  case CTUI_WM_MAIL_REQ_HEAD:
    event->kind = CTUI_WM_MAIL_EV_HEAD;
    return ctui_wm_imapc_head(&wid->c, req->uid, &event->head, err, err_cap);
  case CTUI_WM_MAIL_REQ_SECTIONS: {
    event->kind = CTUI_WM_MAIL_EV_SECTIONS;
    const char *secs[CTUI_WM_MAIL_SECS] = {0};
    int count = req->nsecs < CTUI_WM_MAIL_SECS ? req->nsecs : CTUI_WM_MAIL_SECS;

    for (int i = 0; i < count; i++) {
      secs[i] = req->secs[i];
    }

    event->n = count;
    return ctui_wm_imapc_sections(&wid->c, req->uid, secs, count, req->max,
                                  event->secs, err, err_cap);
  }

  case CTUI_WM_MAIL_REQ_STORE:
    event->kind = CTUI_WM_MAIL_EV_STORED;
    if (req->set) {
      return ctui_wm_imapc_store_set(&wid->c, req->set, req->add, req->flags,
                                     err, err_cap);
    }

    return ctui_wm_imapc_store(&wid->c, req->uid, req->add, req->flags, err,
                               err_cap);
  case CTUI_WM_MAIL_REQ_SEARCH:
    event->kind = CTUI_WM_MAIL_EV_SEARCHED;
    event->mailbox[0] = '\0';
    event->done = 1;
    return search(wid, req, err, err_cap);
  case CTUI_WM_MAIL_REQ_MOVE: {
    event->kind = CTUI_WM_MAIL_EV_MOVED;
    CTUI_WM_IMAPC_COPYUID copyuid;

    if (ctui_wm_imapc_move(&wid->c, req->set ? req->set : "", req->dest,
                           &copyuid, err, err_cap) != 0) {
      return -1;
    }

    event->uids = copyuid.src;
    event->dst = copyuid.dst;
    event->nuids = copyuid.n;
    event->uidvalidity = copyuid.n ? copyuid.validity : -1;

    return 0;
  }

  case CTUI_WM_MAIL_REQ_EXPUNGE:
    event->kind = CTUI_WM_MAIL_EV_EXPUNGED;
    return ctui_wm_imapc_expunge(&wid->c, req->set ? req->set : "", err,
                                 err_cap);
  case CTUI_WM_MAIL_REQ_APPEND:
    event->kind = CTUI_WM_MAIL_EV_APPENDED;
    return ctui_wm_imapc_append(&wid->c, req->mailbox, req->flags,
                                req->data ? req->data : "",
                                req->data ? req->len : 0, err, err_cap);
  }

  snprintf(err, err_cap, "an unknown request");
  return -1;
}

static void handle(W *wid, const CTUI_WM_MAIL_REQ *req) {
  char err[512] = "";
  /* a search isn't made again: what it found so far was said */
  int tries = req->kind == CTUI_WM_MAIL_REQ_SEARCH ? 1 : 2;

  for (int attempt = 0; attempt < tries; attempt++) {
    if (connect_(wid, err, sizeof err) != 0) {
      break;
    }

    CTUI_WM_MAIL_EV *event = ev_new(CTUI_WM_MAIL_EV_ERROR, req);
    if (!event) {
      snprintf(err, sizeof err, "out of memory");
      break;
    }

    if (run(wid, req, event, err, sizeof err) == 0) {
      emit(wid, event);
      changes(wid);
      return;
    }

    ctui_wm_mail_ev_free(event);
    free(event);

    if (refused(err)) {
      break;
    }

    drop(wid, err); /* and once more on a new connection */
  }

  CTUI_WM_MAIL_EV *event = ev_new(CTUI_WM_MAIL_EV_ERROR, req);
  if (event) {
    snprintf(event->err, sizeof event->err, "%s", err[0] ? err : "failed");
    emit(wid, event);
  }
}

/* the next folder's counts (while nothing else is asked) */
static void status_next(W *wid) {
  const char *box = wid->todo[wid->itodo++];
  if (!strcmp(box, wid->home[0] ? wid->home : wid->selected)) {
    return; /* the open one's are the reader's */
  }

  char err[512];
  CTUI_WM_IMAPC_STATUS st;

  if (ctui_wm_imapc_status(&wid->c, box, &st, err, sizeof err) != 0) {
    if (!refused(err)) {
      wid->itodo--; /* asked again once connected */
      drop(wid, err);
    }

    return;
  }

  CTUI_WM_MAIL_EV *event = ev_new(CTUI_WM_MAIL_EV_STATUS, NULL);
  if (event) {
    snprintf(event->mailbox, sizeof event->mailbox, "%s", box);
    event->messages = st.messages;
    event->unseen = st.unseen;
    emit(wid, event);
  }

  changes(wid);
}

/* back on the reader's folder after requests about others: selected
 * again, the reader told (it asks what changed meanwhile) */
static void go_home(W *wid) {
  char err[512];
  CTUI_WM_MAIL_EV *event = ev_new(CTUI_WM_MAIL_EV_OPENED, NULL);

  if (!event) {
    return;
  }

  snprintf(event->mailbox, sizeof event->mailbox, "%s", wid->home);
  event->reopened = 1;

  if (reselect(wid, wid->home, event, err, sizeof err) != 0) {
    ctui_wm_mail_ev_free(event);
    free(event);

    if (refused(err)) {
      wid->home[0] = '\0'; /* gone: the reader hears on its next request */
    }

    else {
      drop(wid, err);
    }

    return;
  }

  emit(wid, event);
  changes(wid);
}

/* up to ms (-1: forever) for a poke */
static void nap(W *wid, int ms) {
  struct pollfd poll_fd = {wid->s->wake[0], POLLIN, 0};
  poll(&poll_fd, 1, ms);
}

/* nothing asked: the open folder watched */
static void wait_idle(W *wid) {
  char err[512];
  if (!wid->c.conn) {
    /* a folder open but the connection gone: again every poll_ms */
    nap(wid, wid->selected[0] ? wid->s->poll_ms : -1);
    int quit;
    CTUI_WM_MAIL_REQ *request = pop(wid, &quit);

    if (request) {
      /* a request came: it connects itself */
      handle(wid, request);
      req_free(request);
    }

    else if (!quit && wid->selected[0]) {
      connect_(wid, err, sizeof err);
    }

    return;
  }

  if (!wid->selected[0]) {
    nap(wid, -1);
    return;
  }

  if (ctui_wm_imapc_has(&wid->c, "IDLE")) {
    if (ctui_wm_imapc_idle_begin(&wid->c, err, sizeof err) != 0) {
      drop(wid, err);
      return;
    }

    int rc = ctui_wm_imapc_idle_wait(&wid->c, wid->s->wake[0],
                                     cserve_net_now() + wid->s->idle_ms, err,
                                     sizeof err);
    if (rc < 0 || ctui_wm_imapc_idle_done(&wid->c, err, sizeof err) != 0) {
      drop(wid, err);
      return;
    }
  }

  else {
    struct pollfd poll_fd = {wid->s->wake[0], POLLIN, 0};
    if (poll(&poll_fd, 1, wid->s->poll_ms) == 0 &&
        ctui_wm_imapc_cmd(&wid->c, err, sizeof err, "NOOP") != 0) {
      drop(wid, err);
      return;
    }
  }

  changes(wid);
}

void *ctui_wm_mail_session_run(void *arg) {
  W wid = {.s = arg, .validity = -1};
  for (;;) {
    drain(&wid);
    int quit;
    CTUI_WM_MAIL_REQ *request = pop(&wid, &quit);

    if (quit) {
      break;
    }

    if (request) {
      handle(&wid, request);
      req_free(request);
      continue;
    }

    if (wid.c.conn && wid.home[0] && strcmp(wid.selected, wid.home) != 0) {
      go_home(&wid);
      continue;
    }

    if (wid.c.conn && wid.itodo < wid.ntodo) {
      status_next(&wid);
      continue;
    }

    /* nothing asked meanwhile: what it was doing is done (its events
     * queued already) */
    pthread_mutex_lock(&wid.s->lock);
    if (!wid.s->head) {
      wid.s->busy = 0;
    }

    pthread_mutex_unlock(&wid.s->lock);
    wait_idle(&wid);
  }

  if (wid.c.conn) {
    ctui_wm_imapc_close(&wid.c);
  }

  ctui_wm_mail_token_clear(&wid.tok);
  free(wid.todo);
  free(wid.fl);

  return NULL;
}
