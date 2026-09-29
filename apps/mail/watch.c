/* pipe2() */
#define _GNU_SOURCE

#include "watch.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int ctui_wm_mail_watch_init(CTUI_WM_MAIL_WATCH *w) {
  if (!w->timeout_ms) {
    w->timeout_ms = 30000;
  }
  if (!w->idle_ms) {
    w->idle_ms = 25 * 60 * 1000;
  }
  if (!w->poll_ms) {
    w->poll_ms = 3 * 60 * 1000;
  }
  if (!w->backoff_ms) {
    w->backoff_ms = 5000;
  }
  if (!w->backoff_max_ms) {
    w->backoff_max_ms = 5 * 60 * 1000;
  }
  return pipe2(w->wake, O_CLOEXEC | O_NONBLOCK);
}

void ctui_wm_mail_watch_poke(CTUI_WM_MAIL_WATCH *w, char what) {
  (void)!write(w->wake[1], &what, 1);
}

void ctui_wm_mail_watch_free(CTUI_WM_MAIL_WATCH *w) {
  close(w->wake[0]);
  close(w->wake[1]);
  w->wake[0] = w->wake[1] = -1;
}

/* what the pipe holds, the strongest first: 'q', 'r', 'c', or 0 */
static char drain(CTUI_WM_MAIL_WATCH *w) {
  char best = 0, buf[64];
  ssize_t n;
  while ((n = read(w->wake[0], buf, sizeof buf)) > 0) {
    for (ssize_t i = 0; i < n; i++) {
      if (buf[i] == 'q' || (buf[i] == 'r' && best != 'q') ||
          (buf[i] == 'c' && !best)) {
        best = buf[i];
      }
    }
  }
  return best;
}

/* up to ms for a poke: what it was, or 0 */
static char nap(CTUI_WM_MAIL_WATCH *w, int ms) {
  long until = ctui_wm_net_now() + ms;
  for (;;) {
    long left = until - ctui_wm_net_now();
    if (left <= 0) {
      return 0;
    }
    struct pollfd p = {w->wake[0], POLLIN, 0};
    if (poll(&p, 1, (int)left) > 0) {
      char c = drain(w);
      if (c) {
        return c;
      }
    }
  }
}

static void report(CTUI_WM_MAIL_WATCH *w, CTUI_WM_MAIL_WATCH_EVENT *e) {
  e->account = w->index;
  if (w->report) {
    w->report(e, w->ud);
  }
}

static void report_error(CTUI_WM_MAIL_WATCH *w, const char *err, int retry) {
  CTUI_WM_MAIL_WATCH_EVENT e = {.kind = CTUI_WM_MAIL_WATCH_ERROR,
                                .retry_ms = retry};
  snprintf(e.err, sizeof e.err, "%s", err);
  ctui_logf(E_WRN, "[CTUI_WM:MAIL] %s: %s (again in %d s)", w->a->id, err,
            retry / 1000);
  report(w, &e);
}

/* what a session carries over to the next one */
typedef struct {
  unsigned hi;         /* the highest UID looked at */
  int have_hi;         /* 0 until the first look */
  long long validity;  /* INBOX's UIDVALIDITY (-1: not known) */
  long long messages;  /* its count, as EXISTS/EXPUNGE keep it */
} SEEN;

static void on_untagged(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r,
                        void *ud) {
  (void)s;
  SEEN *seen = ud;
  if (r->data.n >= 2 && ctui_wm_imap_is(&r->data.items[1], "EXISTS")) {
    seen->messages = ctui_wm_imap_num(&r->data.items[0]);
  } else if (r->data.n >= 2 &&
             ctui_wm_imap_is(&r->data.items[1], "EXPUNGE") &&
             seen->messages > 0) {
    seen->messages--;
  }
}

/* the unseen UIDs looked at: counts reported, new mail's envelopes
 * fetched and reported. 0, or -1 */
static int look(CTUI_WM_MAIL_WATCH *w, CTUI_WM_IMAPC *c, SEEN *seen,
                char *err, size_t err_cap) {
  unsigned *uids;
  int n;
  if (ctui_wm_imapc_search(c, "UNSEEN", &uids, &n, err, err_cap) != 0) {
    return -1;
  }
  int fresh = 0;
  unsigned top = n ? uids[n - 1] : 0;
  if (seen->have_hi) {
    for (int i = n - 1; i >= 0 && uids[i] > seen->hi; i--) {
      fresh++;
    }
  }
  CTUI_WM_MAIL_WATCH_EVENT e = {.kind = CTUI_WM_MAIL_WATCH_COUNTS,
                                .unseen = n,
                                .messages = seen->messages,
                                .idle = ctui_wm_imapc_has(c, "IDLE")};
  report(w, &e);
  if (fresh) {
    /* the newest few, newest first */
    int k = fresh < CTUI_WM_MAIL_WATCH_SHOWN ? fresh : CTUI_WM_MAIL_WATCH_SHOWN;
    unsigned want[CTUI_WM_MAIL_WATCH_SHOWN] = {0};
    for (int i = 0; i < k; i++) {
      want[i] = uids[n - 1 - i];
    }
    CTUI_WM_IMAPC_ENVELOPE got[CTUI_WM_MAIL_WATCH_SHOWN];
    int ng = 0;
    if (ctui_wm_imapc_envelopes(c, want, k, got, &ng, err, err_cap) != 0) {
      free(uids);
      return -1;
    }
    CTUI_WM_MAIL_WATCH_EVENT ne = {.kind = CTUI_WM_MAIL_WATCH_NEW,
                                   .fresh = fresh};
    for (int i = 0; i < k; i++) {
      for (int j = 0; j < ng; j++) {
        if (got[j].uid == want[i]) {
          ne.mail[ne.n_mail++] = got[j];
        }
      }
    }
    ctui_logf(E_INF, "[CTUI_WM:MAIL] %s: %d new", w->a->id, fresh);
    report(w, &ne);
  }
  if (top > seen->hi) {
    seen->hi = top;
  }
  seen->have_hi = 1;
  free(uids);
  return 0;
}

/* one logged-in session: 'q' (quit) or 'r' (reconnect) when poked, -1
 * with why in err when it fails */
static int session(CTUI_WM_MAIL_WATCH *w, CTUI_WM_IMAPC *c, SEEN *seen,
                   char *err, size_t err_cap) {
  c->untagged = on_untagged;
  c->ud = seen;
  CTUI_WM_IMAPC_STATUS st;
  if (ctui_wm_imapc_examine(c, "INBOX", &st, err, err_cap) != 0) {
    return -1;
  }
  if (st.uidvalidity != seen->validity) {
    /* UIDs renumbered (or the first time): nothing to compare with */
    seen->validity = st.uidvalidity;
    seen->have_hi = 0;
    seen->hi = 0;
  }
  seen->messages = st.messages;
  int idle = ctui_wm_imapc_has(c, "IDLE");
  for (;;) {
    if (look(w, c, seen, err, err_cap) != 0) {
      return -1;
    }
    char poke;
    if (idle) {
      if (ctui_wm_imapc_idle_begin(c, err, err_cap) != 0) {
        return -1;
      }
      int r = ctui_wm_imapc_idle_wait(c, w->wake[0],
                                      ctui_wm_net_now() + w->idle_ms, err,
                                      err_cap);
      if (r < 0) {
        return -1;
      }
      poke = r == 2 ? drain(w) : 0;
      if (poke == 'r') {
        return 'r';
      }
      if (ctui_wm_imapc_idle_done(c, err, err_cap) != 0) {
        return -1;
      }
    } else {
      poke = nap(w, w->poll_ms);
      if (poke == 'r') {
        return 'r';
      }
      /* changes come with any command's answer */
      if (poke != 'q' &&
          ctui_wm_imapc_cmd(c, err, err_cap, "NOOP") != 0) {
        return -1;
      }
    }
    if (poke == 'q') {
      return 'q';
    }
  }
}

void *ctui_wm_mail_watch_run(void *arg) {
  CTUI_WM_MAIL_WATCH *w = arg;
  CTUI_WM_MAIL_TOKEN tok = {0};
  SEEN seen = {.validity = -1};
  int backoff = w->backoff_ms;
  char err[512];
  for (;;) {
    if (drain(w) == 'q') {
      break;
    }
    CTUI_WM_IMAPC c;
    long t0 = ctui_wm_net_now();
    int rc = -1;
    if (ctui_wm_mail_login(w->a, w->secret, w->scope, w->oauth, w->timeout_ms,
                           &tok, &c, NULL, NULL, err, sizeof err) == 0) {
      /* a dead peer noticed within minutes, not hours */
      ctui_wm_conn_keepalive(c.conn, 60);
      rc = session(w, &c, &seen, err, sizeof err);
      ctui_wm_imapc_close(&c);
    }
    if (rc == 'q') {
      break;
    }
    if (rc == 'r') {
      backoff = w->backoff_ms;
      continue;
    }
    if (ctui_wm_net_now() - t0 > 60000) {
      backoff = w->backoff_ms;
    }
    report_error(w, err, backoff);
    char poke = nap(w, backoff);
    if (poke == 'q') {
      break;
    }
    if (!poke) {
      backoff = backoff * 2 < w->backoff_max_ms ? backoff * 2
                                                : w->backoff_max_ms;
    }
  }
  ctui_wm_mail_token_clear(&tok);
  CTUI_WM_MAIL_WATCH_EVENT e = {.kind = CTUI_WM_MAIL_WATCH_STOPPED};
  report(w, &e);
  return NULL;
}
