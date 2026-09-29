/* strncasecmp() */
#define _DEFAULT_SOURCE

#include "mime.h"

#include "b64.h"

#include "base/charset.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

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
  *w = (WORD){s + cs, star ? (size_t)(star - (s + cs)) : cl, enc, s + t,
              e - t, e + 2};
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
    if (c == 0xC2 && i + 1 < out->len &&
        (unsigned char)out->s[i + 1] >= 0x80 &&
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
