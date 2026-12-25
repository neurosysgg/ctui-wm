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

/* text[0..text_len) checked as UTF-8: well-formed sequences copied, every
 * byte of a bad one a U+FFFD */
static void utf8_clean(const char *text, size_t text_len, CTUI_BUF *out) {
  const unsigned char *bytes = (const unsigned char *)text;
  size_t run = 0;
  size_t i = 0;

  while (i < text_len) {
    unsigned char ch = bytes[i];
    size_t len = ch < 0x80                  ? 1
                 : ch >= 0xc2 && ch <= 0xdf ? 2
                 : ch >= 0xe0 && ch <= 0xef ? 3
                 : ch >= 0xf0 && ch <= 0xf4 ? 4
                                            : 0;
    int ok = len && i + len <= text_len;

    for (size_t k = 1; ok && k < len; k++) {
      ok = (bytes[i + k] & 0xc0) == 0x80;
    }

    /* overlongs, surrogates, past U+10FFFF */
    if (ok && len == 3) {
      ok = !(ch == 0xe0 && bytes[i + 1] < 0xa0) &&
           !(ch == 0xed && bytes[i + 1] > 0x9f);
    }

    else if (ok && len == 4) {
      ok = !(ch == 0xf0 && bytes[i + 1] < 0x90) &&
           !(ch == 0xf4 && bytes[i + 1] > 0x8f);
    }

    if (ok) {
      i += len;
      continue;
    }

    ctui_buf_add(out, text + run, i - run);
    ctui_buf_add(out, REPLACEMENT, 3);
    i++;
    run = i;
  }

  ctui_buf_add(out, text + run, text_len - run);
}

/* a label as iconv should get it: lower case, trimmed; latin-1 and ASCII
 * as windows-1252, UTF-8 as "" */
static void label(const char *charset, char *out, size_t cap) {
  size_t slot = 0;
  const char *cur = charset ? charset : "";

  while (isspace((unsigned char)*cur) || *cur == '"' || *cur == '\'') {
    cur++;
  }

  for (; *cur && slot + 1 < cap; cur++) {
    out[slot++] = (char)tolower((unsigned char)*cur);
  }

  while (slot > 0 && (isspace((unsigned char)out[slot - 1]) ||
                      out[slot - 1] == '"' || out[slot - 1] == '\'')) {
    slot--;
  }

  out[slot] = '\0';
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

int ctui_wm_charset_utf8(const char *charset, const char *text, size_t text_len,
                         CTUI_BUF *out) {
  char name[48];
  label(charset, name, sizeof name);

  if (!name[0]) {
    if (text_len >= 3 && !memcmp(text, "\xef\xbb\xbf", 3)) {
      text += 3;
      text_len -= 3;
    }

    utf8_clean(text, text_len, out);
    return 0;
  }

  iconv_t conv = iconv_open("UTF-8", name);
  if (conv == (iconv_t)-1) {
    utf8_clean(text, text_len, out);
    return -1;
  }

  /* iconv's output checked too: some sources (UCS-4, ...) give it values
   * past U+10FFFF, which it writes as UTF-8 regardless */
  CTUI_BUF raw = {0};
  char buf[4096];
  char *in = (char *)text;
  size_t left = text_len;

  while (left > 0) {
    char *out_at = buf;
    size_t room = sizeof buf;
    size_t result = iconv(conv, &in, &left, &out_at, &room);
    int saved_errno = errno;

    ctui_buf_add(&raw, buf, (size_t)(out_at - buf));
    if (result != (size_t)-1 || saved_errno == E2BIG) {
      continue;
    }

    /* EILSEQ: a byte it can't read; EINVAL: cut off at the end */
    ctui_buf_add(&raw, REPLACEMENT, 3);
    if (saved_errno != EILSEQ) {
      break;
    }

    in++;
    left--;
  }

  /* a stateful charset's closing sequence */
  char *out_at = buf;
  size_t room = sizeof buf;

  iconv(conv, NULL, NULL, &out_at, &room);
  ctui_buf_add(&raw, buf, (size_t)(out_at - buf));
  iconv_close(conv);
  utf8_clean(raw.s ? raw.s : "", raw.len, out);
  free(raw.s);
  ctui_buf_add(out, "", 0);

  return 0;
}

int ctui_wm_charset_from_utf8(const char *charset, const char *text,
                              size_t text_len, CTUI_BUF *out) {
  char name[48];
  label(charset, name, sizeof name);
  iconv_t conv = name[0] ? iconv_open(name, "UTF-8") : (iconv_t)-1;

  if (conv == (iconv_t)-1) {
    ctui_buf_add(out, text, text_len);
    return name[0] ? -1 : 0;
  }

  /* a character at a time: one the charset lacks fails with EILSEQ in
   * glibc, but musl writes '*' for it and counts an irreversible
   * conversion -- either way it becomes '?' (as does bad UTF-8) */
  char buf[64];
  for (size_t i = 0; i < text_len;) {
    unsigned char ch = (unsigned char)text[i];
    size_t len = ch < 0x80       ? 1
                 : ch >> 5 == 6  ? 2
                 : ch >> 4 == 14 ? 3
                 : ch >> 3 == 30 ? 4
                                 : 1;
    size_t used_len = 1;

    while (used_len < len && i + used_len < text_len &&
           ((unsigned char)text[i + used_len] & 0xc0) == 0x80) {
      used_len++;
    }

    char *in = (char *)text + i;
    char *out_at = buf;
    size_t left = used_len;
    size_t room = sizeof buf;
    size_t rc =
        used_len == len ? iconv(conv, &in, &left, &out_at, &room) : (size_t)-1;

    if (rc == 0 && left == 0) {
      ctui_buf_add(out, buf, (size_t)(out_at - buf));
    }

    else {
      ctui_buf_add(out, "?", 1);
    }

    i += used_len;
  }

  char *out_at = buf;
  size_t room = sizeof buf;

  iconv(conv, NULL, NULL, &out_at, &room);
  ctui_buf_add(out, buf, (size_t)(out_at - buf));
  iconv_close(conv);
  ctui_buf_add(out, "", 0);

  return 0;
}

/* where "charset" starts in text[0..len) (any case), or NULL */
static const char *find_ci(const char *text, size_t len, const char *needle) {
  size_t text_len = strlen(needle);
  for (size_t i = 0; i + text_len <= len; i++) {
    if (strncasecmp(text + i, needle, text_len) == 0) {
      return text + i;
    }
  }

  return NULL;
}

/* the value at `val` (up to end): quoted, or up to a space, ';', '>' or a
 * quote, into out: 1 if it's non-empty */
static int value(const char *val, const char *end, char *out, size_t cap) {
  while (val < end && (*val == ' ' || *val == '=')) {
    val++;
  }

  char quote = val < end && (*val == '"' || *val == '\'') ? *val++ : 0;
  size_t slot = 0;

  for (; val < end && slot + 1 < cap; val++) {
    if (quote ? *val == quote
              : (*val == ' ' || *val == ';' || *val == '>' || *val == '"' ||
                 *val == '\'' || *val == '/' || *val == '\t' || *val == '\n')) {
      break;
    }

    out[slot++] = *val;
  }

  out[slot] = '\0';
  return slot > 0;
}

int ctui_wm_charset_of_type(const char *type, char *out, size_t cap) {
  size_t len = strlen(type);
  const char *cur = find_ci(type, len, "charset=");
  return cur && value(cur + 8, type + len, out, cap);
}

int ctui_wm_charset_sniff(const char *text, size_t len, char *out, size_t cap) {
  const unsigned char *bytes = (const unsigned char *)text;
  if (len >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf) {
    snprintf(out, cap, "utf-8");
    return 1;
  }

  if (len >= 2 && ((bytes[0] == 0xfe && bytes[1] == 0xff) ||
                   (bytes[0] == 0xff && bytes[1] == 0xfe))) {
    snprintf(out, cap, "%s", bytes[0] == 0xfe ? "utf-16be" : "utf-16le");
    return 1;
  }

  size_t head = len < 4096 ? len : 4096;
  if (head >= 5 && !memcmp(text, "<?xml", 5)) {
    const char *end = memchr(text, '>', head);
    const char *enc =
        find_ci(text, end ? (size_t)(end - text) : head, "encoding");
    return enc && value(enc + 8, end ? end : text + head, out, cap);
  }

  /* <meta charset="x">, or http-equiv's content="...; charset=x" */
  for (const char *msg = text;
       (msg = find_ci(msg, head - (size_t)(msg - text), "<meta")); msg += 5) {
    const char *end = memchr(msg, '>', head - (size_t)(msg - text));
    if (!end) {
      break;
    }

    const char *cur = find_ci(msg, (size_t)(end - msg), "charset");
    if (cur && value(cur + 7, end, out, cap)) {
      return 1;
    }
  }

  return 0;
}
