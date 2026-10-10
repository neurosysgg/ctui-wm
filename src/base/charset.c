/* strncasecmp is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/charset.h"

#include <ctype.h>
#include <errno.h>
#include <iconv.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char REPLACEMENT[] = "\xef\xbf\xbd";

/* s[0..n) checked as UTF-8: well-formed sequences copied, every byte of
 * a bad one a U+FFFD */
static void utf8_clean(const char *s, size_t n, CTUI_BUF *out) {
  const unsigned char *u = (const unsigned char *)s;
  size_t run = 0, i = 0;
  while (i < n) {
    unsigned char c = u[i];
    size_t len = c < 0x80                 ? 1
                 : c >= 0xc2 && c <= 0xdf ? 2
                 : c >= 0xe0 && c <= 0xef ? 3
                 : c >= 0xf0 && c <= 0xf4 ? 4
                                          : 0;
    int ok = len && i + len <= n;
    for (size_t k = 1; ok && k < len; k++) {
      ok = (u[i + k] & 0xc0) == 0x80;
    }
    /* overlongs, surrogates, past U+10FFFF */
    if (ok && len == 3) {
      ok = !(c == 0xe0 && u[i + 1] < 0xa0) && !(c == 0xed && u[i + 1] > 0x9f);
    } else if (ok && len == 4) {
      ok = !(c == 0xf0 && u[i + 1] < 0x90) && !(c == 0xf4 && u[i + 1] > 0x8f);
    }
    if (ok) {
      i += len;
      continue;
    }
    ctui_buf_add(out, s + run, i - run);
    ctui_buf_add(out, REPLACEMENT, 3);
    i++;
    run = i;
  }
  ctui_buf_add(out, s + run, n - run);
}

/* a label as iconv should get it: lower case, trimmed; latin-1 and ASCII
 * as windows-1252, UTF-8 as "" */
static void label(const char *charset, char *out, size_t cap) {
  size_t k = 0;
  const char *c = charset ? charset : "";
  while (isspace((unsigned char)*c) || *c == '"' || *c == '\'') {
    c++;
  }
  for (; *c && k + 1 < cap; c++) {
    out[k++] = (char)tolower((unsigned char)*c);
  }
  while (k > 0 && (isspace((unsigned char)out[k - 1]) || out[k - 1] == '"' ||
                   out[k - 1] == '\'')) {
    k--;
  }
  out[k] = '\0';
  static const char *const utf8[] = {"utf-8", "utf8", "unicode-1-1-utf-8"};
  static const char *const w1252[] = {
      "iso-8859-1", "iso8859-1", "iso_8859-1", "latin1",      "l1",
      "cp819",      "ibm819",    "us-ascii",   "ascii",       "iso-ir-100",
      "cp1252",     "x-cp1252",  "iso88591",   "windows-1252"};
  for (size_t i = 0; i < sizeof utf8 / sizeof *utf8; i++) {
    if (!strcmp(out, utf8[i])) {
      out[0] = '\0';
    }
  }
  for (size_t i = 0; i < sizeof w1252 / sizeof *w1252; i++) {
    if (!strcmp(out, w1252[i])) {
      snprintf(out, cap, "windows-1252");
    }
  }
}

int ctui_wm_charset_utf8(const char *charset, const char *s, size_t n,
                         CTUI_BUF *out) {
  char name[48];
  label(charset, name, sizeof name);
  if (!name[0]) {
    if (n >= 3 && !memcmp(s, "\xef\xbb\xbf", 3)) {
      s += 3;
      n -= 3;
    }
    utf8_clean(s, n, out);
    return 0;
  }
  iconv_t cd = iconv_open("UTF-8", name);
  if (cd == (iconv_t)-1) {
    utf8_clean(s, n, out);
    return -1;
  }
  /* iconv's output checked too: some sources (UCS-4, ...) give it values
   * past U+10FFFF, which it writes as UTF-8 regardless */
  CTUI_BUF raw = {0};
  char buf[4096];
  char *in = (char *)s;
  size_t left = n;
  while (left > 0) {
    char *o = buf;
    size_t room = sizeof buf;
    size_t r = iconv(cd, &in, &left, &o, &room);
    int e = errno;
    ctui_buf_add(&raw, buf, (size_t)(o - buf));
    if (r != (size_t)-1 || e == E2BIG) {
      continue;
    }
    /* EILSEQ: a byte it can't read; EINVAL: cut off at the end */
    ctui_buf_add(&raw, REPLACEMENT, 3);
    if (e != EILSEQ) {
      break;
    }
    in++;
    left--;
  }
  /* a stateful charset's closing sequence */
  char *o = buf;
  size_t room = sizeof buf;
  iconv(cd, NULL, NULL, &o, &room);
  ctui_buf_add(&raw, buf, (size_t)(o - buf));
  iconv_close(cd);
  utf8_clean(raw.s ? raw.s : "", raw.len, out);
  free(raw.s);
  ctui_buf_add(out, "", 0);
  return 0;
}

int ctui_wm_charset_from_utf8(const char *charset, const char *s, size_t n,
                              CTUI_BUF *out) {
  char name[48];
  label(charset, name, sizeof name);
  iconv_t cd = name[0] ? iconv_open(name, "UTF-8") : (iconv_t)-1;
  if (cd == (iconv_t)-1) {
    ctui_buf_add(out, s, n);
    return name[0] ? -1 : 0;
  }
  /* a character at a time: one the charset lacks fails with EILSEQ in
   * glibc, but musl writes '*' for it and counts an irreversible
   * conversion -- either way it becomes '?' (as does bad UTF-8) */
  char buf[64];
  for (size_t i = 0; i < n;) {
    unsigned char c = (unsigned char)s[i];
    size_t len = c < 0x80       ? 1
                 : c >> 5 == 6  ? 2
                 : c >> 4 == 14 ? 3
                 : c >> 3 == 30 ? 4
                                : 1;
    size_t k = 1;
    while (k < len && i + k < n && ((unsigned char)s[i + k] & 0xc0) == 0x80) {
      k++;
    }
    char *in = (char *)s + i, *o = buf;
    size_t left = k, room = sizeof buf;
    size_t r = k == len ? iconv(cd, &in, &left, &o, &room) : (size_t)-1;
    if (r == 0 && left == 0) {
      ctui_buf_add(out, buf, (size_t)(o - buf));
    } else {
      ctui_buf_add(out, "?", 1);
    }
    i += k;
  }
  char *o = buf;
  size_t room = sizeof buf;
  iconv(cd, NULL, NULL, &o, &room);
  ctui_buf_add(out, buf, (size_t)(o - buf));
  iconv_close(cd);
  ctui_buf_add(out, "", 0);
  return 0;
}

/* where "charset" starts in s[0..n) (any case), or NULL */
static const char *find_ci(const char *s, size_t n, const char *needle) {
  size_t l = strlen(needle);
  for (size_t i = 0; i + l <= n; i++) {
    if (strncasecmp(s + i, needle, l) == 0) {
      return s + i;
    }
  }
  return NULL;
}

/* the value at v (up to end): quoted, or up to a space, ';', '>' or a
 * quote, into out: 1 if it's non-empty */
static int value(const char *v, const char *end, char *out, size_t cap) {
  while (v < end && (*v == ' ' || *v == '=')) {
    v++;
  }
  char q = v < end && (*v == '"' || *v == '\'') ? *v++ : 0;
  size_t k = 0;
  for (; v < end && k + 1 < cap; v++) {
    if (q ? *v == q
          : (*v == ' ' || *v == ';' || *v == '>' || *v == '"' || *v == '\'' ||
             *v == '/' || *v == '\t' || *v == '\n')) {
      break;
    }
    out[k++] = *v;
  }
  out[k] = '\0';
  return k > 0;
}

int ctui_wm_charset_of_type(const char *type, char *out, size_t cap) {
  size_t n = strlen(type);
  const char *c = find_ci(type, n, "charset=");
  return c && value(c + 8, type + n, out, cap);
}

int ctui_wm_charset_sniff(const char *s, size_t n, char *out, size_t cap) {
  const unsigned char *u = (const unsigned char *)s;
  if (n >= 3 && u[0] == 0xef && u[1] == 0xbb && u[2] == 0xbf) {
    snprintf(out, cap, "utf-8");
    return 1;
  }
  if (n >= 2 &&
      ((u[0] == 0xfe && u[1] == 0xff) || (u[0] == 0xff && u[1] == 0xfe))) {
    snprintf(out, cap, "%s", u[0] == 0xfe ? "utf-16be" : "utf-16le");
    return 1;
  }
  size_t head = n < 4096 ? n : 4096;
  if (head >= 5 && !memcmp(s, "<?xml", 5)) {
    const char *e = memchr(s, '>', head);
    const char *enc = find_ci(s, e ? (size_t)(e - s) : head, "encoding");
    return enc && value(enc + 8, e ? e : s + head, out, cap);
  }
  /* <meta charset="x">, or http-equiv's content="...; charset=x" */
  for (const char *m = s; (m = find_ci(m, head - (size_t)(m - s), "<meta"));
       m += 5) {
    const char *e = memchr(m, '>', head - (size_t)(m - s));
    if (!e) {
      break;
    }
    const char *c = find_ci(m, (size_t)(e - m), "charset");
    if (c && value(c + 7, e, out, cap)) {
      return 1;
    }
  }
  return 0;
}
