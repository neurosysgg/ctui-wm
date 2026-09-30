#define _DEFAULT_SOURCE /* tm_gmtoff, getentropy(), strncasecmp() */
#include "compose.h"

#include "b64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define FOLD 76 /* a header line folded before this (RFC 5322 wants 78) */

static int ascii(const char *s) {
  for (; *s; s++) {
    if ((unsigned char)*s >= 0x80) {
      return 0;
    }
  }
  return 1;
}

/* s with its control bytes (a line break above all: one in a header
 * would start a header of its own) as blanks, a new string or NULL */
static char *one_line(const char *s) {
  char *c = strdup(s);
  for (char *p = c; p && *p; p++) {
    if ((unsigned char)*p < 0x20 || *p == 0x7f) {
      *p = ' ';
    }
  }
  return c;
}

static void trim(char *s) {
  char *a = s + strspn(s, " \t\r\n");
  size_t n = strlen(a);
  while (n && strchr(" \t\r\n", a[n - 1])) {
    n--;
  }
  memmove(s, a, n);
  s[n] = '\0';
}

/* local@domain, as far as sending needs: one '@' with something either
 * side, no blanks, controls or the characters that delimit a list */
static int addr_ok(const char *a) {
  const char *at = strchr(a, '@');
  if (!at || at == a || !at[1] || strchr(at + 1, '@') || strlen(a) > 254 ||
      (size_t)(at - a) > 64) {
    return 0;
  }
  for (const char *c = a; *c; c++) {
    if ((unsigned char)*c <= ' ' || strchr("<>(),;:\"[]\\", *c)) {
      return 0;
    }
  }
  return at[1] != '.' && a[strlen(a) - 1] != '.';
}

/* one entry ("Name <a@b>", "a@b", "\"Q, N\" <a@b>") into a: 0, or -1 */
static int one(char *s, CTUI_WM_MAIL_ADDR *a) {
  memset(a, 0, sizeof *a);
  trim(s);
  char *lt = strrchr(s, '<');
  if (lt) {
    char *gt = strchr(lt, '>');
    if (!gt || gt[1 + strspn(gt + 1, " \t")]) {
      return -1;
    }
    *gt = '\0';
    snprintf(a->addr, sizeof a->addr, "%s", lt + 1);
    *lt = '\0';
    trim(s);
    size_t n = strlen(s);
    if (n >= 2 && s[0] == '"' && s[n - 1] == '"') { /* quoted: unescape */
      size_t o = 0;
      for (size_t i = 1; i + 1 < n && o + 1 < sizeof a->name; i++) {
        if (s[i] == '\\' && i + 2 < n) {
          i++;
        }
        a->name[o++] = s[i];
      }
      a->name[o] = '\0';
    } else {
      snprintf(a->name, sizeof a->name, "%s", s);
    }
  } else {
    snprintf(a->addr, sizeof a->addr, "%s", s);
  }
  trim(a->addr);
  return addr_ok(a->addr) ? 0 : -1;
}

int ctui_wm_mail_addrs(const char *typed, CTUI_WM_MAIL_ADDR **out, int *n,
                       char *err, size_t err_cap) {
  *out = NULL;
  *n = 0;
  if (!typed) {
    return 0;
  }
  size_t len = strlen(typed);
  char *buf = malloc(len + 1);
  CTUI_WM_MAIL_ADDR *v = calloc(len / 3 + 1, sizeof *v);
  if (!buf || !v) {
    free(buf);
    free(v);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  int k = 0;
  size_t start = 0;
  int quote = 0, angle = 0;
  for (size_t i = 0; i <= len; i++) {
    char c = typed[i];
    if (c == '"' && (i == 0 || typed[i - 1] != '\\')) {
      quote = !quote;
    } else if (!quote && c == '<') {
      angle = 1;
    } else if (!quote && c == '>') {
      angle = 0;
    }
    if (c && (quote || angle || (c != ',' && c != ';'))) {
      continue;
    }
    memcpy(buf, typed + start, i - start);
    buf[i - start] = '\0';
    start = i + 1;
    trim(buf);
    if (!buf[0]) {
      continue;
    }
    char shown[128];
    snprintf(shown, sizeof shown, "%s", buf);
    if (one(buf, &v[k]) != 0) {
      snprintf(err, err_cap, "not an address: \"%s\"", shown);
      free(buf);
      free(v);
      return -1;
    }
    k++;
  }
  free(buf);
  if (!k) {
    free(v);
    v = NULL;
  }
  *out = v;
  *n = k;
  return 0;
}

/* s as RFC 2047 encoded words (UTF-8, base64), none past FOLD with its
 * line's start at col; words split between characters, "\r\n " between */
static void encoded(CTUI_WM_BUF *b, const char *s, size_t col) {
  size_t n = strlen(s);
  size_t i = 0;
  while (i < n) {
    /* 45 bytes make 60 of base64: with =?UTF-8?B??= 72 */
    size_t room = col + 12 + 8 < FOLD ? (FOLD - col - 12) / 4 * 3 : 3;
    room = room > 45 ? 45 : room;
    size_t k = n - i < room ? n - i : room;
    while (k > 0 && i + k < n && ((unsigned char)s[i + k] & 0xc0) == 0x80) {
      k--; /* not inside a character */
    }
    if (k == 0) {
      k = n - i < 4 ? n - i : 4;
    }
    char *e = ctui_wm_mail_b64_encode(s + i, k);
    if (!e) {
      return;
    }
    ctui_wm_buf_printf(b, "=?UTF-8?B?%s?=", e);
    free(e);
    i += k;
    if (i < n) {
      ctui_wm_buf_add(b, "\r\n ", 3);
      col = 1;
    }
  }
}

void ctui_wm_mail_addr_format(const CTUI_WM_MAIL_ADDR *a, CTUI_WM_BUF *b) {
  char *name = one_line(a->name);
  if (!name || !name[0]) {
    free(name);
    ctui_wm_buf_add(b, a->addr, strlen(a->addr));
    return;
  }
  if (!ascii(name)) {
    encoded(b, name, 12);
  } else if (strpbrk(name, "()<>[]:;@\\,.\"")) {
    ctui_wm_buf_add(b, "\"", 1);
    for (const char *c = name; *c; c++) {
      if (*c == '"' || *c == '\\') {
        ctui_wm_buf_add(b, "\\", 1);
      }
      ctui_wm_buf_add(b, c, 1);
    }
    ctui_wm_buf_add(b, "\"", 1);
  } else {
    ctui_wm_buf_add(b, name, strlen(name));
  }
  free(name);
  ctui_wm_buf_printf(b, " <%s>", a->addr);
}

/* whether id (k bytes) is a message id to pass on: "<...>", no blanks,
 * short enough to fold around (one from a mail may be anything) */
static int msgid_ok(const char *id, size_t k) {
  if (k < 3 || k > 250 || id[0] != '<' || id[k - 1] != '>') {
    return 0;
  }
  for (size_t i = 0; i < k; i++) {
    if ((unsigned char)id[i] <= ' ' || id[i] == 0x7f) {
      return 0;
    }
  }
  return 1;
}

void ctui_wm_mail_addr_typed(const CTUI_WM_MAIL_ADDR *a, CTUI_WM_BUF *b) {
  char *name = one_line(a->name);
  if (!name || !name[0]) {
    free(name);
    ctui_wm_buf_add(b, a->addr, strlen(a->addr));
    return;
  }
  if (strpbrk(name, ",;<>\"()@")) {
    ctui_wm_buf_add(b, "\"", 1);
    for (const char *c = name; *c; c++) {
      if (*c == '"' || *c == '\\') {
        ctui_wm_buf_add(b, "\\", 1);
      }
      ctui_wm_buf_add(b, c, 1);
    }
    ctui_wm_buf_add(b, "\"", 1);
  } else {
    ctui_wm_buf_add(b, name, strlen(name));
  }
  free(name);
  ctui_wm_buf_printf(b, " <%s>", a->addr);
}

/* the length of b's last line */
static size_t line_len(const CTUI_WM_BUF *b) {
  if (!b->s) {
    return 0;
  }
  const char *nl = b->s + b->len;
  while (nl > b->s && nl[-1] != '\n') {
    nl--;
  }
  return (size_t)(b->s + b->len - nl);
}

/* "Name: a, b" with a fold before an address that wouldn't fit */
static void addr_header(CTUI_WM_BUF *b, const char *name,
                        const CTUI_WM_MAIL_ADDR *v, int n) {
  if (!n) {
    return;
  }
  ctui_wm_buf_printf(b, "%s: ", name);
  for (int i = 0; i < n; i++) {
    CTUI_WM_BUF one = {0};
    ctui_wm_mail_addr_format(&v[i], &one);
    if (i) {
      ctui_wm_buf_add(b, ",", 1);
      if (line_len(b) + 1 + one.len > FOLD) {
        ctui_wm_buf_add(b, "\r\n", 2);
      }
      ctui_wm_buf_add(b, " ", 1);
    }
    ctui_wm_buf_add(b, one.s ? one.s : "", one.len);
    free(one.s);
  }
  ctui_wm_buf_add(b, "\r\n", 2);
}

/* an unstructured header (the subject): encoded words when it isn't
 * ASCII or has a word too long for a line (they split anywhere), else
 * folded at blanks */
static void text_header(CTUI_WM_BUF *b, const char *name, const char *text) {
  char *v = one_line(text);
  if (!v) {
    return;
  }
  ctui_wm_buf_printf(b, "%s: ", name);
  size_t word = 0;
  for (const char *c = v; *c; c++) {
    size_t k = strcspn(c, " ");
    word = k > word ? k : word;
    c += k;
    if (!*c) {
      break;
    }
  }
  if (!ascii(v) || word > 900) {
    encoded(b, v, strlen(name) + 2);
  } else {
    const char *w = v;
    while (*w) {
      size_t k = strcspn(w + 1, " ") + 1; /* a word and the blank before */
      if (line_len(b) + k > FOLD && w != v && *w == ' ') {
        ctui_wm_buf_add(b, "\r\n", 2);
      }
      ctui_wm_buf_add(b, w, k);
      w += k;
    }
  }
  ctui_wm_buf_add(b, "\r\n", 2);
  free(v);
}

void ctui_wm_mail_rfc_date(long long t, char *out, size_t cap) {
  static const char *const DAY[] = {"Sun", "Mon", "Tue", "Wed",
                                    "Thu", "Fri", "Sat"};
  static const char *const MON[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  time_t tt = (time_t)t;
  struct tm tm;
  localtime_r(&tt, &tm);
  long off = tm.tm_gmtoff / 60;
  snprintf(out, cap, "%s, %d %s %d %02d:%02d:%02d %c%02ld%02ld",
           DAY[tm.tm_wday % 7], tm.tm_mday, MON[tm.tm_mon % 12],
           tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec,
           off < 0 ? '-' : '+', labs(off) / 60, labs(off) % 60);
}

/* the body as text/plain: 7bit when it can go as it is (ASCII, lines of
 * 998 at most), else quoted-printable (lines of 76) */
static void body(CTUI_WM_BUF *b, const char *text) {
  size_t line = 0, longest = 0;
  for (const char *c = text; *c; c++) {
    line = *c == '\n' ? 0 : line + 1;
    longest = line > longest ? line : longest;
  }
  int plain = ascii(text) && longest <= 998;
  ctui_wm_buf_printf(b,
                     "Content-Type: text/plain; charset=utf-8\r\n"
                     "Content-Transfer-Encoding: %s\r\n\r\n",
                     plain ? "7bit" : "quoted-printable");
  if (plain) {
    for (const char *c = text; *c; c++) {
      if (*c == '\n') {
        ctui_wm_buf_add(b, "\r\n", 2);
      } else if (*c != '\r') {
        ctui_wm_buf_add(b, c, 1);
      }
    }
  } else {
    size_t col = 0;
    for (const char *c = text; *c; c++) {
      unsigned char u = (unsigned char)*c;
      if (u == '\r') {
        continue;
      }
      if (u == '\n') {
        ctui_wm_buf_add(b, "\r\n", 2);
        col = 0;
        continue;
      }
      /* a blank before a line's end, '=', and 8-bit bytes are escaped */
      int end = c[1] == '\n' || c[1] == '\0' || (c[1] == '\r' && c[2] == '\n');
      int esc =
          u >= 0x80 || u == '=' || u < 0x20 || ((u == ' ' || u == '\t') && end);
      size_t w = esc ? 3 : 1;
      if (col + w > 75) {
        ctui_wm_buf_add(b, "=\r\n", 3);
        col = 0;
      }
      if (esc) {
        ctui_wm_buf_printf(b, "=%02X", u);
      } else {
        ctui_wm_buf_add(b, c, 1);
      }
      col += w;
    }
  }
  if (b->len < 2 || memcmp(b->s + b->len - 2, "\r\n", 2) != 0) {
    ctui_wm_buf_add(b, "\r\n", 2);
  }
}

static int add_rcpts(CTUI_WM_MAIL_BUILT *b, const CTUI_WM_MAIL_ADDR *v, int n) {
  for (int i = 0; i < n; i++) {
    int dup = 0;
    for (int k = 0; k < b->nrcpt && !dup; k++) {
      dup = !strcasecmp(b->rcpt[k], v[i].addr);
    }
    if (dup) {
      continue;
    }
    char **r = realloc(b->rcpt, (size_t)(b->nrcpt + 1) * sizeof *r);
    if (!r) {
      return -1;
    }
    b->rcpt = r;
    if (!(b->rcpt[b->nrcpt] = strdup(v[i].addr))) {
      return -1;
    }
    b->nrcpt++;
  }
  return 0;
}

int ctui_wm_mail_build(const CTUI_WM_MAIL_OUT *o, CTUI_WM_MAIL_BUILT *b,
                       char *err, size_t err_cap) {
  memset(b, 0, sizeof *b);
  if (!o->from_addr || !addr_ok(o->from_addr)) {
    snprintf(err, err_cap, "no sender address (the account's identity)");
    return -1;
  }
  CTUI_WM_MAIL_ADDR *to = NULL, *cc = NULL, *bcc = NULL;
  int nto = 0, ncc = 0, nbcc = 0;
  char why[256];
  const char *field = "To";
  int rc = ctui_wm_mail_addrs(o->to, &to, &nto, why, sizeof why);
  if (rc == 0) {
    field = "Cc";
    rc = ctui_wm_mail_addrs(o->cc, &cc, &ncc, why, sizeof why);
  }
  if (rc == 0) {
    field = "Bcc";
    rc = ctui_wm_mail_addrs(o->bcc, &bcc, &nbcc, why, sizeof why);
  }
  if (rc != 0) {
    snprintf(err, err_cap, "%s: %s", field, why);
  } else if (!nto && !ncc && !nbcc) {
    snprintf(err, err_cap, "no recipient");
    rc = -1;
  } else if (add_rcpts(b, to, nto) || add_rcpts(b, cc, ncc) ||
             add_rcpts(b, bcc, nbcc)) {
    snprintf(err, err_cap, "out of memory");
    rc = -1;
  }
  if (rc != 0) {
    free(to);
    free(cc);
    free(bcc);
    ctui_wm_mail_built_free(b);
    return -1;
  }
  long long when = o->date ? o->date : (long long)time(NULL);
  if (o->msgid) {
    snprintf(b->msgid, sizeof b->msgid, "%s", o->msgid);
  } else {
    unsigned char r[12] = {0};
    if (getentropy(r, sizeof r) != 0) {
      for (size_t i = 0; i < sizeof r; i++) { /* never the same twice */
        r[i] = (unsigned char)(rand() ^ (int)(when >> (i % 8)));
      }
    }
    char hex[25];
    for (size_t i = 0; i < sizeof r; i++) {
      snprintf(hex + 2 * i, 3, "%02x", r[i]);
    }
    snprintf(b->msgid, sizeof b->msgid, "<%lld.%s@%s>", when, hex,
             strchr(o->from_addr, '@') + 1);
  }
  CTUI_WM_BUF m = {0};
  char date[64];
  ctui_wm_mail_rfc_date(when, date, sizeof date);
  ctui_wm_buf_printf(&m, "Date: %s\r\n", date);
  CTUI_WM_MAIL_ADDR from = {0};
  snprintf(from.name, sizeof from.name, "%s", o->from_name ? o->from_name : "");
  snprintf(from.addr, sizeof from.addr, "%s", o->from_addr);
  addr_header(&m, "From", &from, 1);
  addr_header(&m, "To", to, nto);
  addr_header(&m, "Cc", cc, ncc);
  text_header(&m, "Subject", o->subject ? o->subject : "");
  ctui_wm_buf_printf(&m, "Message-ID: %s\r\n", b->msgid);
  if (o->in_reply_to && msgid_ok(o->in_reply_to, strlen(o->in_reply_to))) {
    ctui_wm_buf_printf(&m, "In-Reply-To: %s\r\n", o->in_reply_to);
    /* the chain, then the one answered; folded between ids */
    ctui_wm_buf_add(&m, "References:", 11);
    const char *r = o->references ? o->references : "";
    int again = 0;
    while (*r) {
      r += strspn(r, " \t\r\n");
      size_t k = strcspn(r, " \t\r\n");
      if (msgid_ok(r, k)) {
        again |= k == strlen(o->in_reply_to) && !strncmp(r, o->in_reply_to, k);
        if (line_len(&m) + 1 + k > FOLD) {
          ctui_wm_buf_add(&m, "\r\n", 2);
        }
        ctui_wm_buf_add(&m, " ", 1);
        ctui_wm_buf_add(&m, r, k);
      }
      r += k;
    }
    if (!again) {
      if (line_len(&m) + 1 + strlen(o->in_reply_to) > FOLD) {
        ctui_wm_buf_add(&m, "\r\n", 2);
      }
      ctui_wm_buf_printf(&m, " %s", o->in_reply_to);
    }
    ctui_wm_buf_add(&m, "\r\n", 2);
  }
  ctui_wm_buf_printf(&m, "MIME-Version: 1.0\r\nUser-Agent: ctui-mail\r\n");
  body(&m, o->body ? o->body : "");
  free(to);
  free(cc);
  free(bcc);
  if (!m.s) {
    snprintf(err, err_cap, "out of memory");
    ctui_wm_mail_built_free(b);
    return -1;
  }
  b->msg = m.s;
  b->len = m.len;
  return 0;
}

void ctui_wm_mail_built_free(CTUI_WM_MAIL_BUILT *b) {
  for (int i = 0; i < b->nrcpt; i++) {
    free(b->rcpt[i]);
  }
  free(b->rcpt);
  free(b->msg);
  memset(b, 0, sizeof *b);
}

/* --- replies and forwards --- */

void ctui_wm_mail_re_subject(const char *subject, int forward, char *out,
                             size_t cap) {
  static const char *const RE[] = {
      "re:", "aw:", "sv:", "vs:", "antw:", "réf:", "rif:"};
  const char *s = subject ? subject : "";
  for (int again = 1; again && !forward;) {
    again = 0;
    s += strspn(s, " \t");
    for (size_t i = 0; i < sizeof RE / sizeof *RE; i++) {
      size_t n = strlen(RE[i]);
      if (!strncasecmp(s, RE[i], n)) {
        s += n;
        again = 1;
      }
    }
  }
  s += strspn(s, " \t");
  if (forward) {
    int has = !strncasecmp(s, "fwd:", 4) || !strncasecmp(s, "wg:", 3);
    snprintf(out, cap, "%s%s", has ? "" : "Fwd: ", s);
  } else {
    snprintf(out, cap, "Re: %s", s);
  }
}

/* whether list (as typed) has addr */
static int has_addr(const CTUI_WM_MAIL_ADDR *v, int n, const char *addr) {
  for (int i = 0; i < n; i++) {
    if (!strcasecmp(v[i].addr, addr)) {
      return 1;
    }
  }
  return 0;
}

static void add_list(CTUI_WM_BUF *b, const CTUI_WM_MAIL_ADDR *v, int n,
                     const char *me, const CTUI_WM_MAIL_ADDR *skip, int nskip) {
  for (int i = 0; i < n; i++) {
    if ((me && !strcasecmp(v[i].addr, me)) ||
        has_addr(skip, nskip, v[i].addr)) {
      continue;
    }
    int dup = 0;
    for (int k = 0; k < i && !dup; k++) {
      dup = !strcasecmp(v[k].addr, v[i].addr);
    }
    if (dup) {
      continue;
    }
    if (b->len) {
      ctui_wm_buf_add(b, ", ", 2);
    }
    ctui_wm_mail_addr_typed(&v[i], b);
  }
}

void ctui_wm_mail_reply_to(const CTUI_WM_MAIL_HEAD *h, const char *me, int all,
                           CTUI_WM_BUF *to, CTUI_WM_BUF *cc) {
  char err[64];
  CTUI_WM_MAIL_ADDR *from = NULL, *rt = NULL, *ht = NULL, *hc = NULL;
  int nfrom = 0, nrt = 0, nht = 0, nhc = 0;
  ctui_wm_mail_addrs(h->from, &from, &nfrom, err, sizeof err);
  ctui_wm_mail_addrs(h->reply_to, &rt, &nrt, err, sizeof err);
  ctui_wm_mail_addrs(h->to, &ht, &nht, err, sizeof err);
  ctui_wm_mail_addrs(h->cc, &hc, &nhc, err, sizeof err);
  int mine = me && nfrom && !strcasecmp(from[0].addr, me);
  CTUI_WM_MAIL_ADDR *first = mine ? ht : nrt ? rt : from;
  int nfirst = mine ? nht : nrt ? nrt : nfrom;
  add_list(to, first, nfirst, NULL, NULL, 0);
  if (all) {
    if (!mine) {
      add_list(cc, ht, nht, me, first, nfirst);
    }
    CTUI_WM_BUF more = {0};
    add_list(&more, hc, nhc, me, first, nfirst);
    if (more.len) {
      if (cc->len) {
        ctui_wm_buf_add(cc, ", ", 2);
      }
      ctui_wm_buf_add(cc, more.s, more.len);
    }
    free(more.s);
  }
  free(from);
  free(rt);
  free(ht);
  free(hc);
}

/* text's lines each prefixed ("> ", or ">" before a quoted one) into b */
static void quoted(CTUI_WM_BUF *b, const char *text) {
  const char *l = text;
  size_t n = strlen(l);
  while (n && (l[n - 1] == '\n' || l[n - 1] == ' ')) {
    n--; /* the trailing empty lines left out */
  }
  const char *end = l + n;
  while (l < end) {
    const char *nl = memchr(l, '\n', (size_t)(end - l));
    size_t k = nl ? (size_t)(nl - l) : (size_t)(end - l);
    if (k && l[k - 1] == '\r') {
      k--;
    }
    ctui_wm_buf_add(b,
                    k && l[0] == '>' ? ">"
                    : k              ? "> "
                                     : ">",
                    k && l[0] == '>' ? 1
                    : k              ? 2
                                     : 1);
    ctui_wm_buf_add(b, l, k);
    ctui_wm_buf_add(b, "\n", 1);
    l = nl ? nl + 1 : end;
  }
}

char *ctui_wm_mail_quote(const char *text, const char *who, long long date) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "\n\n", 2);
  if (date > 0) {
    time_t t = (time_t)date;
    struct tm tm;
    localtime_r(&t, &tm);
    char when[64];
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
    ctui_wm_buf_printf(&b, "On %s, %s wrote:\n", when,
                       who && *who ? who : "you");
  } else {
    ctui_wm_buf_printf(&b, "%s wrote:\n", who && *who ? who : "You");
  }
  quoted(&b, text ? text : "");
  return b.s;
}

char *ctui_wm_mail_forward_body(const CTUI_WM_MAIL_HEAD *h, const char *text) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "\n\n-------- Forwarded Message --------\n", 38);
  ctui_wm_buf_printf(&b, "Subject: %s\n", h->subject ? h->subject : "");
  if (h->date > 0) {
    char date[64];
    ctui_wm_mail_rfc_date(h->date, date, sizeof date);
    ctui_wm_buf_printf(&b, "Date: %s\n", date);
  }
  ctui_wm_buf_printf(&b, "From: %s\n", h->from ? h->from : "");
  if (h->to && h->to[0]) {
    ctui_wm_buf_printf(&b, "To: %s\n", h->to);
  }
  if (h->cc && h->cc[0]) {
    ctui_wm_buf_printf(&b, "Cc: %s\n", h->cc);
  }
  ctui_wm_buf_add(&b, "\n", 1);
  if (text) {
    ctui_wm_buf_add(&b, text, strlen(text));
  }
  return b.s;
}
