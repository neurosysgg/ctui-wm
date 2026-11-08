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

void ctui_wm_mail_ev_free(CTUI_WM_MAIL_EV *e) {
  free(e->folders);
  free(e->sums);
  free(e->uids);
  free(e->dst);
  ctui_wm_mail_head_free(&e->head);
  for (int i = 0; i < CTUI_WM_MAIL_SECS; i++) {
    free(e->secs[i].s);
  }
  memset(e, 0, sizeof *e);
}

int ctui_wm_mail_session_init(CTUI_WM_MAIL_SESSION *s) {
  if (!s->timeout_ms) {
    s->timeout_ms = 30000;
  }
  if (!s->idle_ms) {
    s->idle_ms = 25 * 60 * 1000;
  }
  if (!s->poll_ms) {
    s->poll_ms = 60 * 1000;
  }
  s->head = s->tail = NULL;
  s->quit = 0;
  s->busy = 1; /* connecting first */
  if (pipe2(s->wake, O_CLOEXEC | O_NONBLOCK) != 0) {
    return -1;
  }
  pthread_mutex_init(&s->lock, NULL);
  return 0;
}

static void poke(CTUI_WM_MAIL_SESSION *s) { (void)!write(s->wake[1], "w", 1); }

static void req_free(CTUI_WM_MAIL_REQ *q) {
  free(q->uids);
  free(q->set);
  free(q->data);
  free(q);
}

int ctui_wm_mail_session_ask(CTUI_WM_MAIL_SESSION *s,
                             const CTUI_WM_MAIL_REQ *r) {
  CTUI_WM_MAIL_REQ *q = malloc(sizeof *q);
  if (!q) {
    free(r->uids);
    free(r->set);
    free(r->data);
    return -1;
  }
  *q = *r;
  q->next = NULL;
  pthread_mutex_lock(&s->lock);
  if (s->tail) {
    s->tail->next = q;
  } else {
    s->head = q;
  }
  s->tail = q;
  s->busy = 1;
  pthread_mutex_unlock(&s->lock);
  poke(s);
  return 0;
}

int ctui_wm_mail_session_busy(CTUI_WM_MAIL_SESSION *s) {
  pthread_mutex_lock(&s->lock);
  int busy = s->busy;
  pthread_mutex_unlock(&s->lock);
  return busy;
}

void ctui_wm_mail_session_forget(CTUI_WM_MAIL_SESSION *s) {
  pthread_mutex_lock(&s->lock);
  CTUI_WM_MAIL_REQ *q = s->head;
  s->head = s->tail = NULL;
  pthread_mutex_unlock(&s->lock);
  while (q) {
    CTUI_WM_MAIL_REQ *next = q->next;
    req_free(q);
    q = next;
  }
}

void ctui_wm_mail_session_stop(CTUI_WM_MAIL_SESSION *s) {
  pthread_mutex_lock(&s->lock);
  s->quit = 1;
  pthread_mutex_unlock(&s->lock);
  poke(s);
}

void ctui_wm_mail_session_free(CTUI_WM_MAIL_SESSION *s) {
  ctui_wm_mail_session_forget(s);
  close(s->wake[0]);
  close(s->wake[1]);
  s->wake[0] = s->wake[1] = -1;
  pthread_mutex_destroy(&s->lock);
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

static void drain(W *w) {
  char buf[64];
  while (read(w->s->wake[0], buf, sizeof buf) > 0) {
  }
}

/* the next request (NULL: none), or quit (-1 in *quit) */
static CTUI_WM_MAIL_REQ *pop(W *w, int *quit) {
  CTUI_WM_MAIL_SESSION *s = w->s;
  pthread_mutex_lock(&s->lock);
  *quit = s->quit;
  CTUI_WM_MAIL_REQ *q = s->head;
  if (q && !*quit) {
    s->head = q->next;
    if (!s->head) {
      s->tail = NULL;
    }
  } else {
    q = NULL;
  }
  pthread_mutex_unlock(&s->lock);
  return q;
}

static CTUI_WM_MAIL_EV *ev_new(int kind, const CTUI_WM_MAIL_REQ *r) {
  CTUI_WM_MAIL_EV *e = calloc(1, sizeof *e);
  if (e) {
    e->kind = kind;
    e->messages = e->unseen = e->uidvalidity = e->modseq = e->uidnext = -1;
    if (r) {
      e->id = r->id;
      e->req = r->kind;
      e->uid = r->uid;
      snprintf(e->mailbox, sizeof e->mailbox, "%s", r->mailbox);
    }
  }
  return e;
}

static void emit(W *w, CTUI_WM_MAIL_EV *e) {
  if (!e) {
    return;
  }
  e->account = w->s->index;
  if (w->s->report) {
    w->s->report(e, w->s->ud);
  } else {
    ctui_wm_mail_ev_free(e);
    free(e);
  }
}

static void on_untagged(CTUI_WM_IMAPC *c, const CTUI_WM_IMAP_RESP *r,
                        void *ud) {
  (void)c;
  W *w = ud;
  if (!w->selected[0] || strcmp(r->tag, "*") != 0 || r->status[0] ||
      r->data.n < 2) {
    return;
  }
  long long n = ctui_wm_imap_num(&r->data.items[0]);
  if (ctui_wm_imap_is(&r->data.items[1], "EXISTS") && n >= 0) {
    w->exists = n;
  } else if (ctui_wm_imap_is(&r->data.items[1], "EXPUNGE") && n > 0) {
    w->expunged++;
    if (w->exists > 0) {
      w->exists--;
    }
  } else if (ctui_wm_imap_is(&r->data.items[0], "VANISHED") && r->data.n == 2) {
    /* QRESYNC's EXPUNGE (RFC 7162 3.2.10): UIDs */
    unsigned *uids;
    int k;
    const char *set = ctui_wm_imap_str(&r->data.items[1]);
    if (set &&
        ctui_wm_imap_set_parse(set, CTUI_WM_IMAPC_MAX_UIDS, &uids, &k) == 0) {
      free(uids);
      w->expunged += k;
      w->exists = w->exists > k ? w->exists - k : 0;
    }
  } else if (ctui_wm_imap_is(&r->data.items[1], "FETCH") && n > 0 &&
             r->data.n >= 3) {
    const CTUI_WM_IMAP_VAL *l = &r->data.items[2];
    const CTUI_WM_IMAP_VAL *flags = ctui_wm_imap_item(l, "FLAGS");
    if (!flags || n > 0xFFFFFFFFll) {
      return;
    }
    if (w->nfl == w->capfl) {
      int cap = w->capfl ? w->capfl * 2 : 16;
      CTUI_WM_MAIL_SUMMARY *g = realloc(w->fl, (size_t)cap * sizeof *g);
      if (!g) {
        return;
      }
      w->fl = g;
      w->capfl = cap;
    }
    CTUI_WM_MAIL_SUMMARY *m = &w->fl[w->nfl++];
    memset(m, 0, sizeof *m);
    m->seq = (unsigned)n;
    long long uid = ctui_wm_imap_num(ctui_wm_imap_item(l, "UID"));
    m->uid = uid > 0 && uid <= 0xFFFFFFFFll ? (unsigned)uid : 0;
    m->flags = ctui_wm_mail_flags(flags);
  }
}

/* what the server pushed since the last look, as a CHANGED event */
static void changes(W *w) {
  if (w->exists == w->messages && !w->expunged && !w->nfl) {
    return;
  }
  CTUI_WM_MAIL_EV *e = ev_new(CTUI_WM_MAIL_EV_CHANGED, NULL);
  if (!e) {
    return;
  }
  snprintf(e->mailbox, sizeof e->mailbox, "%s", w->selected);
  e->messages = w->exists != w->messages ? w->exists : -1;
  e->expunged = w->expunged;
  e->sums = w->fl;
  e->n = w->nfl;
  w->fl = NULL;
  w->nfl = w->capfl = 0;
  w->expunged = 0;
  w->messages = w->exists;
  emit(w, e);
}

static void state(W *w, int online, const char *why) {
  if (online == w->online && (online || !strcmp(why, w->offline_why))) {
    return;
  }
  w->online = online;
  snprintf(w->offline_why, sizeof w->offline_why, "%s", online ? "" : why);
  CTUI_WM_MAIL_EV *e = ev_new(CTUI_WM_MAIL_EV_STATE, NULL);
  if (e) {
    e->online = online;
    snprintf(e->err, sizeof e->err, "%s", why);
    emit(w, e);
  }
}

/* the connection dropped: said, closed (reconnected on the next need) */
static void drop(W *w, const char *why) {
  ctui_logf(E_WRN, "[CTUI_WM:MAIL] - %s: %s\n", w->s->a->id, why);
  if (w->c.conn) {
    ctui_wm_imapc_close(&w->c);
  }
  state(w, 0, why);
}

/* whether err is the server refusing a command (the connection is fine)
 * rather than the connection failing */
static int refused(const char *err) {
  return !strncmp(err, "NO ", 3) || !strncmp(err, "BAD ", 4) ||
         !strncmp(err, "no such message", 15) ||
         !strncmp(err, "a bad section", 13) || !strncmp(err, "bad flags", 9);
}

static int count_unseen(W *w, long long *unseen, char *err, size_t err_cap) {
  unsigned *uids;
  int n;
  if (ctui_wm_imapc_search(&w->c, "UNSEEN", &uids, &n, err, err_cap) != 0) {
    return -1;
  }
  free(uids);
  *unseen = n;
  return 0;
}

/* what a resync collects: flags of known messages, UIDs gone */
typedef struct {
  CTUI_WM_MAIL_SUMMARY *fl;
  int nfl, capfl;
  unsigned *gone;
  int ngone, oom;
} RESYNC;

static void rs_flags(unsigned uid, unsigned flags, void *ud) {
  RESYNC *y = ud;
  if (y->nfl == y->capfl) {
    int cap = y->capfl ? y->capfl * 2 : 64;
    CTUI_WM_MAIL_SUMMARY *g = realloc(y->fl, (size_t)cap * sizeof *g);
    if (!g) {
      y->oom = 1;
      return;
    }
    y->fl = g;
    y->capfl = cap;
  }
  CTUI_WM_MAIL_SUMMARY *m = &y->fl[y->nfl++];
  memset(m, 0, sizeof *m);
  m->uid = uid;
  m->flags = flags;
}

static void rs_vanished(const unsigned *uids, int n, void *ud) {
  RESYNC *y = ud;
  unsigned *g = realloc(y->gone, ((size_t)y->ngone + (size_t)n) * sizeof *g);
  if (!g) {
    y->oom = 1;
    return;
  }
  memcpy(g + y->ngone, uids, (size_t)n * sizeof *g);
  y->gone = g;
  y->ngone += n;
}

static int cmp_u(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}

/* mailbox selected (w's state follows; e, when given, told) */
static void now_open(W *w, const char *mailbox, const CTUI_WM_IMAPC_STATUS *st,
                     CTUI_WM_MAIL_EV *e) {
  snprintf(w->selected, sizeof w->selected, "%s", mailbox);
  w->messages = w->exists = st->messages < 0 ? 0 : st->messages;
  w->expunged = 0;
  w->nfl = 0;
  w->validity = st->uidvalidity;
  if (!e) {
    return;
  }
  e->messages = w->messages;
  e->uidvalidity = st->uidvalidity;
  e->modseq = st->modseq;
  e->uidnext = st->uidnext;
}

/* mailbox selected unless it is already (a request about another
 * mailbox than the open one; "": the selected one): 0, or -1 */
static int ensure(W *w, const char *mailbox, char *err, size_t err_cap) {
  if (!mailbox[0] || !strcmp(mailbox, w->selected)) {
    return 0;
  }
  CTUI_WM_IMAPC_STATUS st;
  w->selected[0] = '\0';
  if (ctui_wm_imapc_select(&w->c, mailbox, &st, err, err_cap) != 0) {
    return -1;
  }
  now_open(w, mailbox, &st, NULL);
  return 0;
}

/* SELECT only: after a reconnect (the reader asks OPEN again) */
static int reselect(W *w, const char *mailbox, CTUI_WM_MAIL_EV *e, char *err,
                    size_t err_cap) {
  CTUI_WM_IMAPC_STATUS st;
  w->selected[0] = '\0';
  if (ctui_wm_imapc_select(&w->c, mailbox, &st, err, err_cap) != 0) {
    return -1;
  }
  now_open(w, mailbox, &st, e);
  return count_unseen(w, &e->unseen, err, err_cap);
}

/* r's known UIDs less the gone ones, then the new ones (above what was
 * UIDNEXT) asked: 0 with e->uids, or 1 if they don't add up to the count
 * (expunges the server didn't name: ask for every UID), -1 on failure */
static int uids_since(W *w, const CTUI_WM_MAIL_REQ *r, RESYNC *y,
                      CTUI_WM_MAIL_EV *e, char *err, size_t err_cap) {
  if (y->ngone > 1) {
    qsort(y->gone, (size_t)y->ngone, sizeof *y->gone, cmp_u);
  }
  unsigned *fresh = NULL;
  int nfresh = 0;
  if (e->uidnext < 0 || e->uidnext != r->uidnext) {
    char crit[64];
    snprintf(crit, sizeof crit, "UID %lld:*", r->uidnext);
    if (ctui_wm_imapc_search(&w->c, crit, &fresh, &nfresh, err, err_cap) != 0) {
      return -1;
    }
  }
  long long most = (long long)r->nuids + nfresh;
  unsigned *u = malloc(most ? (size_t)most * sizeof *u : 1);
  if (!u) {
    free(fresh);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  int n = 0, g = 0;
  for (int i = 0; i < r->nuids; i++) {
    while (g < y->ngone && y->gone[g] < r->uids[i]) {
      g++;
    }
    if (g < y->ngone && y->gone[g] == r->uids[i]) {
      continue;
    }
    u[n++] = r->uids[i];
  }
  for (int i = 0; i < nfresh; i++) {
    /* "N:*" names the last message even when it's below N */
    if (fresh[i] >= (unsigned long long)r->uidnext &&
        (!n || fresh[i] > u[n - 1])) {
      u[n++] = fresh[i];
    }
  }
  free(fresh);
  if (n != e->messages) {
    free(u);
    return 1;
  }
  e->uids = u;
  e->nuids = n;
  return 0;
}

/* r's mailbox selected and resynced from what the reader knows (RFC 7162:
 * QRESYNC, else CONDSTORE's CHANGEDSINCE, else the known lines' flags),
 * every UID in it into e: 0, or -1 */
static int select_box(W *w, const CTUI_WM_MAIL_REQ *r, CTUI_WM_MAIL_EV *e,
                      char *err, size_t err_cap) {
  RESYNC y = {0};
  CTUI_WM_IMAPC_SYNC cb = {rs_flags, rs_vanished, &y};
  CTUI_WM_IMAPC_STATUS st;
  w->selected[0] = '\0';
  int rc = -1;
  if (ctui_wm_imapc_select_since(&w->c, r->mailbox, r->validity, r->modseq, &st,
                                 &cb, err, err_cap) != 0) {
    goto out;
  }
  now_open(w, r->mailbox, &st, e);
  snprintf(w->home, sizeof w->home, "%s", r->mailbox);
  int known = r->validity > 0 && r->validity == st.uidvalidity;
  e->fresh = !known;
  if (known && !y.oom) {
    int qr = w->c.qresync && r->modseq > 0;
    if (!qr && r->set && r->set[0]) {
      /* what changed where the server can say (CONDSTORE), else every
       * known line's flags */
      long long since = st.modseq > 0 && r->modseq > 0 ? r->modseq : 0;
      if (ctui_wm_imapc_flags(&w->c, r->set, since, &cb, err, err_cap) != 0) {
        goto out;
      }
    }
    if (r->uidnext > 0 && uids_since(w, r, &y, e, err, err_cap) < 0) {
      goto out;
    }
  }
  if (!e->uids) {
    unsigned *all;
    int n;
    if (ctui_wm_imapc_search(&w->c, "ALL", &all, &n, err, err_cap) != 0) {
      goto out;
    }
    e->uids = all;
    e->nuids = n;
  }
  if (y.oom) {
    e->fresh = 1; /* what changed isn't all known: the lines go */
  } else if (known) {
    e->sums = y.fl;
    e->n = y.nfl;
    y.fl = NULL;
  }
  rc = count_unseen(w, &e->unseen, err, err_cap);
out:
  free(y.fl);
  free(y.gone);
  return rc;
}

/* logged in (and the open folder opened again): 0, or -1 */
static int connect_(W *w, char *err, size_t err_cap) {
  if (w->c.conn) {
    return 0;
  }
  CTUI_WM_MAIL_SESSION *s = w->s;
  if (ctui_wm_mail_login(s->a, s->secret, s->scope, s->oauth, s->timeout_ms,
                         &w->tok, &w->c, NULL, NULL, err, err_cap) != 0) {
    memset(&w->c, 0, sizeof w->c);
    state(w, 0, err);
    return -1;
  }
  cserve_conn_keepalive(w->c.conn, 60);
  w->c.untagged = on_untagged;
  w->c.ud = w;
  if (ctui_wm_imapc_enable_qresync(&w->c, err, err_cap) != 0 && !refused(err)) {
    drop(w, err);
    return -1;
  }
  state(w, 1, "");
  if (w->home[0] || w->selected[0]) {
    char box[512];
    snprintf(box, sizeof box, "%s", w->home[0] ? w->home : w->selected);
    CTUI_WM_MAIL_EV *e = ev_new(CTUI_WM_MAIL_EV_OPENED, NULL);
    if (!e) {
      return 0;
    }
    snprintf(e->mailbox, sizeof e->mailbox, "%s", box);
    e->reopened = 1;
    if (reselect(w, box, e, err, err_cap) != 0) {
      ctui_wm_mail_ev_free(e);
      free(e);
      if (!refused(err)) {
        drop(w, err);
        return -1;
      }
      return 0; /* gone meanwhile: the next request says so */
    }
    emit(w, e);
  }
  return 0;
}

typedef struct {
  CTUI_WM_MAIL_SUMMARY *m;
  int n, cap;
} SUMS;

static void on_summary(const CTUI_WM_MAIL_SUMMARY *m, void *ud) {
  SUMS *s = ud;
  if (s->n == s->cap) {
    int cap = s->cap ? s->cap * 2 : 64;
    CTUI_WM_MAIL_SUMMARY *g = realloc(s->m, (size_t)cap * sizeof *g);
    if (!g) {
      return;
    }
    s->m = g;
    s->cap = cap;
  }
  s->m[s->n++] = *m;
}

static void handle(W *w, const CTUI_WM_MAIL_REQ *r);

/* the requests queued meanwhile handled (a search's turn between its
 * mailboxes): 0, or 1 if a newer search came or the session is to quit
 * (this one ends) */
static int between(W *w) {
  for (;;) {
    CTUI_WM_MAIL_SESSION *s = w->s;
    pthread_mutex_lock(&s->lock);
    CTUI_WM_MAIL_REQ *q = s->head;
    if (s->quit || (q && q->kind == CTUI_WM_MAIL_REQ_SEARCH)) {
      pthread_mutex_unlock(&s->lock);
      return 1;
    }
    if (q) {
      s->head = q->next;
      if (!s->head) {
        s->tail = NULL;
      }
    }
    pthread_mutex_unlock(&s->lock);
    if (!q) {
      return 0;
    }
    handle(w, q);
    req_free(q);
  }
}

/* SEARCH: each mailbox in turn (a failure there said in its event, the
 * connection's ends the search) */
static int search(W *w, const CTUI_WM_MAIL_REQ *r, char *err, size_t err_cap) {
  if (!r->data || !r->len) {
    return 0; /* nothing to search: it only ended the one before */
  }
  CTUI_WM_QUERY qy;
  if (ctui_wm_mail_query_parse(r->set ? r->set : "", (long long)time(NULL), &qy,
                               err, err_cap) != 0) {
    char why[256];
    snprintf(why, sizeof why, "%s", err);
    snprintf(err, err_cap, "BAD %s", why); /* the connection is fine */
    return -1;
  }
  int rc = 0;
  const char *end = r->data ? r->data + r->len : NULL;
  for (const char *box = r->data; box && box < end; box += strlen(box) + 1) {
    if (between(w)) {
      break;
    }
    if (!w->c.conn) {
      snprintf(err, err_cap, "the connection dropped");
      rc = -1;
      break;
    }
    CTUI_WM_MAIL_EV *e = ev_new(CTUI_WM_MAIL_EV_SEARCHED, r);
    if (!e) {
      snprintf(err, err_cap, "out of memory");
      rc = -1;
      break;
    }
    snprintf(e->mailbox, sizeof e->mailbox, "%s", box);
    unsigned *uids = NULL;
    int n = 0;
    char why[512] = "";
    int ok =
        ensure(w, box, why, sizeof why) == 0 &&
        ctui_wm_imapc_search_q(&w->c, &qy, &uids, &n, why, sizeof why) == 0;
    if (ok) {
      e->messages = n;
      int from = r->max > 0 && n > r->max ? n - (int)r->max : 0;
      if (n > from) {
        CTUI_BUF set = {0};
        ctui_wm_imap_set_of(&set, uids + from, n - from);
        SUMS sm = {0};
        ok = set.s && ctui_wm_imapc_summaries(&w->c, set.s, on_summary, &sm,
                                              why, sizeof why) == 0;
        free(set.s);
        e->sums = sm.m;
        e->n = sm.n;
      }
    }
    free(uids);
    if (!ok) {
      if (!refused(why)) {
        ctui_wm_mail_ev_free(e);
        free(e);
        snprintf(err, err_cap, "%s", why);
        rc = -1;
        break;
      }
      snprintf(e->err, sizeof e->err, "%s", why);
    }
    emit(w, e);
  }
  ctui_wm_mail_query_free(&qy);
  return rc;
}

/* one request on the connection into e: 0, or -1 */
static int run(W *w, const CTUI_WM_MAIL_REQ *r, CTUI_WM_MAIL_EV *e, char *err,
               size_t err_cap) {
  if (r->kind != CTUI_WM_MAIL_REQ_FOLDERS && r->kind != CTUI_WM_MAIL_REQ_OPEN &&
      r->kind != CTUI_WM_MAIL_REQ_APPEND &&
      r->kind != CTUI_WM_MAIL_REQ_SEARCH &&
      ensure(w, r->mailbox, err, err_cap) != 0) {
    return -1;
  }
  switch (r->kind) {
  case CTUI_WM_MAIL_REQ_FOLDERS: {
    e->kind = CTUI_WM_MAIL_EV_FOLDERS;
    if (ctui_wm_imapc_list(&w->c, &e->folders, &e->n, err, err_cap) != 0) {
      return -1;
    }
    free(w->todo);
    w->todo = calloc(e->n ? (size_t)e->n : 1, sizeof *w->todo);
    w->ntodo = w->itodo = 0;
    for (int i = 0; w->todo && i < e->n; i++) {
      if (!e->folders[i].noselect) {
        snprintf(w->todo[w->ntodo++], sizeof *w->todo, "%s",
                 e->folders[i].name);
      }
    }
    return 0;
  }
  case CTUI_WM_MAIL_REQ_OPEN:
    e->kind = CTUI_WM_MAIL_EV_OPENED;
    return select_box(w, r, e, err, err_cap);
  case CTUI_WM_MAIL_REQ_SUMMARIES: {
    e->kind = CTUI_WM_MAIL_EV_SUMMARIES;
    SUMS s = {0};
    if (!r->set || !r->set[0]) {
      return 0;
    }
    int rc =
        ctui_wm_imapc_summaries(&w->c, r->set, on_summary, &s, err, err_cap);
    e->sums = s.m;
    e->n = s.n;
    return rc;
  }
  case CTUI_WM_MAIL_REQ_HEAD:
    e->kind = CTUI_WM_MAIL_EV_HEAD;
    return ctui_wm_imapc_head(&w->c, r->uid, &e->head, err, err_cap);
  case CTUI_WM_MAIL_REQ_SECTIONS: {
    e->kind = CTUI_WM_MAIL_EV_SECTIONS;
    const char *secs[CTUI_WM_MAIL_SECS] = {0};
    int n = r->nsecs < CTUI_WM_MAIL_SECS ? r->nsecs : CTUI_WM_MAIL_SECS;
    for (int i = 0; i < n; i++) {
      secs[i] = r->secs[i];
    }
    e->n = n;
    return ctui_wm_imapc_sections(&w->c, r->uid, secs, n, r->max, e->secs, err,
                                  err_cap);
  }
  case CTUI_WM_MAIL_REQ_STORE:
    e->kind = CTUI_WM_MAIL_EV_STORED;
    if (r->set) {
      return ctui_wm_imapc_store_set(&w->c, r->set, r->add, r->flags, err,
                                     err_cap);
    }
    return ctui_wm_imapc_store(&w->c, r->uid, r->add, r->flags, err, err_cap);
  case CTUI_WM_MAIL_REQ_SEARCH:
    e->kind = CTUI_WM_MAIL_EV_SEARCHED;
    e->mailbox[0] = '\0';
    e->done = 1;
    return search(w, r, err, err_cap);
  case CTUI_WM_MAIL_REQ_MOVE: {
    e->kind = CTUI_WM_MAIL_EV_MOVED;
    CTUI_WM_IMAPC_COPYUID cu;
    if (ctui_wm_imapc_move(&w->c, r->set ? r->set : "", r->dest, &cu, err,
                           err_cap) != 0) {
      return -1;
    }
    e->uids = cu.src;
    e->dst = cu.dst;
    e->nuids = cu.n;
    e->uidvalidity = cu.n ? cu.validity : -1;
    return 0;
  }
  case CTUI_WM_MAIL_REQ_EXPUNGE:
    e->kind = CTUI_WM_MAIL_EV_EXPUNGED;
    return ctui_wm_imapc_expunge(&w->c, r->set ? r->set : "", err, err_cap);
  case CTUI_WM_MAIL_REQ_APPEND:
    e->kind = CTUI_WM_MAIL_EV_APPENDED;
    return ctui_wm_imapc_append(&w->c, r->mailbox, r->flags,
                                r->data ? r->data : "", r->data ? r->len : 0,
                                err, err_cap);
  }
  snprintf(err, err_cap, "an unknown request");
  return -1;
}

static void handle(W *w, const CTUI_WM_MAIL_REQ *r) {
  char err[512] = "";
  /* a search isn't made again: what it found so far was said */
  int tries = r->kind == CTUI_WM_MAIL_REQ_SEARCH ? 1 : 2;
  for (int attempt = 0; attempt < tries; attempt++) {
    if (connect_(w, err, sizeof err) != 0) {
      break;
    }
    CTUI_WM_MAIL_EV *e = ev_new(CTUI_WM_MAIL_EV_ERROR, r);
    if (!e) {
      snprintf(err, sizeof err, "out of memory");
      break;
    }
    if (run(w, r, e, err, sizeof err) == 0) {
      emit(w, e);
      changes(w);
      return;
    }
    ctui_wm_mail_ev_free(e);
    free(e);
    if (refused(err)) {
      break;
    }
    drop(w, err); /* and once more on a new connection */
  }
  CTUI_WM_MAIL_EV *e = ev_new(CTUI_WM_MAIL_EV_ERROR, r);
  if (e) {
    snprintf(e->err, sizeof e->err, "%s", err[0] ? err : "failed");
    emit(w, e);
  }
}

/* the next folder's counts (while nothing else is asked) */
static void status_next(W *w) {
  const char *box = w->todo[w->itodo++];
  if (!strcmp(box, w->home[0] ? w->home : w->selected)) {
    return; /* the open one's are the reader's */
  }
  char err[512];
  CTUI_WM_IMAPC_STATUS st;
  if (ctui_wm_imapc_status(&w->c, box, &st, err, sizeof err) != 0) {
    if (!refused(err)) {
      w->itodo--; /* asked again once connected */
      drop(w, err);
    }
    return;
  }
  CTUI_WM_MAIL_EV *e = ev_new(CTUI_WM_MAIL_EV_STATUS, NULL);
  if (e) {
    snprintf(e->mailbox, sizeof e->mailbox, "%s", box);
    e->messages = st.messages;
    e->unseen = st.unseen;
    emit(w, e);
  }
  changes(w);
}

/* back on the reader's folder after requests about others: selected
 * again, the reader told (it asks what changed meanwhile) */
static void go_home(W *w) {
  char err[512];
  CTUI_WM_MAIL_EV *e = ev_new(CTUI_WM_MAIL_EV_OPENED, NULL);
  if (!e) {
    return;
  }
  snprintf(e->mailbox, sizeof e->mailbox, "%s", w->home);
  e->reopened = 1;
  if (reselect(w, w->home, e, err, sizeof err) != 0) {
    ctui_wm_mail_ev_free(e);
    free(e);
    if (refused(err)) {
      w->home[0] = '\0'; /* gone: the reader hears on its next request */
    } else {
      drop(w, err);
    }
    return;
  }
  emit(w, e);
  changes(w);
}

/* up to ms (-1: forever) for a poke */
static void nap(W *w, int ms) {
  struct pollfd p = {w->s->wake[0], POLLIN, 0};
  poll(&p, 1, ms);
}

/* nothing asked: the open folder watched */
static void wait_idle(W *w) {
  char err[512];
  if (!w->c.conn) {
    /* a folder open but the connection gone: again every poll_ms */
    nap(w, w->selected[0] ? w->s->poll_ms : -1);
    int quit;
    CTUI_WM_MAIL_REQ *q = pop(w, &quit);
    if (q) {
      /* a request came: it connects itself */
      handle(w, q);
      req_free(q);
    } else if (!quit && w->selected[0]) {
      connect_(w, err, sizeof err);
    }
    return;
  }
  if (!w->selected[0]) {
    nap(w, -1);
    return;
  }
  if (ctui_wm_imapc_has(&w->c, "IDLE")) {
    if (ctui_wm_imapc_idle_begin(&w->c, err, sizeof err) != 0) {
      drop(w, err);
      return;
    }
    int r = ctui_wm_imapc_idle_wait(&w->c, w->s->wake[0],
                                    cserve_net_now() + w->s->idle_ms, err,
                                    sizeof err);
    if (r < 0 || ctui_wm_imapc_idle_done(&w->c, err, sizeof err) != 0) {
      drop(w, err);
      return;
    }
  } else {
    struct pollfd p = {w->s->wake[0], POLLIN, 0};
    if (poll(&p, 1, w->s->poll_ms) == 0 &&
        ctui_wm_imapc_cmd(&w->c, err, sizeof err, "NOOP") != 0) {
      drop(w, err);
      return;
    }
  }
  changes(w);
}

void *ctui_wm_mail_session_run(void *arg) {
  W w = {.s = arg, .validity = -1};
  for (;;) {
    drain(&w);
    int quit;
    CTUI_WM_MAIL_REQ *q = pop(&w, &quit);
    if (quit) {
      break;
    }
    if (q) {
      handle(&w, q);
      req_free(q);
      continue;
    }
    if (w.c.conn && w.home[0] && strcmp(w.selected, w.home) != 0) {
      go_home(&w);
      continue;
    }
    if (w.c.conn && w.itodo < w.ntodo) {
      status_next(&w);
      continue;
    }
    /* nothing asked meanwhile: what it was doing is done (its events
     * queued already) */
    pthread_mutex_lock(&w.s->lock);
    if (!w.s->head) {
      w.s->busy = 0;
    }
    pthread_mutex_unlock(&w.s->lock);
    wait_idle(&w);
  }
  if (w.c.conn) {
    ctui_wm_imapc_close(&w.c);
  }
  ctui_wm_mail_token_clear(&w.tok);
  free(w.todo);
  free(w.fl);
  return NULL;
}
