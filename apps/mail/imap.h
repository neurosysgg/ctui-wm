#ifndef CTUI_WM_MAIL_IMAP_H
#define CTUI_WM_MAIL_IMAP_H

#include "base/json.h" /* CTUI_WM_BUF */

#include <stddef.h>

/* IMAP4rev1/rev2's responses (RFC 9051), parsed from one whole response:
 * its lines with every literal inline ("{5}\r\nhello"), the last CRLF
 * gone -- imapc.h reads them off the connection like that. Pure, so the
 * tests and the fuzzer take it as it is. */

typedef enum {
  CTUI_WM_IMAP_ATOM,   /* numbers and flags too: 42, \Seen, BODY[HEADER] */
  CTUI_WM_IMAP_STRING, /* quoted or literal */
  CTUI_WM_IMAP_NIL,
  CTUI_WM_IMAP_LIST,
} CTUI_WM_IMAP_KIND;

typedef struct CTUI_WM_IMAP_VAL CTUI_WM_IMAP_VAL;
struct CTUI_WM_IMAP_VAL {
  CTUI_WM_IMAP_KIND kind;
  char *s; /* ATOM, STRING: NUL-terminated (a literal may hold NULs) */
  size_t len;
  CTUI_WM_IMAP_VAL *items; /* LIST */
  int n;
};

typedef struct {
  char tag[64]; /* "*", "+", or the command's own */
  /* a status response (OK NO BAD BYE PREAUTH, upper-cased): its [code] as
   * a LIST (n 0: none) and its text; data is empty */
  char status[8];
  CTUI_WM_IMAP_VAL code;
  char *text; /* "+"'s too; "" if none */
  /* anything else: the values after the tag ("3" "FETCH" (...)) */
  CTUI_WM_IMAP_VAL data;
} CTUI_WM_IMAP_RESP;

/* buf (n bytes) into r: 0, or -1 with why in err (r then empty) */
int ctui_wm_imap_parse(const char *buf, size_t n, CTUI_WM_IMAP_RESP *r,
                       char *err, size_t err_cap);
void ctui_wm_imap_free(CTUI_WM_IMAP_RESP *r);

/* v is the atom a (case-insensitive) */
int ctui_wm_imap_is(const CTUI_WM_IMAP_VAL *v, const char *a);
/* an atom's number (up to 2^63), or -1 */
long long ctui_wm_imap_num(const CTUI_WM_IMAP_VAL *v);
/* in a list of name/value pairs (FETCH's, STATUS's), name's value: NULL
 * if there's none */
const CTUI_WM_IMAP_VAL *ctui_wm_imap_item(const CTUI_WM_IMAP_VAL *list,
                                          const char *name);
/* a string's or atom's text, NIL's "" (NULL for a list) */
const char *ctui_wm_imap_str(const CTUI_WM_IMAP_VAL *v);

/* s as an IMAP string into b: an atom-safe word as it is, else quoted
 * (\ and " escaped): 0, or -1 if it can't be quoted (CR, LF, NUL, 8-bit:
 * those need a literal) */
int ctui_wm_imap_quote(CTUI_WM_BUF *b, const char *s);

/* the "{N}" / "{N+}" a line ends with (a literal follows): N, else -1 */
long long ctui_wm_imap_literal(const char *line, size_t n);

/* --- sequence sets ("1:4,7,9:*"; RFC 9051 9's sequence-set) --- */

/* lo:hi as a set's next piece appended to b ("lo" alone when equal), a ','
 * first unless b is empty */
void ctui_wm_imap_set_add(CTUI_WM_BUF *b, unsigned lo, unsigned hi);
/* uids[0..n) (ascending) as a set appended to b, runs of consecutive
 * numbers as lo:hi */
void ctui_wm_imap_set_of(CTUI_WM_BUF *b, const unsigned *uids, int n);
/* a set's numbers (0 and '*' refused: a server's sets name real ones),
 * ascending, each once, into *out (malloc'd, NULL if none): 0, or -1 if s
 * isn't a set or it names more than limit numbers */
int ctui_wm_imap_set_parse(const char *s, int limit, unsigned **out, int *n);

#endif
