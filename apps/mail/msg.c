#include "msg.h"

#include "mime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned ctui_wm_mail_flags(const CTUI_WM_IMAP_VAL *list) {
  static const struct {
    const char *name;
    unsigned bit;
  } FLAGS[] = {{"\\Seen", CTUI_WM_MAIL_SEEN},
               {"\\Answered", CTUI_WM_MAIL_ANSWERED},
               {"\\Flagged", CTUI_WM_MAIL_FLAGGED},
               {"\\Deleted", CTUI_WM_MAIL_DELETED},
               {"\\Draft", CTUI_WM_MAIL_DRAFT},
               {"$Forwarded", CTUI_WM_MAIL_FORWARDED}};
  unsigned flags = 0;

  for (int i = 0; list && list->kind == CTUI_WM_IMAP_LIST && i < list->n; i++) {
    for (size_t k = 0; k < sizeof FLAGS / sizeof *FLAGS; k++) {
      if (ctui_wm_imap_is(&list->items[i], FLAGS[k].name)) {
        flags |= FLAGS[k].bit;
      }
    }
  }

  return flags;
}

/* `text`'s text as header text (decoded, cleaned) into out, cut at a
 * character's start */
static void text_into(const char *text, char *out, size_t cap) {
  CTUI_BUF buf = {0};
  if (text) {
    ctui_wm_mail_header_text(text, strlen(text), &buf);
  }

  size_t len = buf.len < cap - 1 ? buf.len : cap - 1;
  while (len > 0 && len < buf.len &&
         ((unsigned char)buf.s[len] & 0xC0) == 0x80) {
    len--;
  }

  if (len) {
    memcpy(out, buf.s, len);
  }

  out[len] = '\0';
  free(buf.s);
}

int ctui_wm_mail_addresses(const CTUI_WM_IMAP_VAL *list, int names_only,
                           CTUI_BUF *out) {
  int count = 0;
  for (int i = 0; list && list->kind == CTUI_WM_IMAP_LIST && i < list->n; i++) {
    const CTUI_WM_IMAP_VAL *item = &list->items[i];
    if (item->kind != CTUI_WM_IMAP_LIST || item->n < 4) {
      continue;
    }

    const char *mb = ctui_wm_imap_str(&item->items[2]);
    const char *host = ctui_wm_imap_str(&item->items[3]);

    if (item->items[3].kind == CTUI_WM_IMAP_NIL) {
      continue; /* a group's start or end */
    }

    const char *name = ctui_wm_imap_str(&item->items[0]);
    CTUI_BUF name_buf = {0};

    if (name && name[0]) {
      ctui_wm_mail_header_text(name, strlen(name), &name_buf);
    }

    CTUI_BUF addr = {0};
    ctui_buf_printf(&addr, "%s%s%s", mb ? mb : "", host && host[0] ? "@" : "",
                    host ? host : "");
    CTUI_BUF clean = {0};

    ctui_wm_mail_header_text(addr.s ? addr.s : "", addr.len, &clean);
    free(addr.s);

    if (count++) {
      ctui_buf_add(out, ", ", 2);
    }

    if (name_buf.len && names_only) {
      ctui_buf_add(out, name_buf.s, name_buf.len);
    }

    else if (name_buf.len) {
      ctui_buf_printf(out, "%s <%s>", name_buf.s, clean.s ? clean.s : "");
    }

    else if (clean.s) {
      ctui_buf_add(out, clean.s, clean.len);
    }

    free(name_buf.s);
    free(clean.s);
  }

  ctui_buf_add(out, "", 0);
  return count;
}

/* the first address of list (names only) into out, "+N" for the rest */
static void first_into(const CTUI_WM_IMAP_VAL *list, char *out, size_t cap) {
  CTUI_WM_IMAP_VAL one = {0};
  int count = 0;

  if (list && list->kind == CTUI_WM_IMAP_LIST) {
    for (int i = 0; i < list->n; i++) {
      const CTUI_WM_IMAP_VAL *item = &list->items[i];
      if (item->kind == CTUI_WM_IMAP_LIST && item->n >= 4 &&
          item->items[3].kind != CTUI_WM_IMAP_NIL) {
        if (!count) {
          one = (CTUI_WM_IMAP_VAL){.kind = CTUI_WM_IMAP_LIST,
                                   .items = (CTUI_WM_IMAP_VAL *)item,
                                   .n = 1};
        }

        count++;
      }
    }
  }

  CTUI_BUF buf = {0};
  ctui_wm_mail_addresses(&one, 1, &buf);

  if (count > 1) {
    ctui_buf_printf(&buf, " +%d", count - 1);
  }

  /* cut at a character's start */
  size_t len = buf.len < cap - 1 ? buf.len : cap - 1;
  while (len > 0 && len < buf.len &&
         ((unsigned char)buf.s[len] & 0xC0) == 0x80) {
    len--;
  }

  if (len) {
    memcpy(out, buf.s, len);
  }

  out[len] = '\0';
  free(buf.s);
}

int ctui_wm_mail_summary(long long seq, const CTUI_WM_IMAP_VAL *fetch,
                         CTUI_WM_MAIL_SUMMARY *summary) {
  long long uid = ctui_wm_imap_num(ctui_wm_imap_item(fetch, "UID"));
  const CTUI_WM_IMAP_VAL *env = ctui_wm_imap_item(fetch, "ENVELOPE");

  if (seq <= 0 || seq > 0xFFFFFFFFll || uid <= 0 || uid > 0xFFFFFFFFll ||
      !env || env->kind != CTUI_WM_IMAP_LIST || env->n < 6) {
    return 0;
  }

  memset(summary, 0, sizeof *summary);
  summary->seq = (unsigned)seq;
  summary->uid = (unsigned)uid;
  summary->flags = ctui_wm_mail_flags(ctui_wm_imap_item(fetch, "FLAGS"));
  summary->date = ctui_wm_mail_date(ctui_wm_imap_str(&env->items[0]));

  if (summary->date < 0) {
    summary->date = ctui_wm_mail_date(
        ctui_wm_imap_str(ctui_wm_imap_item(fetch, "INTERNALDATE")));
  }

  summary->size = ctui_wm_imap_num(ctui_wm_imap_item(fetch, "RFC822.SIZE"));
  text_into(ctui_wm_imap_str(&env->items[1]), summary->subject,
            sizeof summary->subject);
  first_into(&env->items[2], summary->from, sizeof summary->from);
  first_into(&env->items[5], summary->to, sizeof summary->to);

  return 1;
}

static char *addresses(const CTUI_WM_IMAP_VAL *env, int i) {
  CTUI_BUF buf = {0};
  ctui_wm_mail_addresses(i < env->n ? &env->items[i] : NULL, 0, &buf);
  return buf.s;
}

int ctui_wm_mail_head(const CTUI_WM_IMAP_VAL *fetch, CTUI_WM_MAIL_HEAD *h) {
  memset(h, 0, sizeof *h);
  long long uid = ctui_wm_imap_num(ctui_wm_imap_item(fetch, "UID"));
  const CTUI_WM_IMAP_VAL *env = ctui_wm_imap_item(fetch, "ENVELOPE");
  const CTUI_WM_IMAP_VAL *structure = ctui_wm_imap_item(fetch, "BODYSTRUCTURE");

  if (uid <= 0 || uid > 0xFFFFFFFFll || !env ||
      env->kind != CTUI_WM_IMAP_LIST || env->n < 10 ||
      ctui_wm_mail_parts(structure, &h->parts) != 0) {
    return -1;
  }

  h->uid = (unsigned)uid;
  h->date = ctui_wm_mail_date(ctui_wm_imap_str(&env->items[0]));

  if (h->date < 0) {
    h->date = ctui_wm_mail_date(
        ctui_wm_imap_str(ctui_wm_imap_item(fetch, "INTERNALDATE")));
  }

  CTUI_BUF subj = {0};
  const char *text = ctui_wm_imap_str(&env->items[1]);

  ctui_wm_mail_header_text(text ? text : "", text ? strlen(text) : 0, &subj);
  ctui_buf_add(&subj, "", 0);
  h->subject = subj.s;
  h->from = addresses(env, 2);
  h->reply_to = addresses(env, 4);
  h->to = addresses(env, 5);
  h->cc = addresses(env, 6);
  const char *id = ctui_wm_imap_str(&env->items[9]);
  CTUI_BUF mid = {0};

  ctui_wm_mail_header_text(id ? id : "", id ? strlen(id) : 0, &mid);
  ctui_buf_add(&mid, "", 0);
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
  }

  else if (size < 1000) {
    snprintf(out, cap, "%lld B", size);
  }

  else if (size < 1000 * 1000) {
    snprintf(out, cap, "%lld kB", (size + 500) / 1000);
  }

  else if (size < 10ll * 1000 * 1000) {
    snprintf(out, cap, "%.1f MB", (double)size / 1e6);
  }

  else {
    snprintf(out, cap, "%lld MB", (size + 500000) / 1000000);
  }
}
