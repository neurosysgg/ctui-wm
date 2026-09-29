/* strncasecmp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "imap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* lists deeper than this are refused (BODYSTRUCTURE nests a few levels) */
#define DEPTH 32

typedef struct {
  const char *start, *p, *end;
  char *err;
  size_t err_cap;
  int depth;
} PARSER;

static int fail(PARSER *ps, const char *what) {
  snprintf(ps->err, ps->err_cap, "%s at byte %zu", what,
           (size_t)(ps->p - ps->start));
  return -1;
}

static void val_free(CTUI_WM_IMAP_VAL *v) {
  free(v->s);
  for (int i = 0; i < v->n; i++) {
    val_free(&v->items[i]);
  }
  free(v->items);
  memset(v, 0, sizeof *v);
}

static int set_text(CTUI_WM_IMAP_VAL *v, CTUI_WM_IMAP_KIND kind, const char *s,
                    size_t n) {
  v->kind = kind;
  v->s = malloc(n + 1);
  if (!v->s) {
    return -1;
  }
  memcpy(v->s, s, n);
  v->s[n] = '\0';
  v->len = n;
  return 0;
}

static int push(CTUI_WM_IMAP_VAL *list, int *cap, CTUI_WM_IMAP_VAL **slot) {
  if (list->n == *cap) {
    int ncap = *cap ? *cap * 2 : 8;
    CTUI_WM_IMAP_VAL *items =
        realloc(list->items, (size_t)ncap * sizeof *items);
    if (!items) {
      return -1;
    }
    list->items = items;
    *cap = ncap;
  }
  *slot = &list->items[list->n++];
  memset(*slot, 0, sizeof **slot);
  return 0;
}

static int value(PARSER *ps, CTUI_WM_IMAP_VAL *v, char close);

/* values up to close (')' or ']', consumed) or, with close 0, the end,
 * into the LIST v */
static int values(PARSER *ps, CTUI_WM_IMAP_VAL *v, char close) {
  v->kind = CTUI_WM_IMAP_LIST;
  int cap = 0;
  if (++ps->depth > DEPTH) {
    return fail(ps, "lists nested too deep");
  }
  for (;;) {
    while (ps->p < ps->end && *ps->p == ' ') {
      ps->p++;
    }
    if (ps->p == ps->end) {
      if (close) {
        return fail(ps, "a list not closed");
      }
      break;
    }
    if (close && *ps->p == close) {
      ps->p++;
      break;
    }
    CTUI_WM_IMAP_VAL *item;
    if (push(v, &cap, &item) != 0) {
      return fail(ps, "out of memory");
    }
    if (value(ps, item, close) != 0) {
      return -1;
    }
  }
  ps->depth--;
  return 0;
}

static int quoted(PARSER *ps, CTUI_WM_IMAP_VAL *v) {
  const char *p = ++ps->p;
  size_t n = 0;
  while (p < ps->end && *p != '"') {
    if (*p == '\r' || *p == '\n') {
      return fail(ps, "a line break in a quoted string");
    }
    p += *p == '\\' && p + 1 < ps->end ? 2 : 1;
    n++;
  }
  if (p >= ps->end) {
    return fail(ps, "a quoted string not closed");
  }
  v->kind = CTUI_WM_IMAP_STRING;
  v->s = malloc(n + 1);
  if (!v->s) {
    return fail(ps, "out of memory");
  }
  size_t o = 0;
  for (const char *q = ps->p; q < p; q++) {
    if (*q == '\\') {
      q++;
    }
    v->s[o++] = *q;
  }
  v->s[o] = '\0';
  v->len = o;
  ps->p = p + 1;
  return 0;
}

static int literal(PARSER *ps, CTUI_WM_IMAP_VAL *v) {
  const char *p = ps->p + (*ps->p == '~') + 1;
  unsigned long long n = 0;
  int digits = 0;
  while (p < ps->end && *p >= '0' && *p <= '9' && digits < 19) {
    n = n * 10 + (unsigned)(*p++ - '0');
    digits++;
  }
  if (p < ps->end && *p == '+') {
    p++;
  }
  if (!digits || ps->end - p < 3 || p[0] != '}' || p[1] != '\r' ||
      p[2] != '\n') {
    return fail(ps, "a bad literal");
  }
  p += 3;
  if ((unsigned long long)(ps->end - p) < n) {
    return fail(ps, "a literal cut short");
  }
  if (set_text(v, CTUI_WM_IMAP_STRING, p, (size_t)n) != 0) {
    return fail(ps, "out of memory");
  }
  ps->p = p + n;
  return 0;
}

/* an atom: up to a space, a paren, a quote or close; a '[' takes
 * everything to its ']' along (BODY[HEADER.FIELDS (FROM)]<0.100>) */
static int atom(PARSER *ps, CTUI_WM_IMAP_VAL *v, char close) {
  const char *start = ps->p;
  while (ps->p < ps->end) {
    char c = *ps->p;
    if (c == ' ' || c == '(' || c == ')' || c == '"' || c == '\r' ||
        c == '\n' || (close && c == close)) {
      break;
    }
    if (c == '[' && close != ']') {
      const char *end = memchr(ps->p, ']', (size_t)(ps->end - ps->p));
      if (!end) {
        return fail(ps, "a '[' not closed");
      }
      ps->p = end;
    }
    ps->p++;
  }
  if (ps->p == start) {
    return fail(ps, "an unexpected character");
  }
  size_t n = (size_t)(ps->p - start);
  if (n == 3 && !strncasecmp(start, "NIL", 3)) {
    v->kind = CTUI_WM_IMAP_NIL;
    return 0;
  }
  return set_text(v, CTUI_WM_IMAP_ATOM, start, n) != 0
             ? fail(ps, "out of memory")
             : 0;
}

static int value(PARSER *ps, CTUI_WM_IMAP_VAL *v, char close) {
  char c = *ps->p;
  if (c == '(') {
    ps->p++;
    return values(ps, v, ')');
  }
  if (c == '"') {
    return quoted(ps, v);
  }
  if (c == '{' || (c == '~' && ps->end - ps->p > 1 && ps->p[1] == '{')) {
    return literal(ps, v);
  }
  return atom(ps, v, close);
}

static const char *STATUSES[] = {"OK", "NO", "BAD", "BYE", "PREAUTH"};

int ctui_wm_imap_parse(const char *buf, size_t n, CTUI_WM_IMAP_RESP *r,
                       char *err, size_t err_cap) {
  memset(r, 0, sizeof *r);
  r->code.kind = r->data.kind = CTUI_WM_IMAP_LIST;
  PARSER ps = {buf, buf, buf + n, err, err_cap, 0};
  size_t tl = 0;
  while (tl < n && buf[tl] != ' ') {
    tl++;
  }
  if (tl == 0 || tl >= sizeof r->tag || memchr(buf, '\r', tl) ||
      memchr(buf, '\n', tl) || memchr(buf, '\0', tl)) {
    snprintf(err, err_cap, "no tag");
    return -1;
  }
  memcpy(r->tag, buf, tl);
  ps.p += tl + (tl < n);

  const char *text = ps.p;
  if (strcmp(r->tag, "+") != 0) {
    size_t wl = 0;
    while (ps.p + wl < ps.end && ps.p[wl] != ' ') {
      wl++;
    }
    for (size_t i = 0; i < sizeof STATUSES / sizeof *STATUSES; i++) {
      if (wl == strlen(STATUSES[i]) && !strncasecmp(ps.p, STATUSES[i], wl)) {
        snprintf(r->status, sizeof r->status, "%s", STATUSES[i]);
      }
    }
    if (!r->status[0]) {
      if (values(&ps, &r->data, 0) != 0) {
        ctui_wm_imap_free(r);
        return -1;
      }
      text = ps.end;
    } else {
      ps.p += wl;
      while (ps.p < ps.end && *ps.p == ' ') {
        ps.p++;
      }
      if (ps.p < ps.end && *ps.p == '[') {
        ps.p++;
        if (values(&ps, &r->code, ']') != 0) {
          ctui_wm_imap_free(r);
          return -1;
        }
        while (ps.p < ps.end && *ps.p == ' ') {
          ps.p++;
        }
      }
      text = ps.p;
    }
  }
  size_t len = (size_t)(ps.end - text);
  r->text = malloc(len + 1);
  if (!r->text) {
    ctui_wm_imap_free(r);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  memcpy(r->text, text, len);
  r->text[len] = '\0';
  return 0;
}

void ctui_wm_imap_free(CTUI_WM_IMAP_RESP *r) {
  val_free(&r->code);
  val_free(&r->data);
  free(r->text);
  memset(r, 0, sizeof *r);
  r->code.kind = r->data.kind = CTUI_WM_IMAP_LIST;
}

int ctui_wm_imap_is(const CTUI_WM_IMAP_VAL *v, const char *a) {
  return v && v->kind == CTUI_WM_IMAP_ATOM && !strcasecmp(v->s, a);
}

long long ctui_wm_imap_num(const CTUI_WM_IMAP_VAL *v) {
  if (!v || v->kind != CTUI_WM_IMAP_ATOM || !v->len || v->len > 18 ||
      v->s[strspn(v->s, "0123456789")]) {
    return -1;
  }
  return strtoll(v->s, NULL, 10);
}

const CTUI_WM_IMAP_VAL *ctui_wm_imap_item(const CTUI_WM_IMAP_VAL *list,
                                          const char *name) {
  if (!list || list->kind != CTUI_WM_IMAP_LIST) {
    return NULL;
  }
  for (int i = 0; i + 1 < list->n; i += 2) {
    if (ctui_wm_imap_is(&list->items[i], name)) {
      return &list->items[i + 1];
    }
  }
  return NULL;
}

const char *ctui_wm_imap_str(const CTUI_WM_IMAP_VAL *v) {
  return !v || v->kind == CTUI_WM_IMAP_LIST ? NULL
         : v->kind == CTUI_WM_IMAP_NIL      ? ""
                                            : v->s;
}

int ctui_wm_imap_quote(CTUI_WM_BUF *b, const char *s) {
  int plain = *s != '\0';
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if (*p == '\r' || *p == '\n' || *p >= 0x80) {
      return -1;
    }
    if (*p <= ' ' || strchr("(){%*\"\\]", *p) || *p == 0x7f) {
      plain = 0;
    }
  }
  if (plain && strcasecmp(s, "NIL") != 0) {
    ctui_wm_buf_add(b, s, strlen(s));
    return 0;
  }
  ctui_wm_buf_add(b, "\"", 1);
  for (const char *p = s; *p; p++) {
    if (*p == '"' || *p == '\\') {
      ctui_wm_buf_add(b, "\\", 1);
    }
    ctui_wm_buf_add(b, p, 1);
  }
  ctui_wm_buf_add(b, "\"", 1);
  return 0;
}

long long ctui_wm_imap_literal(const char *line, size_t n) {
  if (n < 3 || line[n - 1] != '}') {
    return -1;
  }
  size_t e = n - 1;
  if (line[e - 1] == '+') {
    e--;
  }
  size_t s = e;
  while (s > 0 && line[s - 1] >= '0' && line[s - 1] <= '9') {
    s--;
  }
  if (s == e || e - s > 18 || s == 0 || line[s - 1] != '{') {
    return -1;
  }
  return strtoll(line + s, NULL, 10);
}

/* --- sequence sets --- */

void ctui_wm_imap_set_add(CTUI_WM_BUF *b, unsigned lo, unsigned hi) {
  char t[32];
  int n = lo == hi
              ? snprintf(t, sizeof t, "%s%u", b->len ? "," : "", lo)
              : snprintf(t, sizeof t, "%s%u:%u", b->len ? "," : "", lo, hi);
  ctui_wm_buf_add(b, t, (size_t)n);
}

void ctui_wm_imap_set_of(CTUI_WM_BUF *b, const unsigned *uids, int n) {
  for (int i = 0; i < n;) {
    int j = i;
    while (j + 1 < n && uids[j + 1] == uids[j] + 1) {
      j++;
    }
    ctui_wm_imap_set_add(b, uids[i], uids[j]);
    i = j + 1;
  }
}

static int cmp_u(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}

/* a set's number at *p (1..2^32-1): 0, or -1 */
static int set_num(const char **p, unsigned *v) {
  const char *s = *p;
  unsigned long long x = 0;
  while (*s >= '0' && *s <= '9' && x <= 0xFFFFFFFFull) {
    x = x * 10 + (unsigned)(*s++ - '0');
  }
  if (s == *p || x == 0 || x > 0xFFFFFFFFull) {
    return -1;
  }
  *v = (unsigned)x;
  *p = s;
  return 0;
}

int ctui_wm_imap_set_parse(const char *s, int limit, unsigned **out, int *n) {
  *out = NULL;
  *n = 0;
  unsigned *u = NULL;
  long long cnt = 0, cap = 0;
  const char *p = s;
  while (*p) {
    unsigned lo, hi;
    if (set_num(&p, &lo) != 0) {
      goto bad;
    }
    hi = lo;
    if (*p == ':' && (p++, set_num(&p, &hi) != 0)) {
      goto bad;
    }
    if (lo > hi) {
      unsigned t = lo;
      lo = hi;
      hi = t;
    }
    if ((long long)hi - lo + 1 > limit - cnt) {
      goto bad;
    }
    if (cnt + (long long)(hi - lo) + 1 > cap) {
      cap = cnt + (long long)(hi - lo) + 1;
      cap = cap < 64 ? 64 : cap * 2 > limit ? limit : cap * 2;
      unsigned *g = realloc(u, (size_t)cap * sizeof *g);
      if (!g) {
        goto bad;
      }
      u = g;
    }
    for (unsigned long long x = lo; x <= hi; x++) {
      u[cnt++] = (unsigned)x;
    }
    if (*p == ',' && p[1]) {
      p++;
    } else if (*p) {
      goto bad;
    }
  }
  if (cnt > 1) {
    qsort(u, (size_t)cnt, sizeof *u, cmp_u);
    long long k = 1;
    for (long long i = 1; i < cnt; i++) {
      if (u[i] != u[k - 1]) {
        u[k++] = u[i];
      }
    }
    cnt = k;
  }
  *out = u;
  *n = (int)cnt;
  return 0;
bad:
  free(u);
  return -1;
}
