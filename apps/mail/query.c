/* strncasecmp(), localtime_r() */
#define _DEFAULT_SOURCE

#include "query.h"

#include "imap.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

void ctui_wm_mail_query_free(CTUI_WM_QUERY *q) {
  for (int i = 0; i < q->n; i++) {
    free(q->t[i].s);
  }
  free(q->t);
  memset(q, 0, sizeof *q);
}

/* a token inserted at index at (n: appended): 0, or -1 without memory */
static int put(CTUI_WM_QUERY *q, int at, int kind, const char *s, size_t n) {
  if (q->n == q->cap) {
    int cap = q->cap ? q->cap * 2 : 16;
    CTUI_WM_QUERY_TOK *g = realloc(q->t, (size_t)cap * sizeof *g);
    if (!g) {
      return -1;
    }
    q->t = g;
    q->cap = cap;
  }
  char *c = malloc(n + 1);
  if (!c) {
    return -1;
  }
  memcpy(c, s, n);
  c[n] = '\0';
  memmove(&q->t[at + 1], &q->t[at], (size_t)(q->n - at) * sizeof *q->t);
  q->t[at] = (CTUI_WM_QUERY_TOK){kind, c};
  q->n++;
  if (kind == CTUI_WM_QUERY_STRING) {
    for (size_t i = 0; i < n; i++) {
      q->utf8 |= (unsigned char)s[i] >= 0x80;
    }
  }
  return 0;
}

static int atom(CTUI_WM_QUERY *q, const char *a) {
  return put(q, q->n, CTUI_WM_QUERY_ATOM, a, strlen(a));
}

static int string(CTUI_WM_QUERY *q, const char *s) {
  return put(q, q->n, CTUI_WM_QUERY_STRING, s, strlen(s));
}

/* --- words --- */

/* the next word of *p (spaces skip; "..." inside a word is one piece, \"
 * and \\ in it escaped) into w, with whether it began with a quote: 1, or
 * 0 at the end */
static int word(const char **p, char *w, size_t cap, int *quoted) {
  const char *s = *p;
  while (*s && isspace((unsigned char)*s)) {
    s++;
  }
  if (!*s) {
    *p = s;
    return 0;
  }
  *quoted = *s == '"';
  size_t n = 0;
  int in = 0;
  for (; *s && (in || !isspace((unsigned char)*s)); s++) {
    if (*s == '"') {
      in = !in;
      continue;
    }
    if (in && *s == '\\' && (s[1] == '"' || s[1] == '\\')) {
      s++;
    }
    if (n + 1 < cap) {
      w[n++] = *s;
    }
  }
  w[n] = '\0';
  *p = s;
  return 1;
}

/* --- dates and sizes --- */

static const char *const MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

/* v as an IMAP date ("30-Sep-2026") into out: YYYY-MM-DD, today,
 * yesterday, or N d/w/m/y before now. 0, or -1 */
static int date(const char *v, long long now, char *out, size_t cap) {
  time_t t = (time_t)now;
  struct tm tm;
  if (!localtime_r(&t, &tm)) {
    return -1;
  }
  int y, m, d;
  char tail;
  long n;
  if (sscanf(v, "%4d-%2d-%2d%c", &y, &m, &d, &tail) == 3) {
    if (y < 1900 || y > 9999 || m < 1 || m > 12 || d < 1 || d > 31) {
      return -1;
    }
    snprintf(out, cap, "%d-%s-%d", d, MONTHS[m - 1], y);
    return 0;
  }
  if (!strcasecmp(v, "today")) {
    n = 0;
    tail = 'd';
  } else if (!strcasecmp(v, "yesterday")) {
    n = 1;
    tail = 'd';
  } else {
    char *end;
    n = strtol(v, &end, 10);
    if (end == v || n < 0 || n > 100000 || !*end || end[1] ||
        !strchr("dwmy", tolower((unsigned char)*end)) ||
        !isdigit((unsigned char)*v)) {
      return -1;
    }
    tail = (char)tolower((unsigned char)*end);
  }
  tm.tm_isdst = -1;
  tm.tm_hour = 12; /* a day's change of time stays inside it */
  switch (tail) {
  case 'd':
    tm.tm_mday -= (int)n;
    break;
  case 'w':
    tm.tm_mday -= (int)n * 7;
    break;
  case 'm':
    tm.tm_mon -= (int)n;
    break;
  default:
    tm.tm_year -= (int)n;
  }
  if (mktime(&tm) == (time_t)-1 || tm.tm_year + 1900 < 1900) {
    return -1;
  }
  snprintf(out, cap, "%d-%s-%d", tm.tm_mday, MONTHS[tm.tm_mon],
           tm.tm_year + 1900);
  return 0;
}

/* v as bytes: 1234, 10k, 2M, 1G (1024s). -1 if it isn't one */
static long long size(const char *v) {
  char *end;
  if (!isdigit((unsigned char)*v)) {
    return -1;
  }
  unsigned long long n = strtoull(v, &end, 10);
  unsigned long long mul = 1;
  switch (tolower((unsigned char)*end)) {
  case '\0':
    break;
  case 'k':
    mul = 1024;
    break;
  case 'm':
    mul = 1024 * 1024;
    break;
  case 'g':
    mul = 1024ull * 1024 * 1024;
    break;
  default:
    return -1;
  }
  if (*end && (end[1] && !(tolower((unsigned char)end[1]) == 'b' && !end[2]))) {
    return -1;
  }
  if (n > 0xFFFFFFFFull / mul) {
    return -1; /* SEARCH's numbers are 32-bit */
  }
  return (long long)(n * mul);
}

/* --- terms --- */

static int bare(CTUI_WM_QUERY *q, const char *v) {
  return atom(q, "OR") | atom(q, "OR") | atom(q, "OR") | atom(q, "FROM") |
         string(q, v) | atom(q, "TO") | string(q, v) | atom(q, "CC") |
         string(q, v) | atom(q, "SUBJECT") | string(q, v);
}

static const struct {
  const char *name, *key;
} IS[] = {
    {"unread", "UNSEEN"},       {"unseen", "UNSEEN"},
    {"new", "UNSEEN"},          {"read", "SEEN"},
    {"seen", "SEEN"},           {"flagged", "FLAGGED"},
    {"starred", "FLAGGED"},     {"unflagged", "UNFLAGGED"},
    {"unstarred", "UNFLAGGED"}, {"answered", "ANSWERED"},
    {"replied", "ANSWERED"},    {"unanswered", "UNANSWERED"},
    {"draft", "DRAFT"},         {"deleted", "DELETED"},
};

/* one term (w: the word, quoted: it began with a quote) appended as one
 * search key: 0, 1 with why in err, -1 without memory */
static int term(CTUI_WM_QUERY *q, const char *w, int quoted, long long now,
                char *err, size_t err_cap) {
  const char *colon = quoted ? NULL : strchr(w, ':');
  if (!colon || colon == w) {
    return bare(q, w) ? -1 : 0;
  }
  size_t kl = (size_t)(colon - w);
  const char *v = colon + 1;
  char key[16];
  if (kl >= sizeof key) {
    return bare(q, w) ? -1 : 0;
  }
  for (size_t i = 0; i < kl; i++) {
    key[i] = (char)tolower((unsigned char)w[i]);
  }
  key[kl] = '\0';
  static const char *const KNOWN[] = {
      "from", "to",    "cc",     "subject", "body",   "text",   "is",
      "has",  "since", "before", "on",      "larger", "smaller"};
  int known = 0;
  for (size_t i = 0; i < sizeof KNOWN / sizeof *KNOWN; i++) {
    known |= !strcmp(key, KNOWN[i]);
  }
  if (!known) {
    return bare(q, w) ? -1 : 0; /* "re:" and the like: just a word */
  }
  if (!*v) {
    snprintf(err, err_cap, "%s: needs something after it", key);
    return 1;
  }
  int rc = 0;
  if (!strcmp(key, "from") || !strcmp(key, "cc") || !strcmp(key, "subject") ||
      !strcmp(key, "body") || !strcmp(key, "text")) {
    char up[16];
    for (size_t i = 0; i <= kl; i++) {
      up[i] = (char)toupper((unsigned char)key[i]);
    }
    rc = atom(q, up) | string(q, v);
  } else if (!strcmp(key, "to")) {
    rc = atom(q, "OR") | atom(q, "TO") | string(q, v) | atom(q, "CC") |
         string(q, v);
  } else if (!strcmp(key, "is")) {
    for (size_t i = 0; i < sizeof IS / sizeof *IS; i++) {
      if (!strcasecmp(v, IS[i].name)) {
        return atom(q, IS[i].key) ? -1 : 0;
      }
    }
    if (!strcasecmp(v, "forwarded")) {
      return atom(q, "KEYWORD") | atom(q, "$Forwarded") ? -1 : 0;
    }
    snprintf(err, err_cap,
             "is: unread, read, flagged, unflagged, answered, unanswered, "
             "forwarded or draft");
    return 1;
  } else if (!strcmp(key, "has")) {
    if (strcasecmp(v, "attachment") != 0 && strcasecmp(v, "attachments")) {
      snprintf(err, err_cap, "has: only attachment");
      return 1;
    }
    rc = atom(q, "HEADER") | string(q, "Content-Type") |
         string(q, "multipart/mixed");
  } else if (!strcmp(key, "since") || !strcmp(key, "before") ||
             !strcmp(key, "on")) {
    char d[32];
    if (date(v, now, d, sizeof d) != 0) {
      snprintf(err, err_cap,
               "%s: a date like 2026-09-30, today, yesterday, or 3d / 2w / "
               "6m / 1y (ago)",
               key);
      return 1;
    }
    rc = atom(q, !strcmp(key, "since")    ? "SINCE"
                 : !strcmp(key, "before") ? "BEFORE"
                                          : "ON") |
         atom(q, d);
  } else {
    long long n = size(v);
    if (n < 0) {
      snprintf(err, err_cap, "%s: a size like 500k or 2M", key);
      return 1;
    }
    char num[24];
    snprintf(num, sizeof num, "%lld", n);
    rc = atom(q, !strcmp(key, "larger") ? "LARGER" : "SMALLER") | atom(q, num);
  }
  return rc ? -1 : 0;
}

int ctui_wm_mail_query_parse(const char *text, long long now, CTUI_WM_QUERY *q,
                             char *err, size_t err_cap) {
  memset(q, 0, sizeof *q);
  const char *p = text;
  char w[1024];
  int quoted;
  int last = -1;   /* the last key's first token */
  int or_next = 0; /* "or" came: the next key goes with the last */
  while (word(&p, w, sizeof w, &quoted)) {
    if (!w[0]) {
      continue; /* "" searches for nothing */
    }
    if (!quoted && !strcasecmp(w, "or") && last >= 0) {
      or_next = 1;
      continue;
    }
    int start = q->n;
    const char *t = w;
    int neg = !quoted && t[0] == '-' && t[1];
    if (neg) {
      t++;
      if (atom(q, "NOT") != 0) {
        goto oom;
      }
    }
    int rc = term(q, t, quoted, now, err, err_cap);
    if (rc < 0) {
      goto oom;
    }
    if (rc > 0) {
      ctui_wm_mail_query_free(q);
      return -1;
    }
    if (or_next) {
      /* OR in front of the last key: OR last this */
      if (put(q, last, CTUI_WM_QUERY_ATOM, "OR", 2) != 0) {
        goto oom;
      }
      or_next = 0;
    } else {
      last = start;
    }
  }
  if (or_next) {
    if (bare(q, "or") != 0) { /* a trailing "or" was a word */
      goto oom;
    }
  }
  if (!q->n) {
    snprintf(err, err_cap, "nothing to search for");
    return -1;
  }
  return 0;
oom:
  ctui_wm_mail_query_free(q);
  snprintf(err, err_cap, "out of memory");
  return -1;
}

void ctui_wm_mail_query_text(const CTUI_WM_QUERY *q, CTUI_WM_BUF *out) {
  for (int i = 0; i < q->n; i++) {
    if (i) {
      ctui_wm_buf_add(out, " ", 1);
    }
    const char *s = q->t[i].s;
    if (q->t[i].kind == CTUI_WM_QUERY_ATOM) {
      ctui_wm_buf_add(out, s, strlen(s));
    } else if (ctui_wm_imap_quote(out, s) != 0) {
      ctui_wm_buf_printf(out, "{%zu}", strlen(s));
      ctui_wm_buf_add(out, s, strlen(s));
    }
  }
  ctui_wm_buf_add(out, "", 0);
}
