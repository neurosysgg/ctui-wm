#ifndef CTUI_WM_META_TAGTEXT_H
#define CTUI_WM_META_TAGTEXT_H

#include <stddef.h>
#include <stdint.h>

/* A tag's text as UTF-8 (ctui-mus's player/tagtext.h, which the readers
 * here were ported from). A tag that isn't UTF-8 is read as Windows-1252:
 * ID3's encoding 0 is Latin-1 by the book, RIFF INFO whatever the
 * tagger's code page was, and 1252 is Latin-1 with the printable
 * 0x80-0x9F Windows taggers write (the ’ and –). A UTF-8 one is never cut
 * mid-character. */

/* the length of the UTF-8 character s[0..n) starts with (1-4), or 0 when
 * it isn't one: a stray byte, an overlong form, a surrogate, past
 * U+10FFFF, or cut off by n */
static inline size_t meta_utf8_len(const unsigned char *s, size_t n) {
  unsigned char c = s[0];
  if (c < 0x80) {
    return 1;
  }

  size_t len = c >= 0xC2 && c <= 0xDF   ? 2
               : (c & 0xF0) == 0xE0     ? 3
               : c >= 0xF0 && c <= 0xF4 ? 4
                                        : 0;
  if (len == 0 || n < len) {
    return 0;
  }

  for (size_t k = 1; k < len; k++) {
    if ((s[k] & 0xC0) != 0x80) {
      return 0;
    }
  }

  if ((c == 0xE0 && s[1] < 0xA0) || (c == 0xED && s[1] >= 0xA0) ||
      (c == 0xF0 && s[1] < 0x90) || (c == 0xF4 && s[1] >= 0x90)) {
    return 0;
  }

  return len;
}

/* code point cp as UTF-8 at dst (room for 4): its length */
static inline size_t meta_utf8_put(char *dst, uint32_t cp) {
  if (cp < 0x80) {
    dst[0] = (char)cp;
    return 1;
  }

  if (cp < 0x800) {
    dst[0] = (char)(0xC0 | (cp >> 6));
    dst[1] = (char)(0x80 | (cp & 0x3F));
    return 2;
  }

  if (cp < 0x10000) {
    dst[0] = (char)(0xE0 | (cp >> 12));
    dst[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    dst[2] = (char)(0x80 | (cp & 0x3F));

    return 3;
  }

  dst[0] = (char)(0xF0 | (cp >> 18));
  dst[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
  dst[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
  dst[3] = (char)(0x80 | (cp & 0x3F));

  return 4;
}

/* src's first len bytes, up to a NUL, into dst (cap >= 1) as UTF-8: as
 * they are when they're UTF-8 (a character cut off at the very end left
 * out: an older tool's truncation), else read as Windows-1252; whole
 * characters, as many as fit. Its length. */
static inline size_t meta_tag_text(char *dst, size_t cap, const void *src,
                                   size_t len) {
  /* 0x80-0x9F; 0: unassigned in 1252, kept as the control it is */
  static const unsigned short CP1252[32] = {
      0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
      0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0,      0x017D, 0,
      0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
      0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178};
  const unsigned char *s = src;
  size_t n = 0;

  while (n < len && s[n]) {
    n++;
  }

  size_t valid = 0;
  size_t w;
  int wide = 0; /* a character of more than one byte seen */

  while (valid < n && (w = meta_utf8_len(s + valid, n - valid)) > 0) {
    valid += w;
    wide |= w > 1;
  }

  int utf8 = valid == n;
  if (!utf8 && wide && s[valid] >= 0xC2 && s[valid] <= 0xF4) {
    /* UTF-8 so far, then a lead byte and only continuations to the end:
     * cut off (without the UTF-8 before, "Caf\xe9" is Latin-1) */
    size_t want = s[valid] >= 0xF0 ? 4 : s[valid] >= 0xE0 ? 3 : 2;
    size_t k = valid + 1;

    while (k < n && (s[k] & 0xC0) == 0x80) {
      k++;
    }

    utf8 = k == n && n - valid < want;
  }

  size_t out = 0;
  if (utf8) {
    while (out < valid) {
      w = meta_utf8_len(s + out, valid - out);
      if (w == 0 || w >= cap - out) {
        break;
      }

      for (size_t k = 0; k < w; k++) {
        dst[out + k] = (char)s[out + k];
      }

      out += w;
    }
  }

  else {
    for (size_t i = 0; i < n; i++) {
      unsigned cp = s[i] >= 0x80 && s[i] < 0xA0 && CP1252[s[i] - 0x80]
                        ? CP1252[s[i] - 0x80]
                        : s[i];
      char tmp[4];

      w = meta_utf8_put(tmp, cp);
      if (out + w >= cap) {
        break;
      }

      for (size_t k = 0; k < w; k++) {
        dst[out++] = tmp[k];
      }
    }
  }

  dst[out] = '\0';
  return out;
}

/* UTF-16 (len bytes; big-endian unless le, a BOM first deciding it when
 * bom) up to a 0 unit, into dst (cap >= 1) as UTF-8, surrogate pairs
 * joined and lone ones dropped: its length */
static inline size_t meta_utf16_text(char *dst, size_t cap,
                                     const unsigned char *s, size_t len, int le,
                                     int bom) {
  size_t i = 0;
  size_t out = 0;

  if (bom && len >= 2) {
    if (s[0] == 0xFF && s[1] == 0xFE) {
      le = 1;
      i = 2;
    }

    else if (s[0] == 0xFE && s[1] == 0xFF) {
      le = 0;
      i = 2;
    }
  }

  for (; i + 1 < len; i += 2) {
    uint32_t cu = le ? (uint32_t)s[i] | (uint32_t)s[i + 1] << 8
                     : (uint32_t)s[i] << 8 | s[i + 1];
    if (cu == 0) {
      break;
    }

    if (cu >= 0xD800 && cu <= 0xDBFF && i + 3 < len) {
      uint32_t lo = le ? (uint32_t)s[i + 2] | (uint32_t)s[i + 3] << 8
                       : (uint32_t)s[i + 2] << 8 | s[i + 3];
      if (lo >= 0xDC00 && lo <= 0xDFFF) {
        cu = 0x10000 + ((cu - 0xD800) << 10) + (lo - 0xDC00);
        i += 2;
      }
    }

    if (cu >= 0xD800 && cu <= 0xDFFF) {
      continue;
    }

    char tmp[4];
    size_t w = meta_utf8_put(tmp, cu);

    if (out + w >= cap) {
      break;
    }

    for (size_t k = 0; k < w; k++) {
      dst[out++] = tmp[k];
    }
  }

  dst[out] = '\0';
  return out;
}

#endif
