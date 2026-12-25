#ifndef CTUI_WM_MAIL_COMPOSE_H
#define CTUI_WM_MAIL_COMPOSE_H

#include "msg.h"

#include "json/buf.h"

#include <stddef.h>

/* A mail being written, made into what's sent (RFC 5322 + MIME): the
 * address lists as typed, the headers (encoded words where a name or the
 * subject isn't ASCII, long ones folded), a text/plain UTF-8 body
 * (quoted-printable when it isn't 7-bit ASCII in short lines), and the
 * envelope's recipients. Replies and forwards start from a message's head
 * and text. Pure: the tests and the fuzzer take it as it is. */

typedef struct {
  char name[256]; /* "" when none; UTF-8 */
  char addr[320]; /* local@domain */
} CTUI_WM_MAIL_ADDR;

/* a list as typed ("Anna <a@x.org>, b@y.de; \"Berg, Bob\" <bob@z>") into
 * *out (malloc'd, NULL when empty), its count in *count: 0, or -1 with the
 * first entry that isn't an address in err */
int ctui_wm_mail_addrs(const char *typed, CTUI_WM_MAIL_ADDR **out, int *count,
                       char *err, size_t err_cap);
/* a as a header shows it, appended to b ("Anna Berg <a@x.org>", quoted or
 * encoded where it must be) */
void ctui_wm_mail_addr_format(const CTUI_WM_MAIL_ADDR *mail_addr,
                              CTUI_BUF *buf);
/* a as it's typed (a To field's text), appended to b: the name as it
 * reads, quoted where a comma or such would split it */
void ctui_wm_mail_addr_typed(const CTUI_WM_MAIL_ADDR *mail_addr, CTUI_BUF *buf);

typedef struct {
  const char *from_name, *from_addr;
  const char *to, *cc, *bcc; /* as typed; NULL = none */
  const char *subject, *body;
  const char *in_reply_to; /* a message's Message-ID as sent, or NULL */
  const char *references;  /* its References (space-separated), or NULL */
  long long date;          /* seconds since the epoch; 0 = now */
  const char *msgid;       /* NULL: one is made (random, at from's domain) */
} CTUI_WM_MAIL_OUT;

typedef struct {
  char *msg; /* the message, CRLF line ends */
  size_t len;
  char **rcpt; /* the envelope's recipients: To, Cc, Bcc, each once */
  int nrcpt;
  char msgid[256]; /* its Message-ID, "<...>" */
} CTUI_WM_MAIL_BUILT;

/* `out` made into b (zeroed first): 0, or -1 with why in err (no recipient,
 * an entry that isn't an address, no sender) */
int ctui_wm_mail_build(const CTUI_WM_MAIL_OUT *out, CTUI_WM_MAIL_BUILT *built,
                       char *err, size_t err_cap);
void ctui_wm_mail_built_free(CTUI_WM_MAIL_BUILT *built);

/* s as an RFC 5322 date ("Tue, 30 Sep 2026 19:40:16 +0200", local time)
 * into out */
void ctui_wm_mail_rfc_date(long long when, char *out, size_t cap);

/* --- replies and forwards --- */

/* a reply's subject ("Re: " once: "Re: Re: x", "AW: x" -> "Re: x") or a
 * forward's ("Fwd: x") into out */
void ctui_wm_mail_re_subject(const char *subject, int forward, char *out,
                             size_t cap);
/* who a reply goes to, from the message's head: its Reply-To or From
 * (the To again when the message was our own, my_name = our address); with
 * all, the others it went to as Cc, us left out. Lists as typed, into to
 * and cc */
void ctui_wm_mail_reply_to(const CTUI_WM_MAIL_HEAD *h, const char *my_name,
                           int all, CTUI_BUF *to, CTUI_BUF *cc);
/* a reply's body: two empty lines to write in, "On DATE, WHO wrote:",
 * then text quoted ("> ", and ">" before a line already quoted). A new
 * string, or NULL */
char *ctui_wm_mail_quote(const char *text, const char *who, long long date);
/* a forward's body: two empty lines, the original's headers, its text. A
 * new string, or NULL */
char *ctui_wm_mail_forward_body(const CTUI_WM_MAIL_HEAD *h, const char *text);

#endif
