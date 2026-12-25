#ifndef CTUI_WM_MAIL_QUERY_H
#define CTUI_WM_MAIL_QUERY_H

#include "json/buf.h" /* CTUI_BUF */

#include <stddef.h>

/* What the reader's search line takes (PLAN.md "b3"), as IMAP SEARCH
 * criteria (RFC 9051 6.4.4): words ANDed, a bare word matching From, To,
 * Cc or Subject; "a phrase"; -word; a or b; from: to: cc: subject: body:
 * text: is: since: before: on: larger: smaller: has:attachment. The
 * criteria come as tokens: atoms go as they are, strings quoted or as
 * literals (imapc.c decides: 8-bit needs a literal). Pure. */

enum { CTUI_WM_QUERY_ATOM, CTUI_WM_QUERY_STRING };

typedef struct {
  int kind;
  char *s;
} CTUI_WM_QUERY_TOK;

typedef struct {
  CTUI_WM_QUERY_TOK *t;
  int n, cap;
  int utf8; /* a string has 8-bit bytes: SEARCH CHARSET UTF-8 */
} CTUI_WM_QUERY;

/* text into `query` (zeroed here), dates relative to now (a time_t: "2w" is
 * two weeks before it, in local time): 0, or -1 with why in err (`query` then
 * empty) */
int ctui_wm_mail_query_parse(const char *text, long long now,
                             CTUI_WM_QUERY *query, char *err, size_t err_cap);
void ctui_wm_mail_query_free(CTUI_WM_QUERY *query);

/* `query` as one line, strings quoted (literals as {N} followed by the bytes,
 * the way a log or a test reads it) */
void ctui_wm_mail_query_text(const CTUI_WM_QUERY *query, CTUI_BUF *out);

#endif
