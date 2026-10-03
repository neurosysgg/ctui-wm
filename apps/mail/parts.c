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

static void lower_into(const CTUI_WM_IMAP_VAL *v, char *out, size_t cap) {
  const char *s = ctui_wm_imap_str(v);
  size_t i = 0;
  for (; s && s[i] && i + 1 < cap; i++) {
    out[i] = (char)tolower((unsigned char)s[i]);
  }
  out[i] = '\0';
}

/* s into out, cut at a character's start */
static void copy_utf8(char *out, size_t cap, const char *s) {
  size_t n = strlen(s);
  if (n >= cap) {
    n = cap - 1;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) {
      n--;
    }
  }
  memcpy(out, s, n);
  out[n] = '\0';
}

static int hexv(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

static void percent_into(const char *s, size_t n, CTUI_WM_BUF *out) {
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    int h, l;
    if (c == '%' && i + 2 < n && (h = hexv(s[i + 1])) >= 0 &&
        (l = hexv(s[i + 2])) >= 0) {
      c = (char)(h << 4 | l);
      i += 2;
    }
    ctui_wm_buf_add(out, &c, 1);
  }
}

/* the value of the pair called key (any case), NULL if none: parameter
 * names are strings, not atoms */
static const char *pair(const CTUI_WM_IMAP_VAL *params, const char *key) {
  for (int i = 0; i + 1 < params->n; i += 2) {
    const char *k = ctui_wm_imap_str(&params->items[i]);
    if (k && !strcasecmp(k, key)) {
      return ctui_wm_imap_str(&params->items[i + 1]);
    }
  }
  return NULL;
}

int ctui_wm_mail_param(const CTUI_WM_IMAP_VAL *params, const char *name,
                       CTUI_WM_BUF *out) {
  if (!params || params->kind != CTUI_WM_IMAP_LIST) {
    return 0;
  }
  char key[96];
  CTUI_WM_BUF raw = {0};
  const char *v;
  if ((v = pair(params, name)) != NULL) {
    /* plain; Outlook's are sometimes RFC 2047 words anyway */
    ctui_wm_mail_header_text(v, strlen(v), out);
    return 1;
  }
  snprintf(key, sizeof key, "%s*", name);
  if ((v = pair(params, key)) != NULL) {
    ctui_wm_mail_ext_value(v, strlen(v), &raw);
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
    v = pair(params, key);
    if (!v) {
      enc = 0;
      snprintf(key, sizeof key, "%s*%d", name, i);
      v = pair(params, key);
    }
    if (!v) {
      break;
    }
    any = 1;
    size_t n = strlen(v);
    if (enc && i == 0) {
      const char *q1 = strchr(v, '\'');
      const char *q2 = q1 ? strchr(q1 + 1, '\'') : NULL;
      if (q2) {
        size_t cl = (size_t)(q1 - v);
        snprintf(charset, sizeof charset, "%.*s",
                 (int)(cl < sizeof charset ? cl : sizeof charset - 1), v);
        n -= (size_t)(q2 + 1 - v);
        v = q2 + 1;
      }
    }
    if (enc) {
      percent_into(v, n, &raw);
    } else {
      ctui_wm_buf_add(&raw, v, n);
    }
  }
  if (!any) {
    return 0;
  }
  CTUI_WM_BUF utf = {0};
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

static int add(W *w) {
  CTUI_WM_MAIL_PARTS *ps = w->ps;
  if (ps->n == w->cap) {
    int cap = w->cap ? w->cap * 2 : 8;
    CTUI_WM_MAIL_PART *g = realloc(ps->p, (size_t)cap * sizeof *g);
    if (!g) {
      w->oom = 1;
      return -1;
    }
    ps->p = g;
    w->cap = cap;
  }
  memset(&ps->p[ps->n], 0, sizeof ps->p[ps->n]);
  return ps->n++;
}

/* a disposition (("attachment" ("filename" "x")) or NIL) into p */
static void disposition(const CTUI_WM_IMAP_VAL *d, CTUI_WM_MAIL_PART *p) {
  if (!d || d->kind != CTUI_WM_IMAP_LIST || d->n < 1) {
    return;
  }
  const char *kind = ctui_wm_imap_str(&d->items[0]);
  p->attachment = kind && !strcasecmp(kind, "attachment");
  if (d->n >= 2) {
    CTUI_WM_BUF b = {0};
    if (ctui_wm_mail_param(&d->items[1], "filename", &b) && b.s && b.s[0]) {
      copy_utf8(p->name, sizeof p->name, b.s);
    }
    free(b.s);
  }
}

static void walk(W *w, const CTUI_WM_IMAP_VAL *v, const char *section,
                 int depth, int parent) {
  if (w->oom || v->kind != CTUI_WM_IMAP_LIST || v->n < 1 || depth > DEPTH) {
    return;
  }
  int i = add(w);
  if (i < 0) {
    return;
  }
  CTUI_WM_MAIL_PART *p = &w->ps->p[i];
  snprintf(p->section, sizeof p->section, "%s", section);
  p->depth = depth;
  p->parent = parent;
  p->size = -1;
  if (v->items[0].kind == CTUI_WM_IMAP_LIST) {
    /* a multipart: its kids, then its subtype */
    snprintf(p->type, sizeof p->type, "multipart");
    int k = 0;
    while (k < v->n && v->items[k].kind == CTUI_WM_IMAP_LIST) {
      k++;
    }
    if (k < v->n) {
      lower_into(&v->items[k], p->subtype, sizeof p->subtype);
    }
    if (k + 2 < v->n) {
      disposition(&v->items[k + 2], p);
    }
    for (int c = 0; c < k; c++) {
      char sub[sizeof p->section];
      int len = depth == 0 ? snprintf(sub, sizeof sub, "%d", c + 1)
                           : snprintf(sub, sizeof sub, "%s.%d", section, c + 1);
      if (len >= (int)sizeof sub) {
        return; /* can't be named */
      }
      walk(w, &v->items[c], sub, depth + 1, i);
    }
    return;
  }
  lower_into(&v->items[0], p->type, sizeof p->type);
  if (v->n >= 2) {
    lower_into(&v->items[1], p->subtype, sizeof p->subtype);
  }
  const CTUI_WM_IMAP_VAL *params = v->n >= 3 ? &v->items[2] : NULL;
  CTUI_WM_BUF b = {0};
  if (ctui_wm_mail_param(params, "charset", &b) && b.s) {
    snprintf(p->charset, sizeof p->charset, "%s", b.s);
  }
  b.len = 0;
  if (ctui_wm_mail_param(params, "format", &b) && b.s &&
      !strcasecmp(b.s, "flowed")) {
    p->flowed = 1;
  }
  b.len = 0;
  if (ctui_wm_mail_param(params, "delsp", &b) && b.s &&
      !strcasecmp(b.s, "yes")) {
    p->delsp = 1;
  }
  b.len = 0;
  if (ctui_wm_mail_param(params, "name", &b) && b.s && b.s[0]) {
    copy_utf8(p->name, sizeof p->name, b.s);
  }
  free(b.s);
  const char *id = v->n >= 4 ? ctui_wm_imap_str(&v->items[3]) : NULL;
  if (id) {
    /* <local@domain>: what's inside the brackets */
    while (*id == ' ' || *id == '<') {
      id++;
    }
    size_t n = strcspn(id, ">");
    n = n < sizeof p->cid ? n : sizeof p->cid - 1;
    memcpy(p->cid, id, n);
    p->cid[n] = '\0';
  }
  if (v->n >= 6) {
    lower_into(&v->items[5], p->encoding, sizeof p->encoding);
  }
  if (!p->encoding[0]) {
    snprintf(p->encoding, sizeof p->encoding, "7bit");
  }
  if (v->n >= 7) {
    p->size = ctui_wm_imap_num(&v->items[6]);
  }
  /* where the extension data starts: past text's lines, a message's
   * envelope, body and lines */
  int ext = !strcmp(p->type, "text") ? 8
            : !strcmp(p->type, "message") && (!strcmp(p->subtype, "rfc822") ||
                                              !strcmp(p->subtype, "global"))
                ? 10
                : 7;
  if (ext + 1 < v->n) {
    disposition(&v->items[ext + 1], p);
  }
}

static int kid(const CTUI_WM_MAIL_PARTS *ps, int of, int from) {
  for (int j = from; j < ps->n; j++) {
    if (ps->p[j].parent == of) {
      return j;
    }
  }
  return -1;
}

static int showable(const CTUI_WM_MAIL_PART *p) {
  return !strcmp(p->type, "text") && !p->attachment &&
         (!strcmp(p->subtype, "plain") || !strcmp(p->subtype, "html"));
}

/* whether i shows as kind: html 1 = text/html, 0 = text/plain, -1 = any */
static int has(const CTUI_WM_MAIL_PARTS *ps, int i, int html) {
  const CTUI_WM_MAIL_PART *p = &ps->p[i];
  if (strcmp(p->type, "multipart") != 0) {
    return showable(p) &&
           (html < 0 || !strcmp(p->subtype, html ? "html" : "plain"));
  }
  for (int k = kid(ps, i, i + 1); k >= 0; k = kid(ps, i, k + 1)) {
    if (has(ps, k, html)) {
      return 1;
    }
  }
  return 0;
}

static void choose(CTUI_WM_MAIL_PARTS *ps, int i, int bit, int html) {
  CTUI_WM_MAIL_PART *p = &ps->p[i];
  if (strcmp(p->type, "multipart") != 0) {
    if (showable(p)) {
      p->show |= bit;
    }
    return;
  }
  if (!strcmp(p->subtype, "alternative")) {
    int best = -1, any = -1;
    for (int k = kid(ps, i, i + 1); k >= 0; k = kid(ps, i, k + 1)) {
      if (has(ps, k, html)) {
        best = k;
      }
      if (has(ps, k, -1)) {
        any = k;
      }
    }
    if (best >= 0 || any >= 0) {
      choose(ps, best >= 0 ? best : any, bit, html);
    }
    return;
  }
  if (!strcmp(p->subtype, "related")) {
    int k = kid(ps, i, i + 1);
    if (k >= 0) {
      choose(ps, k, bit, html);
    }
    return;
  }
  for (int k = kid(ps, i, i + 1); k >= 0; k = kid(ps, i, k + 1)) {
    choose(ps, k, bit, html);
  }
}

int ctui_wm_mail_parts(const CTUI_WM_IMAP_VAL *bs, CTUI_WM_MAIL_PARTS *out) {
  memset(out, 0, sizeof *out);
  if (!bs || bs->kind != CTUI_WM_IMAP_LIST || bs->n < 1) {
    return -1;
  }
  W w = {.ps = out};
  walk(&w, bs, "1", 0, -1);
  if (w.oom || out->n == 0) {
    ctui_wm_mail_parts_free(out);
    return -1;
  }
  choose(out, 0, CTUI_WM_MAIL_SHOW_PLAIN, 0);
  choose(out, 0, CTUI_WM_MAIL_SHOW_HTML, 1);
  for (int i = 0; i < out->n; i++) {
    CTUI_WM_MAIL_PART *p = &out->p[i];
    if (!strcmp(p->type, "multipart") || p->show) {
      continue;
    }
    /* a related part's resources (after its first) aren't attachments */
    const CTUI_WM_MAIL_PART *up = p->parent >= 0 ? &out->p[p->parent] : NULL;
    if (up && !strcmp(up->subtype, "related") &&
        kid(out, p->parent, p->parent + 1) != i && !p->attachment) {
      continue;
    }
    p->listed = 1;
  }
  return 0;
}

void ctui_wm_mail_parts_free(CTUI_WM_MAIL_PARTS *ps) {
  free(ps->p);
  memset(ps, 0, sizeof *ps);
}
