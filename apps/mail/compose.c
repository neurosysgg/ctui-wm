#define _DEFAULT_SOURCE /* tm_gmtoff, getentropy(), strncasecmp() */
#include "compose.h"

#include "b64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define FOLD 76 /* a header line folded before this (RFC 5322 wants 78) */

static int ascii(const char *text) {
  for (; *text; text++) {
    if ((unsigned char)*text >= 0x80) {
      return 0;
    }
  }

  return 1;
}

/* `text` with its control bytes (a line break above all: one in a header
 * would start a header of its own) as blanks, a new string or NULL */
static char *one_line(const char *text) {
  char *copy = strdup(text);
  for (char *cur = copy; cur && *cur; cur++) {
    if ((unsigned char)*cur < 0x20 || *cur == 0x7f) {
      *cur = ' ';
    }
  }

  return copy;
}

static void trim(char *text) {
  char *start = text + strspn(text, " \t\r\n");
  size_t len = strlen(start);

  while (len && strchr(" \t\r\n", start[len - 1])) {
    len--;
  }

  memmove(text, start, len);
  text[len] = '\0';
}

/* local@domain, as far as sending needs: one '@' with something either
 * side, no blanks, controls or the characters that delimit a list */
static int addr_ok(const char *addr) {
  const char *at = strchr(addr, '@');
  if (!at || at == addr || !at[1] || strchr(at + 1, '@') ||
      strlen(addr) > 254 || (size_t)(at - addr) > 64) {
    return 0;
  }

  for (const char *c = addr; *c; c++) {
    if ((unsigned char)*c <= ' ' || strchr("<>(),;:\"[]\\", *c)) {
      return 0;
    }
  }

  return at[1] != '.' && addr[strlen(addr) - 1] != '.';
}

/* one entry ("Name <a@b>", "a@b", "\"Q, N\" <a@b>") into a: 0, or -1 */
static int one(char *text, CTUI_WM_MAIL_ADDR *mail_addr) {
  memset(mail_addr, 0, sizeof *mail_addr);
  trim(text);
  char *found = strrchr(text, '<');

  if (found) {
    char *at = strchr(found, '>');
    if (!at || at[1 + strspn(at + 1, " \t")]) {
      return -1;
    }

    *at = '\0';
    snprintf(mail_addr->addr, sizeof mail_addr->addr, "%s", found + 1);
    *found = '\0';
    trim(text);
    size_t len = strlen(text);

    if (len >= 2 && text[0] == '"' && text[len - 1] == '"') {
      /* quoted: unescape */
      size_t off = 0;
      for (size_t i = 1; i + 1 < len && off + 1 < sizeof mail_addr->name; i++) {
        if (text[i] == '\\' && i + 2 < len) {
          i++;
        }

        mail_addr->name[off++] = text[i];
      }

      mail_addr->name[off] = '\0';
    }

    else {
      snprintf(mail_addr->name, sizeof mail_addr->name, "%s", text);
    }
  }

  else {
    snprintf(mail_addr->addr, sizeof mail_addr->addr, "%s", text);
  }

  trim(mail_addr->addr);
  return addr_ok(mail_addr->addr) ? 0 : -1;
}

int ctui_wm_mail_addrs(const char *typed, CTUI_WM_MAIL_ADDR **out, int *count,
                       char *err, size_t err_cap) {
  *out = NULL;
  *count = 0;

  if (!typed) {
    return 0;
  }

  size_t len = strlen(typed);
  char *buf = malloc(len + 1);
  CTUI_WM_MAIL_ADDR *addr = calloc(len / 3 + 1, sizeof *addr);

  if (!buf || !addr) {
    free(buf);
    free(addr);
    snprintf(err, err_cap, "out of memory");

    return -1;
  }

  int slot = 0;
  size_t start = 0;
  int quote = 0;
  int angle = 0;

  for (size_t i = 0; i <= len; i++) {
    char ch = typed[i];
    if (ch == '"' && (i == 0 || typed[i - 1] != '\\')) {
      quote = !quote;
    }

    else if (!quote && ch == '<') {
      angle = 1;
    }

    else if (!quote && ch == '>') {
      angle = 0;
    }

    if (ch && (quote || angle || (ch != ',' && ch != ';'))) {
      continue;
    }

    memcpy(buf, typed + start, i - start);
    buf[i - start] = '\0';
    start = i + 1;
    trim(buf);

    if (!buf[0]) {
      continue;
    }

    char shown[128];
    snprintf(shown, sizeof shown, "%s", buf);

    if (one(buf, &addr[slot]) != 0) {
      snprintf(err, err_cap, "not an address: \"%s\"", shown);
      free(buf);
      free(addr);

      return -1;
    }

    slot++;
  }

  free(buf);
  if (!slot) {
    free(addr);
    addr = NULL;
  }

  *out = addr;
  *count = slot;
  return 0;
}

/* `text` as RFC 2047 encoded words (UTF-8, base64), none past FOLD with its
 * line's start at col; words split between characters, "\r\n " between */
static void encoded(CTUI_BUF *buf, const char *text, size_t col) {
  size_t len = strlen(text);
  size_t i = 0;

  while (i < len) {
    /* 45 bytes make 60 of base64: with =?UTF-8?B??= 72 */
    size_t room = col + 12 + 8 < FOLD ? (FOLD - col - 12) / 4 * 3 : 3;
    room = room > 45 ? 45 : room;
    size_t chunk_len = len - i < room ? len - i : room;

    while (chunk_len > 0 && i + chunk_len < len &&
           ((unsigned char)text[i + chunk_len] & 0xc0) == 0x80) {
      chunk_len--; /* not inside a character */
    }

    if (chunk_len == 0) {
      chunk_len = len - i < 4 ? len - i : 4;
    }

    char *end = ctui_wm_mail_b64_encode(text + i, chunk_len);
    if (!end) {
      return;
    }

    ctui_buf_printf(buf, "=?UTF-8?B?%s?=", end);
    free(end);
    i += chunk_len;

    if (i < len) {
      ctui_buf_add(buf, "\r\n ", 3);
      col = 1;
    }
  }
}

void ctui_wm_mail_addr_format(const CTUI_WM_MAIL_ADDR *mail_addr,
                              CTUI_BUF *buf) {
  char *name = one_line(mail_addr->name);
  if (!name || !name[0]) {
    free(name);
    ctui_buf_add(buf, mail_addr->addr, strlen(mail_addr->addr));
    return;
  }

  if (!ascii(name)) {
    encoded(buf, name, 12);
  }

  else if (strpbrk(name, "()<>[]:;@\\,.\"")) {
    ctui_buf_add(buf, "\"", 1);
    for (const char *c = name; *c; c++) {
      if (*c == '"' || *c == '\\') {
        ctui_buf_add(buf, "\\", 1);
      }

      ctui_buf_add(buf, c, 1);
    }

    ctui_buf_add(buf, "\"", 1);
  }

  else {
    ctui_buf_add(buf, name, strlen(name));
  }

  free(name);
  ctui_buf_printf(buf, " <%s>", mail_addr->addr);
}

/* whether id (`id_len` bytes) is a message id to pass on: "<...>", no blanks,
 * short enough to fold around (one from a mail may be anything) */
static int msgid_ok(const char *id, size_t id_len) {
  if (id_len < 3 || id_len > 250 || id[0] != '<' || id[id_len - 1] != '>') {
    return 0;
  }

  for (size_t i = 0; i < id_len; i++) {
    if ((unsigned char)id[i] <= ' ' || id[i] == 0x7f) {
      return 0;
    }
  }

  return 1;
}

void ctui_wm_mail_addr_typed(const CTUI_WM_MAIL_ADDR *mail_addr,
                             CTUI_BUF *buf) {
  char *name = one_line(mail_addr->name);
  if (!name || !name[0]) {
    free(name);
    ctui_buf_add(buf, mail_addr->addr, strlen(mail_addr->addr));
    return;
  }

  if (strpbrk(name, ",;<>\"()@")) {
    ctui_buf_add(buf, "\"", 1);
    for (const char *c = name; *c; c++) {
      if (*c == '"' || *c == '\\') {
        ctui_buf_add(buf, "\\", 1);
      }

      ctui_buf_add(buf, c, 1);
    }

    ctui_buf_add(buf, "\"", 1);
  }

  else {
    ctui_buf_add(buf, name, strlen(name));
  }

  free(name);
  ctui_buf_printf(buf, " <%s>", mail_addr->addr);
}

/* the length of b's last line */
static size_t line_len(const CTUI_BUF *buf) {
  if (!buf->s) {
    return 0;
  }

  const char *newline = buf->s + buf->len;
  while (newline > buf->s && newline[-1] != '\n') {
    newline--;
  }

  return (size_t)(buf->s + buf->len - newline);
}

/* "Name: a, b" with a fold before an address that wouldn't fit */
static void addr_header(CTUI_BUF *buf, const char *name,
                        const CTUI_WM_MAIL_ADDR *addr, int count) {
  if (!count) {
    return;
  }

  ctui_buf_printf(buf, "%s: ", name);
  for (int i = 0; i < count; i++) {
    CTUI_BUF one = {0};
    ctui_wm_mail_addr_format(&addr[i], &one);

    if (i) {
      ctui_buf_add(buf, ",", 1);
      if (line_len(buf) + 1 + one.len > FOLD) {
        ctui_buf_add(buf, "\r\n", 2);
      }

      ctui_buf_add(buf, " ", 1);
    }

    ctui_buf_add(buf, one.s ? one.s : "", one.len);
    free(one.s);
  }

  ctui_buf_add(buf, "\r\n", 2);
}

/* an unstructured header (the subject): encoded words when it isn't
 * ASCII or has a word too long for a line (they split anywhere), else
 * folded at blanks */
static void text_header(CTUI_BUF *buf, const char *name, const char *text) {
  char *value = one_line(text);
  if (!value) {
    return;
  }

  ctui_buf_printf(buf, "%s: ", name);
  size_t word = 0;

  for (const char *c = value; *c; c++) {
    size_t len = strcspn(c, " ");
    word = len > word ? len : word;
    c += len;

    if (!*c) {
      break;
    }
  }

  if (!ascii(value) || word > 900) {
    encoded(buf, value, strlen(name) + 2);
  }

  else {
    const char *w = value;
    while (*w) {
      size_t word_len =
          strcspn(w + 1, " ") + 1; /* a word and the blank before */
      if (line_len(buf) + word_len > FOLD && w != value && *w == ' ') {
        ctui_buf_add(buf, "\r\n", 2);
      }

      ctui_buf_add(buf, w, word_len);
      w += word_len;
    }
  }

  ctui_buf_add(buf, "\r\n", 2);
  free(value);
}

void ctui_wm_mail_rfc_date(long long when, char *out, size_t cap) {
  static const char *const DAY[] = {"Sun", "Mon", "Tue", "Wed",
                                    "Thu", "Fri", "Sat"};
  static const char *const MON[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  time_t stamp = (time_t)when;
  struct tm tm;
  localtime_r(&stamp, &tm);

  long off = tm.tm_gmtoff / 60;
  snprintf(out, cap, "%s, %d %s %d %02d:%02d:%02d %c%02ld%02ld",
           DAY[tm.tm_wday % 7], tm.tm_mday, MON[tm.tm_mon % 12],
           tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec,
           off < 0 ? '-' : '+', labs(off) / 60, labs(off) % 60);
}

/* the body as text/plain: 7bit when it can go as it is (ASCII, lines of
 * 998 at most), else quoted-printable (lines of 76) */
static void body(CTUI_BUF *buf, const char *text) {
  size_t line = 0;
  size_t longest = 0;

  for (const char *c = text; *c; c++) {
    line = *c == '\n' ? 0 : line + 1;
    longest = line > longest ? line : longest;
  }

  int plain = ascii(text) && longest <= 998;
  ctui_buf_printf(buf,
                  "Content-Type: text/plain; charset=utf-8\r\n"
                  "Content-Transfer-Encoding: %s\r\n\r\n",
                  plain ? "7bit" : "quoted-printable");

  if (plain) {
    for (const char *c = text; *c; c++) {
      if (*c == '\n') {
        ctui_buf_add(buf, "\r\n", 2);
      }

      else if (*c != '\r') {
        ctui_buf_add(buf, c, 1);
      }
    }
  }

  else {
    size_t col = 0;
    for (const char *c = text; *c; c++) {
      unsigned char byte = (unsigned char)*c;
      if (byte == '\r') {
        continue;
      }

      if (byte == '\n') {
        ctui_buf_add(buf, "\r\n", 2);
        col = 0;
        continue;
      }

      /* a blank before a line's end, '=', and 8-bit bytes are escaped */
      int end = c[1] == '\n' || c[1] == '\0' || (c[1] == '\r' && c[2] == '\n');
      int esc = byte >= 0x80 || byte == '=' || byte < 0x20 ||
                ((byte == ' ' || byte == '\t') && end);
      size_t w = esc ? 3 : 1;

      if (col + w > 75) {
        ctui_buf_add(buf, "=\r\n", 3);
        col = 0;
      }

      if (esc) {
        ctui_buf_printf(buf, "=%02X", byte);
      }

      else {
        ctui_buf_add(buf, c, 1);
      }

      col += w;
    }
  }

  if (buf->len < 2 || memcmp(buf->s + buf->len - 2, "\r\n", 2) != 0) {
    ctui_buf_add(buf, "\r\n", 2);
  }
}

static int add_rcpts(CTUI_WM_MAIL_BUILT *built,
                     const CTUI_WM_MAIL_ADDR *mail_addr, int count) {
  for (int i = 0; i < count; i++) {
    int dup = 0;
    for (int k = 0; k < built->nrcpt && !dup; k++) {
      dup = !strcasecmp(built->rcpt[k], mail_addr[i].addr);
    }

    if (dup) {
      continue;
    }

    char **grown =
        realloc(built->rcpt, (size_t)(built->nrcpt + 1) * sizeof *grown);
    if (!grown) {
      return -1;
    }

    built->rcpt = grown;
    if (!(built->rcpt[built->nrcpt] = strdup(mail_addr[i].addr))) {
      return -1;
    }

    built->nrcpt++;
  }

  return 0;
}

int ctui_wm_mail_build(const CTUI_WM_MAIL_OUT *out, CTUI_WM_MAIL_BUILT *built,
                       char *err, size_t err_cap) {
  memset(built, 0, sizeof *built);
  if (!out->from_addr || !addr_ok(out->from_addr)) {
    snprintf(err, err_cap, "no sender address (the account's identity)");
    return -1;
  }

  CTUI_WM_MAIL_ADDR *to = NULL;
  CTUI_WM_MAIL_ADDR *cc = NULL;
  CTUI_WM_MAIL_ADDR *bcc = NULL;
  int nto = 0;
  int ncc = 0;
  int nbcc = 0;
  char why[256];
  const char *field = "To";
  int rc = ctui_wm_mail_addrs(out->to, &to, &nto, why, sizeof why);

  if (rc == 0) {
    field = "Cc";
    rc = ctui_wm_mail_addrs(out->cc, &cc, &ncc, why, sizeof why);
  }

  if (rc == 0) {
    field = "Bcc";
    rc = ctui_wm_mail_addrs(out->bcc, &bcc, &nbcc, why, sizeof why);
  }

  if (rc != 0) {
    snprintf(err, err_cap, "%s: %s", field, why);
  }

  else if (!nto && !ncc && !nbcc) {
    snprintf(err, err_cap, "no recipient");
    rc = -1;
  }

  else if (add_rcpts(built, to, nto) || add_rcpts(built, cc, ncc) ||
           add_rcpts(built, bcc, nbcc)) {
    snprintf(err, err_cap, "out of memory");
    rc = -1;
  }

  if (rc != 0) {
    free(to);
    free(cc);
    free(bcc);
    ctui_wm_mail_built_free(built);

    return -1;
  }

  long long when = out->date ? out->date : (long long)time(NULL);
  if (out->msgid) {
    snprintf(built->msgid, sizeof built->msgid, "%s", out->msgid);
  }

  else {
    unsigned char random[12] = {0};
    if (getentropy(random, sizeof random) != 0) {
      for (size_t i = 0; i < sizeof random; i++) {
        /* never the same twice */
        random[i] = (unsigned char)(rand() ^ (int)(when >> (i % 8)));
      }
    }

    char hex[25];
    for (size_t i = 0; i < sizeof random; i++) {
      snprintf(hex + 2 * i, 3, "%02x", random[i]);
    }

    snprintf(built->msgid, sizeof built->msgid, "<%lld.%s@%s>", when, hex,
             strchr(out->from_addr, '@') + 1);
  }

  CTUI_BUF buf = {0};
  char date[64];

  ctui_wm_mail_rfc_date(when, date, sizeof date);
  ctui_buf_printf(&buf, "Date: %s\r\n", date);
  CTUI_WM_MAIL_ADDR from = {0};

  snprintf(from.name, sizeof from.name, "%s",
           out->from_name ? out->from_name : "");
  snprintf(from.addr, sizeof from.addr, "%s", out->from_addr);
  addr_header(&buf, "From", &from, 1);
  addr_header(&buf, "To", to, nto);
  addr_header(&buf, "Cc", cc, ncc);
  text_header(&buf, "Subject", out->subject ? out->subject : "");
  ctui_buf_printf(&buf, "Message-ID: %s\r\n", built->msgid);

  if (out->in_reply_to &&
      msgid_ok(out->in_reply_to, strlen(out->in_reply_to))) {
    ctui_buf_printf(&buf, "In-Reply-To: %s\r\n", out->in_reply_to);
    /* the chain, then the one answered; folded between ids */
    ctui_buf_add(&buf, "References:", 11);
    const char *rest = out->references ? out->references : "";
    int again = 0;

    while (*rest) {
      rest += strspn(rest, " \t\r\n");
      size_t text_len = strcspn(rest, " \t\r\n");

      if (msgid_ok(rest, text_len)) {
        again |= text_len == strlen(out->in_reply_to) &&
                 !strncmp(rest, out->in_reply_to, text_len);
        if (line_len(&buf) + 1 + text_len > FOLD) {
          ctui_buf_add(&buf, "\r\n", 2);
        }

        ctui_buf_add(&buf, " ", 1);
        ctui_buf_add(&buf, rest, text_len);
      }

      rest += text_len;
    }

    if (!again) {
      if (line_len(&buf) + 1 + strlen(out->in_reply_to) > FOLD) {
        ctui_buf_add(&buf, "\r\n", 2);
      }

      ctui_buf_printf(&buf, " %s", out->in_reply_to);
    }

    ctui_buf_add(&buf, "\r\n", 2);
  }

  ctui_buf_printf(&buf, "MIME-Version: 1.0\r\nUser-Agent: ctui-mail\r\n");
  body(&buf, out->body ? out->body : "");
  free(to);
  free(cc);
  free(bcc);

  if (!buf.s) {
    snprintf(err, err_cap, "out of memory");
    ctui_wm_mail_built_free(built);
    return -1;
  }

  built->msg = buf.s;
  built->len = buf.len;
  return 0;
}

void ctui_wm_mail_built_free(CTUI_WM_MAIL_BUILT *built) {
  for (int i = 0; i < built->nrcpt; i++) {
    free(built->rcpt[i]);
  }

  free(built->rcpt);
  free(built->msg);
  memset(built, 0, sizeof *built);
}

/* --- replies and forwards --- */

void ctui_wm_mail_re_subject(const char *subject, int forward, char *out,
                             size_t cap) {
  static const char *const PREFIXES[] = {
      "re:", "aw:", "sv:", "vs:", "antw:", "réf:", "rif:"};
  const char *text = subject ? subject : "";

  for (int again = 1; again && !forward;) {
    again = 0;
    text += strspn(text, " \t");

    for (size_t i = 0; i < sizeof PREFIXES / sizeof *PREFIXES; i++) {
      size_t len = strlen(PREFIXES[i]);
      if (!strncasecmp(text, PREFIXES[i], len)) {
        text += len;
        again = 1;
      }
    }
  }

  text += strspn(text, " \t");
  if (forward) {
    int has = !strncasecmp(text, "fwd:", 4) || !strncasecmp(text, "wg:", 3);
    snprintf(out, cap, "%s%s", has ? "" : "Fwd: ", text);
  }

  else {
    snprintf(out, cap, "Re: %s", text);
  }
}

/* whether list (as typed) has addr */
static int has_addr(const CTUI_WM_MAIL_ADDR *mail_addr, int count,
                    const char *addr) {
  for (int i = 0; i < count; i++) {
    if (!strcasecmp(mail_addr[i].addr, addr)) {
      return 1;
    }
  }

  return 0;
}

static void add_list(CTUI_BUF *buf, const CTUI_WM_MAIL_ADDR *mail_addr,
                     int count, const char *my_name,
                     const CTUI_WM_MAIL_ADDR *skip, int nskip) {
  for (int i = 0; i < count; i++) {
    if ((my_name && !strcasecmp(mail_addr[i].addr, my_name)) ||
        has_addr(skip, nskip, mail_addr[i].addr)) {
      continue;
    }

    int dup = 0;
    for (int k = 0; k < i && !dup; k++) {
      dup = !strcasecmp(mail_addr[k].addr, mail_addr[i].addr);
    }

    if (dup) {
      continue;
    }

    if (buf->len) {
      ctui_buf_add(buf, ", ", 2);
    }

    ctui_wm_mail_addr_typed(&mail_addr[i], buf);
  }
}

void ctui_wm_mail_reply_to(const CTUI_WM_MAIL_HEAD *h, const char *my_name,
                           int all, CTUI_BUF *to, CTUI_BUF *cc) {
  char err[64];
  CTUI_WM_MAIL_ADDR *from = NULL;
  CTUI_WM_MAIL_ADDR *reply_addrs = NULL;
  CTUI_WM_MAIL_ADDR *to_addrs = NULL;
  CTUI_WM_MAIL_ADDR *cc_addrs = NULL;
  int nfrom = 0;
  int nrt = 0;
  int nht = 0;
  int nhc = 0;

  ctui_wm_mail_addrs(h->from, &from, &nfrom, err, sizeof err);
  ctui_wm_mail_addrs(h->reply_to, &reply_addrs, &nrt, err, sizeof err);
  ctui_wm_mail_addrs(h->to, &to_addrs, &nht, err, sizeof err);
  ctui_wm_mail_addrs(h->cc, &cc_addrs, &nhc, err, sizeof err);
  int mine = my_name && nfrom && !strcasecmp(from[0].addr, my_name);
  CTUI_WM_MAIL_ADDR *first = mine ? to_addrs : nrt ? reply_addrs : from;
  int nfirst = mine ? nht : nrt ? nrt : nfrom;

  add_list(to, first, nfirst, NULL, NULL, 0);
  if (all) {
    if (!mine) {
      add_list(cc, to_addrs, nht, my_name, first, nfirst);
    }

    CTUI_BUF more = {0};
    add_list(&more, cc_addrs, nhc, my_name, first, nfirst);

    if (more.len) {
      if (cc->len) {
        ctui_buf_add(cc, ", ", 2);
      }

      ctui_buf_add(cc, more.s, more.len);
    }

    free(more.s);
  }

  free(from);
  free(reply_addrs);
  free(to_addrs);
  free(cc_addrs);
}

/* text's lines each prefixed ("> ", or ">" before a quoted one) into b */
static void quoted(CTUI_BUF *buf, const char *text) {
  const char *line = text;
  size_t len = strlen(line);

  while (len && (line[len - 1] == '\n' || line[len - 1] == ' ')) {
    len--; /* the trailing empty lines left out */
  }

  const char *end = line + len;
  while (line < end) {
    const char *newline = memchr(line, '\n', (size_t)(end - line));
    size_t line_len = newline ? (size_t)(newline - line) : (size_t)(end - line);

    if (line_len && line[line_len - 1] == '\r') {
      line_len--;
    }

    ctui_buf_add(buf,
                 line_len && line[0] == '>' ? ">"
                 : line_len                 ? "> "
                                            : ">",
                 line_len && line[0] == '>' ? 1
                 : line_len                 ? 2
                                            : 1);
    ctui_buf_add(buf, line, line_len);
    ctui_buf_add(buf, "\n", 1);
    line = newline ? newline + 1 : end;
  }
}

char *ctui_wm_mail_quote(const char *text, const char *who, long long date) {
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "\n\n", 2);

  if (date > 0) {
    time_t now_time = (time_t)date;
    struct tm tm;
    localtime_r(&now_time, &tm);

    char when[64];
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
    ctui_buf_printf(&buf, "On %s, %s wrote:\n", when,
                    who && *who ? who : "you");
  }

  else {
    ctui_buf_printf(&buf, "%s wrote:\n", who && *who ? who : "You");
  }

  quoted(&buf, text ? text : "");
  return buf.s;
}

char *ctui_wm_mail_forward_body(const CTUI_WM_MAIL_HEAD *h, const char *text) {
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "\n\n-------- Forwarded Message --------\n", 38);
  ctui_buf_printf(&buf, "Subject: %s\n", h->subject ? h->subject : "");

  if (h->date > 0) {
    char date[64];
    ctui_wm_mail_rfc_date(h->date, date, sizeof date);
    ctui_buf_printf(&buf, "Date: %s\n", date);
  }

  ctui_buf_printf(&buf, "From: %s\n", h->from ? h->from : "");
  if (h->to && h->to[0]) {
    ctui_buf_printf(&buf, "To: %s\n", h->to);
  }

  if (h->cc && h->cc[0]) {
    ctui_buf_printf(&buf, "Cc: %s\n", h->cc);
  }

  ctui_buf_add(&buf, "\n", 1);
  if (text) {
    ctui_buf_add(&buf, text, strlen(text));
  }

  return buf.s;
}
