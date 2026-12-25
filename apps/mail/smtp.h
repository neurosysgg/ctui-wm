#ifndef CTUI_WM_MAIL_SMTP_H
#define CTUI_WM_MAIL_SMTP_H

#include <stddef.h>

/* SMTP's pure half (RFC 5321, PLAN.md "Sending, planned"): a reply's lines
 * gathered ("250-..." then "250 ..."), EHLO's capabilities read from one,
 * and a message made ready for DATA. No sockets: smtpc.c talks, the tests
 * and the fuzzer take this as it is. */

typedef struct {
  int code;        /* 250; 0 until the first line */
  char enh[16];    /* its enhanced status code ("2.1.0"), "" if none */
  char text[2048]; /* the lines' texts (the codes left out), '\n' between */
  int lines;
  int done;
} CTUI_WM_SMTP_REPLY;

/* one line of a reply (without its CRLF) added to `reply` (zeroed before the
 * first): 1 when it was the last, 0 when more follow, -1 with why in err
 * (not a reply line, a code that changed mid-reply) */
int ctui_wm_smtp_reply_line(CTUI_WM_SMTP_REPLY *reply, const char *line,
                            char *err, size_t err_cap);

enum {
  CTUI_WM_SMTP_AUTH_PLAIN = 1,
  CTUI_WM_SMTP_AUTH_LOGIN = 2,
  CTUI_WM_SMTP_AUTH_XOAUTH2 = 4,
};

typedef struct {
  int starttls, eightbit, smtputf8, pipelining, enhanced;
  unsigned auth;  /* CTUI_WM_SMTP_AUTH_* the server offers */
  long long size; /* the most it takes (0: it didn't say) */
} CTUI_WM_SMTP_CAPS;

/* an EHLO reply's capabilities (its lines after the first) into `caps` */
void ctui_wm_smtp_caps(const CTUI_WM_SMTP_REPLY *reply,
                       CTUI_WM_SMTP_CAPS *caps);

/* msg (`len` bytes, lines ending in LF or CRLF) as DATA sends it: CRLF line
 * ends, a leading '.' doubled, ended by CRLF "." CRLF. A new string (its
 * length in *out), or NULL without memory */
char *ctui_wm_smtp_data(const char *msg, size_t len, size_t *out);

/* whether `text` has a byte past ASCII (an address wanting SMTPUTF8, a body
 * wanting 8BITMIME or an encoding) */
int ctui_wm_smtp_8bit(const char *text, size_t len);

#endif
