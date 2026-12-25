/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "prefs.h"

#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void skip_space(const char **text_at) {
  const char *cur = *text_at;
  for (;;) {
    cur += strspn(cur, " \t\r\n\f\v");
    if (cur[0] == '/' && cur[1] == '/') {
      cur += strcspn(cur, "\n");
    }

    else if (cur[0] == '#') {
      cur += strcspn(cur, "\n");
    }

    else if (cur[0] == '/' && cur[1] == '*') {
      const char *end = strstr(cur + 2, "*/");
      cur = end ? end + 2 : cur + strlen(cur);
    }

    else {
      break;
    }
  }

  *text_at = cur;
}

static int hex(char ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

/* `len` hex digits at `cur`: their value, or -1 */
static long hexn(const char *cur, int len) {
  long number = 0;
  for (int i = 0; i < len; i++) {
    int digit = hex(cur[i]);
    if (digit < 0) {
      return -1;
    }

    number = number * 16 + digit;
  }

  return number;
}

static size_t utf8(unsigned long codepoint, char *out) {
  if (codepoint < 0x80) {
    out[0] = (char)codepoint;
    return 1;
  }

  if (codepoint < 0x800) {
    out[0] = (char)(0xc0 | codepoint >> 6);
    out[1] = (char)(0x80 | (codepoint & 0x3f));
    return 2;
  }

  if (codepoint < 0x10000) {
    out[0] = (char)(0xe0 | codepoint >> 12);
    out[1] = (char)(0x80 | (codepoint >> 6 & 0x3f));
    out[2] = (char)(0x80 | (codepoint & 0x3f));

    return 3;
  }

  out[0] = (char)(0xf0 | codepoint >> 18);
  out[1] = (char)(0x80 | (codepoint >> 12 & 0x3f));
  out[2] = (char)(0x80 | (codepoint >> 6 & 0x3f));
  out[3] = (char)(0x80 | (codepoint & 0x3f));

  return 4;
}

/* a quoted string at *text_at (its quote char first): a new string, *text_at
 * past it; NULL if it doesn't parse (or has a NUL in it) */
static char *string(const char **text_at) {
  const char *cur = *text_at;
  char quote = *cur++;
  const char *end = cur;

  while (*end && *end != quote) {
    end += end[0] == '\\' && end[1] ? 2 : 1;
  }

  if (*end != quote) {
    return NULL;
  }

  /* escapes only shrink: \uXXXX (6) is at most 3 bytes, a pair (12) 4 */
  char *out = malloc((size_t)(end - cur) + 1);
  if (!out) {
    return NULL;
  }

  size_t off = 0;
  while (cur < end) {
    if (*cur != '\\') {
      out[off++] = *cur++;
      continue;
    }

    cur++;
    long ch;

    switch (*cur) {
    case 'n':
      ch = '\n';
      cur++;
      break;
    case 'r':
      ch = '\r';
      cur++;
      break;
    case 't':
      ch = '\t';
      cur++;
      break;
    case 'x':
      ch = end - cur > 2 ? hexn(cur + 1, 2) : -1;
      cur += 3;
      break;
    case 'u':
      ch = end - cur > 4 ? hexn(cur + 1, 4) : -1;
      cur += 5;

      if (ch >= 0xd800 && ch < 0xdc00) {
        long lo = end - cur > 5 && cur[0] == '\\' && cur[1] == 'u'
                      ? hexn(cur + 2, 4)
                      : -1;
        ch = lo >= 0xdc00 && lo < 0xe000
                 ? 0x10000 + ((ch - 0xd800) << 10) + (lo - 0xdc00)
                 : -1;
        cur += 6;
      }

      else if (ch >= 0xdc00 && ch < 0xe000) {
        ch = -1;
      }

      break;
    default:
      ch = (unsigned char)*cur++;
      break;
    }

    if (ch <= 0) {
      free(out);
      return NULL;
    }

    off += utf8((unsigned long)ch, out + off);
  }

  out[off] = '\0';
  *text_at = end + 1;
  return out;
}

/* a value at *text_at: a new string, *text_at past it; NULL if it doesn't
 * parse */
static char *value(const char **text_at) {
  const char *cur = *text_at;
  if (*cur == '"' || *cur == '\'') {
    return string(text_at);
  }

  const char *words[] = {"true", "false"};
  for (int i = 0; i < 2; i++) {
    size_t len = strlen(words[i]);
    if (!strncmp(cur, words[i], len)) {
      *text_at = cur + len;
      return strdup(words[i]);
    }
  }

  const char *digits = cur + (*cur == '-' || *cur == '+');
  size_t text_len = strspn(digits, "0123456789");

  if (!text_len) {
    return NULL;
  }

  char *out = malloc(text_len + 2);
  if (out) {
    size_t off = 0;
    if (*cur == '-') {
      out[off++] = '-';
    }

    memcpy(out + off, digits, text_len);
    out[off + text_len] = '\0';
  }

  *text_at = digits + text_len;
  return out;
}

static int expect(const char **text_at, char ch) {
  skip_space(text_at);
  if (**text_at != ch) {
    return 0;
  }

  (*text_at)++;
  skip_space(text_at);
  return 1;
}

static int add(CTUI_WM_PREFS *prefs, char *name, char *val) {
  if (prefs->n == prefs->cap) {
    int cap = prefs->cap ? prefs->cap * 2 : 64;
    CTUI_WM_PREF *pref = realloc(prefs->v, (size_t)cap * sizeof *pref);

    if (!pref) {
      return -1;
    }

    prefs->v = pref;
    prefs->cap = cap;
  }

  prefs->v[prefs->n++] = (CTUI_WM_PREF){name, val};
  return 0;
}

int ctui_wm_prefs_parse(const char *text, CTUI_WM_PREFS *prefs) {
  memset(prefs, 0, sizeof *prefs);
  const char *str = text;

  for (;;) {
    skip_space(&str);
    if (!*str) {
      return 0;
    }

    size_t id = strspn(str, "abcdefghijklmnopqrstuvwxyz_");
    char *name = NULL;
    char *val = NULL;
    const char *input = str + id;
    int ok = ((id == 9 && !strncmp(str, "user_pref", 9)) ||
              (id == 4 && !strncmp(str, "pref", 4)) ||
              (id == 11 && !strncmp(str, "sticky_pref", 11))) &&
             expect(&input, '(') && (*input == '"' || *input == '\'') &&
             (name = string(&input)) && expect(&input, ',') &&
             (val = value(&input));

    if (ok) {
      skip_space(&input);
      /* pref("x", 1, locked): attributes, default files' only */
      while (*input == ',') {
        input++;
        skip_space(&input);
        input += strspn(input, "abcdefghijklmnopqrstuvwxyz_");
        skip_space(&input);
      }

      ok = expect(&input, ')') && *input == ';';
    }

    if (!ok) {
      free(name);
      free(val);
      prefs->bad++;
      /* on to the next statement: past the next ';' or line */
      str += strcspn(str, ";\n");
      str += *str != '\0';
      continue;
    }

    if (add(prefs, name, val) != 0) {
      free(name);
      free(val);
      ctui_wm_prefs_free(prefs);

      return -1;
    }

    str = input + 1;
  }
}

void ctui_wm_prefs_free(CTUI_WM_PREFS *prefs) {
  for (int i = 0; i < prefs->n; i++) {
    free(prefs->v[i].name);
    free(prefs->v[i].value);
  }

  free(prefs->v);
  memset(prefs, 0, sizeof *prefs);
}

const char *ctui_wm_prefs_get(const CTUI_WM_PREFS *prefs, const char *name) {
  for (int i = prefs->n - 1; i >= 0; i--) {
    if (!strcmp(prefs->v[i].name, name)) {
      return prefs->v[i].value;
    }
  }

  return NULL;
}

const char *ctui_wm_prefs_getf(const CTUI_WM_PREFS *prefs, const char *fmt,
                               ...) {
  char name[512];
  va_list ap;
  va_start(ap, fmt);
  int written = vsnprintf(name, sizeof name, fmt, ap);

  va_end(ap);
  return written >= 0 && (size_t)written < sizeof name
             ? ctui_wm_prefs_get(prefs, name)
             : NULL;
}

int ctui_wm_prefs_int(const char *value, int fallback) {
  if (!value) {
    return fallback;
  }

  const char *digits = value + (*value == '-');
  if (!*digits || digits[strspn(digits, "0123456789")] || strlen(digits) > 9) {
    return fallback;
  }

  return atoi(value);
}
