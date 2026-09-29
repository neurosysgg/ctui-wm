#include "msg.h"

#include "mime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned ctui_wm_mail_flags(const CTUI_WM_IMAP_VAL *list) {
  static const struct {
    const char *name;
    unsigned bit;
  } F[] = {{"\\Seen", CTUI_WM_MAIL_SEEN},
           {"\\Answered", CTUI_WM_MAIL_ANSWERED},
           {"\\Flagged", CTUI_WM_MAIL_FLAGGED},
           {"\\Deleted", CTUI_WM_MAIL_DELETED},
           {"\\Draft", CTUI_WM_MAIL_DRAFT},
           {"$Forwarded", CTUI_WM_MAIL_FORWARDED}};
  unsigned f = 0;
  for (int i = 0; list && list->kind == CTUI_WM_IMAP_LIST && i < list->n; i++) {
    for (size_t k = 0; k < sizeof F / sizeof *F; k++) {
      if (ctui_wm_imap_is(&list->items[i], F[k].name)) {
        f |= F[k].bit;
      }
    }
  }
  return f;
}

/* s's text as header text (decoded, cleaned) into out, cut at a
 * character's start */
static void text_into(const char *s, char *out, size_t cap) {
  CTUI_WM_BUF b = {0};
  if (s) {
    ctui_wm_mail_header_text(s, strlen(s), &b);
  }
  size_t len = b.len < cap - 1 ? b.len : cap - 1;
  while (len > 0 && len < b.len && ((unsigned char)b.s[len] & 0xC0) == 0x80) {
    len--;
  }
  if (len) {
    memcpy(out, b.s, len);
  }
  out[len] = '\0';
  free(b.s);
}

int ctui_wm_mail_addresses(const CTUI_WM_IMAP_VAL *list, int names_only,
                           CTUI_WM_BUF *out) {
  int count = 0;
  for (int i = 0; list && list->kind == CTUI_WM_IMAP_LIST && i < list->n; i++) {
    const CTUI_WM_IMAP_VAL *a = &list->items[i];
    if (a->kind != CTUI_WM_IMAP_LIST || a->n < 4) {
      continue;
    }
    const char *mb = ctui_wm_imap_str(&a->items[2]);
    const char *host = ctui_wm_imap_str(&a->items[3]);
    if (a->items[3].kind == CTUI_WM_IMAP_NIL) {
      continue; /* a group's start or end */
    }
    const char *name = ctui_wm_imap_str(&a->items[0]);
    CTUI_WM_BUF nm = {0};
    if (name && name[0]) {
      ctui_wm_mail_header_text(name, strlen(name), &nm);
    }
    CTUI_WM_BUF addr = {0};
    ctui_wm_buf_printf(&addr, "%s%s%s", mb ? mb : "",
                       host && host[0] ? "@" : "", host ? host : "");
    CTUI_WM_BUF clean = {0};
    ctui_wm_mail_header_text(addr.s ? addr.s : "", addr.len, &clean);
    free(addr.s);
    if (count++) {
      ctui_wm_buf_add(out, ", ", 2);
    }
    if (nm.len && names_only) {
      ctui_wm_buf_add(out, nm.s, nm.len);
    } else if (nm.len) {
      ctui_wm_buf_printf(out, "%s <%s>", nm.s, clean.s ? clean.s : "");
    } else if (clean.s) {
      ctui_wm_buf_add(out, clean.s, clean.len);
    }
    free(nm.s);
    free(clean.s);
  }
  ctui_wm_buf_add(out, "", 0);
  return count;
}

/* the first address of list (names only) into out, "+N" for the rest */
static void first_into(const CTUI_WM_IMAP_VAL *list, char *out, size_t cap) {
  CTUI_WM_IMAP_VAL one = {0};
  int n = 0;
  if (list && list->kind == CTUI_WM_IMAP_LIST) {
    for (int i = 0; i < list->n; i++) {
      const CTUI_WM_IMAP_VAL *a = &list->items[i];
      if (a->kind == CTUI_WM_IMAP_LIST && a->n >= 4 &&
          a->items[3].kind != CTUI_WM_IMAP_NIL) {
        if (!n) {
          one = (CTUI_WM_IMAP_VAL){.kind = CTUI_WM_IMAP_LIST,
                                   .items = (CTUI_WM_IMAP_VAL *)a,
                                   .n = 1};
        }
        n++;
      }
    }
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_mail_addresses(&one, 1, &b);
  if (n > 1) {
    ctui_wm_buf_printf(&b, " +%d", n - 1);
  }
  /* cut at a character's start */
  size_t len = b.len < cap - 1 ? b.len : cap - 1;
  while (len > 0 && len < b.len && ((unsigned char)b.s[len] & 0xC0) == 0x80) {
    len--;
  }
  if (len) {
    memcpy(out, b.s, len);
  }
  out[len] = '\0';
  free(b.s);
}

int ctui_wm_mail_summary(long long seq, const CTUI_WM_IMAP_VAL *fetch,
                         CTUI_WM_MAIL_SUMMARY *s) {
  long long uid = ctui_wm_imap_num(ctui_wm_imap_item(fetch, "UID"));
  const CTUI_WM_IMAP_VAL *env = ctui_wm_imap_item(fetch, "ENVELOPE");
  if (seq <= 0 || seq > 0xFFFFFFFFll || uid <= 0 || uid > 0xFFFFFFFFll ||
      !env || env->kind != CTUI_WM_IMAP_LIST || env->n < 6) {
    return 0;
  }
  memset(s, 0, sizeof *s);
  s->seq = (unsigned)seq;
  s->uid = (unsigned)uid;
  s->flags = ctui_wm_mail_flags(ctui_wm_imap_item(fetch, "FLAGS"));
  s->date = ctui_wm_mail_date(ctui_wm_imap_str(&env->items[0]));
  if (s->date < 0) {
    s->date = ctui_wm_mail_date(
        ctui_wm_imap_str(ctui_wm_imap_item(fetch, "INTERNALDATE")));
  }
  s->size = ctui_wm_imap_num(ctui_wm_imap_item(fetch, "RFC822.SIZE"));
  text_into(ctui_wm_imap_str(&env->items[1]), s->subject, sizeof s->subject);
  first_into(&env->items[2], s->from, sizeof s->from);
  first_into(&env->items[5], s->to, sizeof s->to);
  return 1;
}

static char *addresses(const CTUI_WM_IMAP_VAL *env, int i) {
  CTUI_WM_BUF b = {0};
  ctui_wm_mail_addresses(i < env->n ? &env->items[i] : NULL, 0, &b);
  return b.s;
}

int ctui_wm_mail_head(const CTUI_WM_IMAP_VAL *fetch, CTUI_WM_MAIL_HEAD *h) {
  memset(h, 0, sizeof *h);
  long long uid = ctui_wm_imap_num(ctui_wm_imap_item(fetch, "UID"));
  const CTUI_WM_IMAP_VAL *env = ctui_wm_imap_item(fetch, "ENVELOPE");
  const CTUI_WM_IMAP_VAL *bs = ctui_wm_imap_item(fetch, "BODYSTRUCTURE");
  if (uid <= 0 || uid > 0xFFFFFFFFll || !env ||
      env->kind != CTUI_WM_IMAP_LIST || env->n < 10 ||
      ctui_wm_mail_parts(bs, &h->parts) != 0) {
    return -1;
  }
  h->uid = (unsigned)uid;
  h->date = ctui_wm_mail_date(ctui_wm_imap_str(&env->items[0]));
  if (h->date < 0) {
    h->date = ctui_wm_mail_date(
        ctui_wm_imap_str(ctui_wm_imap_item(fetch, "INTERNALDATE")));
  }
  CTUI_WM_BUF subj = {0};
  const char *s = ctui_wm_imap_str(&env->items[1]);
  ctui_wm_mail_header_text(s ? s : "", s ? strlen(s) : 0, &subj);
  ctui_wm_buf_add(&subj, "", 0);
  h->subject = subj.s;
  h->from = addresses(env, 2);
  h->reply_to = addresses(env, 4);
  h->to = addresses(env, 5);
  h->cc = addresses(env, 6);
  const char *id = ctui_wm_imap_str(&env->items[9]);
  CTUI_WM_BUF mid = {0};
  ctui_wm_mail_header_text(id ? id : "", id ? strlen(id) : 0, &mid);
  ctui_wm_buf_add(&mid, "", 0);
  h->message_id = mid.s;
  if (!h->subject || !h->from || !h->reply_to || !h->to || !h->cc ||
      !h->message_id) {
    ctui_wm_mail_head_free(h);
    return -1;
  }
  /* Reply-To is the sender's own unless it says otherwise */
  if (!strcmp(h->reply_to, h->from)) {
    h->reply_to[0] = '\0';
  }
  return 0;
}

void ctui_wm_mail_head_free(CTUI_WM_MAIL_HEAD *h) {
  free(h->from);
  free(h->to);
  free(h->cc);
  free(h->reply_to);
  free(h->subject);
  free(h->message_id);
  ctui_wm_mail_parts_free(&h->parts);
  memset(h, 0, sizeof *h);
}

void ctui_wm_mail_size(long long size, char *out, size_t cap) {
  if (size < 0) {
    snprintf(out, cap, "?");
  } else if (size < 1000) {
    snprintf(out, cap, "%lld B", size);
  } else if (size < 1000 * 1000) {
    snprintf(out, cap, "%lld kB", (size + 500) / 1000);
  } else if (size < 10ll * 1000 * 1000) {
    snprintf(out, cap, "%.1f MB", (double)size / 1e6);
  } else {
    snprintf(out, cap, "%lld MB", (size + 500000) / 1000000);
  }
}
