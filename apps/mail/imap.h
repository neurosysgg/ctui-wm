#ifndef CTUI_WM_MAIL_IMAP_H
#define CTUI_WM_MAIL_IMAP_H

#include "json/buf.h" /* CTUI_BUF */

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

/* buf (`text_len` bytes) into `resp`: 0, or -1 with why in err (`resp` then
 * empty) */
int ctui_wm_imap_parse(const char *buf, size_t text_len,
                       CTUI_WM_IMAP_RESP *resp, char *err, size_t err_cap);
void ctui_wm_imap_free(CTUI_WM_IMAP_RESP *resp);

/* `val` is the atom a (case-insensitive) */
int ctui_wm_imap_is(const CTUI_WM_IMAP_VAL *val, const char *atom);
/* an atom's number (up to 2^63), or -1 */
long long ctui_wm_imap_num(const CTUI_WM_IMAP_VAL *val);
/* in a list of name/value pairs (FETCH's, STATUS's), name's value: NULL
 * if there's none */
const CTUI_WM_IMAP_VAL *ctui_wm_imap_item(const CTUI_WM_IMAP_VAL *list,
                                          const char *name);
/* a string's or atom's text, NIL's "" (NULL for a list) */
const char *ctui_wm_imap_str(const CTUI_WM_IMAP_VAL *val);

/* `text` as an IMAP string into b: an atom-safe word as it is, else quoted
 * (\ and " escaped): 0, or -1 if it can't be quoted (CR, LF, NUL, 8-bit:
 * those need a literal) */
int ctui_wm_imap_quote(CTUI_BUF *buf, const char *text);

/* the "{N}" / "{N+}" a line ends with (a literal follows): N, else -1 */
long long ctui_wm_imap_literal(const char *line, size_t len);

/* --- sequence sets ("1:4,7,9:*"; RFC 9051 9's sequence-set) --- */

/* lo:hi as a set's next piece appended to b ("lo" alone when equal), a ','
 * first unless b is empty */
void ctui_wm_imap_set_add(CTUI_BUF *buf, unsigned lo, unsigned hi);
/* uids[0..count) (ascending) as a set appended to b, runs of consecutive
 * numbers as lo:hi */
void ctui_wm_imap_set_of(CTUI_BUF *buf, const unsigned *uids, int count);
/* a set's numbers (0 and '*' refused: a server's sets name real ones),
 * ascending, each once, into *out (malloc'd, NULL if none): 0, or -1 if `text`
 * isn't a set or it names more than limit numbers */
int ctui_wm_imap_set_parse(const char *text, int limit, unsigned **out,
                           int *count);

#endif
