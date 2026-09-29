/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "prefs.h"

#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void skip_space(const char **s) {
  const char *p = *s;
  for (;;) {
    p += strspn(p, " \t\r\n\f\v");
    if (p[0] == '/' && p[1] == '/') {
      p += strcspn(p, "\n");
    } else if (p[0] == '#') {
      p += strcspn(p, "\n");
    } else if (p[0] == '/' && p[1] == '*') {
      const char *end = strstr(p + 2, "*/");
      p = end ? end + 2 : p + strlen(p);
    } else {
      break;
    }
  }
  *s = p;
}

static int hex(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

/* n hex digits at p: their value, or -1 */
static long hexn(const char *p, int n) {
  long v = 0;
  for (int i = 0; i < n; i++) {
    int d = hex(p[i]);
    if (d < 0) {
      return -1;
    }
    v = v * 16 + d;
  }
  return v;
}

static size_t utf8(unsigned long c, char *out) {
  if (c < 0x80) {
    out[0] = (char)c;
    return 1;
  }
  if (c < 0x800) {
    out[0] = (char)(0xc0 | c >> 6);
    out[1] = (char)(0x80 | (c & 0x3f));
    return 2;
  }
  if (c < 0x10000) {
    out[0] = (char)(0xe0 | c >> 12);
    out[1] = (char)(0x80 | (c >> 6 & 0x3f));
    out[2] = (char)(0x80 | (c & 0x3f));
    return 3;
  }
  out[0] = (char)(0xf0 | c >> 18);
  out[1] = (char)(0x80 | (c >> 12 & 0x3f));
  out[2] = (char)(0x80 | (c >> 6 & 0x3f));
  out[3] = (char)(0x80 | (c & 0x3f));
  return 4;
}

/* a quoted string at *s (its quote char first): a new string, *s past it;
 * NULL if it doesn't parse (or has a NUL in it) */
static char *string(const char **s) {
  const char *p = *s;
  char q = *p++;
  const char *end = p;
  while (*end && *end != q) {
    end += end[0] == '\\' && end[1] ? 2 : 1;
  }
  if (*end != q) {
    return NULL;
  }
  /* escapes only shrink: \uXXXX (6) is at most 3 bytes, a pair (12) 4 */
  char *out = malloc((size_t)(end - p) + 1);
  if (!out) {
    return NULL;
  }
  size_t o = 0;
  while (p < end) {
    if (*p != '\\') {
      out[o++] = *p++;
      continue;
    }
    p++;
    long c;
    switch (*p) {
    case 'n': c = '\n', p++; break;
    case 'r': c = '\r', p++; break;
    case 't': c = '\t', p++; break;
    case 'x':
      c = end - p > 2 ? hexn(p + 1, 2) : -1;
      p += 3;
      break;
    case 'u':
      c = end - p > 4 ? hexn(p + 1, 4) : -1;
      p += 5;
      if (c >= 0xd800 && c < 0xdc00) {
        long lo = end - p > 5 && p[0] == '\\' && p[1] == 'u' ? hexn(p + 2, 4)
                                                             : -1;
        c = lo >= 0xdc00 && lo < 0xe000
                ? 0x10000 + ((c - 0xd800) << 10) + (lo - 0xdc00)
                : -1;
        p += 6;
      } else if (c >= 0xdc00 && c < 0xe000) {
        c = -1;
      }
      break;
    default: c = (unsigned char)*p++; break;
    }
    if (c <= 0) {
      free(out);
      return NULL;
    }
    o += utf8((unsigned long)c, out + o);
  }
  out[o] = '\0';
  *s = end + 1;
  return out;
}

/* a value at *s: a new string, *s past it; NULL if it doesn't parse */
static char *value(const char **s) {
  const char *p = *s;
  if (*p == '"' || *p == '\'') {
    return string(s);
  }
  const char *words[] = {"true", "false"};
  for (int i = 0; i < 2; i++) {
    size_t n = strlen(words[i]);
    if (!strncmp(p, words[i], n)) {
      *s = p + n;
      return strdup(words[i]);
    }
  }
  const char *d = p + (*p == '-' || *p == '+');
  size_t n = strspn(d, "0123456789");
  if (!n) {
    return NULL;
  }
  char *out = malloc(n + 2);
  if (out) {
    size_t o = 0;
    if (*p == '-') {
      out[o++] = '-';
    }
    memcpy(out + o, d, n);
    out[o + n] = '\0';
  }
  *s = d + n;
  return out;
}

static int expect(const char **s, char c) {
  skip_space(s);
  if (**s != c) {
    return 0;
  }
  (*s)++;
  skip_space(s);
  return 1;
}

static int add(CTUI_WM_PREFS *p, char *name, char *val) {
  if (p->n == p->cap) {
    int cap = p->cap ? p->cap * 2 : 64;
    CTUI_WM_PREF *v = realloc(p->v, (size_t)cap * sizeof *v);
    if (!v) {
      return -1;
    }
    p->v = v;
    p->cap = cap;
  }
  p->v[p->n++] = (CTUI_WM_PREF){name, val};
  return 0;
}

int ctui_wm_prefs_parse(const char *text, CTUI_WM_PREFS *p) {
  memset(p, 0, sizeof *p);
  const char *s = text;
  for (;;) {
    skip_space(&s);
    if (!*s) {
      return 0;
    }
    size_t id = strspn(s, "abcdefghijklmnopqrstuvwxyz_");
    char *name = NULL, *val = NULL;
    const char *t = s + id;
    int ok = ((id == 9 && !strncmp(s, "user_pref", 9)) ||
              (id == 4 && !strncmp(s, "pref", 4)) ||
              (id == 11 && !strncmp(s, "sticky_pref", 11))) &&
             expect(&t, '(') && (*t == '"' || *t == '\'') &&
             (name = string(&t)) && expect(&t, ',') && (val = value(&t));
    if (ok) {
      skip_space(&t);
      /* pref("x", 1, locked): attributes, default files' only */
      while (*t == ',') {
        t++;
        skip_space(&t);
        t += strspn(t, "abcdefghijklmnopqrstuvwxyz_");
        skip_space(&t);
      }
      ok = expect(&t, ')') && *t == ';';
    }
    if (!ok) {
      free(name);
      free(val);
      p->bad++;
      /* on to the next statement: past the next ';' or line */
      s += strcspn(s, ";\n");
      s += *s != '\0';
      continue;
    }
    if (add(p, name, val) != 0) {
      free(name);
      free(val);
      ctui_wm_prefs_free(p);
      return -1;
    }
    s = t + 1;
  }
}

void ctui_wm_prefs_free(CTUI_WM_PREFS *p) {
  for (int i = 0; i < p->n; i++) {
    free(p->v[i].name);
    free(p->v[i].value);
  }
  free(p->v);
  memset(p, 0, sizeof *p);
}

const char *ctui_wm_prefs_get(const CTUI_WM_PREFS *p, const char *name) {
  for (int i = p->n - 1; i >= 0; i--) {
    if (!strcmp(p->v[i].name, name)) {
      return p->v[i].value;
    }
  }
  return NULL;
}

const char *ctui_wm_prefs_getf(const CTUI_WM_PREFS *p, const char *fmt, ...) {
  char name[512];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(name, sizeof name, fmt, ap);
  va_end(ap);
  return n >= 0 && (size_t)n < sizeof name ? ctui_wm_prefs_get(p, name) : NULL;
}

int ctui_wm_prefs_int(const char *value, int fallback) {
  if (!value) {
    return fallback;
  }
  const char *d = value + (*value == '-');
  if (!*d || d[strspn(d, "0123456789")] || strlen(d) > 9) {
    return fallback;
  }
  return atoi(value);
}
