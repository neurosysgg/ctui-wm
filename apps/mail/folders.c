/* strcasecmp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "folders.h"

#include "mime.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int b64v(char c) {
  return c >= 'A' && c <= 'Z'   ? c - 'A'
         : c >= 'a' && c <= 'z' ? c - 'a' + 26
         : c >= '0' && c <= '9' ? c - '0' + 52
         : c == '+'             ? 62
         : c == ','             ? 63
                                : -1;
}

static void utf8_put(unsigned cp, CTUI_WM_BUF *out) {
  char b[4];
  int n;
  if (cp < 0x80) {
    b[0] = (char)cp;
    n = 1;
  } else if (cp < 0x800) {
    b[0] = (char)(0xC0 | cp >> 6);
    b[1] = (char)(0x80 | (cp & 0x3F));
    n = 2;
  } else if (cp < 0x10000) {
    b[0] = (char)(0xE0 | cp >> 12);
    b[1] = (char)(0x80 | (cp >> 6 & 0x3F));
    b[2] = (char)(0x80 | (cp & 0x3F));
    n = 3;
  } else {
    b[0] = (char)(0xF0 | cp >> 18);
    b[1] = (char)(0x80 | (cp >> 12 & 0x3F));
    b[2] = (char)(0x80 | (cp >> 6 & 0x3F));
    b[3] = (char)(0x80 | (cp & 0x3F));
    n = 4;
  }
  ctui_wm_buf_add(out, b, (size_t)n);
}

/* s[0..n) (between '&' and '-') as UTF-16BE in base64: 0 with its
 * characters appended, -1 (out untouched) if it isn't */
static int shifted(const char *s, size_t n, CTUI_WM_BUF *out) {
  unsigned bits = 0, acc = 0, hi = 0;
  CTUI_WM_BUF tmp = {0};
  for (size_t i = 0; i < n; i++) {
    int v = b64v(s[i]);
    if (v < 0) {
      free(tmp.s);
      return -1;
    }
    acc = (acc << 6 | (unsigned)v) & 0xFFFFFF;
    bits += 6;
    if (bits < 16) {
      continue;
    }
    bits -= 16;
    unsigned u = acc >> bits & 0xFFFF;
    if (u >= 0xD800 && u < 0xDC00) {
      if (hi) {
        break;
      }
      hi = u;
      continue;
    }
    if (u >= 0xDC00 && u < 0xE000) {
      if (!hi) {
        break;
      }
      utf8_put(0x10000 + ((hi - 0xD800) << 10) + (u - 0xDC00), &tmp);
      hi = 0;
      continue;
    }
    if (hi || u < 0x20 || (u >= 0x7F && u < 0xA0)) {
      break; /* a lone surrogate; a control character */
    }
    utf8_put(u, &tmp);
  }
  if (hi || !tmp.len) {
    free(tmp.s);
    return -1;
  }
  ctui_wm_buf_add(out, tmp.s, tmp.len);
  free(tmp.s);
  return 0;
}

void ctui_wm_mail_mutf7(const char *s, CTUI_WM_BUF *out) {
  size_t n = strlen(s), i = 0;
  while (i < n) {
    if (s[i] != '&') {
      /* 8-bit (a server with UTF8=ACCEPT on) as UTF-8, checked later */
      ctui_wm_buf_add(out, s + i, 1);
      i++;
      continue;
    }
    const char *end = memchr(s + i + 1, '-', n - i - 1);
    if (!end) {
      ctui_wm_buf_add(out, s + i, n - i);
      break;
    }
    size_t len = (size_t)(end - (s + i + 1));
    if (len == 0) {
      ctui_wm_buf_add(out, "&", 1);
    } else if (shifted(s + i + 1, len, out) != 0) {
      ctui_wm_buf_add(out, s + i, len + 2);
    }
    i += len + 2;
  }
  ctui_wm_buf_add(out, "", 0);
}

static const struct {
  const char *attr;
  int special;
} ATTRS[] = {
    {"\\Drafts", CTUI_WM_MAIL_F_DRAFTS},   {"\\Sent", CTUI_WM_MAIL_F_SENT},
    {"\\Archive", CTUI_WM_MAIL_F_ARCHIVE}, {"\\Junk", CTUI_WM_MAIL_F_JUNK},
    {"\\Trash", CTUI_WM_MAIL_F_TRASH},     {"\\All", CTUI_WM_MAIL_F_ALL},
    {"\\Flagged", CTUI_WM_MAIL_F_FLAGGED},
};

/* names servers without SPECIAL-USE give them (English and German) */
static const struct {
  const char *name;
  int special;
} NAMES[] = {
    {"Drafts", CTUI_WM_MAIL_F_DRAFTS},
    {"Entw\xc3\xbc"
     "rfe",
     CTUI_WM_MAIL_F_DRAFTS},
    {"Sent", CTUI_WM_MAIL_F_SENT},
    {"Sent Items", CTUI_WM_MAIL_F_SENT},
    {"Sent Messages", CTUI_WM_MAIL_F_SENT},
    {"Gesendet", CTUI_WM_MAIL_F_SENT},
    {"Gesendete Objekte", CTUI_WM_MAIL_F_SENT},
    {"Gesendete Elemente", CTUI_WM_MAIL_F_SENT},
    {"Archive", CTUI_WM_MAIL_F_ARCHIVE},
    {"Archiv", CTUI_WM_MAIL_F_ARCHIVE},
    {"Junk", CTUI_WM_MAIL_F_JUNK},
    {"Junk E-Mail", CTUI_WM_MAIL_F_JUNK},
    {"Junk-E-Mail", CTUI_WM_MAIL_F_JUNK},
    {"Spam", CTUI_WM_MAIL_F_JUNK},
    {"Spamverdacht", CTUI_WM_MAIL_F_JUNK},
    {"Trash", CTUI_WM_MAIL_F_TRASH},
    {"Deleted Items", CTUI_WM_MAIL_F_TRASH},
    {"Deleted Messages", CTUI_WM_MAIL_F_TRASH},
    {"Papierkorb", CTUI_WM_MAIL_F_TRASH},
    {"Gel\xc3\xb6schte Elemente", CTUI_WM_MAIL_F_TRASH},
};

int ctui_wm_mail_folder_from(const CTUI_WM_IMAP_RESP *r,
                             CTUI_WM_MAIL_FOLDER *f) {
  const CTUI_WM_IMAP_VAL *d = &r->data;
  if (strcmp(r->tag, "*") != 0 || r->status[0] || d->n < 4 ||
      !ctui_wm_imap_is(&d->items[0], "LIST") ||
      d->items[1].kind != CTUI_WM_IMAP_LIST) {
    return 0;
  }
  const char *name = ctui_wm_imap_str(&d->items[3]);
  if (!name || !name[0] || strlen(name) >= sizeof f->name ||
      strlen(name) != d->items[3].len) {
    return 0; /* a NUL in it: no command could name it */
  }
  memset(f, 0, sizeof *f);
  f->messages = f->unseen = -1;
  snprintf(f->name, sizeof f->name, "%s", name);
  const char *delim = ctui_wm_imap_str(&d->items[2]);
  f->delim = delim && strlen(delim) == 1 ? delim[0] : 0;
  const CTUI_WM_IMAP_VAL *attrs = &d->items[1];
  for (int i = 0; i < attrs->n; i++) {
    const CTUI_WM_IMAP_VAL *a = &attrs->items[i];
    if (ctui_wm_imap_is(a, "\\Noselect") ||
        ctui_wm_imap_is(a, "\\NonExistent")) {
      f->noselect = 1;
    }
    for (size_t k = 0; k < sizeof ATTRS / sizeof *ATTRS; k++) {
      if (ctui_wm_imap_is(a, ATTRS[k].attr)) {
        f->special = ATTRS[k].special;
      }
    }
  }
  const char *leaf = name;
  if (f->delim) {
    for (const char *p = name; *p; p++) {
      if (*p == f->delim && p[1]) {
        f->depth++;
        leaf = p + 1;
      }
    }
  }
  if (!strcasecmp(name, "INBOX")) {
    f->special = CTUI_WM_MAIL_F_INBOX;
    snprintf(f->label, sizeof f->label, "Inbox");
    return 1;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_mail_mutf7(leaf, &b);
  /* as header text: valid UTF-8, no control characters */
  CTUI_WM_BUF clean = {0};
  ctui_wm_mail_header_text(b.s ? b.s : "", b.len, &clean);
  free(b.s);
  const char *label = clean.s && clean.s[0] ? clean.s : leaf;
  size_t n = strlen(label);
  if (n >= sizeof f->label) {
    n = sizeof f->label - 1;
    while (n > 0 && ((unsigned char)label[n] & 0xC0) == 0x80) {
      n--;
    }
  }
  memcpy(f->label, label, n);
  f->label[n] = '\0';
  free(clean.s);
  /* a known name at the top, or right under INBOX (Dovecot's "INBOX.Sent") */
  int top = f->depth == 0 || (f->depth == 1 && !strncasecmp(name, "INBOX", 5) &&
                              name[5] == f->delim);
  for (size_t k = 0; !f->special && top && k < sizeof NAMES / sizeof *NAMES;
       k++) {
    if (!strcasecmp(f->label, NAMES[k].name)) {
      f->special = NAMES[k].special;
    }
  }
  return 1;
}

/* --- the order --- */

static int rank(const CTUI_WM_MAIL_FOLDER *f, int n, const char *name,
                size_t len) {
  for (int i = 0; i < n; i++) {
    if (strlen(f[i].name) == len && !strncmp(f[i].name, name, len)) {
      return f[i].special ? f[i].special : CTUI_WM_MAIL_F_OTHER;
    }
  }
  return CTUI_WM_MAIL_F_OTHER;
}

typedef struct {
  char *key;
  int i;
} KEY;

static int cmp_key(const void *a, const void *b) {
  int c = strcmp(((const KEY *)a)->key, ((const KEY *)b)->key);
  return c ? c : ((const KEY *)a)->i - ((const KEY *)b)->i;
}

/* per level: its rank as a letter, its name in lower case, then \1 (below
 * any character a name has), so a folder's kids follow it */
static char *key_of(const CTUI_WM_MAIL_FOLDER *f, int n, int i) {
  CTUI_WM_BUF k = {0};
  const char *name = f[i].name;
  size_t start = 0, len = strlen(name);
  for (size_t p = 0; p <= len; p++) {
    if (p < len && (!f[i].delim || name[p] != f[i].delim)) {
      continue;
    }
    char r = (char)('A' + rank(f, n, name, p));
    ctui_wm_buf_add(&k, &r, 1);
    for (size_t q = start; q < p; q++) {
      char c = (char)tolower((unsigned char)name[q]);
      ctui_wm_buf_add(&k, &c, 1);
    }
    ctui_wm_buf_add(&k, "\x01", 1);
    start = p + 1;
  }
  return k.s;
}

void ctui_wm_mail_folders_sort(CTUI_WM_MAIL_FOLDER *f, int n) {
  if (n < 2) {
    return;
  }
  KEY *keys = malloc(sizeof *keys * (size_t)n);
  CTUI_WM_MAIL_FOLDER *tmp = malloc(sizeof *tmp * (size_t)n);
  int ok = keys && tmp;
  for (int i = 0; ok && i < n; i++) {
    keys[i] = (KEY){key_of(f, n, i), i};
    ok = keys[i].key != NULL;
    if (!ok) {
      for (int k = 0; k < i; k++) {
        free(keys[k].key);
      }
    }
  }
  if (ok) {
    qsort(keys, (size_t)n, sizeof *keys, cmp_key);
    for (int i = 0; i < n; i++) {
      tmp[i] = f[keys[i].i];
      free(keys[i].key);
    }
    memcpy(f, tmp, sizeof *tmp * (size_t)n);
  }
  free(keys);
  free(tmp);
}
