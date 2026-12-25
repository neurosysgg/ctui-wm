#ifndef CTUI_WM_MAIL_PARTS_H
#define CTUI_WM_MAIL_PARTS_H

#include "imap.h"

/* A message's parts from the server's BODYSTRUCTURE (RFC 9051 7.5.2), so
 * the reader fetches only what it shows (BODY.PEEK[section]) and an
 * attachment only when it's saved or opened. Pure: the tests and the
 * fuzzer take it as it is.
 *
 * What's shown: the text leaves a reader would show, chosen twice -- once
 * preferring HTML, once plain text -- the way mail clients do: in
 * multipart/alternative the last kid that has the kind wanted (else the
 * last that shows anything), in multipart/related its first, in any other
 * multipart (mixed, signed, report) every kid in turn. Attachments: every
 * other leaf neither choice shows, except a related part's resources
 * (inline images) unless they're marked as attachments. An attached
 * message (message/rfc822) is an attachment as a whole. */

enum {
  CTUI_WM_MAIL_SHOW_PLAIN = 1, /* shown when plain text is preferred */
  CTUI_WM_MAIL_SHOW_HTML = 2,  /* ... when HTML is */
};

typedef struct {
  char section[64]; /* "1.2"; a single-part message's body is "1" */
  char type[32];    /* lower case: "text", "multipart", "image" */
  char subtype[64]; /* lower case: "plain", "alternative" */
  char charset[48];
  char encoding[32]; /* lower case; "7bit" when not given */
  char name[256];    /* the file name (UTF-8, decoded): the disposition's
                      * filename, else the type's name; "" none */
  char cid[256];     /* its Content-ID without the <>: what an HTML part's
                      * cid: URLs name (an inline picture); "" none */
  long long size;    /* bytes as sent (encoded); -1 not given */
  int flowed, delsp; /* text/plain; format=flowed; delsp=yes */
  int attachment;    /* Content-Disposition: attachment */
  int depth;         /* 0 the message's own */
  int parent;        /* the multipart it's in, -1 none */
  int show;          /* CTUI_WM_MAIL_SHOW_* bits */
  int listed;        /* an attachment (as above) */
} CTUI_WM_MAIL_PART;

typedef struct {
  CTUI_WM_MAIL_PART *p; /* multiparts too, in order: each before its kids */
  int n;
} CTUI_WM_MAIL_PARTS;

/* `structure` (a BODYSTRUCTURE value) into out: 0, or -1 if it isn't one (out
 * empty) */
int ctui_wm_mail_parts(const CTUI_WM_IMAP_VAL *structure,
                       CTUI_WM_MAIL_PARTS *out);
void ctui_wm_mail_parts_free(CTUI_WM_MAIL_PARTS *parts);

/* a parameter from an IMAP parameter list ("name" "value" ...) as UTF-8
 * into out: name, else RFC 2231's name* or its pieces name*0, name*1*,
 * ... joined. 1, or 0 if there's none */
int ctui_wm_mail_param(const CTUI_WM_IMAP_VAL *params, const char *name,
                       CTUI_BUF *out);

#endif
