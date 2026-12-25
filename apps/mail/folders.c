/* strcasecmp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "folders.h"

#include "mime.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int b64v(char ch) {
  return ch >= 'A' && ch <= 'Z'   ? ch - 'A'
         : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26
         : ch >= '0' && ch <= '9' ? ch - '0' + 52
         : ch == '+'              ? 62
         : ch == ','              ? 63
                                  : -1;
}

static void utf8_put(unsigned codepoint, CTUI_BUF *out) {
  char buf[4];
  int count;

  if (codepoint < 0x80) {
    buf[0] = (char)codepoint;
    count = 1;
  }

  else if (codepoint < 0x800) {
    buf[0] = (char)(0xC0 | codepoint >> 6);
    buf[1] = (char)(0x80 | (codepoint & 0x3F));
    count = 2;
  }

  else if (codepoint < 0x10000) {
    buf[0] = (char)(0xE0 | codepoint >> 12);
    buf[1] = (char)(0x80 | (codepoint >> 6 & 0x3F));
    buf[2] = (char)(0x80 | (codepoint & 0x3F));
    count = 3;
  }

  else {
    buf[0] = (char)(0xF0 | codepoint >> 18);
    buf[1] = (char)(0x80 | (codepoint >> 12 & 0x3F));
    buf[2] = (char)(0x80 | (codepoint >> 6 & 0x3F));
    buf[3] = (char)(0x80 | (codepoint & 0x3F));
    count = 4;
  }

  ctui_buf_add(out, buf, (size_t)count);
}

/* text[0..text_len) (between '&' and '-') as UTF-16BE in base64: 0 with its
 * characters appended, -1 (out untouched) if it isn't */
static int shifted(const char *text, size_t text_len, CTUI_BUF *out) {
  unsigned bits = 0;
  unsigned acc = 0;
  unsigned hi = 0;
  CTUI_BUF tmp = {0};

  for (size_t i = 0; i < text_len; i++) {
    int value = b64v(text[i]);
    if (value < 0) {
      free(tmp.s);
      return -1;
    }

    acc = (acc << 6 | (unsigned)value) & 0xFFFFFF;
    bits += 6;

    if (bits < 16) {
      continue;
    }

    bits -= 16;
    unsigned unit = acc >> bits & 0xFFFF;

    if (unit >= 0xD800 && unit < 0xDC00) {
      if (hi) {
        break;
      }

      hi = unit;
      continue;
    }

    if (unit >= 0xDC00 && unit < 0xE000) {
      if (!hi) {
        break;
      }

      utf8_put(0x10000 + ((hi - 0xD800) << 10) + (unit - 0xDC00), &tmp);
      hi = 0;
      continue;
    }

    if (hi || unit < 0x20 || (unit >= 0x7F && unit < 0xA0)) {
      break; /* a lone surrogate; a control character */
    }

    utf8_put(unit, &tmp);
  }

  if (hi || !tmp.len) {
    free(tmp.s);
    return -1;
  }

  ctui_buf_add(out, tmp.s, tmp.len);
  free(tmp.s);
  return 0;
}

void ctui_wm_mail_mutf7(const char *text, CTUI_BUF *out) {
  size_t text_len = strlen(text);
  size_t i = 0;

  while (i < text_len) {
    if (text[i] != '&') {
      /* 8-bit (a server with UTF8=ACCEPT on) as UTF-8, checked later */
      ctui_buf_add(out, text + i, 1);
      i++;
      continue;
    }

    const char *end = memchr(text + i + 1, '-', text_len - i - 1);
    if (!end) {
      ctui_buf_add(out, text + i, text_len - i);
      break;
    }

    size_t len = (size_t)(end - (text + i + 1));
    if (len == 0) {
      ctui_buf_add(out, "&", 1);
    }

    else if (shifted(text + i + 1, len, out) != 0) {
      ctui_buf_add(out, text + i, len + 2);
    }

    i += len + 2;
  }

  ctui_buf_add(out, "", 0);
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

int ctui_wm_mail_folder_from(const CTUI_WM_IMAP_RESP *resp,
                             CTUI_WM_MAIL_FOLDER *folder) {
  const CTUI_WM_IMAP_VAL *val = &resp->data;
  if (strcmp(resp->tag, "*") != 0 || resp->status[0] || val->n < 4 ||
      !ctui_wm_imap_is(&val->items[0], "LIST") ||
      val->items[1].kind != CTUI_WM_IMAP_LIST) {
    return 0;
  }

  const char *name = ctui_wm_imap_str(&val->items[3]);
  if (!name || !name[0] || strlen(name) >= sizeof folder->name ||
      strlen(name) != val->items[3].len) {
    return 0; /* a NUL in it: no command could name it */
  }

  memset(folder, 0, sizeof *folder);
  folder->messages = folder->unseen = -1;
  snprintf(folder->name, sizeof folder->name, "%s", name);
  const char *delim = ctui_wm_imap_str(&val->items[2]);
  folder->delim = delim && strlen(delim) == 1 ? delim[0] : 0;
  const CTUI_WM_IMAP_VAL *attrs = &val->items[1];

  for (int i = 0; i < attrs->n; i++) {
    const CTUI_WM_IMAP_VAL *item = &attrs->items[i];
    if (ctui_wm_imap_is(item, "\\Noselect") ||
        ctui_wm_imap_is(item, "\\NonExistent")) {
      folder->noselect = 1;
    }

    for (size_t k = 0; k < sizeof ATTRS / sizeof *ATTRS; k++) {
      if (ctui_wm_imap_is(item, ATTRS[k].attr)) {
        folder->special = ATTRS[k].special;
      }
    }
  }

  const char *leaf = name;
  if (folder->delim) {
    for (const char *cur = name; *cur; cur++) {
      if (*cur == folder->delim && cur[1]) {
        folder->depth++;
        leaf = cur + 1;
      }
    }
  }

  if (!strcasecmp(name, "INBOX")) {
    folder->special = CTUI_WM_MAIL_F_INBOX;
    snprintf(folder->label, sizeof folder->label, "Inbox");
    return 1;
  }

  CTUI_BUF buf = {0};
  ctui_wm_mail_mutf7(leaf, &buf);
  /* as header text: valid UTF-8, no control characters */
  CTUI_BUF clean = {0};

  ctui_wm_mail_header_text(buf.s ? buf.s : "", buf.len, &clean);
  free(buf.s);
  const char *label = clean.s && clean.s[0] ? clean.s : leaf;
  size_t text_len = strlen(label);

  if (text_len >= sizeof folder->label) {
    text_len = sizeof folder->label - 1;
    while (text_len > 0 && ((unsigned char)label[text_len] & 0xC0) == 0x80) {
      text_len--;
    }
  }

  memcpy(folder->label, label, text_len);
  folder->label[text_len] = '\0';
  free(clean.s);
  /* a known name at the top, or right under INBOX (Dovecot's "INBOX.Sent") */
  int top = folder->depth == 0 ||
            (folder->depth == 1 && !strncasecmp(name, "INBOX", 5) &&
             name[5] == folder->delim);

  for (size_t k = 0;
       !folder->special && top && k < sizeof NAMES / sizeof *NAMES; k++) {
    if (!strcasecmp(folder->label, NAMES[k].name)) {
      folder->special = NAMES[k].special;
    }
  }

  return 1;
}

/* --- the order --- */

static int rank(const CTUI_WM_MAIL_FOLDER *folder, int count, const char *name,
                size_t len) {
  for (int i = 0; i < count; i++) {
    if (strlen(folder[i].name) == len && !strncmp(folder[i].name, name, len)) {
      return folder[i].special ? folder[i].special : CTUI_WM_MAIL_F_OTHER;
    }
  }

  return CTUI_WM_MAIL_F_OTHER;
}

typedef struct {
  char *key;
  int i;
} KEY;

static int cmp_key(const void *a, const void *b) {
  int order = strcmp(((const KEY *)a)->key, ((const KEY *)b)->key);
  return order ? order : ((const KEY *)a)->i - ((const KEY *)b)->i;
}

/* per level: its rank as a letter, its name in lower case, then \1 (below
 * any character a name has), so a folder's kids follow it */
static char *key_of(const CTUI_WM_MAIL_FOLDER *folder, int count, int i) {
  CTUI_BUF buf = {0};
  const char *name = folder[i].name;
  size_t start = 0;
  size_t len = strlen(name);

  for (size_t pos = 0; pos <= len; pos++) {
    if (pos < len && (!folder[i].delim || name[pos] != folder[i].delim)) {
      continue;
    }

    char rank_ch = (char)('A' + rank(folder, count, name, pos));
    ctui_buf_add(&buf, &rank_ch, 1);

    for (size_t seg_from = start; seg_from < pos; seg_from++) {
      char ch = (char)tolower((unsigned char)name[seg_from]);
      ctui_buf_add(&buf, &ch, 1);
    }

    ctui_buf_add(&buf, "\x01", 1);
    start = pos + 1;
  }

  return buf.s;
}

void ctui_wm_mail_folders_sort(CTUI_WM_MAIL_FOLDER *folder, int count) {
  if (count < 2) {
    return;
  }

  KEY *keys = malloc(sizeof *keys * (size_t)count);
  CTUI_WM_MAIL_FOLDER *tmp = malloc(sizeof *tmp * (size_t)count);
  int ok = keys && tmp;

  for (int i = 0; ok && i < count; i++) {
    keys[i] = (KEY){key_of(folder, count, i), i};
    ok = keys[i].key != NULL;

    if (!ok) {
      for (int k = 0; k < i; k++) {
        free(keys[k].key);
      }
    }
  }

  if (ok) {
    qsort(keys, (size_t)count, sizeof *keys, cmp_key);
    for (int i = 0; i < count; i++) {
      tmp[i] = folder[keys[i].i];
      free(keys[i].key);
    }

    memcpy(folder, tmp, sizeof *tmp * (size_t)count);
  }

  free(keys);
  free(tmp);
}
