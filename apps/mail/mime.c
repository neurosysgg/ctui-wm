/* strncasecmp() */
#define _DEFAULT_SOURCE

#include "mime.h"

#include "b64.h"

#include "base/charset.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static int is_space(char ch) {
  return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

static int hex(char ch) {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }

  if (ch >= 'a' && ch <= 'f') {
    return ch - 'a' + 10;
  }

  if (ch >= 'A' && ch <= 'F') {
    return ch - 'A' + 10;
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

/* an encoded word at text[i..len): 1 with w filled, else 0 */
static int word_at(const char *text, size_t len, size_t i, WORD *w) {
  if (i + 1 >= len || text[i] != '=' || text[i + 1] != '?') {
    return 0;
  }

  size_t pos = i + 2;
  size_t charset_at = pos;

  while (pos < len && text[pos] != '?' && !is_space(text[pos])) {
    pos++;
  }

  if (pos == charset_at || pos + 2 >= len || text[pos] != '?' ||
      text[pos + 2] != '?') {
    return 0;
  }

  char enc = (char)(text[pos + 1] & ~0x20);
  if (enc != 'B' && enc != 'Q') {
    return 0;
  }

  size_t text_at = pos + 3;
  size_t end = text_at;

  while (end + 1 < len && !(text[end] == '?' && text[end + 1] == '=')) {
    if (is_space(text[end])) {
      return 0;
    }

    end++;
  }

  if (end + 1 >= len) {
    return 0;
  }

  /* RFC 2231's language: "utf-8*de" */
  size_t comment_len = pos - charset_at;
  const char *star = memchr(text + charset_at, '*', comment_len);

  *w = (WORD){text + charset_at,
              star ? (size_t)(star - (text + charset_at)) : comment_len,
              enc,
              text + text_at,
              end - text_at,
              end + 2};
  return 1;
}

static void decode_word(const WORD *w, CTUI_BUF *raw) {
  if (w->enc == 'B') {
    unsigned char *tmp = malloc(w->text_len / 4 * 3 + 3);
    if (tmp) {
      size_t raw_len = ctui_wm_mail_b64_decode(w->text, w->text_len, tmp);
      ctui_buf_add(raw, (const char *)tmp, raw_len);
      free(tmp);
    }

    return;
  }

  for (size_t i = 0; i < w->text_len; i++) {
    char ch = w->text[i];
    int h;
    int low;

    if (ch == '_') {
      ch = ' ';
    }

    else if (ch == '=' && i + 2 < w->text_len &&
             (h = hex(w->text[i + 1])) >= 0 &&
             (low = hex(w->text[i + 2])) >= 0) {
      ch = (char)(h << 4 | low);
      i += 2;
    }

    ctui_buf_add(raw, &ch, 1);
  }
}

/* decoded bytes waiting for their charset's conversion: a run of words in
 * one charset goes through iconv together */
typedef struct {
  char charset[64];
  CTUI_BUF raw;
} PENDING;

static void flush(PENDING *pending, CTUI_BUF *out) {
  if (pending->raw.len) {
    ctui_wm_charset_utf8(pending->charset, pending->raw.s, pending->raw.len,
                         out);
  }

  pending->raw.len = 0;
  pending->charset[0] = '\0';
}

/* out's bytes from `from` on: C0 and DEL as spaces, C1 (U+0080-U+009F,
 * which a terminal may act on) dropped */
static void clean(CTUI_BUF *out, size_t from) {
  size_t off = from;
  for (size_t i = from; i < out->len; i++) {
    unsigned char ch = (unsigned char)out->s[i];
    if (ch == 0xC2 && i + 1 < out->len &&
        (unsigned char)out->s[i + 1] >= 0x80 &&
        (unsigned char)out->s[i + 1] <= 0x9F) {
      i++;
      continue;
    }

    out->s[off++] = ch < 0x20 || ch == 0x7F ? ' ' : (char)ch;
  }

  out->len = off;
  if (out->s) {
    out->s[off] = '\0';
  }
}

void ctui_wm_mail_header_text(const char *text, size_t text_len,
                              CTUI_BUF *out) {
  size_t from = out->len;
  PENDING pending = {0};
  int last_word = 0;
  int space = 0;
  int any = 0;
  size_t i = 0;

  while (i < text_len) {
    if (is_space(text[i])) {
      space = 1;
      i++;
      continue;
    }

    WORD w;
    if (word_at(text, text_len, i, &w)) {
      char charset[64];
      size_t comment_len =
          w.cs_len < sizeof charset - 1 ? w.cs_len : sizeof charset - 1;

      memcpy(charset, w.charset, comment_len);
      charset[comment_len] = '\0';

      if (!last_word || strcasecmp(charset, pending.charset) != 0) {
        flush(&pending, out);
        /* the space between two encoded words isn't text */
        if (space && any && !last_word) {
          ctui_buf_add(out, " ", 1);
        }

        memcpy(pending.charset, charset, comment_len + 1);
      }

      decode_word(&w, &pending.raw);
      i = w.end;
      last_word = any = 1;
      space = 0;
      continue;
    }

    flush(&pending, out);
    if (space && any) {
      ctui_buf_add(out, " ", 1);
    }

    /* raw text up to a space or an encoded word */
    size_t j = i + 1;
    while (j < text_len && !is_space(text[j]) &&
           !word_at(text, text_len, j, &w)) {
      j++;
    }

    ctui_wm_charset_utf8(NULL, text + i, j - i, out);
    i = j;
    last_word = space = 0;
    any = 1;
  }

  flush(&pending, out);
  free(pending.raw.s);
  clean(out, from);
}

/* --- bodies --- */

static void decode_qp(const char *text, size_t len, CTUI_BUF *out) {
  size_t i = 0;
  size_t plain = 0;

  while (i < len) {
    if (text[i] != '=') {
      i++;
      continue;
    }

    ctui_buf_add(out, text + plain, i - plain);
    int h;
    int low;

    if (i + 2 < len && (h = hex(text[i + 1])) >= 0 &&
        (low = hex(text[i + 2])) >= 0) {
      char ch = (char)(h << 4 | low);
      ctui_buf_add(out, &ch, 1);
      i += 3;
    }

    else {
      /* a soft line break: '=' then (trailing blanks and) the line's end */
      size_t slot = i + 1;
      while (slot < len && (text[slot] == ' ' || text[slot] == '\t')) {
        slot++;
      }

      if (slot < len && text[slot] == '\r') {
        slot++;
      }

      if (slot < len && text[slot] == '\n') {
        i = slot + 1;
      }

      else if (slot >= len) {
        i = len;
      }

      else {
        ctui_buf_add(out, "=", 1); /* a stray '=' stays */
        i++;
      }
    }

    plain = i;
  }

  ctui_buf_add(out, text + plain, len - plain);
}

void ctui_wm_mail_decode(const char *enc, const char *text, size_t len,
                         CTUI_BUF *out) {
  if (enc && !strcasecmp(enc, "base64")) {
    unsigned char *tmp = malloc(len / 4 * 3 + 3);
    if (tmp) {
      size_t raw_len = ctui_wm_mail_b64_decode(text, len, tmp);
      ctui_buf_add(out, (const char *)tmp, raw_len);
      free(tmp);
    }
  }

  else if (enc && !strcasecmp(enc, "quoted-printable")) {
    decode_qp(text, len, out);
  }

  else {
    ctui_buf_add(out, text, len);
  }

  ctui_buf_add(out, "", 0); /* a string, even when empty */
}

/* RFC 3676: a line ending in a space (not "-- ") goes on in the next one
 * with the same quote depth; one leading space after the quote marks is
 * stuffing */
static void unflow(const char *text, size_t text_len, int delsp,
                   CTUI_BUF *out) {
  size_t i = 0;
  /* a flowed line waiting for its rest */
  int open = 0;
  int open_depth = 0;

  while (i < text_len) {
    const char *newline = memchr(text + i, '\n', text_len - i);
    size_t end = newline ? (size_t)(newline - text) : text_len;
    const char *line = text + i;
    size_t len = end - i;
    int depth = 0;

    while ((size_t)depth < len && line[depth] == '>') {
      depth++;
    }

    const char *str = line + depth;
    size_t piece_len = len - (size_t)depth;

    if (piece_len && str[0] == ' ') {
      str++;
      piece_len--;
    }

    int sig = piece_len == 3 && !memcmp(str, "-- ", 3);
    if (open && depth != open_depth) {
      ctui_buf_add(out, "\n", 1);
      open = 0;
    }

    if (!open) {
      for (int k = 0; k < depth; k++) {
        ctui_buf_add(out, ">", 1);
      }

      if (depth) {
        ctui_buf_add(out, " ", 1);
      }
    }

    int flowed = !sig && piece_len && str[piece_len - 1] == ' ';
    ctui_buf_add(out, str, flowed && delsp ? piece_len - 1 : piece_len);

    if (flowed) {
      open = 1;
      open_depth = depth;
    }

    else {
      open = 0;
      if (newline) {
        ctui_buf_add(out, "\n", 1);
      }
    }

    i = end + 1;
  }
}

void ctui_wm_mail_text(const char *enc, const char *charset, int flowed,
                       int delsp, const char *text, size_t text_len,
                       CTUI_BUF *out) {
  CTUI_BUF raw = {0};
  CTUI_BUF utf = {0};

  ctui_wm_mail_decode(enc, text, text_len, &raw);
  ctui_wm_charset_utf8(charset && charset[0] ? charset : NULL,
                       raw.s ? raw.s : "", raw.len, &utf);
  free(raw.s);
  /* CRLF and lone CR as LF, NULs gone */
  size_t off = 0;

  for (size_t i = 0; i < utf.len; i++) {
    char ch = utf.s[i];
    if (ch == '\r') {
      if (i + 1 < utf.len && utf.s[i + 1] == '\n') {
        continue;
      }

      ch = '\n';
    }

    if (ch != '\0') {
      utf.s[off++] = ch;
    }
  }

  utf.len = off;
  if (flowed) {
    unflow(utf.s ? utf.s : "", utf.len, delsp, out);
  }

  else {
    ctui_buf_add(out, utf.s ? utf.s : "", utf.len);
  }

  ctui_buf_add(out, "", 0);
  free(utf.s);
}

void ctui_wm_mail_ext_value(const char *text, size_t text_len, CTUI_BUF *out) {
  const char *found = memchr(text, '\'', text_len);
  const char *at =
      found ? memchr(found + 1, '\'', text_len - (size_t)(found + 1 - text))
            : NULL;
  char charset[64] = "";

  if (at) {
    size_t comment_len = (size_t)(found - text) < sizeof charset - 1
                             ? (size_t)(found - text)
                             : sizeof charset - 1;
    memcpy(charset, text, comment_len);
    charset[comment_len] = '\0';
    text_len -= (size_t)(at + 1 - text);
    text = at + 1;
  }

  CTUI_BUF raw = {0};
  for (size_t i = 0; i < text_len; i++) {
    int h;
    int low;
    char ch = text[i];

    if (ch == '%' && i + 2 < text_len && (h = hex(text[i + 1])) >= 0 &&
        (low = hex(text[i + 2])) >= 0) {
      ch = (char)(h << 4 | low);
      i += 2;
    }

    ctui_buf_add(&raw, &ch, 1);
  }

  ctui_wm_charset_utf8(charset[0] ? charset : NULL, raw.s ? raw.s : "", raw.len,
                       out);
  free(raw.s);
}

/* --- dates --- */

static int month_of(const char *text) {
  static const char *const MONTHS[] = {"jan", "feb", "mar", "apr",
                                       "may", "jun", "jul", "aug",
                                       "sep", "oct", "nov", "dec"};
  for (int i = 0; i < 12; i++) {
    if (!strncasecmp(text, MONTHS[i], 3)) {
      return i;
    }
  }

  return -1;
}

/* an obsolete zone's offset in minutes (RFC 5322 4.3; military ones read
 * as 0, as the RFC says to) */
static int zone_name(const char *text, size_t len, int *off) {
  static const struct {
    const char *name;
    int off;
  } z[] = {{"UT", 0},        {"GMT", 0},       {"UTC", 0},
           {"Z", 0},         {"EST", -5 * 60}, {"EDT", -4 * 60},
           {"CST", -6 * 60}, {"CDT", -5 * 60}, {"MST", -7 * 60},
           {"MDT", -6 * 60}, {"PST", -8 * 60}, {"PDT", -7 * 60},
           {"CET", 60},      {"CEST", 120}};
  for (size_t i = 0; i < sizeof z / sizeof *z; i++) {
    if (strlen(z[i].name) == len && !strncasecmp(text, z[i].name, len)) {
      *off = z[i].off;
      return 1;
    }
  }

  return 0;
}

static long num(const char **cur_at, int max_digits, int *digits) {
  long value = 0;
  *digits = 0;

  while (isdigit((unsigned char)**cur_at) && *digits < max_digits) {
    value = value * 10 + (**cur_at - '0');
    (*cur_at)++;
    (*digits)++;
  }

  return value;
}

static void skip_blank(const char **cur_at) {
  while (**cur_at == ' ' || **cur_at == '\t' || **cur_at == '\r' ||
         **cur_at == '\n') {
    (*cur_at)++;
  }
}

long long ctui_wm_mail_date(const char *text) {
  if (!text) {
    return -1;
  }

  const char *cur = text;
  skip_blank(&cur);

  /* a weekday ("Mon,") */
  if (isalpha((unsigned char)*cur)) {
    while (isalpha((unsigned char)*cur)) {
      cur++;
    }

    skip_blank(&cur);
    if (*cur == ',') {
      cur++;
    }

    skip_blank(&cur);
  }

  int mday;
  long day = num(&cur, 2, &mday);

  if (!mday || day < 1 || day > 31) {
    return -1;
  }

  if (*cur == '-') {
    cur++;
  }

  skip_blank(&cur);
  int mon = month_of(cur);

  if (mon < 0) {
    return -1;
  }

  while (isalpha((unsigned char)*cur)) {
    cur++;
  }

  if (*cur == '-') {
    cur++;
  }

  skip_blank(&cur);
  long year = num(&cur, 4, &mday);

  if (mday == 2) {
    year += year < 50 ? 2000 : 1900;
  }

  else if (mday == 3) {
    year += 1900;
  }

  else if (mday != 4) {
    return -1;
  }

  skip_blank(&cur);
  long hh = num(&cur, 2, &mday);

  if (!mday || *cur != ':') {
    return -1;
  }

  cur++;
  long mm = num(&cur, 2, &mday);

  if (!mday) {
    return -1;
  }

  long ss = 0;
  if (*cur == ':') {
    cur++;
    ss = num(&cur, 2, &mday);
  }

  if (hh > 23 || mm > 59 || ss > 60) {
    return -1;
  }

  skip_blank(&cur);
  int off = 0;

  if (*cur == '+' || *cur == '-') {
    int neg = *cur == '-';
    cur++;
    long z = num(&cur, 4, &mday);

    if (mday == 4) {
      off = (int)(z / 100 * 60 + z % 100);
      off = neg ? -off : off;
    }
  }

  else if (isalpha((unsigned char)*cur)) {
    size_t count = 0;
    while (isalpha((unsigned char)cur[count])) {
      count++;
    }

    zone_name(cur, count, &off);
  }

  struct tm tm = {.tm_year = (int)year - 1900,
                  .tm_mon = mon,
                  .tm_mday = (int)day,
                  .tm_hour = (int)hh,
                  .tm_min = (int)mm,
                  .tm_sec = (int)ss};
  time_t when = timegm(&tm);

  if (when == (time_t)-1) {
    return -1;
  }

  return (long long)when - (long long)off * 60;
}

void ctui_wm_mail_date_short(long long when, long long now, char *out,
                             size_t cap) {
  if (when < 0 || cap == 0) {
    if (cap) {
      out[0] = '\0';
    }

    return;
  }

  time_t stamp = (time_t)when;
  time_t now_time = (time_t)now;
  struct tm a;
  struct tm b;

  localtime_r(&stamp, &a);
  localtime_r(&now_time, &b);
  /* today's midnight, and six days before it */
  struct tm mid = b;

  mid.tm_hour = mid.tm_min = mid.tm_sec = 0;
  mid.tm_isdst = -1;
  time_t today = mktime(&mid);

  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) {
    strftime(out, cap, "%H:%M", &a);
  }

  else if (stamp < today && stamp >= today - 6 * 86400) {
    strftime(out, cap, "%a %H:%M", &a);
  }

  else if (a.tm_year == b.tm_year && stamp <= now_time) {
    strftime(out, cap, "%b %d", &a);
  }

  else {
    strftime(out, cap, "%Y-%m-%d", &a);
  }
}
