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

static int fail(PARSER *parser, const char *what) {
  snprintf(parser->err, parser->err_cap, "%s at byte %zu", what,
           (size_t)(parser->p - parser->start));
  return -1;
}

static void val_free(CTUI_WM_IMAP_VAL *val) {
  free(val->s);
  for (int i = 0; i < val->n; i++) {
    val_free(&val->items[i]);
  }

  free(val->items);
  memset(val, 0, sizeof *val);
}

static int set_text(CTUI_WM_IMAP_VAL *val, CTUI_WM_IMAP_KIND kind,
                    const char *text, size_t text_len) {
  val->kind = kind;
  val->s = malloc(text_len + 1);

  if (!val->s) {
    return -1;
  }

  memcpy(val->s, text, text_len);
  val->s[text_len] = '\0';
  val->len = text_len;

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

static int value(PARSER *parser, CTUI_WM_IMAP_VAL *val, char close);

/* values up to close (')' or ']', consumed) or, with close 0, the end,
 * into the LIST `val` */
static int values(PARSER *parser, CTUI_WM_IMAP_VAL *val, char close) {
  val->kind = CTUI_WM_IMAP_LIST;
  int cap = 0;

  if (++parser->depth > DEPTH) {
    return fail(parser, "lists nested too deep");
  }

  for (;;) {
    while (parser->p < parser->end && *parser->p == ' ') {
      parser->p++;
    }

    if (parser->p == parser->end) {
      if (close) {
        return fail(parser, "a list not closed");
      }

      break;
    }

    if (close && *parser->p == close) {
      parser->p++;
      break;
    }

    CTUI_WM_IMAP_VAL *item;
    if (push(val, &cap, &item) != 0) {
      return fail(parser, "out of memory");
    }

    if (value(parser, item, close) != 0) {
      return -1;
    }
  }

  parser->depth--;
  return 0;
}

static int quoted(PARSER *parser, CTUI_WM_IMAP_VAL *val) {
  const char *cur = ++parser->p;
  size_t size = 0;

  while (cur < parser->end && *cur != '"') {
    if (*cur == '\r' || *cur == '\n') {
      return fail(parser, "a line break in a quoted string");
    }

    cur += *cur == '\\' && cur + 1 < parser->end ? 2 : 1;
    size++;
  }

  if (cur >= parser->end) {
    return fail(parser, "a quoted string not closed");
  }

  val->kind = CTUI_WM_IMAP_STRING;
  val->s = malloc(size + 1);

  if (!val->s) {
    return fail(parser, "out of memory");
  }

  size_t off = 0;
  for (const char *query = parser->p; query < cur; query++) {
    if (*query == '\\') {
      query++;
    }

    val->s[off++] = *query;
  }

  val->s[off] = '\0';
  val->len = off;
  parser->p = cur + 1;

  return 0;
}

static int literal(PARSER *parser, CTUI_WM_IMAP_VAL *val) {
  const char *cur = parser->p + (*parser->p == '~') + 1;
  unsigned long long size = 0;
  int digits = 0;

  while (cur < parser->end && *cur >= '0' && *cur <= '9' && digits < 19) {
    size = size * 10 + (unsigned)(*cur++ - '0');
    digits++;
  }

  if (cur < parser->end && *cur == '+') {
    cur++;
  }

  if (!digits || parser->end - cur < 3 || cur[0] != '}' || cur[1] != '\r' ||
      cur[2] != '\n') {
    return fail(parser, "a bad literal");
  }

  cur += 3;
  if ((unsigned long long)(parser->end - cur) < size) {
    return fail(parser, "a literal cut short");
  }

  if (set_text(val, CTUI_WM_IMAP_STRING, cur, (size_t)size) != 0) {
    return fail(parser, "out of memory");
  }

  parser->p = cur + size;
  return 0;
}

/* an atom: up to a space, a paren, a quote or close; a '[' takes
 * everything to its ']' along (BODY[HEADER.FIELDS (FROM)]<0.100>) */
static int atom(PARSER *parser, CTUI_WM_IMAP_VAL *val, char close) {
  const char *start = parser->p;
  while (parser->p < parser->end) {
    char ch = *parser->p;
    if (ch == ' ' || ch == '(' || ch == ')' || ch == '"' || ch == '\r' ||
        ch == '\n' || (close && ch == close)) {
      break;
    }

    if (ch == '[' && close != ']') {
      const char *end =
          memchr(parser->p, ']', (size_t)(parser->end - parser->p));
      if (!end) {
        return fail(parser, "a '[' not closed");
      }

      parser->p = end;
    }

    parser->p++;
  }

  if (parser->p == start) {
    return fail(parser, "an unexpected character");
  }

  size_t len = (size_t)(parser->p - start);
  if (len == 3 && !strncasecmp(start, "NIL", 3)) {
    val->kind = CTUI_WM_IMAP_NIL;
    return 0;
  }

  return set_text(val, CTUI_WM_IMAP_ATOM, start, len) != 0
             ? fail(parser, "out of memory")
             : 0;
}

static int value(PARSER *parser, CTUI_WM_IMAP_VAL *val, char close) {
  char ch = *parser->p;
  if (ch == '(') {
    parser->p++;
    return values(parser, val, ')');
  }

  if (ch == '"') {
    return quoted(parser, val);
  }

  if (ch == '{' ||
      (ch == '~' && parser->end - parser->p > 1 && parser->p[1] == '{')) {
    return literal(parser, val);
  }

  return atom(parser, val, close);
}

static const char *STATUSES[] = {"OK", "NO", "BAD", "BYE", "PREAUTH"};

int ctui_wm_imap_parse(const char *buf, size_t text_len,
                       CTUI_WM_IMAP_RESP *resp, char *err, size_t err_cap) {
  memset(resp, 0, sizeof *resp);
  resp->code.kind = resp->data.kind = CTUI_WM_IMAP_LIST;
  PARSER parser = {buf, buf, buf + text_len, err, err_cap, 0};
  size_t piece_len = 0;

  while (piece_len < text_len && buf[piece_len] != ' ') {
    piece_len++;
  }

  if (piece_len == 0 || piece_len >= sizeof resp->tag ||
      memchr(buf, '\r', piece_len) || memchr(buf, '\n', piece_len) ||
      memchr(buf, '\0', piece_len)) {
    snprintf(err, err_cap, "no tag");
    return -1;
  }

  memcpy(resp->tag, buf, piece_len);
  parser.p += piece_len + (piece_len < text_len);

  const char *text = parser.p;
  if (strcmp(resp->tag, "+") != 0) {
    size_t word_len = 0;
    while (parser.p + word_len < parser.end && parser.p[word_len] != ' ') {
      word_len++;
    }

    for (size_t i = 0; i < sizeof STATUSES / sizeof *STATUSES; i++) {
      if (word_len == strlen(STATUSES[i]) &&
          !strncasecmp(parser.p, STATUSES[i], word_len)) {
        snprintf(resp->status, sizeof resp->status, "%s", STATUSES[i]);
      }
    }

    if (!resp->status[0]) {
      if (values(&parser, &resp->data, 0) != 0) {
        ctui_wm_imap_free(resp);
        return -1;
      }

      text = parser.end;
    }

    else {
      parser.p += word_len;
      while (parser.p < parser.end && *parser.p == ' ') {
        parser.p++;
      }

      if (parser.p < parser.end && *parser.p == '[') {
        parser.p++;
        if (values(&parser, &resp->code, ']') != 0) {
          ctui_wm_imap_free(resp);
          return -1;
        }

        while (parser.p < parser.end && *parser.p == ' ') {
          parser.p++;
        }
      }

      text = parser.p;
    }
  }

  size_t len = (size_t)(parser.end - text);
  resp->text = malloc(len + 1);

  if (!resp->text) {
    ctui_wm_imap_free(resp);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  memcpy(resp->text, text, len);
  resp->text[len] = '\0';
  return 0;
}

void ctui_wm_imap_free(CTUI_WM_IMAP_RESP *resp) {
  val_free(&resp->code);
  val_free(&resp->data);
  free(resp->text);
  memset(resp, 0, sizeof *resp);
  resp->code.kind = resp->data.kind = CTUI_WM_IMAP_LIST;
}

int ctui_wm_imap_is(const CTUI_WM_IMAP_VAL *val, const char *atom) {
  return val && val->kind == CTUI_WM_IMAP_ATOM && !strcasecmp(val->s, atom);
}

long long ctui_wm_imap_num(const CTUI_WM_IMAP_VAL *val) {
  if (!val || val->kind != CTUI_WM_IMAP_ATOM || !val->len || val->len > 18 ||
      val->s[strspn(val->s, "0123456789")]) {
    return -1;
  }

  return strtoll(val->s, NULL, 10);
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

const char *ctui_wm_imap_str(const CTUI_WM_IMAP_VAL *val) {
  return !val || val->kind == CTUI_WM_IMAP_LIST ? NULL
         : val->kind == CTUI_WM_IMAP_NIL        ? ""
                                                : val->s;
}

int ctui_wm_imap_quote(CTUI_BUF *buf, const char *text) {
  int plain = *text != '\0';
  for (const unsigned char *bytes = (const unsigned char *)text; *bytes;
       bytes++) {
    if (*bytes == '\r' || *bytes == '\n' || *bytes >= 0x80) {
      return -1;
    }

    if (*bytes <= ' ' || strchr("(){%*\"\\]", *bytes) || *bytes == 0x7f) {
      plain = 0;
    }
  }

  if (plain && strcasecmp(text, "NIL") != 0) {
    ctui_buf_add(buf, text, strlen(text));
    return 0;
  }

  ctui_buf_add(buf, "\"", 1);
  for (const char *cur = text; *cur; cur++) {
    if (*cur == '"' || *cur == '\\') {
      ctui_buf_add(buf, "\\", 1);
    }

    ctui_buf_add(buf, cur, 1);
  }

  ctui_buf_add(buf, "\"", 1);
  return 0;
}

long long ctui_wm_imap_literal(const char *line, size_t len) {
  if (len < 3 || line[len - 1] != '}') {
    return -1;
  }

  size_t end = len - 1;
  if (line[end - 1] == '+') {
    end--;
  }

  size_t start = end;
  while (start > 0 && line[start - 1] >= '0' && line[start - 1] <= '9') {
    start--;
  }

  if (start == end || end - start > 18 || start == 0 ||
      line[start - 1] != '{') {
    return -1;
  }

  return strtoll(line + start, NULL, 10);
}

/* --- sequence sets --- */

void ctui_wm_imap_set_add(CTUI_BUF *buf, unsigned lo, unsigned hi) {
  char text[32];
  int written =
      lo == hi
          ? snprintf(text, sizeof text, "%s%u", buf->len ? "," : "", lo)
          : snprintf(text, sizeof text, "%s%u:%u", buf->len ? "," : "", lo, hi);

  ctui_buf_add(buf, text, (size_t)written);
}

void ctui_wm_imap_set_of(CTUI_BUF *buf, const unsigned *uids, int count) {
  for (int i = 0; i < count;) {
    int j = i;
    while (j + 1 < count && uids[j + 1] == uids[j] + 1) {
      j++;
    }

    ctui_wm_imap_set_add(buf, uids[i], uids[j]);
    i = j + 1;
  }
}

static int cmp_u(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a;
  unsigned y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}

/* a set's number at *cur_at (1..2^32-1): 0, or -1 */
static int set_num(const char **cur_at, unsigned *number_out) {
  const char *text = *cur_at;
  unsigned long long x = 0;

  while (*text >= '0' && *text <= '9' && x <= 0xFFFFFFFFull) {
    x = x * 10 + (unsigned)(*text++ - '0');
  }

  if (text == *cur_at || x == 0 || x > 0xFFFFFFFFull) {
    return -1;
  }

  *number_out = (unsigned)x;
  *cur_at = text;
  return 0;
}

int ctui_wm_imap_set_parse(const char *text, int limit, unsigned **out,
                           int *count) {
  *out = NULL;
  *count = 0;
  unsigned *number = NULL;
  long long cnt = 0;
  long long cap = 0;
  const char *cur = text;

  while (*cur) {
    unsigned lo;
    unsigned hi;

    if (set_num(&cur, &lo) != 0) {
      goto bad;
    }

    hi = lo;
    if (*cur == ':' && (cur++, set_num(&cur, &hi) != 0)) {
      goto bad;
    }

    if (lo > hi) {
      unsigned swapped = lo;
      lo = hi;
      hi = swapped;
    }

    if ((long long)hi - lo + 1 > limit - cnt) {
      goto bad;
    }

    if (cnt + (long long)(hi - lo) + 1 > cap) {
      cap = cnt + (long long)(hi - lo) + 1;
      cap = cap < 64 ? 64 : cap * 2 > limit ? limit : cap * 2;
      unsigned *grown = realloc(number, (size_t)cap * sizeof *grown);

      if (!grown) {
        goto bad;
      }

      number = grown;
    }

    for (unsigned long long x = lo; x <= hi; x++) {
      number[cnt++] = (unsigned)x;
    }

    if (*cur == ',' && cur[1]) {
      cur++;
    }

    else if (*cur) {
      goto bad;
    }
  }

  if (cnt > 1) {
    qsort(number, (size_t)cnt, sizeof *number, cmp_u);
    long long number_at = 1;

    for (long long i = 1; i < cnt; i++) {
      if (number[i] != number[number_at - 1]) {
        number[number_at++] = number[i];
      }
    }

    cnt = number_at;
  }

  *out = number;
  *count = (int)cnt;
  return 0;
bad:
  free(number);

  return -1;
}
