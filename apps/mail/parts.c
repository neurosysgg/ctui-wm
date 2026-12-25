/* strcasecmp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "parts.h"

#include "mime.h"

#include "base/charset.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* how deep multiparts nest before the rest is left out (the parser's
 * lists stop at 32 anyway) */
#define DEPTH 16

static void lower_into(const CTUI_WM_IMAP_VAL *val, char *out, size_t cap) {
  const char *text = ctui_wm_imap_str(val);
  size_t i = 0;

  for (; text && text[i] && i + 1 < cap; i++) {
    out[i] = (char)tolower((unsigned char)text[i]);
  }

  out[i] = '\0';
}

/* `text` into out, cut at a character's start */
static void copy_utf8(char *out, size_t cap, const char *text) {
  size_t len = strlen(text);
  if (len >= cap) {
    len = cap - 1;
    while (len > 0 && ((unsigned char)text[len] & 0xC0) == 0x80) {
      len--;
    }
  }

  memcpy(out, text, len);
  out[len] = '\0';
}

static int hexv(char ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

static void percent_into(const char *text, size_t len, CTUI_BUF *out) {
  for (size_t i = 0; i < len; i++) {
    char ch = text[i];
    int h;
    int low;

    if (ch == '%' && i + 2 < len && (h = hexv(text[i + 1])) >= 0 &&
        (low = hexv(text[i + 2])) >= 0) {
      ch = (char)(h << 4 | low);
      i += 2;
    }

    ctui_buf_add(out, &ch, 1);
  }
}

/* the value of the pair called key (any case), NULL if none: parameter
 * names are strings, not atoms */
static const char *pair(const CTUI_WM_IMAP_VAL *params, const char *key) {
  for (int i = 0; i + 1 < params->n; i += 2) {
    const char *param_name = ctui_wm_imap_str(&params->items[i]);
    if (param_name && !strcasecmp(param_name, key)) {
      return ctui_wm_imap_str(&params->items[i + 1]);
    }
  }

  return NULL;
}

int ctui_wm_mail_param(const CTUI_WM_IMAP_VAL *params, const char *name,
                       CTUI_BUF *out) {
  if (!params || params->kind != CTUI_WM_IMAP_LIST) {
    return 0;
  }

  char key[96];
  CTUI_BUF raw = {0};
  const char *value;

  if ((value = pair(params, name)) != NULL) {
    /* plain; Outlook's are sometimes RFC 2047 words anyway */
    ctui_wm_mail_header_text(value, strlen(value), out);
    return 1;
  }

  snprintf(key, sizeof key, "%s*", name);
  if ((value = pair(params, key)) != NULL) {
    ctui_wm_mail_ext_value(value, strlen(value), &raw);
    ctui_wm_mail_header_text(raw.s ? raw.s : "", raw.len, out);
    free(raw.s);

    return 1;
  }

  /* pieces: name*0*=utf-8''a%C3, name*1*=%BC, name*2=plain */
  char charset[64] = "";
  int any = 0;

  for (int i = 0; i < 100; i++) {
    int enc = 1;
    snprintf(key, sizeof key, "%s*%d*", name, i);
    value = pair(params, key);

    if (!value) {
      enc = 0;
      snprintf(key, sizeof key, "%s*%d", name, i);
      value = pair(params, key);
    }

    if (!value) {
      break;
    }

    any = 1;
    size_t text_len = strlen(value);

    if (enc && i == 0) {
      const char *found = strchr(value, '\'');
      const char *at = found ? strchr(found + 1, '\'') : NULL;

      if (at) {
        size_t comment_len = (size_t)(found - value);
        snprintf(charset, sizeof charset, "%.*s",
                 (int)(comment_len < sizeof charset ? comment_len
                                                    : sizeof charset - 1),
                 value);
        text_len -= (size_t)(at + 1 - value);
        value = at + 1;
      }
    }

    if (enc) {
      percent_into(value, text_len, &raw);
    }

    else {
      ctui_buf_add(&raw, value, text_len);
    }
  }

  if (!any) {
    return 0;
  }

  CTUI_BUF utf = {0};
  ctui_wm_charset_utf8(charset[0] ? charset : NULL, raw.s ? raw.s : "", raw.len,
                       &utf);
  ctui_wm_mail_header_text(utf.s ? utf.s : "", utf.len, out);
  free(utf.s);
  free(raw.s);

  return 1;
}

typedef struct {
  CTUI_WM_MAIL_PARTS *ps;
  int cap, oom;
} W;

static int add(W *wid) {
  CTUI_WM_MAIL_PARTS *parts = wid->ps;
  if (parts->n == wid->cap) {
    int cap = wid->cap ? wid->cap * 2 : 8;
    CTUI_WM_MAIL_PART *part = realloc(parts->p, (size_t)cap * sizeof *part);

    if (!part) {
      wid->oom = 1;
      return -1;
    }

    parts->p = part;
    wid->cap = cap;
  }

  memset(&parts->p[parts->n], 0, sizeof parts->p[parts->n]);
  return parts->n++;
}

/* a disposition (("attachment" ("filename" "x")) or NIL) into `part` */
static void disposition(const CTUI_WM_IMAP_VAL *val, CTUI_WM_MAIL_PART *part) {
  if (!val || val->kind != CTUI_WM_IMAP_LIST || val->n < 1) {
    return;
  }

  const char *kind = ctui_wm_imap_str(&val->items[0]);
  part->attachment = kind && !strcasecmp(kind, "attachment");

  if (val->n >= 2) {
    CTUI_BUF buf = {0};
    if (ctui_wm_mail_param(&val->items[1], "filename", &buf) && buf.s &&
        buf.s[0]) {
      copy_utf8(part->name, sizeof part->name, buf.s);
    }

    free(buf.s);
  }
}

static void walk(W *wid, const CTUI_WM_IMAP_VAL *val, const char *section,
                 int depth, int parent) {
  if (wid->oom || val->kind != CTUI_WM_IMAP_LIST || val->n < 1 ||
      depth > DEPTH) {
    return;
  }

  int i = add(wid);
  if (i < 0) {
    return;
  }

  CTUI_WM_MAIL_PART *part = &wid->ps->p[i];
  snprintf(part->section, sizeof part->section, "%s", section);
  part->depth = depth;
  part->parent = parent;
  part->size = -1;

  if (val->items[0].kind == CTUI_WM_IMAP_LIST) {
    /* a multipart: its kids, then its subtype */
    snprintf(part->type, sizeof part->type, "multipart");
    int slot = 0;

    while (slot < val->n && val->items[slot].kind == CTUI_WM_IMAP_LIST) {
      slot++;
    }

    if (slot < val->n) {
      lower_into(&val->items[slot], part->subtype, sizeof part->subtype);
    }

    if (slot + 2 < val->n) {
      disposition(&val->items[slot + 2], part);
    }

    for (int c = 0; c < slot; c++) {
      char sub[sizeof part->section];
      int len = depth == 0 ? snprintf(sub, sizeof sub, "%d", c + 1)
                           : snprintf(sub, sizeof sub, "%s.%d", section, c + 1);

      if (len >= (int)sizeof sub) {
        return; /* can't be named */
      }

      walk(wid, &val->items[c], sub, depth + 1, i);
    }

    return;
  }

  lower_into(&val->items[0], part->type, sizeof part->type);
  if (val->n >= 2) {
    lower_into(&val->items[1], part->subtype, sizeof part->subtype);
  }

  const CTUI_WM_IMAP_VAL *params = val->n >= 3 ? &val->items[2] : NULL;
  CTUI_BUF buf = {0};

  if (ctui_wm_mail_param(params, "charset", &buf) && buf.s) {
    snprintf(part->charset, sizeof part->charset, "%s", buf.s);
  }

  buf.len = 0;
  if (ctui_wm_mail_param(params, "format", &buf) && buf.s &&
      !strcasecmp(buf.s, "flowed")) {
    part->flowed = 1;
  }

  buf.len = 0;
  if (ctui_wm_mail_param(params, "delsp", &buf) && buf.s &&
      !strcasecmp(buf.s, "yes")) {
    part->delsp = 1;
  }

  buf.len = 0;
  if (ctui_wm_mail_param(params, "name", &buf) && buf.s && buf.s[0]) {
    copy_utf8(part->name, sizeof part->name, buf.s);
  }

  free(buf.s);
  const char *id = val->n >= 4 ? ctui_wm_imap_str(&val->items[3]) : NULL;

  if (id) {
    /* <local@domain>: what's inside the brackets */
    while (*id == ' ' || *id == '<') {
      id++;
    }

    size_t text_len = strcspn(id, ">");
    text_len = text_len < sizeof part->cid ? text_len : sizeof part->cid - 1;
    memcpy(part->cid, id, text_len);
    part->cid[text_len] = '\0';
  }

  if (val->n >= 6) {
    lower_into(&val->items[5], part->encoding, sizeof part->encoding);
  }

  if (!part->encoding[0]) {
    snprintf(part->encoding, sizeof part->encoding, "7bit");
  }

  if (val->n >= 7) {
    part->size = ctui_wm_imap_num(&val->items[6]);
  }

  /* where the extension data starts: past text's lines, a message's
   * envelope, body and lines */
  int ext =
      !strcmp(part->type, "text") ? 8
      : !strcmp(part->type, "message") && (!strcmp(part->subtype, "rfc822") ||
                                           !strcmp(part->subtype, "global"))
          ? 10
          : 7;
  if (ext + 1 < val->n) {
    disposition(&val->items[ext + 1], part);
  }
}

static int kid(const CTUI_WM_MAIL_PARTS *parts, int parent_part, int from) {
  for (int j = from; j < parts->n; j++) {
    if (parts->p[j].parent == parent_part) {
      return j;
    }
  }

  return -1;
}

static int showable(const CTUI_WM_MAIL_PART *part) {
  return !strcmp(part->type, "text") && !part->attachment &&
         (!strcmp(part->subtype, "plain") || !strcmp(part->subtype, "html"));
}

/* whether i shows as kind: html 1 = text/html, 0 = text/plain, -1 = any */
static int has(const CTUI_WM_MAIL_PARTS *parts, int i, int html) {
  const CTUI_WM_MAIL_PART *part = &parts->p[i];
  if (strcmp(part->type, "multipart") != 0) {
    return showable(part) &&
           (html < 0 || !strcmp(part->subtype, html ? "html" : "plain"));
  }

  for (int k = kid(parts, i, i + 1); k >= 0; k = kid(parts, i, k + 1)) {
    if (has(parts, k, html)) {
      return 1;
    }
  }

  return 0;
}

static void choose(CTUI_WM_MAIL_PARTS *parts, int i, int bit, int html) {
  CTUI_WM_MAIL_PART *part = &parts->p[i];
  if (strcmp(part->type, "multipart") != 0) {
    if (showable(part)) {
      part->show |= bit;
    }

    return;
  }

  if (!strcmp(part->subtype, "alternative")) {
    int best = -1;
    int any = -1;

    for (int kid_at = kid(parts, i, i + 1); kid_at >= 0;
         kid_at = kid(parts, i, kid_at + 1)) {
      if (has(parts, kid_at, html)) {
        best = kid_at;
      }

      if (has(parts, kid_at, -1)) {
        any = kid_at;
      }
    }

    if (best >= 0 || any >= 0) {
      choose(parts, best >= 0 ? best : any, bit, html);
    }

    return;
  }

  if (!strcmp(part->subtype, "related")) {
    int kid_at = kid(parts, i, i + 1);
    if (kid_at >= 0) {
      choose(parts, kid_at, bit, html);
    }

    return;
  }

  for (int kid_at = kid(parts, i, i + 1); kid_at >= 0;
       kid_at = kid(parts, i, kid_at + 1)) {
    choose(parts, kid_at, bit, html);
  }
}

int ctui_wm_mail_parts(const CTUI_WM_IMAP_VAL *structure,
                       CTUI_WM_MAIL_PARTS *out) {
  memset(out, 0, sizeof *out);
  if (!structure || structure->kind != CTUI_WM_IMAP_LIST || structure->n < 1) {
    return -1;
  }

  W wid = {.ps = out};
  walk(&wid, structure, "1", 0, -1);

  if (wid.oom || out->n == 0) {
    ctui_wm_mail_parts_free(out);
    return -1;
  }

  choose(out, 0, CTUI_WM_MAIL_SHOW_PLAIN, 0);
  choose(out, 0, CTUI_WM_MAIL_SHOW_HTML, 1);

  for (int i = 0; i < out->n; i++) {
    CTUI_WM_MAIL_PART *part = &out->p[i];
    if (!strcmp(part->type, "multipart") || part->show) {
      continue;
    }

    /* a related part's resources (after its first) aren't attachments */
    const CTUI_WM_MAIL_PART *up =
        part->parent >= 0 ? &out->p[part->parent] : NULL;
    if (up && !strcmp(up->subtype, "related") &&
        kid(out, part->parent, part->parent + 1) != i && !part->attachment) {
      continue;
    }

    part->listed = 1;
  }

  return 0;
}

void ctui_wm_mail_parts_free(CTUI_WM_MAIL_PARTS *parts) {
  free(parts->p);
  memset(parts, 0, sizeof *parts);
}
