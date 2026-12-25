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
  CTUI_WM_SMTP_REPLY reply = {0};
  int a = ctui_wm_smtp_reply_line(&reply, "250-mx.example greets you", g_err,
                                  sizeof g_err);
  int b =
      ctui_wm_smtp_reply_line(&reply, "250-SIZE 35882577", g_err, sizeof g_err);
  int first_rc = ctui_wm_smtp_reply_line(&reply, "250-AUTH=PLAIN LOGIN", g_err,
                                         sizeof g_err);
  int second_rc =
      ctui_wm_smtp_reply_line(&reply, "250-STARTTLS", g_err, sizeof g_err);
  int third_rc =
      ctui_wm_smtp_reply_line(&reply, "250 8BITMIME", g_err, sizeof g_err);
  CTUI_TEST_ASSERT(a == 0 && b == 0 && first_rc == 0 && second_rc == 0 &&
                       third_rc == 1 && reply.code == 250 && reply.lines == 5 &&
                       reply.done,
                   "a multi-line reply gathered");
  CTUI_WM_SMTP_CAPS caps;
  ctui_wm_smtp_caps(&reply, &caps);
  CTUI_TEST_ASSERT(
      caps.size == 35882577 && caps.starttls && caps.eightbit &&
          caps.auth == (CTUI_WM_SMTP_AUTH_PLAIN | CTUI_WM_SMTP_AUTH_LOGIN) &&
          !caps.smtputf8,
      "EHLO's capabilities (the old AUTH= form too)");
  memset(&reply, 0, sizeof reply);
  ctui_wm_smtp_reply_line(&reply, "550 5.1.1 <x@y>: Recipient address rejected",
                          g_err, sizeof g_err);
  CTUI_TEST_ASSERT(reply.code == 550 && !strcmp(reply.enh, "5.1.1") &&
                       !strcmp(reply.text, "<x@y>: Recipient address rejected"),
                   "an enhanced status code split off");
  memset(&reply, 0, sizeof reply);
  ctui_wm_smtp_reply_line(&reply, "250-one", g_err, sizeof g_err);
  CTUI_TEST_ASSERT(
      ctui_wm_smtp_reply_line(&reply, "251 two", g_err, sizeof g_err) == -1 &&
          ctui_wm_smtp_reply_line(&reply, "* OK imap", g_err, sizeof g_err) ==
              -1,
      "a code changing mid-reply, and not SMTP, refused");
  memset(&reply, 0, sizeof reply);
  CTUI_TEST_ASSERT(
      ctui_wm_smtp_reply_line(&reply, "220", g_err, sizeof g_err) == 1 &&
          reply.code == 220,
      "a bare code is a whole reply");
  size_t len;
  char *dotted = ctui_wm_smtp_data(".hidden\n..two\nplain\r\nlast", 25, &len);

  CTUI_TEST_ASSERT(dotted && len == strlen(dotted) &&
                       !strcmp(dotted,
                               "..hidden\r\n...two\r\nplain\r\nlast\r\n."
                               "\r\n"),
                   "DATA: dots doubled, line ends CRLF, ended by a dot");
  free(dotted);
  dotted = ctui_wm_smtp_data("", 0, &len);
  CTUI_TEST_ASSERT(dotted && !strcmp(dotted, ".\r\n"),
                   "an empty body: just the dot");
  free(dotted);
}

static void test_addrs(void) {
  CTUI_WM_MAIL_ADDR *mail_addr;
  int count;
  CTUI_TEST_ASSERT(
      ctui_wm_mail_addrs("Anna Berg <anna@x.org>, b@y.de; \"Berg, Bob\" "
                         "<bob@z.test> ,, \"Q \\\"x\\\"\" <q@q.q>",
                         &mail_addr, &count, g_err, sizeof g_err) == 0 &&
          count == 4 && !strcmp(mail_addr[0].name, "Anna Berg") &&
          !strcmp(mail_addr[0].addr, "anna@x.org") && !mail_addr[1].name[0] &&
          !strcmp(mail_addr[1].addr, "b@y.de") &&
          !strcmp(mail_addr[2].name, "Berg, Bob") &&
          !strcmp(mail_addr[3].name, "Q \"x\""),
      "a list as typed: names, quotes, commas and semicolons");
  free(mail_addr);
  CTUI_TEST_ASSERT(ctui_wm_mail_addrs("a@b.c, nope, c@d.e", &mail_addr, &count,
                                      g_err, sizeof g_err) == -1 &&
                       strstr(g_err, "\"nope\""),
                   "an entry that isn't an address named (%s)", g_err);
  static const char *const BAD[] = {"a b@c.d",    "@x.y", "a@",      "a@@b",
                                    "<a@b> tail", "a@b.", "x <a@b.c"};
  int bad = 0;

  for (size_t i = 0; i < sizeof BAD / sizeof *BAD; i++) {
    bad += ctui_wm_mail_addrs(BAD[i], &mail_addr, &count, g_err,
                              sizeof g_err) == -1;
  }

  CTUI_TEST_ASSERT(bad == (int)(sizeof BAD / sizeof *BAD),
                   "not addresses refused (%d of %zu)", bad,
                   sizeof BAD / sizeof *BAD);
  CTUI_TEST_ASSERT(
      ctui_wm_mail_addrs("  ", &mail_addr, &count, g_err, sizeof g_err) == 0 &&
          count == 0 && !mail_addr,
      "blank: no addresses");
  CTUI_BUF buf = {0};
  CTUI_WM_MAIL_ADDR comma_addr = {"Berg, Anna", "a@x.org"};
  ctui_wm_mail_addr_format(&comma_addr, &buf);
  CTUI_WM_MAIL_ADDR umlaut_addr = {"Jürgen", "j@x.de"};

  ctui_buf_add(&buf, " | ", 3);
  ctui_wm_mail_addr_format(&umlaut_addr, &buf);
  CTUI_TEST_ASSERT(!strcmp(buf.s, "\"Berg, Anna\" <a@x.org> | "
                                  "=?UTF-8?B?SsO8cmdlbg==?= <j@x.de>"),
                   "names quoted, or encoded: %s", buf.s);
  free(buf.s);
}

static const char *header_value(const char *msg, const char *name, char *out,
                                size_t cap) {
  size_t nl = strlen(name);
  for (const char *cur = msg; *cur && strncmp(cur, "\r\n", 2);) {
    const char *end = strstr(cur, "\r\n");
    if (!end) {
      break;
    }

    if (!strncmp(cur, name, nl) && cur[nl] == ':') {
      while (end && (end[2] == ' ' || end[2] == '\t')) {
        end = strstr(end + 2, "\r\n");
      }

      if (!end) {
        break;
      }

      snprintf(out, cap, "%.*s", (int)(end - cur - nl - 2), cur + nl + 2);
      return out;
    }

    cur = end + 2;
  }

  return NULL;
}

static void test_build(void) {
  CTUI_WM_MAIL_OUT out = {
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
  CTUI_WM_MAIL_BUILT built;
  CTUI_TEST_ASSERT(ctui_wm_mail_build(&out, &built, g_err, sizeof g_err) == 0,
                   "built (%s)", g_err);

  char value[1024];
  CTUI_TEST_ASSERT(built.nrcpt == 4 &&
                       !strcmp(built.rcpt[0], "anna@example.org") &&
                       !strcmp(built.rcpt[2], "carl@example.org") &&
                       !strcmp(built.rcpt[3], "secret@example.org"),
                   "the envelope: To, Cc, Bcc, each once (%d)", built.nrcpt);
  CTUI_TEST_ASSERT(!strstr(built.msg, "secret@") && !strstr(built.msg, "Bcc:"),
                   "Bcc only in the envelope");
  CTUI_TEST_ASSERT(header_value(built.msg, "From", value, sizeof value) &&
                       !strcmp(value, "Me Myself <me@example.test>"),
                   "From: %s", value);
  CTUI_TEST_ASSERT(
      header_value(built.msg, "Message-ID", value, sizeof value) &&
          !strcmp(value, "<fixed@example.test>") &&
          header_value(built.msg, "References", value, sizeof value) &&
          !strcmp(value, "<a@x> <b@x> <orig@x>") &&
          header_value(built.msg, "In-Reply-To", value, sizeof value),
      "In-Reply-To, References: the chain and the one answered");
  const char *subj = strstr(built.msg, "Subject: ");
  CTUI_TEST_ASSERT(subj && !strncmp(subj + 9, "=?UTF-8?B?", 10) &&
                       strstr(subj, "?=\r\n =?UTF-8?B?"),
                   "a long non-ASCII subject: encoded words, folded");
  int longest = 0;
  int cur = 0;

  for (const char *c = built.msg; *c; c++) {
    cur = *c == '\n' ? 0 : cur + 1;
    longest = cur > longest ? cur : longest;
  }

  CTUI_TEST_ASSERT(longest <= 78, "no line past 78 (%d)", longest);
  CTUI_TEST_ASSERT(strstr(built.msg, "Content-Transfer-Encoding: "
                                     "quoted-printable") &&
                       strstr(built.msg, "sch=C3=B6n =3D gut. Trailing space=20"
                                         "\r\n.dot line\r\n"),
                   "8-bit text: quoted-printable, a trailing blank escaped");
  ctui_wm_mail_built_free(&built);

  char body[3000] = "";
  for (int i = 0; i < 40; i++) {
    strcat(body, "word word ");
  }

  out = (CTUI_WM_MAIL_OUT){.from_addr = "me@example.test",
                           .to = "a@b.c",
                           .subject = "plain",
                           .body = "just ascii\n",
                           .date = 1790000000};
  ctui_wm_mail_build(&out, &built, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(
      strstr(built.msg, "Content-Transfer-Encoding: 7bit") &&
          strstr(built.msg, "\r\n\r\njust ascii\r\n") &&
          header_value(built.msg, "Message-ID", value, sizeof value) &&
          strstr(value, "@example.test>") && !strstr(built.msg, "In-Re"),
      "ASCII: 7bit; a Message-ID made at our domain");
  ctui_wm_mail_built_free(&built);
  out.body = body;
  ctui_wm_mail_build(&out, &built, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(strstr(built.msg, "Content-Transfer-Encoding: 7bit"),
                   "a 400-byte line is still 7bit (998 at most)");
  ctui_wm_mail_built_free(&built);
  char many[2000] = "";

  for (int i = 0; i < 12; i++) {
    char one[64];
    snprintf(one, sizeof one, "%sPerson Number %d <p%d@example.org>",
             i ? ", " : "", i, i);
    strcat(many, one);
  }

  out.to = many;
  out.body = "x";
  ctui_wm_mail_build(&out, &built, g_err, sizeof g_err);
  longest = 0;
  cur = 0;

  for (const char *c = built.msg; *c; c++) {
    cur = *c == '\n' ? 0 : cur + 1;
    longest = cur > longest ? cur : longest;
  }

  CTUI_TEST_ASSERT(built.nrcpt == 12 && longest <= 78,
                   "a long To folded between addresses (%d)", longest);
  ctui_wm_mail_built_free(&built);
  out.to = "\"Evil\nBcc: x\" <a@b.c>";
  out.subject = "Hi\r\nBcc: victim@example.org";
  ctui_wm_mail_build(&out, &built, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(built.msg && !strstr(built.msg, "\nBcc:") &&
                       strstr(built.msg, "Subject: Hi  Bcc: victim"),
                   "line breaks in a subject or a name can't start a header");
  ctui_wm_mail_built_free(&built);
  out.subject = "plain";
  out.to = "";
  CTUI_TEST_ASSERT(ctui_wm_mail_build(&out, &built, g_err, sizeof g_err) ==
                           -1 &&
                       strstr(g_err, "no recipient"),
                   "no recipient refused");
  out.to = "a@b.c";
  out.cc = "not one";
  CTUI_TEST_ASSERT(ctui_wm_mail_build(&out, &built, g_err, sizeof g_err) ==
                           -1 &&
                       !strncmp(g_err, "Cc: ", 4),
                   "a bad Cc named as the Cc's (%s)", g_err);
}

static void test_replies_forwards(void) {
  char text[256];
  ctui_wm_mail_re_subject("Re: AW: re:Termin", 0, text, sizeof text);
  CTUI_TEST_ASSERT(!strcmp(text, "Re: Termin"), "Re: once (%s)", text);
  ctui_wm_mail_re_subject("Termin", 1, text, sizeof text);
  char title[256];

  ctui_wm_mail_re_subject("Fwd: Termin", 1, title, sizeof title);
  CTUI_TEST_ASSERT(!strcmp(text, "Fwd: Termin") &&
                       !strcmp(title, "Fwd: Termin"),
                   "Fwd: once");
  CTUI_WM_MAIL_HEAD h = {.from = "Anna Berg <anna@example.org>",
                         .to = "Me Myself <me@example.test>, "
                               "bob@example.org",
                         .cc = "Carl <carl@example.org>, me@example.test",
                         .reply_to = "",
                         .subject = "Termin",
                         .date = 1790000000};
  CTUI_BUF to = {0};
  CTUI_BUF copies = {0};

  ctui_wm_mail_reply_to(&h, "me@example.test", 0, &to, &copies);
  CTUI_TEST_ASSERT(to.s && !strcmp(to.s, "Anna Berg <anna@example.org>") &&
                       !copies.s,
                   "reply: the sender");
  free(to.s);
  to = (CTUI_BUF){0};
  ctui_wm_mail_reply_to(&h, "me@example.test", 1, &to, &copies);
  CTUI_TEST_ASSERT(copies.s && !strcmp(copies.s, "bob@example.org, Carl "
                                                 "<carl@example.org>"),
                   "reply all: the others, us left out (%s)",
                   copies.s ? copies.s : "");
  free(to.s);
  free(copies.s);
  to = copies = (CTUI_BUF){0};
  h.reply_to = "List <list@example.org>";
  ctui_wm_mail_reply_to(&h, "me@example.test", 0, &to, &copies);
  CTUI_TEST_ASSERT(to.s && !strcmp(to.s, "List <list@example.org>"),
                   "Reply-To wins");
  free(to.s);
  to = (CTUI_BUF){0};
  to = (CTUI_BUF){0};
  CTUI_WM_MAIL_HEAD umlaut_head = {.from = "Jürgen Müller <jm@example.de>",
                                   .to = "\"Berg, Anna\" <anna@example.org>",
                                   .cc = "",
                                   .reply_to = ""};

  ctui_wm_mail_reply_to(&umlaut_head, "me@example.test", 1, &to, &copies);
  CTUI_TEST_ASSERT(to.s && !strcmp(to.s, "Jürgen Müller <jm@example.de>") &&
                       copies.s &&
                       !strcmp(copies.s, "\"Berg, Anna\" "
                                         "<anna@example.org>"),
                   "the lists read as typed: UTF-8 names, quoted commas "
                   "(%s | %s)",
                   to.s ? to.s : "", copies.s ? copies.s : "");
  free(to.s);
  free(copies.s);
  to = copies = (CTUI_BUF){0};
  CTUI_WM_MAIL_HEAD mine = {.from = "Me <me@example.test>",
                            .to = "Anna <anna@example.org>",
                            .cc = "",
                            .reply_to = ""};

  ctui_wm_mail_reply_to(&mine, "ME@example.test", 0, &to, &copies);
  CTUI_TEST_ASSERT(to.s && !strcmp(to.s, "Anna <anna@example.org>"),
                   "a reply to our own mail: its recipients again");
  free(to.s);
  char *query = ctui_wm_mail_quote("Hi,\n> earlier\n\nbye\n\n", "Anna Berg", 0);

  CTUI_TEST_ASSERT(query && !strcmp(query,
                                    "\n\nAnna Berg wrote:\n> Hi,\n>> earlier\n"
                                    ">\n> bye\n"),
                   "quoted: \"> \", \">\" before a quote and an empty line");
  free(query);
  char *forward_body = ctui_wm_mail_forward_body(&h, "the text");

  CTUI_TEST_ASSERT(
      forward_body &&
          strstr(forward_body, "-------- Forwarded Message --------\n"
                               "Subject: Termin\nDate: ") &&
          strstr(forward_body, "From: Anna Berg <anna@example.org>\nTo: ") &&
          strstr(forward_body, "\n\nthe text"),
      "a forward: the original's headers, its text");
  free(forward_body);
}

/* --- smtpc against a scripted server --- */

typedef struct {
  const char *ehlo; /* EHLO's lines after the first, '\n' between */
  int tls_ok;       /* STARTTLS goes through */
  CSERVE_TLS_SERVER *tls;
  const char *reject; /* a recipient refused */
  int oauth_challenge;
  /* what it saw */
  char auth[256];
  char from[256], rcpts[512], data[4096];
  int starttls_done, rset, quit;
} FAKE;

static int say(CSERVE_CONN *conn, const char *text) {
  char err[128];
  return cserve_conn_write(conn, text, strlen(text), err, sizeof err);
}

static void fake_ehlo(CSERVE_CONN *conn, FAKE *fake) {
  char out[1024];
  size_t written = (size_t)snprintf(out, sizeof out, "250%sfake\r\n",
                                    fake->ehlo[0] ? "-" : " ");

  for (const char *line = fake->ehlo; *line;) {
    size_t len = strcspn(line, "\n");
    written +=
        (size_t)snprintf(out + written, sizeof out - written, "250%c%.*s\r\n",
                         line[len] ? '-' : ' ', (int)len, line);
    line += len + (line[len] == '\n');
  }

  say(conn, out);
}

static void on_fake(CSERVE_CONN *conn, const char *peer, void *ctx) {
  (void)peer;
  FAKE *fake = ctx;
  char err[256];

  say(conn, "220 fake ESMTP\r\n");
  for (;;) {
    const char *line;
    if (cserve_conn_line(conn, &line, 4096, err, sizeof err) < 0) {
      break;
    }

    char label[4096];
    snprintf(label, sizeof label, "%s", line);

    if (!strncmp(label, "EHLO", 4)) {
      fake_ehlo(conn, fake);
    }

    else if (!strcmp(label, "STARTTLS")) {
      say(conn, "220 2.0.0 go\r\n");
      if (cserve_conn_accept_tls(conn, fake->tls, err, sizeof err) != 0) {
        break;
      }

      fake->starttls_done = 1;
    }

    else if (!strncmp(label, "AUTH PLAIN ", 11)) {
      unsigned char raw[256];
      raw[ctui_wm_mail_b64_decode(label + 11, strlen(label + 11), raw)] = '\0';
      snprintf(fake->auth, sizeof fake->auth, "PLAIN %s/%s", raw + 1,
               raw + 2 + strlen((char *)raw + 1));
      say(conn, "235 2.7.0 ok\r\n");
    }

    else if (!strcmp(label, "AUTH LOGIN")) {
      say(conn, "334 VXNlcm5hbWU6\r\n");
      char user[128] = "";
      char pass[128] = "";

      if (cserve_conn_line(conn, &line, 4096, err, sizeof err) < 0) {
        break;
      }

      user[ctui_wm_mail_b64_decode(line, strlen(line), (unsigned char *)user)] =
          '\0';
      say(conn, "334 UGFzc3dvcmQ6\r\n");

      if (cserve_conn_line(conn, &line, 4096, err, sizeof err) < 0) {
        break;
      }

      pass[ctui_wm_mail_b64_decode(line, strlen(line), (unsigned char *)pass)] =
          '\0';
      snprintf(fake->auth, sizeof fake->auth, "LOGIN %s/%s", user, pass);
      say(conn, "235 2.7.0 ok\r\n");
    }

    else if (!strncmp(label, "AUTH XOAUTH2 ", 13)) {
      char raw[512];
      raw[ctui_wm_mail_b64_decode(label + 13, strlen(label + 13),
                                  (unsigned char *)raw)] = '\0';

      for (char *cur = raw; *cur; cur++) {
        *cur = *cur == '\001' ? '|' : *cur;
      }

      snprintf(fake->auth, sizeof fake->auth, "XOAUTH2 %s", raw);
      if (fake->oauth_challenge) {
        say(conn, "334 eyJzdGF0dXMiOiI0MDEifQ==\r\n");
        if (cserve_conn_line(conn, &line, 4096, err, sizeof err) < 0) {
          break;
        }

        say(conn, "535 5.7.8 Username and Password not accepted\r\n");
      }

      else {
        say(conn, "235 2.7.0 ok\r\n");
      }
    }

    else if (!strncmp(label, "MAIL FROM:", 10)) {
      snprintf(fake->from, sizeof fake->from, "%s", label + 10);
      say(conn, "250 2.1.0 ok\r\n");
    }

    else if (!strncmp(label, "RCPT TO:", 8)) {
      if (fake->reject && strstr(label, fake->reject)) {
        say(conn, "550 5.1.1 no such user\r\n");
      }

      else {
        size_t have = strlen(fake->rcpts);
        snprintf(fake->rcpts + have, sizeof fake->rcpts - have, "%s",
                 label + 8);
        say(conn, "250 2.1.5 ok\r\n");
      }
    }

    else if (!strcmp(label, "DATA")) {
      say(conn, "354 go on\r\n");
      for (;;) {
        if (cserve_conn_line(conn, &line, 4096, err, sizeof err) < 0) {
          return;
        }

        if (!strcmp(line, ".")) {
          break;
        }

        strncat(fake->data, line, sizeof fake->data - strlen(fake->data) - 2);
        strcat(fake->data, "\n");
      }

      say(conn, "250 2.0.0 queued as 7\r\n");
    }

    else if (!strcmp(label, "RSET")) {
      fake->rset = 1;
      say(conn, "250 2.0.0 ok\r\n");
    }

    else if (!strcmp(label, "QUIT")) {
      fake->quit = 1;
      say(conn, "221 2.0.0 bye\r\n");
      break;
    }

    else {
      say(conn, "500 5.5.2 what\r\n");
    }
  }

  cserve_conn_close(conn);
}

typedef struct {
  CSERVE_LISTEN *l;
  int stop[2];
  pthread_t th;
} SERVER;

static void *serve_run(void *arg) {
  SERVER *server = arg;
  char err[128];

  cserve_listen_serve(&server->l, 1, server->stop[0], err, sizeof err);
  return NULL;
}

static void server_start(SERVER *server, FAKE *fake) {
  server->l =
      cserve_listen_new("127.0.0.1", 0, on_fake, fake, g_err, sizeof g_err);
  if (pipe(server->stop) != 0 || !server->l) {
    return;
  }

  pthread_create(&server->th, NULL, serve_run, server);
}

static void server_stop(SERVER *server) {
  ssize_t w = write(server->stop[1], "x", 1);
  (void)w;
  pthread_join(server->th, NULL);

  for (int i = 0; i < 100 && cserve_listen_active(); i++) {
    usleep(10000);
  }

  cserve_listen_free(server->l);
  close(server->stop[0]);
  close(server->stop[1]);
}

static void test_session(void) {
  FAKE fake = {.ehlo = "SIZE 100000\nAUTH PLAIN LOGIN XOAUTH2\n8BITMIME"};
  SERVER server = {0};
  server_start(&server, &fake);
  CTUI_WM_SMTPC smtp;
  const char *rc[] = {"anna@example.org", "bob@example.org"};
  const char *msg = "Subject: hi\r\n\r\n.dot\r\nok\r\n";
  int ok = ctui_wm_smtpc_open(&smtp, "127.0.0.1", server.l->port,
                              CTUI_WM_MAIL_TLS_NONE, "me.test", 3000, g_err,
                              sizeof g_err) == 0 &&
           ctui_wm_smtpc_login(&smtp, CTUI_WM_MAIL_AUTH_PASSWORD, "me", "pw",
                               g_err, sizeof g_err) == 0 &&
           ctui_wm_smtpc_send(&smtp, "me@example.test", rc, 2, msg, strlen(msg),
                              g_err, sizeof g_err) == 0;

  ctui_wm_smtpc_close(&smtp);
  CTUI_TEST_ASSERT(
      ok && !strcmp(fake.auth, "PLAIN me/pw") &&
          !strcmp(fake.from, "<me@example.test> SIZE=25") &&
          !strcmp(fake.rcpts, "<anna@example.org><bob@example.org>") &&
          !strcmp(fake.data, "Subject: hi\n\n..dot\nok\n") && fake.quit,
      "sent: AUTH PLAIN, MAIL with SIZE, both RCPTs, DATA "
      "stuffed, QUIT (%s)",
      g_err);
  server_stop(&server);

  fake = (FAKE){.ehlo = "AUTH LOGIN\nSTARTTLS"};
  fake.tls = cserve_tls_server_new("tests/data/pki/server.crt",
                                   "tests/data/pki/server.key", NULL, g_err,
                                   sizeof g_err);
  server_start(&server, &fake);
  const char *one[] = {"anna@example.org"};
  const char *utf = "Subject: x\r\n\r\nschön\r\n";

  ok = ctui_wm_smtpc_open(&smtp, "localhost", server.l->port,
                          CTUI_WM_MAIL_TLS_STARTTLS, "me.test", 3000, g_err,
                          sizeof g_err) == 0 &&
       ctui_wm_smtpc_login(&smtp, CTUI_WM_MAIL_AUTH_PASSWORD, "me", "pw", g_err,
                           sizeof g_err) == 0 &&
       ctui_wm_smtpc_send(&smtp, "me@example.test", one, 1, utf, strlen(utf),
                          g_err, sizeof g_err) == 0;
  ctui_wm_smtpc_close(&smtp);
  CTUI_TEST_ASSERT(ok && fake.starttls_done &&
                       !strcmp(fake.auth, "LOGIN me/pw") &&
                       !strcmp(fake.from, "<me@example.test>"),
                   "STARTTLS (the test CA), AUTH LOGIN; no 8BITMIME asked "
                   "for when not offered (%s)",
                   g_err);

  fake.reject = "bob@";
  fake.rcpts[0] = '\0';
  ok = ctui_wm_smtpc_open(&smtp, "localhost", server.l->port,
                          CTUI_WM_MAIL_TLS_STARTTLS, "me.test", 3000, g_err,
                          sizeof g_err) == 0;
  int sent = ok ? ctui_wm_smtpc_send(&smtp, "me@example.test", rc, 2, msg,
                                     strlen(msg), g_err, sizeof g_err)
                : 0;

  ctui_wm_smtpc_close(&smtp);
  CTUI_TEST_ASSERT(ok && sent == -1 && strstr(g_err, "<bob@example.org>") &&
                       strstr(g_err, "550 5.1.1 no such user") && fake.rset,
                   "a refused recipient: named, RSET, nothing sent (%s)",
                   g_err);
  server_stop(&server);
  cserve_tls_server_free(fake.tls);

  fake = (FAKE){.ehlo = "AUTH XOAUTH2", .oauth_challenge = 1};
  server_start(&server, &fake);
  ok = ctui_wm_smtpc_open(&smtp, "127.0.0.1", server.l->port,
                          CTUI_WM_MAIL_TLS_NONE, "me.test", 3000, g_err,
                          sizeof g_err) == 0;
  int in = ok ? ctui_wm_smtpc_login(&smtp, CTUI_WM_MAIL_AUTH_OAUTH2,
                                    "me@g.test", "tok", g_err, sizeof g_err)
              : 0;

  ctui_wm_smtpc_close(&smtp);
  CTUI_TEST_ASSERT(ok && in == -1 &&
                       !strcmp(fake.auth, "XOAUTH2 user=me@g.test|auth=Bearer "
                                          "tok||") &&
                       strstr(g_err, "535 5.7.8"),
                   "XOAUTH2 answered with a challenge: the failure after it "
                   "(%s)",
                   g_err);
  ok = ctui_wm_smtpc_open(&smtp, "127.0.0.1", server.l->port,
                          CTUI_WM_MAIL_TLS_STARTTLS, "me.test", 3000, g_err,
                          sizeof g_err);
  CTUI_TEST_ASSERT(ok == -1 && strstr(g_err, "no STARTTLS"),
                   "no STARTTLS offered: not sent in the clear (%s)", g_err);
  server_stop(&server);

  fake = (FAKE){.ehlo = "SIZE 10"};
  server_start(&server, &fake);
  ok = ctui_wm_smtpc_open(&smtp, "127.0.0.1", server.l->port,
                          CTUI_WM_MAIL_TLS_NONE, "me.test", 3000, g_err,
                          sizeof g_err) == 0 &&
       ctui_wm_smtpc_send(&smtp, "me@example.test", one, 1, msg, strlen(msg),
                          g_err, sizeof g_err) == 0;
  ctui_wm_smtpc_close(&smtp);
  CTUI_TEST_ASSERT(!ok && strstr(g_err, "10 bytes at most") && !fake.from[0],
                   "over the server's SIZE: not even MAIL (%s)", g_err);
  server_stop(&server);
}

static void test_send(void) {
  FAKE fake = {.ehlo = "AUTH PLAIN LOGIN"};
  SERVER server = {0};
  server_start(&server, &fake);
  CTUI_WM_MAIL_ACCOUNT a = {
      .name = "Fake", .email = "me@example.test", .full_name = "Me"};

  snprintf(a.smtp.type, sizeof a.smtp.type, "smtp");
  snprintf(a.smtp.host, sizeof a.smtp.host, "127.0.0.1");
  a.smtp.port = server.l->port;
  a.smtp.auth = CTUI_WM_MAIL_AUTH_PASSWORD;
  CTUI_WM_MAIL_OUT out = {.from_addr = "me@example.test",
                          .to = "you@example.test",
                          .bcc = "hidden@example.test",
                          .subject = "s",
                          .body = "b\n"};
  CTUI_WM_MAIL_BUILT b;
  ctui_wm_mail_build(&out, &b, g_err, sizeof g_err);

  CTUI_WM_MAIL_SEND job = {
      .a = &a, .secret = "pw", .b = &b, .timeout_ms = 3000};
  ctui_wm_mail_send(&job);
  CTUI_TEST_ASSERT(job.ok && !strcmp(fake.auth, "PLAIN me@example.test/pw") &&
                       !strcmp(fake.rcpts, "<you@example.test>"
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
  server_stop(&server);
}

static void test_drafts(void) {
  char dir[256];
  snprintf(dir, sizeof dir, "/tmp/ctui-wm-drafts-test-%d", (int)getpid());
  setenv("XDG_STATE_HOME", dir, 1);
  char file_path[4096];
  char path[4200];
  char newest[4200];

  CTUI_TEST_ASSERT(
      ctui_wm_mail_drafts_dir(file_path, sizeof file_path) == 0 &&
          strstr(file_path, "/ctui-mail/drafts") &&
          ctui_wm_mail_drafts_newest(file_path, newest, sizeof newest) == 0,
      "the drafts' folder made, empty");
  ctui_wm_mail_draft_path(file_path, path, sizeof path);
  CTUI_WM_MAIL_UNSENT unsent = {.to = "a@b.c",
                                .cc = "",
                                .bcc = "",
                                .subject = "Grüße \"quoted\"",
                                .body = "line one\nline two\n\ttab",
                                .in_reply_to = "<x@y>",
                                .references = "",
                                .kind = CTUI_WM_MAIL_DRAFT_REPLY,
                                .orig_uid = 42,
                                .saved = 1790000000};

  snprintf(unsent.account, sizeof unsent.account, "account1");
  snprintf(unsent.orig_box, sizeof unsent.orig_box, "INBOX");
  CTUI_WM_MAIL_UNSENT mail_unsent = {0};

  CTUI_TEST_ASSERT(ctui_wm_mail_draft_save(path, &unsent) == 0 &&
                       ctui_wm_mail_draft_load(path, &mail_unsent) == 0 &&
                       !strcmp(mail_unsent.subject, unsent.subject) &&
                       !strcmp(mail_unsent.body, unsent.body) &&
                       mail_unsent.orig_uid == 42 &&
                       mail_unsent.kind == CTUI_WM_MAIL_DRAFT_REPLY &&
                       !strcmp(mail_unsent.account, "account1") &&
                       !strcmp(mail_unsent.orig_box, "INBOX") &&
                       mail_unsent.saved == 1790000000,
                   "a draft kept and read back whole");
  ctui_wm_mail_draft_free(&mail_unsent);
  struct stat file_info;
  CTUI_TEST_ASSERT(
      stat(path, &file_info) == 0 && (file_info.st_mode & 077) == 0 &&
          ctui_wm_mail_drafts_newest(file_path, newest, sizeof newest) == 1 &&
          !strcmp(newest, path),
      "only the user reads it; the newest found");
  unlink(path);
  char mail[4200];

  snprintf(mail, sizeof mail, "%s/ctui-mail", dir);
  rmdir(file_path);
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
