#ifndef CTUI_WM_FILES_IXJSON_H
#define CTUI_WM_FILES_IXJSON_H

/* The index's JSON, private to its files (fileindex.c, ixbuild.c,
 * ixchanges.c): a scanner over a known shape (no tree; strict, a broken
 * value fails), and strings as the index writes them -- UTF-8 as it is, a
 * byte that isn't UTF-8 as \udcXX (Python's surrogateescape: names are
 * bytes, JSON is text). Inline: the scanner runs per number and per name
 * of a million-entry index. */

#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* a name or a meta text: what a string may decode to */
#define CTUI_WM_FILES_IXJ_TEXT_MAX 65536

/* a cursor over a section's text */
typedef struct {
  const char *p, *end;
} IXJ;

static inline void ixj_ws(IXJ *c) {
  while (c->p < c->end &&
         (*c->p == ' ' || *c->p == '\n' || *c->p == '\t' || *c->p == '\r')) {
    c->p++;
  }
}

static inline int ixj_expect(IXJ *c, char ch) {
  ixj_ws(c);
  if (c->p < c->end && *c->p == ch) {
    c->p++;
    return 1;
  }

  return 0;
}

/* an integer: 0, or -1 */
static inline int ixj_num(IXJ *c, long long *out) {
  const char *p = c->p;
  const char *end = c->end;

  while (p < end && (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r')) {
    p++;
  }

  int neg = p < end && *p == '-';
  p += neg;
  const char *digits = p;
  unsigned long long v = 0;

  /* 19 digits always fit in an unsigned long long */
  while (p < end && (unsigned)(*p - '0') <= 9 && p - digits < 19) {
    v = v * 10 + (unsigned)(*p - '0');
    p++;
  }

  if (p == digits || (p < end && (unsigned)(*p - '0') <= 9) ||
      v > (unsigned long long)LLONG_MAX) {
    return -1;
  }

  c->p = p;
  *out = neg ? -(long long)v : (long long)v;
  return 0;
}

static inline int ixj_hex4(const char *p, const char *end, unsigned *out) {
  if (end - p < 4) {
    return -1;
  }

  unsigned v = 0;
  for (int i = 0; i < 4; i++) {
    char h = p[i];
    int d = h >= '0' && h <= '9'   ? h - '0'
            : h >= 'a' && h <= 'f' ? h - 'a' + 10
            : h >= 'A' && h <= 'F' ? h - 'A' + 10
                                   : -1;

    if (d < 0) {
      return -1;
    }

    v = v * 16 + (unsigned)d;
  }

  *out = v;
  return 0;
}

static inline size_t ixj_put_utf8(char *o, unsigned cp) {
  if (cp < 0x80) {
    o[0] = (char)cp;
    return 1;
  }

  if (cp < 0x800) {
    o[0] = (char)(0xc0 | cp >> 6);
    o[1] = (char)(0x80 | (cp & 0x3f));
    return 2;
  }

  if (cp < 0x10000) {
    o[0] = (char)(0xe0 | cp >> 12);
    o[1] = (char)(0x80 | (cp >> 6 & 0x3f));
    o[2] = (char)(0x80 | (cp & 0x3f));

    return 3;
  }

  o[0] = (char)(0xf0 | cp >> 18);
  o[1] = (char)(0x80 | (cp >> 12 & 0x3f));
  o[2] = (char)(0x80 | (cp >> 6 & 0x3f));
  o[3] = (char)(0x80 | (cp & 0x3f));

  return 4;
}

/* a string decoded into o (room: as long as its text, which it never
 * outgrows), NUL-terminated: its length, or -1 (a NUL in it, broken) */
static inline long ixj_str(IXJ *c, char *o) {
  ixj_ws(c);
  if (c->p >= c->end || *c->p != '"') {
    return -1;
  }

  const char *p = c->p + 1;
  size_t n = 0;

  while (p < c->end && *p != '"') {
    unsigned char ch = (unsigned char)*p;
    if (ch < 0x20) {
      return -1;
    }

    if (ch != '\\') {
      /* the run up to the next quote, escape or control byte at once */
      const char *run = p;
      while (p < c->end && *p != '"' && *p != '\\' &&
             (unsigned char)*p >= 0x20) {
        p++;
      }

      memcpy(o + n, run, (size_t)(p - run));
      n += (size_t)(p - run);
      continue;
    }

    if (++p >= c->end) {
      return -1;
    }

    char e = *p++;
    unsigned cp;

    switch (e) {
    case '"':
    case '\\':
    case '/':
      o[n++] = e;
      break;
    case 'b':
      o[n++] = '\b';
      break;
    case 'f':
      o[n++] = '\f';
      break;
    case 'n':
      o[n++] = '\n';
      break;
    case 'r':
      o[n++] = '\r';
      break;
    case 't':
      o[n++] = '\t';
      break;
    case 'u':
      if (ixj_hex4(p, c->end, &cp) != 0 || cp == 0) {
        return -1;
      }

      p += 4;
      if (cp >= 0xd800 && cp <= 0xdbff) {
        unsigned lo;
        if (c->end - p < 6 || p[0] != '\\' || p[1] != 'u' ||
            ixj_hex4(p + 2, c->end, &lo) != 0 || lo < 0xdc00 || lo > 0xdfff) {
          return -1;
        }

        p += 6;
        cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
      }

      else if (cp >= 0xdc80 && cp <= 0xdcff) {
        o[n++] = (char)(cp & 0xff); /* a byte that wasn't UTF-8 */
        break;
      }

      else if (cp >= 0xdc00 && cp <= 0xdfff) {
        return -1;
      }

      n += ixj_put_utf8(o + n, cp);
      break;
    default:
      return -1;
    }
  }

  if (p >= c->end || n >= CTUI_WM_FILES_IXJ_TEXT_MAX) {
    return -1;
  }

  c->p = p + 1;
  o[n] = '\0';
  return (long)n;
}

/* a string as it stands in the map when it has no escape (*at into the
 * map), else decoded into o (*at = o, NUL-terminated): its length, or -1 */
static inline long ixj_raw_str(IXJ *c, char *o, const char **at) {
  ixj_ws(c);
  if (c->p >= c->end || *c->p != '"') {
    return -1;
  }

  const char *p = c->p + 1;
  while (p < c->end && *p != '"' && *p != '\\' && (unsigned char)*p >= 0x20) {
    p++;
  }

  if (p < c->end && *p == '"' && p - (c->p + 1) < CTUI_WM_FILES_IXJ_TEXT_MAX) {
    *at = c->p + 1;
    long n = (long)(p - *at);

    c->p = p + 1;
    return n;
  }

  *at = o;
  return ixj_str(c, o);
}

/* the next element of an array: 1 there's one, 0 the array ended, -1
 * broken. first: none read yet */
static inline int ixj_next(IXJ *c, int first) {
  ixj_ws(c);
  if (c->p < c->end && *c->p == ']') {
    c->p++;
    return 0;
  }

  return first || ixj_expect(c, ',') ? 1 : -1;
}

static inline int ixj_at_end(IXJ *c) {
  ixj_ws(c);
  return c->p == c->end;
}

/* --- writing --- */

/* the length of the well-formed UTF-8 sequence at p (no overlongs, no
 * surrogates, nothing past U+10FFFF), 0 for none */
static inline int ixj_utf8_len(const unsigned char *p) {
  if (p[0] >= 0xc2 && p[0] <= 0xdf) {
    return (p[1] & 0xc0) == 0x80 ? 2 : 0;
  }

  if (p[0] >= 0xe0 && p[0] <= 0xef) {
    unsigned lo = p[0] == 0xe0 ? 0xa0 : 0x80;
    unsigned hi = p[0] == 0xed ? 0x9f : 0xbf;
    return p[1] >= lo && p[1] <= hi && (p[2] & 0xc0) == 0x80 ? 3 : 0;
  }

  if (p[0] >= 0xf0 && p[0] <= 0xf4) {
    unsigned lo = p[0] == 0xf0 ? 0x90 : 0x80;
    unsigned hi = p[0] == 0xf4 ? 0x8f : 0xbf;
    return p[1] >= lo && p[1] <= hi && (p[2] & 0xc0) == 0x80 &&
                   (p[3] & 0xc0) == 0x80
               ? 4
               : 0;
  }

  return 0;
}

/* s quoted, through put (runs of plain bytes at once) */
static inline void ixj_put_str(void (*put)(void *ctx, const char *text,
                                           size_t len),
                               void *ctx, const char *s) {
  put(ctx, "\"", 1);
  const unsigned char *p = (const unsigned char *)s;

  while (*p) {
    const unsigned char *run = p;
    int n = 0;

    while (*p && *p != '"' && *p != '\\' && *p >= 0x20 &&
           (*p < 0x80 || (n = ixj_utf8_len(p)) > 0)) {
      p += *p < 0x80 ? 1 : n;
    }

    if (p > run) {
      put(ctx, (const char *)run, (size_t)(p - run));
    }

    if (!*p) {
      break;
    }

    char esc[8];
    if (*p == '"' || *p == '\\') {
      esc[0] = '\\';
      esc[1] = (char)*p;
      put(ctx, esc, 2);
    }

    else {
      /* a control byte, or one that isn't UTF-8 */
      snprintf(esc, sizeof esc, *p < 0x20 ? "\\u%04x" : "\\udc%02x", *p);
      put(ctx, esc, 6);
    }

    p++;
  }

  put(ctx, "\"", 1);
}

#endif
