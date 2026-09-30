/* ctui-mail's sending (PLAN.md "Sending, planned", c2): SMTP replies and
 * capabilities, DATA's dot-stuffing, address lists, the message as built
 * (headers, encoded words, folding, 7bit / quoted-printable, Bcc only in
 * the envelope, References), replies' and forwards' subjects, recipients
 * and bodies; then smtpc against a scripted server on plugins/net's
 * listener -- AUTH PLAIN, LOGIN, an XOAUTH2 challenge, STARTTLS (the test
 * CA through SSL_CERT_FILE), a refused recipient, no STARTTLS offered, a
 * size limit; a whole send (send.c) with a password and with OAuth2's
 * token fetched first; drafts kept and read back. */
#define _DEFAULT_SOURCE

#include "mail/b64.h"
#include "mail/compose.h"
#include "mail/drafts.h"
#include "mail/send.h"
#include "mail/smtp.h"
#include "mail/smtpc.h"

#include "conn.h"
#include "listen.h"

#include "ctui.h"
#include "ctui_test.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_err[512];

static void test_replies(void) {
  CTUI_WM_SMTP_REPLY r = {0};
  int a = ctui_wm_smtp_reply_line(&r, "250-mx.example greets you", g_err,
                                  sizeof g_err);
  int b = ctui_wm_smtp_reply_line(&r, "250-SIZE 35882577", g_err,
                                  sizeof g_err);
  int c = ctui_wm_smtp_reply_line(&r, "250-AUTH=PLAIN LOGIN", g_err,
                                  sizeof g_err);
  int d = ctui_wm_smtp_reply_line(&r, "250-STARTTLS", g_err, sizeof g_err);
  int e = ctui_wm_smtp_reply_line(&r, "250 8BITMIME", g_err, sizeof g_err);
  CTUI_TEST_ASSERT(a == 0 && b == 0 && c == 0 && d == 0 && e == 1 &&
                       r.code == 250 && r.lines == 5 && r.done,
                   "a multi-line reply gathered");
  CTUI_WM_SMTP_CAPS caps;
  ctui_wm_smtp_caps(&r, &caps);
  CTUI_TEST_ASSERT(caps.size == 35882577 && caps.starttls && caps.eightbit &&
                       caps.auth == (CTUI_WM_SMTP_AUTH_PLAIN |
                                     CTUI_WM_SMTP_AUTH_LOGIN) &&
                       !caps.smtputf8,
                   "EHLO's capabilities (the old AUTH= form too)");
  memset(&r, 0, sizeof r);
  ctui_wm_smtp_reply_line(&r, "550 5.1.1 <x@y>: Recipient address rejected",
                          g_err, sizeof g_err);
  CTUI_TEST_ASSERT(r.code == 550 && !strcmp(r.enh, "5.1.1") &&
                       !strcmp(r.text, "<x@y>: Recipient address rejected"),
                   "an enhanced status code split off");
  memset(&r, 0, sizeof r);
  ctui_wm_smtp_reply_line(&r, "250-one", g_err, sizeof g_err);
  CTUI_TEST_ASSERT(
      ctui_wm_smtp_reply_line(&r, "251 two", g_err, sizeof g_err) == -1 &&
          ctui_wm_smtp_reply_line(&r, "* OK imap", g_err, sizeof g_err) == -1,
      "a code changing mid-reply, and not SMTP, refused");
  memset(&r, 0, sizeof r);
  CTUI_TEST_ASSERT(ctui_wm_smtp_reply_line(&r, "220", g_err, sizeof g_err) ==
                           1 &&
                       r.code == 220,
                   "a bare code is a whole reply");
  size_t n;
  char *dd = ctui_wm_smtp_data(".hidden\n..two\nplain\r\nlast", 25, &n);
  CTUI_TEST_ASSERT(dd && n == strlen(dd) &&
                       !strcmp(dd, "..hidden\r\n...two\r\nplain\r\nlast\r\n."
                                   "\r\n"),
                   "DATA: dots doubled, line ends CRLF, ended by a dot");
  free(dd);
  dd = ctui_wm_smtp_data("", 0, &n);
  CTUI_TEST_ASSERT(dd && !strcmp(dd, ".\r\n"), "an empty body: just the dot");
  free(dd);
}

static void test_addrs(void) {
  CTUI_WM_MAIL_ADDR *v;
  int n;
  CTUI_TEST_ASSERT(
      ctui_wm_mail_addrs("Anna Berg <anna@x.org>, b@y.de; \"Berg, Bob\" "
                         "<bob@z.test> ,, \"Q \\\"x\\\"\" <q@q.q>",
                         &v, &n, g_err, sizeof g_err) == 0 &&
          n == 4 && !strcmp(v[0].name, "Anna Berg") &&
          !strcmp(v[0].addr, "anna@x.org") && !v[1].name[0] &&
          !strcmp(v[1].addr, "b@y.de") && !strcmp(v[2].name, "Berg, Bob") &&
          !strcmp(v[3].name, "Q \"x\""),
      "a list as typed: names, quotes, commas and semicolons");
  free(v);
  CTUI_TEST_ASSERT(ctui_wm_mail_addrs("a@b.c, nope, c@d.e", &v, &n, g_err,
                                      sizeof g_err) == -1 &&
                       strstr(g_err, "\"nope\""),
                   "an entry that isn't an address named (%s)", g_err);
  static const char *const BAD[] = {"a b@c.d", "@x.y", "a@", "a@@b",
                                    "<a@b> tail", "a@b.", "x <a@b.c"};
  int bad = 0;
  for (size_t i = 0; i < sizeof BAD / sizeof *BAD; i++) {
    bad += ctui_wm_mail_addrs(BAD[i], &v, &n, g_err, sizeof g_err) == -1;
  }
  CTUI_TEST_ASSERT(bad == (int)(sizeof BAD / sizeof *BAD),
                   "not addresses refused (%d of %zu)", bad,
                   sizeof BAD / sizeof *BAD);
  CTUI_TEST_ASSERT(ctui_wm_mail_addrs("  ", &v, &n, g_err, sizeof g_err) ==
                           0 &&
                       n == 0 && !v,
                   "blank: no addresses");
  CTUI_WM_BUF b = {0};
  CTUI_WM_MAIL_ADDR a = {"Berg, Anna", "a@x.org"};
  ctui_wm_mail_addr_format(&a, &b);
  CTUI_WM_MAIL_ADDR u = {"Jürgen", "j@x.de"};
  ctui_wm_buf_add(&b, " | ", 3);
  ctui_wm_mail_addr_format(&u, &b);
  CTUI_TEST_ASSERT(!strcmp(b.s, "\"Berg, Anna\" <a@x.org> | "
                                "=?UTF-8?B?SsO8cmdlbg==?= <j@x.de>"),
                   "names quoted, or encoded: %s", b.s);
  free(b.s);
}

static const char *header_value(const char *msg, const char *name,
                                char *out, size_t cap) {
  size_t nl = strlen(name);
  for (const char *p = msg; *p && strncmp(p, "\r\n", 2);) {
    const char *e = strstr(p, "\r\n");
    if (!e) {
      break;
    }
    if (!strncmp(p, name, nl) && p[nl] == ':') {
      while (e && (e[2] == ' ' || e[2] == '\t')) {
        e = strstr(e + 2, "\r\n");
      }
      if (!e) {
        break;
      }
      snprintf(out, cap, "%.*s", (int)(e - p - nl - 2), p + nl + 2);
      return out;
    }
    p = e + 2;
  }
  return NULL;
}

static void test_build(void) {
  CTUI_WM_MAIL_OUT o = {
      .from_name = "Me Myself",
      .from_addr = "me@example.test",
      .to = "Anna Berg <anna@example.org>, bob@example.org",
      .cc = "anna@example.org, Carl <carl@example.org>",
      .bcc = "secret@example.org",
      .subject = "Grüße aus Köln – ein sehr langer Betreff, der über mehrere "
                 "kodierte Wörter gehen muss",
      .body = "Hallo Anna,\n\nschön = gut. Trailing space \n.dot line\n",
      .in_reply_to = "<orig@x>",
      .references = "<a@x> <b@x>",
      .date = 1790000000,
      .msgid = "<fixed@example.test>"};
  CTUI_WM_MAIL_BUILT b;
  CTUI_TEST_ASSERT(ctui_wm_mail_build(&o, &b, g_err, sizeof g_err) == 0,
                   "built (%s)", g_err);
  char v[1024];
  CTUI_TEST_ASSERT(b.nrcpt == 4 && !strcmp(b.rcpt[0], "anna@example.org") &&
                       !strcmp(b.rcpt[2], "carl@example.org") &&
                       !strcmp(b.rcpt[3], "secret@example.org"),
                   "the envelope: To, Cc, Bcc, each once (%d)", b.nrcpt);
  CTUI_TEST_ASSERT(!strstr(b.msg, "secret@") && !strstr(b.msg, "Bcc:"),
                   "Bcc only in the envelope");
  CTUI_TEST_ASSERT(header_value(b.msg, "From", v, sizeof v) &&
                       !strcmp(v, "Me Myself <me@example.test>"),
                   "From: %s", v);
  CTUI_TEST_ASSERT(header_value(b.msg, "Message-ID", v, sizeof v) &&
                       !strcmp(v, "<fixed@example.test>") &&
                       header_value(b.msg, "References", v, sizeof v) &&
                       !strcmp(v, "<a@x> <b@x> <orig@x>") &&
                       header_value(b.msg, "In-Reply-To", v, sizeof v),
                   "In-Reply-To, References: the chain and the one answered");
  const char *subj = strstr(b.msg, "Subject: ");
  CTUI_TEST_ASSERT(subj && !strncmp(subj + 9, "=?UTF-8?B?", 10) &&
                       strstr(subj, "?=\r\n =?UTF-8?B?"),
                   "a long non-ASCII subject: encoded words, folded");
  int longest = 0, cur = 0;
  for (const char *c = b.msg; *c; c++) {
    cur = *c == '\n' ? 0 : cur + 1;
    longest = cur > longest ? cur : longest;
  }
  CTUI_TEST_ASSERT(longest <= 78, "no line past 78 (%d)", longest);
  CTUI_TEST_ASSERT(strstr(b.msg, "Content-Transfer-Encoding: "
                                 "quoted-printable") &&
                       strstr(b.msg, "sch=C3=B6n =3D gut. Trailing space=20"
                                     "\r\n.dot line\r\n"),
                   "8-bit text: quoted-printable, a trailing blank escaped");
  ctui_wm_mail_built_free(&b);

  char body[3000] = "";
  for (int i = 0; i < 40; i++) {
    strcat(body, "word word ");
  }
  o = (CTUI_WM_MAIL_OUT){.from_addr = "me@example.test",
                         .to = "a@b.c",
                         .subject = "plain",
                         .body = "just ascii\n",
                         .date = 1790000000};
  ctui_wm_mail_build(&o, &b, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(strstr(b.msg, "Content-Transfer-Encoding: 7bit") &&
                       strstr(b.msg, "\r\n\r\njust ascii\r\n") &&
                       header_value(b.msg, "Message-ID", v, sizeof v) &&
                       strstr(v, "@example.test>") && !strstr(b.msg, "In-Re"),
                   "ASCII: 7bit; a Message-ID made at our domain");
  ctui_wm_mail_built_free(&b);
  o.body = body;
  ctui_wm_mail_build(&o, &b, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(strstr(b.msg, "Content-Transfer-Encoding: 7bit"),
                   "a 400-byte line is still 7bit (998 at most)");
  ctui_wm_mail_built_free(&b);
  char many[2000] = "";
  for (int i = 0; i < 12; i++) {
    char one[64];
    snprintf(one, sizeof one, "%sPerson Number %d <p%d@example.org>",
             i ? ", " : "", i, i);
    strcat(many, one);
  }
  o.to = many;
  o.body = "x";
  ctui_wm_mail_build(&o, &b, g_err, sizeof g_err);
  longest = 0;
  cur = 0;
  for (const char *c = b.msg; *c; c++) {
    cur = *c == '\n' ? 0 : cur + 1;
    longest = cur > longest ? cur : longest;
  }
  CTUI_TEST_ASSERT(b.nrcpt == 12 && longest <= 78,
                   "a long To folded between addresses (%d)", longest);
  ctui_wm_mail_built_free(&b);
  o.to = "\"Evil\nBcc: x\" <a@b.c>";
  o.subject = "Hi\r\nBcc: victim@example.org";
  ctui_wm_mail_build(&o, &b, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(b.msg && !strstr(b.msg, "\nBcc:") &&
                       strstr(b.msg, "Subject: Hi  Bcc: victim"),
                   "line breaks in a subject or a name can't start a header");
  ctui_wm_mail_built_free(&b);
  o.subject = "plain";
  o.to = "";
  CTUI_TEST_ASSERT(ctui_wm_mail_build(&o, &b, g_err, sizeof g_err) == -1 &&
                       strstr(g_err, "no recipient"),
                   "no recipient refused");
  o.to = "a@b.c";
  o.cc = "not one";
  CTUI_TEST_ASSERT(ctui_wm_mail_build(&o, &b, g_err, sizeof g_err) == -1 &&
                       !strncmp(g_err, "Cc: ", 4),
                   "a bad Cc named as the Cc's (%s)", g_err);
}

static void test_replies_forwards(void) {
  char s[256];
  ctui_wm_mail_re_subject("Re: AW: re:Termin", 0, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "Re: Termin"), "Re: once (%s)", s);
  ctui_wm_mail_re_subject("Termin", 1, s, sizeof s);
  char t[256];
  ctui_wm_mail_re_subject("Fwd: Termin", 1, t, sizeof t);
  CTUI_TEST_ASSERT(!strcmp(s, "Fwd: Termin") && !strcmp(t, "Fwd: Termin"),
                   "Fwd: once");
  CTUI_WM_MAIL_HEAD h = {.from = "Anna Berg <anna@example.org>",
                         .to = "Me Myself <me@example.test>, "
                               "bob@example.org",
                         .cc = "Carl <carl@example.org>, me@example.test",
                         .reply_to = "",
                         .subject = "Termin",
                         .date = 1790000000};
  CTUI_WM_BUF to = {0}, cc = {0};
  ctui_wm_mail_reply_to(&h, "me@example.test", 0, &to, &cc);
  CTUI_TEST_ASSERT(to.s && !strcmp(to.s, "Anna Berg <anna@example.org>") &&
                       !cc.s,
                   "reply: the sender");
  free(to.s);
  to = (CTUI_WM_BUF){0};
  ctui_wm_mail_reply_to(&h, "me@example.test", 1, &to, &cc);
  CTUI_TEST_ASSERT(cc.s && !strcmp(cc.s, "bob@example.org, Carl "
                                         "<carl@example.org>"),
                   "reply all: the others, us left out (%s)",
                   cc.s ? cc.s : "");
  free(to.s);
  free(cc.s);
  to = cc = (CTUI_WM_BUF){0};
  h.reply_to = "List <list@example.org>";
  ctui_wm_mail_reply_to(&h, "me@example.test", 0, &to, &cc);
  CTUI_TEST_ASSERT(to.s && !strcmp(to.s, "List <list@example.org>"),
                   "Reply-To wins");
  free(to.s);
  to = (CTUI_WM_BUF){0};
  to = (CTUI_WM_BUF){0};
  CTUI_WM_MAIL_HEAD jm = {.from = "Jürgen Müller <jm@example.de>",
                          .to = "\"Berg, Anna\" <anna@example.org>",
                          .cc = "",
                          .reply_to = ""};
  ctui_wm_mail_reply_to(&jm, "me@example.test", 1, &to, &cc);
  CTUI_TEST_ASSERT(to.s && !strcmp(to.s, "Jürgen Müller <jm@example.de>") &&
                       cc.s && !strcmp(cc.s, "\"Berg, Anna\" "
                                             "<anna@example.org>"),
                   "the lists read as typed: UTF-8 names, quoted commas "
                   "(%s | %s)",
                   to.s ? to.s : "", cc.s ? cc.s : "");
  free(to.s);
  free(cc.s);
  to = cc = (CTUI_WM_BUF){0};
  CTUI_WM_MAIL_HEAD mine = {.from = "Me <me@example.test>",
                            .to = "Anna <anna@example.org>",
                            .cc = "",
                            .reply_to = ""};
  ctui_wm_mail_reply_to(&mine, "ME@example.test", 0, &to, &cc);
  CTUI_TEST_ASSERT(to.s && !strcmp(to.s, "Anna <anna@example.org>"),
                   "a reply to our own mail: its recipients again");
  free(to.s);
  char *q = ctui_wm_mail_quote("Hi,\n> earlier\n\nbye\n\n", "Anna Berg", 0);
  CTUI_TEST_ASSERT(q && !strcmp(q, "\n\nAnna Berg wrote:\n> Hi,\n>> earlier\n"
                                   ">\n> bye\n"),
                   "quoted: \"> \", \">\" before a quote and an empty line");
  free(q);
  char *f = ctui_wm_mail_forward_body(&h, "the text");
  CTUI_TEST_ASSERT(f && strstr(f, "-------- Forwarded Message --------\n"
                                  "Subject: Termin\nDate: ") &&
                       strstr(f, "From: Anna Berg <anna@example.org>\nTo: ") &&
                       strstr(f, "\n\nthe text"),
                   "a forward: the original's headers, its text");
  free(f);
}

/* --- smtpc against a scripted server --- */

typedef struct {
  const char *ehlo;   /* EHLO's lines after the first, '\n' between */
  int tls_ok;         /* STARTTLS goes through */
  CTUI_WM_TLS_SERVER *tls;
  const char *reject; /* a recipient refused */
  int oauth_challenge;
  /* what it saw */
  char auth[256];
  char from[256], rcpts[512], data[4096];
  int starttls_done, rset, quit;
} FAKE;

static int say(CTUI_WM_CONN *c, const char *s) {
  char err[128];
  return ctui_wm_conn_write(c, s, strlen(s), err, sizeof err);
}

static void fake_ehlo(CTUI_WM_CONN *c, FAKE *f) {
  char out[1024];
  size_t o = (size_t)snprintf(out, sizeof out, "250%sfake\r\n",
                              f->ehlo[0] ? "-" : " ");
  for (const char *l = f->ehlo; *l;) {
    size_t k = strcspn(l, "\n");
    o += (size_t)snprintf(out + o, sizeof out - o, "250%c%.*s\r\n",
                          l[k] ? '-' : ' ', (int)k, l);
    l += k + (l[k] == '\n');
  }
  say(c, out);
}

static void on_fake(CTUI_WM_CONN *c, const char *peer, void *ud) {
  (void)peer;
  FAKE *f = ud;
  char err[256];
  say(c, "220 fake ESMTP\r\n");
  for (;;) {
    const char *line;
    if (ctui_wm_conn_line(c, &line, 4096, err, sizeof err) < 0) {
      break;
    }
    char l[4096];
    snprintf(l, sizeof l, "%s", line);
    if (!strncmp(l, "EHLO", 4)) {
      fake_ehlo(c, f);
    } else if (!strcmp(l, "STARTTLS")) {
      say(c, "220 2.0.0 go\r\n");
      if (ctui_wm_conn_accept_tls(c, f->tls, err, sizeof err) != 0) {
        break;
      }
      f->starttls_done = 1;
    } else if (!strncmp(l, "AUTH PLAIN ", 11)) {
      unsigned char raw[256];
      raw[ctui_wm_mail_b64_decode(l + 11, strlen(l + 11), raw)] = '\0';
      snprintf(f->auth, sizeof f->auth, "PLAIN %s/%s", raw + 1,
               raw + 2 + strlen((char *)raw + 1));
      say(c, "235 2.7.0 ok\r\n");
    } else if (!strcmp(l, "AUTH LOGIN")) {
      say(c, "334 VXNlcm5hbWU6\r\n");
      char user[128] = "", pass[128] = "";
      if (ctui_wm_conn_line(c, &line, 4096, err, sizeof err) < 0) {
        break;
      }
      user[ctui_wm_mail_b64_decode(line, strlen(line), (unsigned char *)user)] =
          '\0';
      say(c, "334 UGFzc3dvcmQ6\r\n");
      if (ctui_wm_conn_line(c, &line, 4096, err, sizeof err) < 0) {
        break;
      }
      pass[ctui_wm_mail_b64_decode(line, strlen(line), (unsigned char *)pass)] =
          '\0';
      snprintf(f->auth, sizeof f->auth, "LOGIN %s/%s", user, pass);
      say(c, "235 2.7.0 ok\r\n");
    } else if (!strncmp(l, "AUTH XOAUTH2 ", 13)) {
      char raw[512];
      raw[ctui_wm_mail_b64_decode(l + 13, strlen(l + 13),
                                  (unsigned char *)raw)] = '\0';
      for (char *p = raw; *p; p++) {
        *p = *p == '\001' ? '|' : *p;
      }
      snprintf(f->auth, sizeof f->auth, "XOAUTH2 %s", raw);
      if (f->oauth_challenge) {
        say(c, "334 eyJzdGF0dXMiOiI0MDEifQ==\r\n");
        if (ctui_wm_conn_line(c, &line, 4096, err, sizeof err) < 0) {
          break;
        }
        say(c, "535 5.7.8 Username and Password not accepted\r\n");
      } else {
        say(c, "235 2.7.0 ok\r\n");
      }
    } else if (!strncmp(l, "MAIL FROM:", 10)) {
      snprintf(f->from, sizeof f->from, "%s", l + 10);
      say(c, "250 2.1.0 ok\r\n");
    } else if (!strncmp(l, "RCPT TO:", 8)) {
      if (f->reject && strstr(l, f->reject)) {
        say(c, "550 5.1.1 no such user\r\n");
      } else {
        size_t have = strlen(f->rcpts);
        snprintf(f->rcpts + have, sizeof f->rcpts - have, "%s", l + 8);
        say(c, "250 2.1.5 ok\r\n");
      }
    } else if (!strcmp(l, "DATA")) {
      say(c, "354 go on\r\n");
      for (;;) {
        if (ctui_wm_conn_line(c, &line, 4096, err, sizeof err) < 0) {
          return;
        }
        if (!strcmp(line, ".")) {
          break;
        }
        strncat(f->data, line, sizeof f->data - strlen(f->data) - 2);
        strcat(f->data, "\n");
      }
      say(c, "250 2.0.0 queued as 7\r\n");
    } else if (!strcmp(l, "RSET")) {
      f->rset = 1;
      say(c, "250 2.0.0 ok\r\n");
    } else if (!strcmp(l, "QUIT")) {
      f->quit = 1;
      say(c, "221 2.0.0 bye\r\n");
      break;
    } else {
      say(c, "500 5.5.2 what\r\n");
    }
  }
  ctui_wm_conn_close(c);
}

typedef struct {
  CTUI_WM_LISTEN *l;
  int stop[2];
  pthread_t th;
} SERVER;

static void *serve_run(void *arg) {
  SERVER *s = arg;
  char err[128];
  ctui_wm_listen_serve(&s->l, 1, s->stop[0], err, sizeof err);
  return NULL;
}

static void server_start(SERVER *s, FAKE *f) {
  s->l = ctui_wm_listen_new("127.0.0.1", 0, on_fake, f, g_err, sizeof g_err);
  if (pipe(s->stop) != 0 || !s->l) {
    return;
  }
  pthread_create(&s->th, NULL, serve_run, s);
}

static void server_stop(SERVER *s) {
  ssize_t w = write(s->stop[1], "x", 1);
  (void)w;
  pthread_join(s->th, NULL);
  for (int i = 0; i < 100 && ctui_wm_listen_active(); i++) {
    usleep(10000);
  }
  ctui_wm_listen_free(s->l);
  close(s->stop[0]);
  close(s->stop[1]);
}

static void test_session(void) {
  FAKE f = {.ehlo = "SIZE 100000\nAUTH PLAIN LOGIN XOAUTH2\n8BITMIME"};
  SERVER sv = {0};
  server_start(&sv, &f);
  CTUI_WM_SMTPC s;
  const char *rc[] = {"anna@example.org", "bob@example.org"};
  const char *msg = "Subject: hi\r\n\r\n.dot\r\nok\r\n";
  int ok = ctui_wm_smtpc_open(&s, "127.0.0.1", sv.l->port,
                              CTUI_WM_MAIL_TLS_NONE, "me.test", 3000, g_err,
                              sizeof g_err) == 0 &&
           ctui_wm_smtpc_login(&s, CTUI_WM_MAIL_AUTH_PASSWORD, "me", "pw",
                               g_err, sizeof g_err) == 0 &&
           ctui_wm_smtpc_send(&s, "me@example.test", rc, 2, msg, strlen(msg),
                              g_err, sizeof g_err) == 0;
  ctui_wm_smtpc_close(&s);
  CTUI_TEST_ASSERT(ok && !strcmp(f.auth, "PLAIN me/pw") &&
                       !strcmp(f.from, "<me@example.test> SIZE=25") &&
                       !strcmp(f.rcpts, "<anna@example.org><bob@example.org>") &&
                       !strcmp(f.data, "Subject: hi\n\n..dot\nok\n") && f.quit,
                   "sent: AUTH PLAIN, MAIL with SIZE, both RCPTs, DATA "
                   "stuffed, QUIT (%s)",
                   g_err);
  server_stop(&sv);

  f = (FAKE){.ehlo = "AUTH LOGIN\nSTARTTLS"};
  f.tls = ctui_wm_tls_server_new("tests/data/pki/server.crt",
                                 "tests/data/pki/server.key", NULL, g_err,
                                 sizeof g_err);
  server_start(&sv, &f);
  const char *one[] = {"anna@example.org"};
  const char *utf = "Subject: x\r\n\r\nschön\r\n";
  ok = ctui_wm_smtpc_open(&s, "localhost", sv.l->port,
                          CTUI_WM_MAIL_TLS_STARTTLS, "me.test", 3000, g_err,
                          sizeof g_err) == 0 &&
       ctui_wm_smtpc_login(&s, CTUI_WM_MAIL_AUTH_PASSWORD, "me", "pw", g_err,
                           sizeof g_err) == 0 &&
       ctui_wm_smtpc_send(&s, "me@example.test", one, 1, utf, strlen(utf),
                          g_err, sizeof g_err) == 0;
  ctui_wm_smtpc_close(&s);
  CTUI_TEST_ASSERT(ok && f.starttls_done && !strcmp(f.auth, "LOGIN me/pw") &&
                       !strcmp(f.from, "<me@example.test>"),
                   "STARTTLS (the test CA), AUTH LOGIN; no 8BITMIME asked "
                   "for when not offered (%s)",
                   g_err);

  f.reject = "bob@";
  f.rcpts[0] = '\0';
  ok = ctui_wm_smtpc_open(&s, "localhost", sv.l->port,
                          CTUI_WM_MAIL_TLS_STARTTLS, "me.test", 3000, g_err,
                          sizeof g_err) == 0;
  int sent = ok ? ctui_wm_smtpc_send(&s, "me@example.test", rc, 2, msg,
                                     strlen(msg), g_err, sizeof g_err)
                : 0;
  ctui_wm_smtpc_close(&s);
  CTUI_TEST_ASSERT(ok && sent == -1 && strstr(g_err, "<bob@example.org>") &&
                       strstr(g_err, "550 5.1.1 no such user") && f.rset,
                   "a refused recipient: named, RSET, nothing sent (%s)",
                   g_err);
  server_stop(&sv);
  ctui_wm_tls_server_free(f.tls);

  f = (FAKE){.ehlo = "AUTH XOAUTH2", .oauth_challenge = 1};
  server_start(&sv, &f);
  ok = ctui_wm_smtpc_open(&s, "127.0.0.1", sv.l->port, CTUI_WM_MAIL_TLS_NONE,
                          "me.test", 3000, g_err, sizeof g_err) == 0;
  int in = ok ? ctui_wm_smtpc_login(&s, CTUI_WM_MAIL_AUTH_OAUTH2, "me@g.test",
                                    "tok", g_err, sizeof g_err)
              : 0;
  ctui_wm_smtpc_close(&s);
  CTUI_TEST_ASSERT(ok && in == -1 &&
                       !strcmp(f.auth, "XOAUTH2 user=me@g.test|auth=Bearer "
                                       "tok||") &&
                       strstr(g_err, "535 5.7.8"),
                   "XOAUTH2 answered with a challenge: the failure after it "
                   "(%s)",
                   g_err);
  ok = ctui_wm_smtpc_open(&s, "127.0.0.1", sv.l->port,
                          CTUI_WM_MAIL_TLS_STARTTLS, "me.test", 3000, g_err,
                          sizeof g_err);
  CTUI_TEST_ASSERT(ok == -1 && strstr(g_err, "no STARTTLS"),
                   "no STARTTLS offered: not sent in the clear (%s)", g_err);
  server_stop(&sv);

  f = (FAKE){.ehlo = "SIZE 10"};
  server_start(&sv, &f);
  ok = ctui_wm_smtpc_open(&s, "127.0.0.1", sv.l->port, CTUI_WM_MAIL_TLS_NONE,
                          "me.test", 3000, g_err, sizeof g_err) == 0 &&
       ctui_wm_smtpc_send(&s, "me@example.test", one, 1, msg, strlen(msg),
                          g_err, sizeof g_err) == 0;
  ctui_wm_smtpc_close(&s);
  CTUI_TEST_ASSERT(!ok && strstr(g_err, "10 bytes at most") && !f.from[0],
                   "over the server's SIZE: not even MAIL (%s)", g_err);
  server_stop(&sv);
}

static void test_send(void) {
  FAKE f = {.ehlo = "AUTH PLAIN LOGIN"};
  SERVER sv = {0};
  server_start(&sv, &f);
  CTUI_WM_MAIL_ACCOUNT a = {.name = "Fake",
                            .email = "me@example.test",
                            .full_name = "Me"};
  snprintf(a.smtp.type, sizeof a.smtp.type, "smtp");
  snprintf(a.smtp.host, sizeof a.smtp.host, "127.0.0.1");
  a.smtp.port = sv.l->port;
  a.smtp.auth = CTUI_WM_MAIL_AUTH_PASSWORD;
  CTUI_WM_MAIL_OUT o = {.from_addr = "me@example.test",
                        .to = "you@example.test",
                        .bcc = "hidden@example.test",
                        .subject = "s",
                        .body = "b\n"};
  CTUI_WM_MAIL_BUILT b;
  ctui_wm_mail_build(&o, &b, g_err, sizeof g_err);
  CTUI_WM_MAIL_SEND job = {.a = &a, .secret = "pw", .b = &b,
                           .timeout_ms = 3000};
  ctui_wm_mail_send(&job);
  CTUI_TEST_ASSERT(job.ok && !strcmp(f.auth, "PLAIN me@example.test/pw") &&
                       !strcmp(f.rcpts, "<you@example.test>"
                                        "<hidden@example.test>") &&
                       strstr(job.reply, "queued as 7"),
                   "sent: the account's address as the user when it names "
                   "none, Bcc in the envelope (%s)",
                   job.err);
  a.smtp.port = 1; /* nothing listens there */
  ctui_wm_mail_send(&job);
  CTUI_TEST_ASSERT(!job.ok && job.err[0], "no server: why (%s)", job.err);
  a.smtp.type[0] = '\0';
  ctui_wm_mail_send(&job);
  CTUI_TEST_ASSERT(!job.ok && strstr(job.err, "no outgoing server"),
                   "no outgoing server said so");
  ctui_wm_mail_built_free(&b);
  server_stop(&sv);
}

static void test_drafts(void) {
  char dir[256];
  snprintf(dir, sizeof dir, "/tmp/ctui-wm-drafts-test-%d", (int)getpid());
  setenv("XDG_STATE_HOME", dir, 1);
  char d[4096], path[4200], newest[4200];
  CTUI_TEST_ASSERT(ctui_wm_mail_drafts_dir(d, sizeof d) == 0 &&
                       strstr(d, "/ctui-mail/drafts") &&
                       ctui_wm_mail_drafts_newest(d, newest,
                                                  sizeof newest) == 0,
                   "the drafts' folder made, empty");
  ctui_wm_mail_draft_path(d, path, sizeof path);
  CTUI_WM_MAIL_UNSENT u = {.to = "a@b.c",
                           .cc = "",
                           .bcc = "",
                           .subject = "Grüße \"quoted\"",
                           .body = "line one\nline two\n\ttab",
                           .in_reply_to = "<x@y>",
                           .references = "",
                           .kind = CTUI_WM_MAIL_DRAFT_REPLY,
                           .orig_uid = 42,
                           .saved = 1790000000};
  snprintf(u.account, sizeof u.account, "account1");
  snprintf(u.orig_box, sizeof u.orig_box, "INBOX");
  CTUI_WM_MAIL_UNSENT r;
  CTUI_TEST_ASSERT(ctui_wm_mail_draft_save(path, &u) == 0 &&
                       ctui_wm_mail_draft_load(path, &r) == 0 &&
                       !strcmp(r.subject, u.subject) &&
                       !strcmp(r.body, u.body) && r.orig_uid == 42 &&
                       r.kind == CTUI_WM_MAIL_DRAFT_REPLY &&
                       !strcmp(r.account, "account1") &&
                       !strcmp(r.orig_box, "INBOX") && r.saved == 1790000000,
                   "a draft kept and read back whole");
  ctui_wm_mail_draft_free(&r);
  struct stat st;
  CTUI_TEST_ASSERT(stat(path, &st) == 0 && (st.st_mode & 077) == 0 &&
                       ctui_wm_mail_drafts_newest(d, newest,
                                                  sizeof newest) == 1 &&
                       !strcmp(newest, path),
                   "only the user reads it; the newest found");
  unlink(path);
  char mail[4200];
  snprintf(mail, sizeof mail, "%s/ctui-mail", dir);
  rmdir(d);
  rmdir(mail);
  rmdir(dir);
}

int main(void) {
  ctui_log_init(E_ERR);
  setenv("SSL_CERT_FILE", "tests/data/pki/ca.crt", 1);
  test_replies();
  test_addrs();
  test_build();
  test_replies_forwards();
  test_session();
  test_send();
  test_drafts();
  return ctui_test_summary();
}
