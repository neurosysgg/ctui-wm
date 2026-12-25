/* ctui-mail's parsers of outside input: Thunderbird's prefs.js (and the
 * accounts read from it, each server's OAuth2 provider), its logins.json,
 * an IMAP server's responses (and the literal count a line ends with), a
 * token endpoint's reply, base64, a header's text (encoded words); the
 * reader's: a FETCH's list line, headers and BODYSTRUCTURE and a LIST
 * reply, a body part's text (transfer encoding, format=flowed), dates and
 * folder names; the header cache's files and IMAP sequence sets. First
 * byte: 0 = prefs.js, 1 = logins.json (and each login matched to a page
 * at its own origin and action, plugins/moz/pass.h), 2 = an IMAP response, 3 =
 * a token reply, 5 = header text, 6 = a FETCH or LIST reply, 7 = a part's text
 * (next byte: its encoding, flowed, delsp), 8 = a date and a folder name,
 * 9 = a header cache file (a mailbox's, else its folders) and a set,
 * 10 = an SMTP server's reply lines (and EHLO's capabilities), 11 = what
 * compose takes as typed: an address list, then a whole mail built from
 * NUL-separated To, Cc, subject, body (and replies quoted from it),
 * 12 = the search line (query.c: what's typed as SEARCH criteria),
 * 13 = Thunderbird's omni.ja (a zip: its providers' module read out) and
 * that module's text (the OAuth2 client ids, oauth.h),
 * anything else = base64. */
#include "fuzz.h"

#include "logins.h"
#include "mail/accounts.h"
#include "mail/b64.h"
#include "mail/compose.h"
#include "mail/folders.h"
#include "mail/hcache.h"
#include "mail/imap.h"
#include "mail/mime.h"
#include "mail/msg.h"
#include "mail/oauth.h"
#include "mail/omnija.h"
#include "mail/parts.h"
#include "mail/prefs.h"
#include "mail/query.h"
#include "mail/smtp.h"
#include "pass.h"

static void prefs(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  CTUI_WM_PREFS parsed_prefs;

  if (ctui_wm_prefs_parse(text, &parsed_prefs) == 0) {
    for (int i = 0; i < parsed_prefs.n; i++) {
      FUZZ_CHECK(parsed_prefs.v[i].name && parsed_prefs.v[i].value,
                 "a pref without name or value");
      FUZZ_CHECK(ctui_wm_prefs_get(&parsed_prefs, parsed_prefs.v[i].name),
                 "a parsed name not found");
    }

    CTUI_WM_MAIL_ACCOUNT *account;
    int count;

    if (ctui_wm_mail_accounts(&parsed_prefs, &account, &count) == 0) {
      for (int i = 0; i < count; i++) {
        FUZZ_CHECK(account[i].id[0] && account[i].name[0] &&
                       account[i].in.host[0],
                   "an account without id, name or host");
        FUZZ_CHECK(strcmp(account[i].in.type, "none") != 0,
                   "Local Folders listed");
        const CTUI_WM_MAIL_OAUTH *oauth =
            ctui_wm_mail_oauth_for(account[i].in.host);

        if (oauth) {
          ctui_wm_mail_oauth_scope(oauth, account[i].in.type);
        }
      }

      free(account);
    }

    ctui_wm_prefs_free(&parsed_prefs);
  }

  free(text);
}

static void logins(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  CTUI_WM_MOZ_LOGIN *login;
  int count;
  char err[256];

  if (ctui_wm_moz_logins_parse(text, &login, &count, err, sizeof err) == 0) {
    for (int i = 0; i < count; i++) {
      FUZZ_CHECK(login[i].origin && login[i].realm && login[i].enc_user &&
                     login[i].enc_pass,
                 "a login with a field missing");
      ctui_wm_moz_realm_has(login[i].realm, "https://mail.google.com/");
      FUZZ_CHECK(login[i].user_field && login[i].pass_field && login[i].guid,
                 "a login's form fields missing");
      int how =
          ctui_wm_moz_pass_match(&login[i], login[i].origin, login[i].action);

      FUZZ_CHECK(how >= 0 && how <= 2, "a fit out of range");
      ctui_wm_moz_pass_match(&login[i], "https://a.test", login[i].guid);
    }

    ctui_wm_moz_logins_free(login, count);
  }

  else {
    FUZZ_CHECK(err[0], "refused without why");
  }

  free(text);
}

static void walk(const CTUI_WM_IMAP_VAL *val, int depth) {
  FUZZ_CHECK(depth <= 34, "nested %d deep", depth);
  if (val->kind == CTUI_WM_IMAP_LIST) {
    for (int i = 0; i < val->n; i++) {
      walk(&val->items[i], depth + 1);
    }

    ctui_wm_imap_item(val, "UID");
  }

  else if (val->kind != CTUI_WM_IMAP_NIL) {
    FUZZ_CHECK(val->s && val->s[val->len] == '\0', "a text not NUL-terminated");
    ctui_wm_imap_num(val);
  }
}

static void imap(const uint8_t *data, size_t size) {
  /* its own allocation, so reading past it is caught */
  char *buf = malloc(size ? size : 1);
  memcpy(buf, data, size);
  CTUI_WM_IMAP_RESP resp;
  char err[128];

  if (ctui_wm_imap_parse(buf, size, &resp, err, sizeof err) == 0) {
    FUZZ_CHECK(resp.tag[0] && resp.text, "a response without tag or text");
    walk(&resp.code, 0);
    walk(&resp.data, 0);
    ctui_wm_imap_free(&resp);
  }

  else {
    FUZZ_CHECK(err[0], "refused without why");
  }

  ctui_wm_imap_literal(buf, size);
  free(buf);
  char *text = fuzz_str(data, size);
  CTUI_BUF out_buf = {0};

  if (ctui_wm_imap_quote(&out_buf, text) == 0) {
    FUZZ_CHECK(out_buf.s && !strpbrk(out_buf.s, "\r\n"),
               "a quoted string with a break");
  }

  free(out_buf.s);
  free(text);
}

static void token(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  char *access;
  char err[256];
  int exp;
  int rot;

  if (ctui_wm_mail_oauth_reply(200, text, "R", &access, &exp, &rot, err,
                               sizeof err) == 0) {
    FUZZ_CHECK(access && access[0], "a token that's empty");
    free(access);
  }

  else {
    FUZZ_CHECK(err[0] && !access, "refused without why, or with a token");
  }

  free(text);
}

static void omni(const uint8_t *data, size_t size) {
  size_t got;
  char *title = ctui_wm_mail_zip_member(
      data, size, "modules/OAuth2Providers.sys.mjs", 1 << 20, &got);
  FUZZ_CHECK(!title || (got <= 1 << 20 && title[got] == '\0'),
             "member: bounded, ended");
  char *text = title ? title : fuzz_str(data, size);
  ctui_wm_mail_oauth_clients(text);
  const CTUI_WM_MAIL_OAUTH *oauth = ctui_wm_mail_oauth_for("imap.gmail.com");

  FUZZ_CHECK(strlen(oauth->client_id) < sizeof oauth->client_id &&
                 strlen(oauth->client_secret) < sizeof oauth->client_secret,
             "ids within their arrays");
  free(text);
}

static void b64(const uint8_t *data, size_t size) {
  unsigned char *out = malloc(size * 3 / 4 + 1);
  size_t len = ctui_wm_mail_b64_decode((const char *)data, size, out);
  FUZZ_CHECK(len <= size * 3 / 4 + 1, "decoded more than fits");
  char *end = ctui_wm_mail_b64_encode(out, len);

  if (end) {
    unsigned char *back = malloc(strlen(end) + 1);
    size_t back_len = ctui_wm_mail_b64_decode(end, strlen(end), back);

    FUZZ_CHECK(back_len == len && !memcmp(back, out, len),
               "encode/decode lost bytes");
    free(back);
    free(end);
  }

  free(out);
}

static void header(const uint8_t *data, size_t size) {
  CTUI_BUF buf = {0};
  ctui_wm_mail_header_text((const char *)data, size, &buf);

  for (size_t i = 0; i < buf.len; i++) {
    unsigned char ch = (unsigned char)buf.s[i];
    FUZZ_CHECK(ch >= 0x20 && ch != 0x7F, "a control character left");
    FUZZ_CHECK(!(ch == 0xC2 && i + 1 < buf.len &&
                 (unsigned char)buf.s[i + 1] >= 0x80 &&
                 (unsigned char)buf.s[i + 1] <= 0x9F),
               "a C1 control left");
  }

  FUZZ_CHECK(fuzz_utf8_ok(buf.s ? buf.s : "", buf.len), "not UTF-8");
  free(buf.s);
}

static void part_checks(const CTUI_WM_MAIL_PARTS *parts) {
  for (int i = 0; i < parts->n; i++) {
    const CTUI_WM_MAIL_PART *part = &parts->p[i];
    FUZZ_CHECK(part->section[0], "a part without a section");
    FUZZ_CHECK(!part->show || !strcmp(part->type, "text"), "a %s part shown",
               part->type);
    FUZZ_CHECK(!(part->show && part->listed), "shown and listed");
    FUZZ_CHECK(part->parent < i, "a parent after its kid");
    FUZZ_CHECK(fuzz_utf8_ok(part->name, strlen(part->name)),
               "a name not UTF-8");
  }
}

/* every list in `val` tried as a body structure and a FETCH's items */
static void fetch_walk(const CTUI_WM_IMAP_VAL *val, int depth) {
  if (val->kind != CTUI_WM_IMAP_LIST || depth > 40) {
    return;
  }

  CTUI_WM_MAIL_PARTS mail_parts;
  if (ctui_wm_mail_parts(val, &mail_parts) == 0) {
    FUZZ_CHECK(mail_parts.n > 0, "parts without a part");
    part_checks(&mail_parts);
    ctui_wm_mail_parts_free(&mail_parts);
  }

  CTUI_WM_MAIL_SUMMARY summary;
  if (ctui_wm_mail_summary(1, val, &summary)) {
    FUZZ_CHECK(fuzz_utf8_ok(summary.from, strlen(summary.from)) &&
                   fuzz_utf8_ok(summary.to, strlen(summary.to)) &&
                   fuzz_utf8_ok(summary.subject, strlen(summary.subject)),
               "a list line not UTF-8");
  }

  CTUI_WM_MAIL_HEAD h;
  if (ctui_wm_mail_head(val, &h) == 0) {
    FUZZ_CHECK(h.from && h.to && h.cc && h.subject && h.reply_to,
               "a head missing a field");
    part_checks(&h.parts);
    ctui_wm_mail_head_free(&h);
  }

  for (int i = 0; i < val->n; i++) {
    fetch_walk(&val->items[i], depth + 1);
  }
}

static void fetch(const uint8_t *data, size_t size) {
  CTUI_WM_IMAP_RESP resp;
  char err[256];

  if (ctui_wm_imap_parse((const char *)data, size, &resp, err, sizeof err) !=
      0) {
    return;
  }

  fetch_walk(&resp.data, 0);
  CTUI_WM_MAIL_FOLDER folders[2];

  if (ctui_wm_mail_folder_from(&resp, &folders[0])) {
    FUZZ_CHECK(fuzz_utf8_ok(folders[0].label, strlen(folders[0].label)),
               "a folder's label not UTF-8");
    FUZZ_CHECK(folders[0].name[0], "a folder without a name");
    folders[1] = folders[0];
    ctui_wm_mail_folders_sort(folders, 2);
  }

  ctui_wm_imap_free(&resp);
}

static void body(const uint8_t *data, size_t size) {
  if (size < 1) {
    return;
  }

  static const char *const enc[] = {"7bit", "quoted-printable", "base64"};
  CTUI_BUF buf = {0};

  ctui_wm_mail_text(enc[data[0] % 3], (data[0] & 4) ? "iso-8859-2" : NULL,
                    data[0] & 8, data[0] & 16, (const char *)data + 1, size - 1,
                    &buf);
  FUZZ_CHECK(buf.s && strlen(buf.s) == buf.len, "a NUL in the text, or none");
  FUZZ_CHECK(fuzz_utf8_ok(buf.s, buf.len), "text not UTF-8");
  free(buf.s);
}

static void date_name(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  long long when = ctui_wm_mail_date(text);
  char date_text[32];
  ctui_wm_mail_date_short(when, 1790683200, date_text, sizeof date_text);
  CTUI_BUF buf = {0};

  ctui_wm_mail_mutf7(text, &buf);
  FUZZ_CHECK(buf.s != NULL, "no name");
  free(buf.s);
  buf = (CTUI_BUF){0};
  ctui_wm_mail_ext_value(text, strlen(text), &buf);
  FUZZ_CHECK(fuzz_utf8_ok(buf.s ? buf.s : "", buf.len), "an RFC 2231 value not "
                                                        "UTF-8");
  free(buf.s);
  free(text);
}

static void hcache(const uint8_t *data, size_t size) {
  const char *str = (const char *)data;
  CTUI_WM_MAIL_BOX box;

  if (ctui_wm_mail_hcache_box_parse(str, size, "INBOX", &box) == 0) {
    for (int i = 1; i < box.n; i++) {
      FUZZ_CHECK(box.uids[i] > box.uids[i - 1], "UIDs not ascending");
    }

    for (int i = 0; i < box.nsums; i++) {
      FUZZ_CHECK(box.sums[i].uid &&
                     (!i || box.sums[i].uid > box.sums[i - 1].uid),
                 "lines not by UID, once each");
      FUZZ_CHECK(
          fuzz_utf8_ok(box.sums[i].subject, strlen(box.sums[i].subject)) ||
              !fuzz_utf8_ok(str, size),
          "a subject cut mid-character");
    }

    /* written back, read back the same */
    CTUI_BUF out = {0};
    ctui_wm_mail_hcache_box_format("INBOX", &box, &out);
    CTUI_WM_MAIL_BOX mail_box;
    FUZZ_CHECK(out.s &&
                   ctui_wm_mail_hcache_box_parse(out.s, out.len, "INBOX",
                                                 &mail_box) == 0 &&
                   mail_box.n == box.n && mail_box.nsums == box.nsums &&
                   mail_box.validity == box.validity &&
                   mail_box.modseq == box.modseq,
               "a box not read back as written");
    ctui_wm_mail_box_free(&mail_box);
    free(out.s);
    ctui_wm_mail_box_free(&box);
  }

  CTUI_WM_MAIL_FOLDER *folder;
  int count;

  if (ctui_wm_mail_hcache_folders_parse(str, size, &folder, &count) == 0) {
    for (int i = 0; i < count; i++) {
      FUZZ_CHECK(folder[i].name[0] && !strpbrk(folder[i].name, "\t\n"),
                 "a folder without a name, or a tab in it");
    }

    free(folder);
  }

  char *text = fuzz_str(data, size);
  unsigned *number;

  if (ctui_wm_imap_set_parse(text, 1 << 16, &number, &count) == 0) {
    FUZZ_CHECK(count <= 1 << 16, "a set past its limit");
    for (int i = 1; i < count; i++) {
      FUZZ_CHECK(number[i] > number[i - 1], "a set not ascending");
    }

    CTUI_BUF second_buf = {0};
    ctui_wm_imap_set_of(&second_buf, number, count);
    unsigned *values;
    int value_count;
    FUZZ_CHECK(!count ||
                   (ctui_wm_imap_set_parse(second_buf.s, 1 << 16, &values,
                                           &value_count) == 0 &&
                    value_count == count &&
                    !memcmp(number, values, (size_t)count * sizeof *number)),
               "a set not read back as written");

    if (count) {
      free(values);
    }

    free(second_buf.s);
    free(number);
  }

  free(text);
}

static void smtp(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  CTUI_WM_SMTP_REPLY reply = {0};
  char err[128];

  for (char *line = text, *newline; line; line = newline) {
    newline = strchr(line, '\n');
    if (newline) {
      *newline++ = '\0';
    }

    if (ctui_wm_smtp_reply_line(&reply, line, err, sizeof err) != 0) {
      break;
    }
  }

  FUZZ_CHECK(strlen(reply.text) < sizeof reply.text, "a reply's text overran");
  CTUI_WM_SMTP_CAPS caps;
  ctui_wm_smtp_caps(&reply, &caps);
  FUZZ_CHECK(caps.size >= 0, "a negative SIZE");
  size_t len;
  char *data_text = ctui_wm_smtp_data((const char *)data, size, &len);

  FUZZ_CHECK(data_text && len >= 3 &&
                 !memcmp(data_text + len - 3, ".\r\n", 3) &&
                 (len == 3 || !memcmp(data_text + len - 5, "\r\n.\r\n", 5)),
             "DATA doesn't end in CRLF . CRLF");
  for (size_t i = 0; data_text && i + 4 < len; i++) {
    FUZZ_CHECK(memcmp(data_text + i, "\r\n.\r\n", 5) != 0 || i + 5 == len,
               "a lone dot inside DATA at %zu", i);
  }

  free(data_text);
  free(text);
}

static void query(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  CTUI_WM_QUERY mail_query;
  char err[256];

  /* a fixed "now": relative dates reproduce */
  if (ctui_wm_mail_query_parse(text, 1790762400, &mail_query, err,
                               sizeof err) == 0) {
    FUZZ_CHECK(mail_query.n > 0, "a query without criteria");
    for (int i = 0; i < mail_query.n; i++) {
      FUZZ_CHECK(mail_query.t[i].s && mail_query.t[i].s[0], "an empty token");
      if (mail_query.t[i].kind == CTUI_WM_QUERY_ATOM) {
        FUZZ_CHECK(!strpbrk(mail_query.t[i].s, " \r\n\"(){"),
                   "an atom that isn't one");
      }
    }

    CTUI_BUF buf = {0};
    ctui_wm_mail_query_text(&mail_query, &buf);
    FUZZ_CHECK(buf.s && buf.len, "no criteria written");
    free(buf.s);
    ctui_wm_mail_query_free(&mail_query);
  }

  free(text);
}

static void compose(const uint8_t *data, size_t size) {
  char *part[4];
  fuzz_split(data, size, part, 4);
  CTUI_WM_MAIL_ADDR *mail_addr;
  int count;
  char err[256];

  if (ctui_wm_mail_addrs(part[0], &mail_addr, &count, err, sizeof err) == 0) {
    CTUI_BUF buf = {0};
    for (int i = 0; i < count; i++) {
      FUZZ_CHECK(strchr(mail_addr[i].addr, '@') &&
                     !strpbrk(mail_addr[i].addr, " <>,\r\n"),
                 "a bad address taken: %s", mail_addr[i].addr);
      ctui_wm_mail_addr_format(&mail_addr[i], &buf);
    }

    free(buf.s);
    free(mail_addr);
  }

  CTUI_WM_MAIL_OUT out = {.from_name = "Fuzz Ö",
                          .from_addr = "me@example.test",
                          .to = part[0],
                          .cc = part[1],
                          .subject = part[2],
                          .body = part[3],
                          .in_reply_to = "<a@b>",
                          .references = part[1],
                          .date = 1790000000};
  CTUI_WM_MAIL_BUILT built;

  if (ctui_wm_mail_build(&out, &built, err, sizeof err) == 0) {
    FUZZ_CHECK(built.nrcpt > 0 && strstr(built.msg, "\r\n\r\n"),
               "a mail without recipients or a body");
    /* header lines stay short enough to send: 998 is SMTP's limit */
    size_t line = 0;

    for (size_t i = 0; i < built.len; i++) {
      line = built.msg[i] == '\n' ? 0 : line + (built.msg[i] != '\r');
      FUZZ_CHECK(line <= 998, "a line past 998 at %zu", i);
    }

    ctui_wm_mail_built_free(&built);
  }

  char subj[256];
  ctui_wm_mail_re_subject(part[2], part[1][0] & 1, subj, sizeof subj);
  char *quote = ctui_wm_mail_quote(part[3], part[2], 1790000000);

  free(quote);
  fuzz_free(part, 4);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size == 0) {
    return 0;
  }

  switch (data[0]) {
  case 0:
    prefs(data + 1, size - 1);
    break;
  case 1:
    logins(data + 1, size - 1);
    break;
  case 2:
    imap(data + 1, size - 1);
    break;
  case 3:
    token(data + 1, size - 1);
    break;
  case 5:
    header(data + 1, size - 1);
    break;
  case 6:
    fetch(data + 1, size - 1);
    break;
  case 7:
    body(data + 1, size - 1);
    break;
  case 8:
    date_name(data + 1, size - 1);
    break;
  case 9:
    hcache(data + 1, size - 1);
    break;
  case 10:
    smtp(data + 1, size - 1);
    break;
  case 11:
    compose(data + 1, size - 1);
    break;
  case 12:
    query(data + 1, size - 1);
    break;
  case 13:
    omni(data + 1, size - 1);
    break;
  default:
    b64(data + 1, size - 1);
    break;
  }

  return 0;
}
