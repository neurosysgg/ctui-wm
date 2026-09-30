/* ctui-mail's b3 (PLAN.md "b3: search, moving, flags"): the search line's
 * query as SEARCH criteria (words, phrases, prefixes, dates, sizes, NOT,
 * OR, 8-bit strings), the IMAP commands behind it against a scripted
 * server (a search with literals, LITERAL+ or waiting for "+", STORE on a
 * set, MOVE with its COPYUID and the COPY fallback, expunging), and a
 * session end to end: a move queued mid-search runs between its folders,
 * a folder refusing the search says so in its event, and the session goes
 * back to the reader's folder once done. */
#define _DEFAULT_SOURCE

#include "mail/imapc.h"
#include "mail/query.h"
#include "mail/session.h"

#include "ctui.h"
#include "ctui_test.h"
#include "imap_fake.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static char g_err[256];

/* --- the query --- */

static long long g_now; /* 2026-09-30 12:00 local */

/* text's criteria as one line, "" with the error in g_err */
static const char *crit(const char *text) {
  static char out[1024];
  CTUI_WM_QUERY q;
  g_err[0] = '\0';
  if (ctui_wm_mail_query_parse(text, g_now, &q, g_err, sizeof g_err) != 0) {
    return "";
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_mail_query_text(&q, &b);
  snprintf(out, sizeof out, "%s", b.s ? b.s : "");
  free(b.s);
  ctui_wm_mail_query_free(&q);
  return out;
}

#define BARE(w) "OR OR OR FROM " w " TO " w " CC " w " SUBJECT " w

static void test_query(void) {
  struct tm tm = {.tm_year = 126,
                  .tm_mon = 8,
                  .tm_mday = 30,
                  .tm_hour = 12,
                  .tm_isdst = -1};
  g_now = (long long)mktime(&tm);
  static const struct {
    const char *in, *out, *what;
  } ok[] = {
      {"anna", BARE("anna"), "a word: From, To, Cc or Subject"},
      {"anna rechnung", BARE("anna") " " BARE("rechnung"), "two words: both"},
      {"\"Anna Berg\"", BARE("\"Anna Berg\""), "a phrase"},
      {"from:\"Anna Berg\" is:unread", "FROM \"Anna Berg\" UNSEEN",
       "a quoted value, is:"},
      {"-subject:x", "NOT SUBJECT x", "negated"},
      {"to:bob", "OR TO bob CC bob", "to: is To or Cc"},
      {"a or b c", "OR " BARE("a") " " BARE("b") " " BARE("c"),
       "or binds the two around it"},
      {"from:a or from:b or from:c", "OR OR FROM a FROM b FROM c", "or chains"},
      {"body:x text:y cc:z", "BODY x TEXT y CC z", "body:, text:, cc:"},
      {"since:2026-09-30 before:2w on:yesterday",
       "SINCE 30-Sep-2026 BEFORE 16-Sep-2026 ON 29-Sep-2026",
       "dates: absolute, weeks ago, yesterday"},
      {"since:3m since:1y since:10d",
       "SINCE 30-Jun-2026 SINCE 30-Sep-2025 "
       "SINCE 20-Sep-2026",
       "months, years, days ago"},
      {"larger:10k smaller:2M larger:5",
       "LARGER 10240 SMALLER 2097152 LARGER 5", "sizes"},
      {"has:attachment", "HEADER Content-Type multipart/mixed",
       "has:attachment, approximately"},
      {"is:forwarded is:flagged is:read", "KEYWORD $Forwarded FLAGGED SEEN",
       "is: forwarded, flagged, read"},
      {"re:foo", BARE("re:foo"), "an unknown prefix is part of the word"},
      {"\"from:x\"", BARE("from:x"), "a quoted prefix is a word"},
      {"or", BARE("or"), "a lone or is a word"},
      {"a or", BARE("a") " " BARE("or"), "a trailing or is a word"},
      {"FROM:Anna IS:Unread", "FROM Anna UNSEEN", "prefixes in any case"},
  };
  for (size_t i = 0; i < sizeof ok / sizeof *ok; i++) {
    const char *got = crit(ok[i].in);
    CTUI_TEST_ASSERT(!strcmp(got, ok[i].out), "query: %s (%s -> \"%s\" %s)",
                     ok[i].what, ok[i].in, got, g_err);
  }
  CTUI_WM_QUERY q;
  CTUI_TEST_ASSERT(ctui_wm_mail_query_parse("from:J\xc3\xbcrgen", g_now, &q,
                                            g_err, sizeof g_err) == 0 &&
                       q.utf8 && q.n == 2,
                   "query: an 8-bit string noticed (CHARSET UTF-8)");
  if (q.n) {
    ctui_wm_mail_query_free(&q);
  }
  CTUI_TEST_ASSERT(
      ctui_wm_mail_query_parse("anna", g_now, &q, g_err, sizeof g_err) == 0 &&
          !q.utf8,
      "query: ASCII needs no CHARSET");
  ctui_wm_mail_query_free(&q);
  static const struct {
    const char *in, *err;
  } bad[] = {
      {"", "nothing"},
      {"   ", "nothing"},
      {"since:friday", "a date"},
      {"since:2026-13-01", "a date"},
      {"is:bogus", "unread"},
      {"from:", "needs"},
      {"larger:10q", "a size"},
      {"has:pictures", "attachment"},
      {"larger:99999999999", "a size"},
  };
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    CTUI_TEST_ASSERT(!crit(bad[i].in)[0] && strstr(g_err, bad[i].err),
                     "query: \"%s\" refused (%s)", bad[i].in, g_err);
  }
}

/* --- the commands --- */

#define ENV                                                                    \
  "ENVELOPE (\"Mon, 1 Sep 2026 10:00:00 +0200\" \"hi\" "                       \
  "((\"Anna\" NIL \"anna\" \"x.de\")) NIL NIL ((NIL NIL \"b\" \"y.de\")) NIL " \
  "NIL NIL NIL)"

static CTUI_WM_IMAPC *open_c(CTUI_WM_IMAPC *c, int port) {
  if (ctui_wm_imapc_open(c, "127.0.0.1", port, CTUI_WM_MAIL_TLS_NONE, 5000,
                         g_err, sizeof g_err) != 0) {
    CTUI_TEST_ASSERT(0, "open (%s)", g_err);
    return NULL;
  }
  return c;
}

static int search(CTUI_WM_IMAPC *c, const char *text, unsigned **u, int *n) {
  *u = NULL;
  *n = 0;
  CTUI_WM_QUERY q;
  if (ctui_wm_mail_query_parse(text, g_now, &q, g_err, sizeof g_err) != 0) {
    return -1;
  }
  int rc = ctui_wm_imapc_search_q(c, &q, u, n, g_err, sizeof g_err);
  ctui_wm_mail_query_free(&q);
  return rc;
}

static void test_imapc(void) {
  int port;
  const STEP steps[] = {
      /* LITERAL+: the literal follows at once */
      {"UID SEARCH CHARSET UTF-8 FROM {7+}", ""},
      {"J\xc3\xbcrgen", "* SEARCH 5 3\r\n$ OK\r\n"},
      {"UID SEARCH " BARE("anna") " FLAGGED", "* SEARCH\r\n$ OK\r\n"},
      {"UID STORE 3,5 +FLAGS.SILENT (\\Flagged)", "$ OK\r\n"},
      {"UID MOVE 3:5 Trash",
       "* OK [COPYUID 77 3:5 10:12] moved\r\n* 3 EXPUNGE\r\n* 3 EXPUNGE\r\n"
       "* 3 EXPUNGE\r\n$ OK done\r\n"},
      {"UID MOVE 1 \"No such\"", "$ NO [TRYCREATE] no such folder\r\n"},
      {"UID STORE 7 +FLAGS.SILENT (\\Deleted)", "$ OK\r\n"},
      {"UID EXPUNGE 7", "* 2 EXPUNGE\r\n$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  pid_t pid =
      imap_server("* OK [CAPABILITY IMAP4rev1 LITERAL+ MOVE UIDPLUS] hi", steps,
                  (int)(sizeof steps / sizeof *steps), &port);
  CTUI_WM_IMAPC c;
  if (!open_c(&c, port)) {
    server_status(pid);
    return;
  }
  unsigned *u;
  int n;
  CTUI_TEST_ASSERT(search(&c, "from:J\xc3\xbcrgen", &u, &n) == 0 && n == 2 &&
                       u[0] == 3 && u[1] == 5,
                   "search: an 8-bit string as a literal (LITERAL+), the UIDs "
                   "ascending (%s)",
                   g_err);
  free(u);
  CTUI_TEST_ASSERT(search(&c, "anna is:flagged", &u, &n) == 0 && n == 0 && !u,
                   "search: ASCII quoted in the line, nothing found");
  CTUI_TEST_ASSERT(ctui_wm_imapc_store_set(&c, "3,5", 1, "\\Flagged", g_err,
                                           sizeof g_err) == 0 &&
                       ctui_wm_imapc_store_set(&c, "3 5", 1, "\\Flagged", g_err,
                                               sizeof g_err) == -1,
                   "STORE on a set; a set that isn't one refused");
  CTUI_WM_IMAPC_COPYUID cu;
  int rc = ctui_wm_imapc_move(&c, "3:5", "Trash", &cu, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(
      rc == 0 && cu.n == 3 && cu.validity == 77 && cu.src[0] == 3 &&
          cu.src[2] == 5 && cu.dst[0] == 10 && cu.dst[2] == 12,
      "MOVE: where they went, from the untagged COPYUID (%s)", g_err);
  ctui_wm_imapc_copyuid_free(&cu);
  CTUI_TEST_ASSERT(
      ctui_wm_imapc_move(&c, "1", "No such", &cu, g_err, sizeof g_err) == -1 &&
          strstr(g_err, "no such folder") && !cu.n,
      "MOVE: refused -> the server's words, no COPYUID");
  CTUI_TEST_ASSERT(ctui_wm_imapc_expunge(&c, "7", g_err, sizeof g_err) == 0,
                   "expunge: \\Deleted, then UID EXPUNGE of just those");
  ctui_wm_imapc_close(&c);
  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "the server got every command as expected");

  /* no LITERAL+, no MOVE, no UIDPLUS: the long ways */
  const STEP plain[] = {
      {"UID SEARCH CHARSET UTF-8 FROM {7}", "+ go ahead\r\n"},
      {"J\xc3\xbcrgen", "* SEARCH 2\r\n$ OK\r\n"},
      {"UID COPY 2 Archiv/2025", "$ OK [COPYUID 5 2 9] copied\r\n"},
      {"UID STORE 2 +FLAGS.SILENT (\\Deleted)", "$ OK\r\n"},
      {"EXPUNGE", "* 1 EXPUNGE\r\n$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  pid = imap_server("* OK [CAPABILITY IMAP4rev1] hi", plain,
                    (int)(sizeof plain / sizeof *plain), &port);
  if (!open_c(&c, port)) {
    server_status(pid);
    return;
  }
  CTUI_TEST_ASSERT(
      search(&c, "from:J\xc3\xbcrgen", &u, &n) == 0 && n == 1 && u[0] == 2,
      "search: a literal waits for the server's \"+\" (%s)", g_err);
  free(u);
  rc = ctui_wm_imapc_move(&c, "2", "Archiv/2025", &cu, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(rc == 0 && cu.n == 1 && cu.dst[0] == 9 && cu.validity == 5,
                   "move without MOVE: COPY (its tagged COPYUID), \\Deleted, "
                   "EXPUNGE (%s)",
                   g_err);
  ctui_wm_imapc_copyuid_free(&cu);
  ctui_wm_imapc_close(&c);
  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "the server got every fallback command as expected");
}

/* --- a session: a search over two folders, a move between them --- */

typedef struct {
  int kind, id, req, done, reopened, expunged, n, nuids;
  long long messages;
  unsigned dst0, uid0;
  char mailbox[64], err[128];
} SEEN;

typedef struct {
  pthread_mutex_t lock;
  SEEN ev[16];
  int n;
  CTUI_WM_MAIL_SESSION *s;
} GOT;

static void on_ev(CTUI_WM_MAIL_EV *e, void *ud) {
  GOT *g = ud;
  pthread_mutex_lock(&g->lock);
  if (g->n < 16) {
    SEEN *v = &g->ev[g->n++];
    v->kind = e->kind;
    v->id = e->id;
    v->req = e->req;
    v->done = e->done;
    v->reopened = e->reopened;
    v->expunged = e->expunged;
    v->n = e->n;
    v->nuids = e->nuids;
    v->messages = e->messages;
    v->dst0 = e->dst && e->nuids ? e->dst[0] : 0;
    v->uid0 = e->sums && e->n ? e->sums[0].uid : 0;
    snprintf(v->mailbox, sizeof v->mailbox, "%s", e->mailbox);
    snprintf(v->err, sizeof v->err, "%s", e->err);
  }
  pthread_mutex_unlock(&g->lock);
  if (e->kind == CTUI_WM_MAIL_EV_OPENED && e->reopened) {
    ctui_wm_mail_session_stop(g->s);
  }
  ctui_wm_mail_ev_free(e);
  free(e);
}

static void test_session(void) {
  int port;
  const STEP steps[] = {
      {"LOGIN a@example.de secret", "$ OK in\r\n"},
      {"SELECT INBOX", "* 3 EXISTS\r\n* OK [UIDVALIDITY 9] v\r\n$ OK\r\n"},
      {"UID SEARCH ALL", "* SEARCH 1 2 3\r\n$ OK\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH\r\n$ OK\r\n"},
      /* the move asked after the search runs before its first folder */
      {"SELECT Archive", "* 2 EXISTS\r\n* OK [UIDVALIDITY 4] v\r\n$ OK\r\n"},
      {"UID MOVE 1 INBOX",
       "* OK [COPYUID 9 1 4] moved\r\n* 1 EXPUNGE\r\n$ OK\r\n"},
      {"SELECT INBOX", "* 4 EXISTS\r\n* OK [UIDVALIDITY 9] v\r\n$ OK\r\n"},
      {"UID SEARCH " BARE("anna"), "* SEARCH 1 3\r\n$ OK\r\n"},
      {"UID FETCH 3 (UID FLAGS ENVELOPE INTERNALDATE RFC822.SIZE)",
       "* 3 FETCH (UID 3 FLAGS () " ENV " RFC822.SIZE 10)\r\n$ OK\r\n"},
      {"SELECT Archive", "* 1 EXISTS\r\n* OK [UIDVALIDITY 4] v\r\n$ OK\r\n"},
      {"UID SEARCH " BARE("anna"), "$ NO [CANNOT] too hard\r\n"},
      /* done: back to the reader's folder */
      {"SELECT INBOX", "* 4 EXISTS\r\n* OK [UIDVALIDITY 9] v\r\n$ OK\r\n"},
      {"UID SEARCH UNSEEN", "* SEARCH 4\r\n$ OK\r\n"},
      {"LOGOUT", "$ OK\r\n"},
  };
  pid_t pid = imap_server("* OK [CAPABILITY IMAP4rev1 IDLE MOVE UIDPLUS] hi",
                          steps, (int)(sizeof steps / sizeof *steps), &port);
  CTUI_WM_MAIL_ACCOUNT a = {0};
  snprintf(a.id, sizeof a.id, "account1");
  snprintf(a.in.type, sizeof a.in.type, "imap");
  snprintf(a.in.host, sizeof a.in.host, "127.0.0.1");
  snprintf(a.in.user, sizeof a.in.user, "a@example.de");
  a.in.port = port;
  a.in.tls = CTUI_WM_MAIL_TLS_NONE;
  a.in.auth = CTUI_WM_MAIL_AUTH_PASSWORD;
  CTUI_WM_MAIL_SESSION s = {
      .a = &a, .index = 0, .secret = "secret", .timeout_ms = 5000};
  GOT g = {.lock = PTHREAD_MUTEX_INITIALIZER, .s = &s};
  s.report = on_ev;
  s.ud = &g;
  ctui_wm_mail_session_init(&s);
  CTUI_WM_MAIL_REQ q = {.kind = CTUI_WM_MAIL_REQ_OPEN, .id = 1, .validity = -1};
  snprintf(q.mailbox, sizeof q.mailbox, "INBOX");
  ctui_wm_mail_session_ask(&s, &q);
  static const char boxes[] = "INBOX\0Archive";
  q = (CTUI_WM_MAIL_REQ){.kind = CTUI_WM_MAIL_REQ_SEARCH,
                         .id = 2,
                         .max = 1,
                         .set = strdup("anna"),
                         .data = malloc(sizeof boxes),
                         .len = sizeof boxes};
  memcpy(q.data, boxes, sizeof boxes);
  ctui_wm_mail_session_ask(&s, &q);
  q = (CTUI_WM_MAIL_REQ){
      .kind = CTUI_WM_MAIL_REQ_MOVE, .id = 3, .set = strdup("1")};
  snprintf(q.mailbox, sizeof q.mailbox, "Archive");
  snprintf(q.dest, sizeof q.dest, "INBOX");
  ctui_wm_mail_session_ask(&s, &q);
  pthread_t th;
  pthread_create(&th, NULL, ctui_wm_mail_session_run, &s);
  pthread_join(th, NULL);
  CTUI_TEST_ASSERT(server_status(pid) == 0,
                   "session: open, the move between the search's folders, "
                   "each folder searched, back to INBOX");
  static const int kinds[] = {
      CTUI_WM_MAIL_EV_STATE,    CTUI_WM_MAIL_EV_OPENED,
      CTUI_WM_MAIL_EV_MOVED,    CTUI_WM_MAIL_EV_CHANGED,
      CTUI_WM_MAIL_EV_SEARCHED, CTUI_WM_MAIL_EV_SEARCHED,
      CTUI_WM_MAIL_EV_SEARCHED, CTUI_WM_MAIL_EV_OPENED};
  int nk = (int)(sizeof kinds / sizeof *kinds);
  int ok = g.n == nk;
  for (int i = 0; ok && i < nk; i++) {
    ok = g.ev[i].kind == kinds[i];
  }
  CTUI_TEST_ASSERT(ok,
                   "session: online, opened, moved, the change there, two "
                   "folders searched, done, reopened (%d events)",
                   g.n);
  if (!ok) {
    ctui_wm_mail_session_free(&s);
    return;
  }
  CTUI_TEST_ASSERT(g.ev[2].id == 3 && g.ev[2].nuids == 1 && g.ev[2].dst0 == 4,
                   "session: MOVED with where it went");
  CTUI_TEST_ASSERT(!strcmp(g.ev[3].mailbox, "Archive") && g.ev[3].expunged == 1,
                   "session: the move's EXPUNGE told as Archive's change");
  CTUI_TEST_ASSERT(g.ev[4].id == 2 && !strcmp(g.ev[4].mailbox, "INBOX") &&
                       g.ev[4].messages == 2 && g.ev[4].n == 1 &&
                       g.ev[4].uid0 == 3 && !g.ev[4].err[0] && !g.ev[4].done,
                   "session: INBOX: 2 hits, the newest one's line (max 1)");
  CTUI_TEST_ASSERT(!strcmp(g.ev[5].mailbox, "Archive") &&
                       strstr(g.ev[5].err, "too hard") && !g.ev[5].done,
                   "session: Archive refused: said in its event, the search "
                   "goes on");
  CTUI_TEST_ASSERT(g.ev[6].done && g.ev[6].id == 2 && !g.ev[6].mailbox[0],
                   "session: the search's last event");
  CTUI_TEST_ASSERT(g.ev[7].reopened && !strcmp(g.ev[7].mailbox, "INBOX"),
                   "session: back on INBOX, the reader told (reopened)");
  ctui_wm_mail_session_free(&s);
}

int main(void) {
  ctui_log_init(E_ERR);
  test_query();
  test_imapc();
  test_session();
  return ctui_test_summary();
}
