/* strncasecmp() */
#define _DEFAULT_SOURCE

#include "mime.h"

#include "b64.h"

#include "base/charset.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static int is_space(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int hex(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

typedef struct {
  const char *charset; /* not NUL-terminated: cs_len */
  size_t cs_len;
  char enc; /* 'B' or 'Q' */
  const char *text;
  size_t text_len;
  size_t end; /* just past its "?=" */
} WORD;

/* an encoded word at s[i..n): 1 with w filled, else 0 */
static int word_at(const char *s, size_t n, size_t i, WORD *w) {
  if (i + 1 >= n || s[i] != '=' || s[i + 1] != '?') {
    return 0;
  }
  size_t p = i + 2, cs = p;
  while (p < n && s[p] != '?' && !is_space(s[p])) {
    p++;
  }
  if (p == cs || p + 2 >= n || s[p] != '?' || s[p + 2] != '?') {
    return 0;
  }
  char enc = (char)(s[p + 1] & ~0x20);
  if (enc != 'B' && enc != 'Q') {
    return 0;
  }
  size_t t = p + 3, e = t;
  while (e + 1 < n && !(s[e] == '?' && s[e + 1] == '=')) {
    if (is_space(s[e])) {
      return 0;
    }
    e++;
  }
  if (e + 1 >= n) {
    return 0;
  }
  /* RFC 2231's language: "utf-8*de" */
  size_t cl = p - cs;
  const char *star = memchr(s + cs, '*', cl);
  *w = (WORD){s + cs, star ? (size_t)(star - (s + cs)) : cl, enc, s + t, e - t,
              e + 2};
  return 1;
}

static void decode_word(const WORD *w, CTUI_WM_BUF *raw) {
  if (w->enc == 'B') {
    unsigned char *tmp = malloc(w->text_len / 4 * 3 + 3);
    if (tmp) {
      size_t k = ctui_wm_mail_b64_decode(w->text, w->text_len, tmp);
      ctui_wm_buf_add(raw, (const char *)tmp, k);
      free(tmp);
    }
    return;
  }
  for (size_t i = 0; i < w->text_len; i++) {
    char c = w->text[i];
    int h, l;
    if (c == '_') {
      c = ' ';
    } else if (c == '=' && i + 2 < w->text_len &&
               (h = hex(w->text[i + 1])) >= 0 &&
               (l = hex(w->text[i + 2])) >= 0) {
      c = (char)(h << 4 | l);
      i += 2;
    }
    ctui_wm_buf_add(raw, &c, 1);
  }
}

/* decoded bytes waiting for their charset's conversion: a run of words in
 * one charset goes through iconv together */
typedef struct {
  char charset[64];
  CTUI_WM_BUF raw;
} PENDING;

static void flush(PENDING *p, CTUI_WM_BUF *out) {
  if (p->raw.len) {
    ctui_wm_charset_utf8(p->charset, p->raw.s, p->raw.len, out);
  }
  p->raw.len = 0;
  p->charset[0] = '\0';
}

/* out's bytes from `from` on: C0 and DEL as spaces, C1 (U+0080-U+009F,
 * which a terminal may act on) dropped */
static void clean(CTUI_WM_BUF *out, size_t from) {
  size_t o = from;
  for (size_t i = from; i < out->len; i++) {
    unsigned char c = (unsigned char)out->s[i];
    if (c == 0xC2 && i + 1 < out->len && (unsigned char)out->s[i + 1] >= 0x80 &&
        (unsigned char)out->s[i + 1] <= 0x9F) {
      i++;
      continue;
    }
    out->s[o++] = c < 0x20 || c == 0x7F ? ' ' : (char)c;
  }
  out->len = o;
  if (out->s) {
    out->s[o] = '\0';
  }
}

void ctui_wm_mail_header_text(const char *s, size_t n, CTUI_WM_BUF *out) {
  size_t from = out->len;
  PENDING p = {0};
  int last_word = 0, space = 0, any = 0;
  size_t i = 0;
  while (i < n) {
    if (is_space(s[i])) {
      space = 1;
      i++;
      continue;
    }
    WORD w;
    if (word_at(s, n, i, &w)) {
      char cs[64];
      size_t cl = w.cs_len < sizeof cs - 1 ? w.cs_len : sizeof cs - 1;
      memcpy(cs, w.charset, cl);
      cs[cl] = '\0';
      if (!last_word || strcasecmp(cs, p.charset) != 0) {
        flush(&p, out);
        /* the space between two encoded words isn't text */
        if (space && any && !last_word) {
          ctui_wm_buf_add(out, " ", 1);
        }
        memcpy(p.charset, cs, cl + 1);
      }
      decode_word(&w, &p.raw);
      i = w.end;
      last_word = any = 1;
      space = 0;
      continue;
    }
    flush(&p, out);
    if (space && any) {
      ctui_wm_buf_add(out, " ", 1);
    }
    /* raw text up to a space or an encoded word */
    size_t j = i + 1;
    while (j < n && !is_space(s[j]) && !word_at(s, n, j, &w)) {
      j++;
    }
    ctui_wm_charset_utf8(NULL, s + i, j - i, out);
    i = j;
    last_word = space = 0;
    any = 1;
  }
  flush(&p, out);
  free(p.raw.s);
  clean(out, from);
}

/* --- bodies --- */

static void decode_qp(const char *s, size_t n, CTUI_WM_BUF *out) {
  size_t i = 0, plain = 0;
  while (i < n) {
    if (s[i] != '=') {
      i++;
      continue;
    }
    ctui_wm_buf_add(out, s + plain, i - plain);
    int h, l;
    if (i + 2 < n && (h = hex(s[i + 1])) >= 0 && (l = hex(s[i + 2])) >= 0) {
      char c = (char)(h << 4 | l);
      ctui_wm_buf_add(out, &c, 1);
      i += 3;
    } else {
      /* a soft line break: '=' then (trailing blanks and) the line's end */
      size_t k = i + 1;
      while (k < n && (s[k] == ' ' || s[k] == '\t')) {
        k++;
      }
      if (k < n && s[k] == '\r') {
        k++;
      }
      if (k < n && s[k] == '\n') {
        i = k + 1;
      } else if (k >= n) {
        i = n;
      } else {
        ctui_wm_buf_add(out, "=", 1); /* a stray '=' stays */
        i++;
      }
    }
    plain = i;
  }
  ctui_wm_buf_add(out, s + plain, n - plain);
}

void ctui_wm_mail_decode(const char *enc, const char *s, size_t n,
                         CTUI_WM_BUF *out) {
  if (enc && !strcasecmp(enc, "base64")) {
    unsigned char *tmp = malloc(n / 4 * 3 + 3);
    if (tmp) {
      size_t k = ctui_wm_mail_b64_decode(s, n, tmp);
      ctui_wm_buf_add(out, (const char *)tmp, k);
      free(tmp);
    }
  } else if (enc && !strcasecmp(enc, "quoted-printable")) {
    decode_qp(s, n, out);
  } else {
    ctui_wm_buf_add(out, s, n);
  }
  ctui_wm_buf_add(out, "", 0); /* a string, even when empty */
}

/* RFC 3676: a line ending in a space (not "-- ") goes on in the next one
 * with the same quote depth; one leading space after the quote marks is
 * stuffing */
static void unflow(const char *s, size_t n, int delsp, CTUI_WM_BUF *out) {
  size_t i = 0;
  int open = 0, open_depth = 0; /* a flowed line waiting for its rest */
  while (i < n) {
    const char *nl = memchr(s + i, '\n', n - i);
    size_t e = nl ? (size_t)(nl - s) : n;
    const char *l = s + i;
    size_t len = e - i;
    int depth = 0;
    while ((size_t)depth < len && l[depth] == '>') {
      depth++;
    }
    const char *t = l + depth;
    size_t tl = len - (size_t)depth;
    if (tl && t[0] == ' ') {
      t++;
      tl--;
    }
    int sig = tl == 3 && !memcmp(t, "-- ", 3);
    if (open && depth != open_depth) {
      ctui_wm_buf_add(out, "\n", 1);
      open = 0;
    }
    if (!open) {
      for (int k = 0; k < depth; k++) {
        ctui_wm_buf_add(out, ">", 1);
      }
      if (depth) {
        ctui_wm_buf_add(out, " ", 1);
      }
    }
    int flowed = !sig && tl && t[tl - 1] == ' ';
    ctui_wm_buf_add(out, t, flowed && delsp ? tl - 1 : tl);
    if (flowed) {
      open = 1;
      open_depth = depth;
    } else {
      open = 0;
      if (nl) {
        ctui_wm_buf_add(out, "\n", 1);
      }
    }
    i = e + 1;
  }
}

void ctui_wm_mail_text(const char *enc, const char *charset, int flowed,
                       int delsp, const char *s, size_t n, CTUI_WM_BUF *out) {
  CTUI_WM_BUF raw = {0}, utf = {0};
  ctui_wm_mail_decode(enc, s, n, &raw);
  ctui_wm_charset_utf8(charset && charset[0] ? charset : NULL,
                       raw.s ? raw.s : "", raw.len, &utf);
  free(raw.s);
  /* CRLF and lone CR as LF, NULs gone */
  size_t o = 0;
  for (size_t i = 0; i < utf.len; i++) {
    char c = utf.s[i];
    if (c == '\r') {
      if (i + 1 < utf.len && utf.s[i + 1] == '\n') {
        continue;
      }
      c = '\n';
    }
    if (c != '\0') {
      utf.s[o++] = c;
    }
  }
  utf.len = o;
  if (flowed) {
    unflow(utf.s ? utf.s : "", utf.len, delsp, out);
  } else {
    ctui_wm_buf_add(out, utf.s ? utf.s : "", utf.len);
  }
  ctui_wm_buf_add(out, "", 0);
  free(utf.s);
}

void ctui_wm_mail_ext_value(const char *s, size_t n, CTUI_WM_BUF *out) {
  const char *q1 = memchr(s, '\'', n);
  const char *q2 = q1 ? memchr(q1 + 1, '\'', n - (size_t)(q1 + 1 - s)) : NULL;
  char cs[64] = "";
  if (q2) {
    size_t cl =
        (size_t)(q1 - s) < sizeof cs - 1 ? (size_t)(q1 - s) : sizeof cs - 1;
    memcpy(cs, s, cl);
    cs[cl] = '\0';
    n -= (size_t)(q2 + 1 - s);
    s = q2 + 1;
  }
  CTUI_WM_BUF raw = {0};
  for (size_t i = 0; i < n; i++) {
    int h, l;
    char c = s[i];
    if (c == '%' && i + 2 < n && (h = hex(s[i + 1])) >= 0 &&
        (l = hex(s[i + 2])) >= 0) {
      c = (char)(h << 4 | l);
      i += 2;
    }
    ctui_wm_buf_add(&raw, &c, 1);
  }
  ctui_wm_charset_utf8(cs[0] ? cs : NULL, raw.s ? raw.s : "", raw.len, out);
  free(raw.s);
}

/* --- dates --- */

static int month_of(const char *s) {
  static const char *const m[] = {"jan", "feb", "mar", "apr", "may", "jun",
                                  "jul", "aug", "sep", "oct", "nov", "dec"};
  for (int i = 0; i < 12; i++) {
    if (!strncasecmp(s, m[i], 3)) {
      return i;
    }
  }
  return -1;
}

/* an obsolete zone's offset in minutes (RFC 5322 4.3; military ones read
 * as 0, as the RFC says to) */
static int zone_name(const char *s, size_t n, int *off) {
  static const struct {
    const char *name;
    int off;
  } z[] = {{"UT", 0},        {"GMT", 0},       {"UTC", 0},
           {"Z", 0},         {"EST", -5 * 60}, {"EDT", -4 * 60},
           {"CST", -6 * 60}, {"CDT", -5 * 60}, {"MST", -7 * 60},
           {"MDT", -6 * 60}, {"PST", -8 * 60}, {"PDT", -7 * 60},
           {"CET", 60},      {"CEST", 120}};
  for (size_t i = 0; i < sizeof z / sizeof *z; i++) {
    if (strlen(z[i].name) == n && !strncasecmp(s, z[i].name, n)) {
      *off = z[i].off;
      return 1;
    }
  }
  return 0;
}

static long num(const char **p, int max_digits, int *digits) {
  long v = 0;
  *digits = 0;
  while (isdigit((unsigned char)**p) && *digits < max_digits) {
    v = v * 10 + (**p - '0');
    (*p)++;
    (*digits)++;
  }
  return v;
}

static void skip_blank(const char **p) {
  while (**p == ' ' || **p == '\t' || **p == '\r' || **p == '\n') {
    (*p)++;
  }
}

long long ctui_wm_mail_date(const char *s) {
  if (!s) {
    return -1;
  }
  const char *p = s;
  skip_blank(&p);
  /* a weekday ("Mon,") */
  if (isalpha((unsigned char)*p)) {
    while (isalpha((unsigned char)*p)) {
      p++;
    }
    skip_blank(&p);
    if (*p == ',') {
      p++;
    }
    skip_blank(&p);
  }
  int d;
  long day = num(&p, 2, &d);
  if (!d || day < 1 || day > 31) {
    return -1;
  }
  if (*p == '-') {
    p++;
  }
  skip_blank(&p);
  int mon = month_of(p);
  if (mon < 0) {
    return -1;
  }
  while (isalpha((unsigned char)*p)) {
    p++;
  }
  if (*p == '-') {
    p++;
  }
  skip_blank(&p);
  long year = num(&p, 4, &d);
  if (d == 2) {
    year += year < 50 ? 2000 : 1900;
  } else if (d == 3) {
    year += 1900;
  } else if (d != 4) {
    return -1;
  }
  skip_blank(&p);
  long hh = num(&p, 2, &d);
  if (!d || *p != ':') {
    return -1;
  }
  p++;
  long mm = num(&p, 2, &d);
  if (!d) {
    return -1;
  }
  long ss = 0;
  if (*p == ':') {
    p++;
    ss = num(&p, 2, &d);
  }
  if (hh > 23 || mm > 59 || ss > 60) {
    return -1;
  }
  skip_blank(&p);
  int off = 0;
  if (*p == '+' || *p == '-') {
    int neg = *p == '-';
    p++;
    long z = num(&p, 4, &d);
    if (d == 4) {
      off = (int)(z / 100 * 60 + z % 100);
      off = neg ? -off : off;
    }
  } else if (isalpha((unsigned char)*p)) {
    size_t n = 0;
    while (isalpha((unsigned char)p[n])) {
      n++;
    }
    zone_name(p, n, &off);
  }
  struct tm tm = {.tm_year = (int)year - 1900,
                  .tm_mon = mon,
                  .tm_mday = (int)day,
                  .tm_hour = (int)hh,
                  .tm_min = (int)mm,
                  .tm_sec = (int)ss};
  time_t t = timegm(&tm);
  if (t == (time_t)-1) {
    return -1;
  }
  return (long long)t - (long long)off * 60;
}

void ctui_wm_mail_date_short(long long t, long long now, char *out,
                             size_t cap) {
  if (t < 0 || cap == 0) {
    if (cap) {
      out[0] = '\0';
    }
    return;
  }
  time_t tt = (time_t)t, tn = (time_t)now;
  struct tm a, b;
  localtime_r(&tt, &a);
  localtime_r(&tn, &b);
  /* today's midnight, and six days before it */
  struct tm mid = b;
  mid.tm_hour = mid.tm_min = mid.tm_sec = 0;
  mid.tm_isdst = -1;
  time_t today = mktime(&mid);
  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) {
    strftime(out, cap, "%H:%M", &a);
  } else if (tt < today && tt >= today - 6 * 86400) {
    strftime(out, cap, "%a %H:%M", &a);
  } else if (a.tm_year == b.tm_year && tt <= tn) {
    strftime(out, cap, "%b %d", &a);
  } else {
    strftime(out, cap, "%Y-%m-%d", &a);
  }
}
