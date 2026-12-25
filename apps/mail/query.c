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

void ctui_wm_mail_query_free(CTUI_WM_QUERY *query) {
  for (int i = 0; i < query->n; i++) {
    free(query->t[i].s);
  }

  free(query->t);
  memset(query, 0, sizeof *query);
}

/* a token inserted at index at (`len`: appended): 0, or -1 without memory */
static int put(CTUI_WM_QUERY *query, int at, int kind, const char *text,
               size_t len) {
  if (query->n == query->cap) {
    int cap = query->cap ? query->cap * 2 : 16;
    CTUI_WM_QUERY_TOK *tok = realloc(query->t, (size_t)cap * sizeof *tok);

    if (!tok) {
      return -1;
    }

    query->t = tok;
    query->cap = cap;
  }

  char *buf = malloc(len + 1);
  if (!buf) {
    return -1;
  }

  memcpy(buf, text, len);
  buf[len] = '\0';
  memmove(&query->t[at + 1], &query->t[at],
          (size_t)(query->n - at) * sizeof *query->t);
  query->t[at] = (CTUI_WM_QUERY_TOK){kind, buf};
  query->n++;

  if (kind == CTUI_WM_QUERY_STRING) {
    for (size_t i = 0; i < len; i++) {
      query->utf8 |= (unsigned char)text[i] >= 0x80;
    }
  }

  return 0;
}

static int atom(CTUI_WM_QUERY *query, const char *text_atom) {
  return put(query, query->n, CTUI_WM_QUERY_ATOM, text_atom, strlen(text_atom));
}

static int string(CTUI_WM_QUERY *query, const char *text) {
  return put(query, query->n, CTUI_WM_QUERY_STRING, text, strlen(text));
}

/* --- words --- */

/* the next word of *cur_at (spaces skip; "..." inside a word is one piece, \"
 * and \\ in it escaped) into w, with whether it began with a quote: 1, or
 * 0 at the end */
static int word(const char **cur_at, char *w, size_t cap, int *quoted) {
  const char *text = *cur_at;
  while (*text && isspace((unsigned char)*text)) {
    text++;
  }

  if (!*text) {
    *cur_at = text;
    return 0;
  }

  *quoted = *text == '"';
  size_t count = 0;
  int in = 0;

  for (; *text && (in || !isspace((unsigned char)*text)); text++) {
    if (*text == '"') {
      in = !in;
      continue;
    }

    if (in && *text == '\\' && (text[1] == '"' || text[1] == '\\')) {
      text++;
    }

    if (count + 1 < cap) {
      w[count++] = *text;
    }
  }

  w[count] = '\0';
  *cur_at = text;
  return 1;
}

/* --- dates and sizes --- */

static const char *const MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

/* `value` as an IMAP date ("30-Sep-2026") into out: YYYY-MM-DD, today,
 * yesterday, or N d/w/m/y before now. 0, or -1 */
static int date(const char *value, long long now, char *out, size_t cap) {
  time_t when = (time_t)now;
  struct tm tm;

  if (!localtime_r(&when, &tm)) {
    return -1;
  }

  int y;
  int month;
  int mday;
  char tail;
  long number;

  if (sscanf(value, "%4d-%2d-%2d%c", &y, &month, &mday, &tail) == 3) {
    if (y < 1900 || y > 9999 || month < 1 || month > 12 || mday < 1 ||
        mday > 31) {
      return -1;
    }

    snprintf(out, cap, "%d-%s-%d", mday, MONTHS[month - 1], y);
    return 0;
  }

  if (!strcasecmp(value, "today")) {
    number = 0;
    tail = 'd';
  }

  else if (!strcasecmp(value, "yesterday")) {
    number = 1;
    tail = 'd';
  }

  else {
    char *end;
    number = strtol(value, &end, 10);

    if (end == value || number < 0 || number > 100000 || !*end || end[1] ||
        !strchr("dwmy", tolower((unsigned char)*end)) ||
        !isdigit((unsigned char)*value)) {
      return -1;
    }

    tail = (char)tolower((unsigned char)*end);
  }

  tm.tm_isdst = -1;
  tm.tm_hour = 12; /* a day's change of time stays inside it */

  switch (tail) {
  case 'd':
    tm.tm_mday -= (int)number;
    break;
  case 'w':
    tm.tm_mday -= (int)number * 7;
    break;
  case 'm':
    tm.tm_mon -= (int)number;
    break;
  default:
    tm.tm_year -= (int)number;
  }

  if (mktime(&tm) == (time_t)-1 || tm.tm_year + 1900 < 1900) {
    return -1;
  }

  snprintf(out, cap, "%d-%s-%d", tm.tm_mday, MONTHS[tm.tm_mon],
           tm.tm_year + 1900);
  return 0;
}

/* `value` as bytes: 1234, 10k, 2M, 1G (1024s). -1 if it isn't one */
static long long size(const char *value) {
  char *end;
  if (!isdigit((unsigned char)*value)) {
    return -1;
  }

  unsigned long long number = strtoull(value, &end, 10);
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

  if (number > 0xFFFFFFFFull / mul) {
    return -1; /* SEARCH's numbers are 32-bit */
  }

  return (long long)(number * mul);
}

/* --- terms --- */

static int bare(CTUI_WM_QUERY *query, const char *value) {
  return atom(query, "OR") | atom(query, "OR") | atom(query, "OR") |
         atom(query, "FROM") | string(query, value) | atom(query, "TO") |
         string(query, value) | atom(query, "CC") | string(query, value) |
         atom(query, "SUBJECT") | string(query, value);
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
static int term(CTUI_WM_QUERY *query, const char *w, int quoted, long long now,
                char *err, size_t err_cap) {
  const char *colon = quoted ? NULL : strchr(w, ':');
  if (!colon || colon == w) {
    return bare(query, w) ? -1 : 0;
  }

  size_t key_len = (size_t)(colon - w);
  const char *value = colon + 1;
  char key[16];

  if (key_len >= sizeof key) {
    return bare(query, w) ? -1 : 0;
  }

  for (size_t i = 0; i < key_len; i++) {
    key[i] = (char)tolower((unsigned char)w[i]);
  }

  key[key_len] = '\0';
  static const char *const KNOWN[] = {
      "from", "to",    "cc",     "subject", "body",   "text",   "is",
      "has",  "since", "before", "on",      "larger", "smaller"};
  int known = 0;

  for (size_t i = 0; i < sizeof KNOWN / sizeof *KNOWN; i++) {
    known |= !strcmp(key, KNOWN[i]);
  }

  if (!known) {
    return bare(query, w) ? -1 : 0; /* "re:" and the like: just a word */
  }

  if (!*value) {
    snprintf(err, err_cap, "%s: needs something after it", key);
    return 1;
  }

  int rc = 0;
  if (!strcmp(key, "from") || !strcmp(key, "cc") || !strcmp(key, "subject") ||
      !strcmp(key, "body") || !strcmp(key, "text")) {
    char up[16];
    for (size_t i = 0; i <= key_len; i++) {
      up[i] = (char)toupper((unsigned char)key[i]);
    }

    rc = atom(query, up) | string(query, value);
  }

  else if (!strcmp(key, "to")) {
    rc = atom(query, "OR") | atom(query, "TO") | string(query, value) |
         atom(query, "CC") | string(query, value);
  }

  else if (!strcmp(key, "is")) {
    for (size_t i = 0; i < sizeof IS / sizeof *IS; i++) {
      if (!strcasecmp(value, IS[i].name)) {
        return atom(query, IS[i].key) ? -1 : 0;
      }
    }

    if (!strcasecmp(value, "forwarded")) {
      return atom(query, "KEYWORD") | atom(query, "$Forwarded") ? -1 : 0;
    }

    snprintf(err, err_cap,
             "is: unread, read, flagged, unflagged, answered, unanswered, "
             "forwarded or draft");
    return 1;
  }

  else if (!strcmp(key, "has")) {
    if (strcasecmp(value, "attachment") != 0 &&
        strcasecmp(value, "attachments")) {
      snprintf(err, err_cap, "has: only attachment");
      return 1;
    }

    rc = atom(query, "HEADER") | string(query, "Content-Type") |
         string(query, "multipart/mixed");
  }

  else if (!strcmp(key, "since") || !strcmp(key, "before") ||
           !strcmp(key, "on")) {
    char date_text[32];
    if (date(value, now, date_text, sizeof date_text) != 0) {
      snprintf(err, err_cap,
               "%s: a date like 2026-09-30, today, yesterday, or 3d / 2w / "
               "6m / 1y (ago)",
               key);
      return 1;
    }

    rc = atom(query, !strcmp(key, "since")    ? "SINCE"
                     : !strcmp(key, "before") ? "BEFORE"
                                              : "ON") |
         atom(query, date_text);
  }

  else {
    long long number = size(value);
    if (number < 0) {
      snprintf(err, err_cap, "%s: a size like 500k or 2M", key);
      return 1;
    }

    char num[24];
    snprintf(num, sizeof num, "%lld", number);
    rc = atom(query, !strcmp(key, "larger") ? "LARGER" : "SMALLER") |
         atom(query, num);
  }

  return rc ? -1 : 0;
}

int ctui_wm_mail_query_parse(const char *text, long long now,
                             CTUI_WM_QUERY *query, char *err, size_t err_cap) {
  memset(query, 0, sizeof *query);
  const char *cur = text;
  char w[1024];
  int quoted;
  int last = -1;   /* the last key's first token */
  int or_next = 0; /* "or" came: the next key goes with the last */

  while (word(&cur, w, sizeof w, &quoted)) {
    if (!w[0]) {
      continue; /* "" searches for nothing */
    }

    if (!quoted && !strcasecmp(w, "or") && last >= 0) {
      or_next = 1;
      continue;
    }

    int start = query->n;
    const char *str = w;
    int neg = !quoted && str[0] == '-' && str[1];

    if (neg) {
      str++;
      if (atom(query, "NOT") != 0) {
        goto oom;
      }
    }

    int rc = term(query, str, quoted, now, err, err_cap);
    if (rc < 0) {
      goto oom;
    }

    if (rc > 0) {
      ctui_wm_mail_query_free(query);
      return -1;
    }

    if (or_next) {
      /* OR in front of the last key: OR last this */
      if (put(query, last, CTUI_WM_QUERY_ATOM, "OR", 2) != 0) {
        goto oom;
      }

      or_next = 0;
    }

    else {
      last = start;
    }
  }

  if (or_next) {
    if (bare(query, "or") != 0) {
      /* a trailing "or" was a word */
      goto oom;
    }
  }

  if (!query->n) {
    snprintf(err, err_cap, "nothing to search for");
    return -1;
  }

  return 0;
oom:
  ctui_wm_mail_query_free(query);
  snprintf(err, err_cap, "out of memory");

  return -1;
}

void ctui_wm_mail_query_text(const CTUI_WM_QUERY *query, CTUI_BUF *out) {
  for (int i = 0; i < query->n; i++) {
    if (i) {
      ctui_buf_add(out, " ", 1);
    }

    const char *text = query->t[i].s;
    if (query->t[i].kind == CTUI_WM_QUERY_ATOM) {
      ctui_buf_add(out, text, strlen(text));
    }

    else if (ctui_wm_imap_quote(out, text) != 0) {
      ctui_buf_printf(out, "{%zu}", strlen(text));
      ctui_buf_add(out, text, strlen(text));
    }
  }

  ctui_buf_add(out, "", 0);
}
