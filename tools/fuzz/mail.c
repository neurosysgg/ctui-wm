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
  CTUI_WM_PREFS p;
  if (ctui_wm_prefs_parse(text, &p) == 0) {
    for (int i = 0; i < p.n; i++) {
      FUZZ_CHECK(p.v[i].name && p.v[i].value, "a pref without name or value");
      FUZZ_CHECK(ctui_wm_prefs_get(&p, p.v[i].name), "a parsed name not found");
    }
    CTUI_WM_MAIL_ACCOUNT *a;
    int n;
    if (ctui_wm_mail_accounts(&p, &a, &n) == 0) {
      for (int i = 0; i < n; i++) {
        FUZZ_CHECK(a[i].id[0] && a[i].name[0] && a[i].in.host[0],
                   "an account without id, name or host");
        FUZZ_CHECK(strcmp(a[i].in.type, "none") != 0, "Local Folders listed");
        const CTUI_WM_MAIL_OAUTH *o = ctui_wm_mail_oauth_for(a[i].in.host);
        if (o) {
          ctui_wm_mail_oauth_scope(o, a[i].in.type);
        }
      }
      free(a);
    }
    ctui_wm_prefs_free(&p);
  }
  free(text);
}

static void logins(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  CTUI_WM_MOZ_LOGIN *l;
  int n;
  char err[256];
  if (ctui_wm_moz_logins_parse(text, &l, &n, err, sizeof err) == 0) {
    for (int i = 0; i < n; i++) {
      FUZZ_CHECK(l[i].origin && l[i].realm && l[i].enc_user && l[i].enc_pass,
                 "a login with a field missing");
      ctui_wm_moz_realm_has(l[i].realm, "https://mail.google.com/");
      FUZZ_CHECK(l[i].user_field && l[i].pass_field && l[i].guid,
                 "a login's form fields missing");
      int how = ctui_wm_moz_pass_match(&l[i], l[i].origin, l[i].action);
      FUZZ_CHECK(how >= 0 && how <= 2, "a fit out of range");
      ctui_wm_moz_pass_match(&l[i], "https://a.test", l[i].guid);
    }
    ctui_wm_moz_logins_free(l, n);
  } else {
    FUZZ_CHECK(err[0], "refused without why");
  }
  free(text);
}

static void walk(const CTUI_WM_IMAP_VAL *v, int depth) {
  FUZZ_CHECK(depth <= 34, "nested %d deep", depth);
  if (v->kind == CTUI_WM_IMAP_LIST) {
    for (int i = 0; i < v->n; i++) {
      walk(&v->items[i], depth + 1);
    }
    ctui_wm_imap_item(v, "UID");
  } else if (v->kind != CTUI_WM_IMAP_NIL) {
    FUZZ_CHECK(v->s && v->s[v->len] == '\0', "a text not NUL-terminated");
    ctui_wm_imap_num(v);
  }
}

static void imap(const uint8_t *data, size_t size) {
  /* its own allocation, so reading past it is caught */
  char *buf = malloc(size ? size : 1);
  memcpy(buf, data, size);
  CTUI_WM_IMAP_RESP r;
  char err[128];
  if (ctui_wm_imap_parse(buf, size, &r, err, sizeof err) == 0) {
    FUZZ_CHECK(r.tag[0] && r.text, "a response without tag or text");
    walk(&r.code, 0);
    walk(&r.data, 0);
    ctui_wm_imap_free(&r);
  } else {
    FUZZ_CHECK(err[0], "refused without why");
  }
  ctui_wm_imap_literal(buf, size);
  free(buf);
  char *text = fuzz_str(data, size);
  CTUI_BUF b = {0};
  if (ctui_wm_imap_quote(&b, text) == 0) {
    FUZZ_CHECK(b.s && !strpbrk(b.s, "\r\n"), "a quoted string with a break");
  }
  free(b.s);
  free(text);
}

static void token(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  char *access, err[256];
  int exp, rot;
  if (ctui_wm_mail_oauth_reply(200, text, "R", &access, &exp, &rot, err,
                               sizeof err) == 0) {
    FUZZ_CHECK(access && access[0], "a token that's empty");
    free(access);
  } else {
    FUZZ_CHECK(err[0] && !access, "refused without why, or with a token");
  }
  free(text);
}

static void omni(const uint8_t *data, size_t size) {
  size_t got;
  char *t = ctui_wm_mail_zip_member(
      data, size, "modules/OAuth2Providers.sys.mjs", 1 << 20, &got);
  FUZZ_CHECK(!t || (got <= 1 << 20 && t[got] == '\0'),
             "member: bounded, ended");
  char *text = t ? t : fuzz_str(data, size);
  ctui_wm_mail_oauth_clients(text);
  const CTUI_WM_MAIL_OAUTH *o = ctui_wm_mail_oauth_for("imap.gmail.com");
  FUZZ_CHECK(strlen(o->client_id) < sizeof o->client_id &&
                 strlen(o->client_secret) < sizeof o->client_secret,
             "ids within their arrays");
  free(text);
}

static void b64(const uint8_t *data, size_t size) {
  unsigned char *out = malloc(size * 3 / 4 + 1);
  size_t n = ctui_wm_mail_b64_decode((const char *)data, size, out);
  FUZZ_CHECK(n <= size * 3 / 4 + 1, "decoded more than fits");
  char *e = ctui_wm_mail_b64_encode(out, n);
  if (e) {
    unsigned char *back = malloc(strlen(e) + 1);
    size_t m = ctui_wm_mail_b64_decode(e, strlen(e), back);
    FUZZ_CHECK(m == n && !memcmp(back, out, n), "encode/decode lost bytes");
    free(back);
    free(e);
  }
  free(out);
}

static void header(const uint8_t *data, size_t size) {
  CTUI_BUF b = {0};
  ctui_wm_mail_header_text((const char *)data, size, &b);
  for (size_t i = 0; i < b.len; i++) {
    unsigned char c = (unsigned char)b.s[i];
    FUZZ_CHECK(c >= 0x20 && c != 0x7F, "a control character left");
    FUZZ_CHECK(!(c == 0xC2 && i + 1 < b.len &&
                 (unsigned char)b.s[i + 1] >= 0x80 &&
                 (unsigned char)b.s[i + 1] <= 0x9F),
               "a C1 control left");
  }
  FUZZ_CHECK(fuzz_utf8_ok(b.s ? b.s : "", b.len), "not UTF-8");
  free(b.s);
}

static void part_checks(const CTUI_WM_MAIL_PARTS *ps) {
  for (int i = 0; i < ps->n; i++) {
    const CTUI_WM_MAIL_PART *p = &ps->p[i];
    FUZZ_CHECK(p->section[0], "a part without a section");
    FUZZ_CHECK(!p->show || !strcmp(p->type, "text"), "a %s part shown",
               p->type);
    FUZZ_CHECK(!(p->show && p->listed), "shown and listed");
    FUZZ_CHECK(p->parent < i, "a parent after its kid");
    FUZZ_CHECK(fuzz_utf8_ok(p->name, strlen(p->name)), "a name not UTF-8");
  }
}

/* every list in v tried as a body structure and a FETCH's items */
static void fetch_walk(const CTUI_WM_IMAP_VAL *v, int depth) {
  if (v->kind != CTUI_WM_IMAP_LIST || depth > 40) {
    return;
  }
  CTUI_WM_MAIL_PARTS ps;
  if (ctui_wm_mail_parts(v, &ps) == 0) {
    FUZZ_CHECK(ps.n > 0, "parts without a part");
    part_checks(&ps);
    ctui_wm_mail_parts_free(&ps);
  }
  CTUI_WM_MAIL_SUMMARY m;
  if (ctui_wm_mail_summary(1, v, &m)) {
    FUZZ_CHECK(fuzz_utf8_ok(m.from, strlen(m.from)) &&
                   fuzz_utf8_ok(m.to, strlen(m.to)) &&
                   fuzz_utf8_ok(m.subject, strlen(m.subject)),
               "a list line not UTF-8");
  }
  CTUI_WM_MAIL_HEAD h;
  if (ctui_wm_mail_head(v, &h) == 0) {
    FUZZ_CHECK(h.from && h.to && h.cc && h.subject && h.reply_to,
               "a head missing a field");
    part_checks(&h.parts);
    ctui_wm_mail_head_free(&h);
  }
  for (int i = 0; i < v->n; i++) {
    fetch_walk(&v->items[i], depth + 1);
  }
}

static void fetch(const uint8_t *data, size_t size) {
  CTUI_WM_IMAP_RESP r;
  char err[256];
  if (ctui_wm_imap_parse((const char *)data, size, &r, err, sizeof err) != 0) {
    return;
  }
  fetch_walk(&r.data, 0);
  CTUI_WM_MAIL_FOLDER f[2];
  if (ctui_wm_mail_folder_from(&r, &f[0])) {
    FUZZ_CHECK(fuzz_utf8_ok(f[0].label, strlen(f[0].label)),
               "a folder's label not UTF-8");
    FUZZ_CHECK(f[0].name[0], "a folder without a name");
    f[1] = f[0];
    ctui_wm_mail_folders_sort(f, 2);
  }
  ctui_wm_imap_free(&r);
}

static void body(const uint8_t *data, size_t size) {
  if (size < 1) {
    return;
  }
  static const char *const enc[] = {"7bit", "quoted-printable", "base64"};
  CTUI_BUF b = {0};
  ctui_wm_mail_text(enc[data[0] % 3], (data[0] & 4) ? "iso-8859-2" : NULL,
                    data[0] & 8, data[0] & 16, (const char *)data + 1, size - 1,
                    &b);
  FUZZ_CHECK(b.s && strlen(b.s) == b.len, "a NUL in the text, or none");
  FUZZ_CHECK(fuzz_utf8_ok(b.s, b.len), "text not UTF-8");
  free(b.s);
}

static void date_name(const uint8_t *data, size_t size) {
  char *s = fuzz_str(data, size);
  long long t = ctui_wm_mail_date(s);
  char d[32];
  ctui_wm_mail_date_short(t, 1790683200, d, sizeof d);
  CTUI_BUF b = {0};
  ctui_wm_mail_mutf7(s, &b);
  FUZZ_CHECK(b.s != NULL, "no name");
  free(b.s);
  b = (CTUI_BUF){0};
  ctui_wm_mail_ext_value(s, strlen(s), &b);
  FUZZ_CHECK(fuzz_utf8_ok(b.s ? b.s : "", b.len), "an RFC 2231 value not "
                                                  "UTF-8");
  free(b.s);
  free(s);
}

static void hcache(const uint8_t *data, size_t size) {
  const char *t = (const char *)data;
  CTUI_WM_MAIL_BOX b;
  if (ctui_wm_mail_hcache_box_parse(t, size, "INBOX", &b) == 0) {
    for (int i = 1; i < b.n; i++) {
      FUZZ_CHECK(b.uids[i] > b.uids[i - 1], "UIDs not ascending");
    }
    for (int i = 0; i < b.nsums; i++) {
      FUZZ_CHECK(b.sums[i].uid && (!i || b.sums[i].uid > b.sums[i - 1].uid),
                 "lines not by UID, once each");
      FUZZ_CHECK(fuzz_utf8_ok(b.sums[i].subject, strlen(b.sums[i].subject)) ||
                     !fuzz_utf8_ok(t, size),
                 "a subject cut mid-character");
    }
    /* written back, read back the same */
    CTUI_BUF out = {0};
    ctui_wm_mail_hcache_box_format("INBOX", &b, &out);
    CTUI_WM_MAIL_BOX r;
    FUZZ_CHECK(out.s &&
                   ctui_wm_mail_hcache_box_parse(out.s, out.len, "INBOX", &r) ==
                       0 &&
                   r.n == b.n && r.nsums == b.nsums &&
                   r.validity == b.validity && r.modseq == b.modseq,
               "a box not read back as written");
    ctui_wm_mail_box_free(&r);
    free(out.s);
    ctui_wm_mail_box_free(&b);
  }
  CTUI_WM_MAIL_FOLDER *f;
  int n;
  if (ctui_wm_mail_hcache_folders_parse(t, size, &f, &n) == 0) {
    for (int i = 0; i < n; i++) {
      FUZZ_CHECK(f[i].name[0] && !strpbrk(f[i].name, "\t\n"),
                 "a folder without a name, or a tab in it");
    }
    free(f);
  }
  char *s = fuzz_str(data, size);
  unsigned *u;
  if (ctui_wm_imap_set_parse(s, 1 << 16, &u, &n) == 0) {
    FUZZ_CHECK(n <= 1 << 16, "a set past its limit");
    for (int i = 1; i < n; i++) {
      FUZZ_CHECK(u[i] > u[i - 1], "a set not ascending");
    }
    CTUI_BUF b2 = {0};
    ctui_wm_imap_set_of(&b2, u, n);
    unsigned *v;
    int m;
    FUZZ_CHECK(!n || (ctui_wm_imap_set_parse(b2.s, 1 << 16, &v, &m) == 0 &&
                      m == n && !memcmp(u, v, (size_t)n * sizeof *u)),
               "a set not read back as written");
    if (n) {
      free(v);
    }
    free(b2.s);
    free(u);
  }
  free(s);
}

static void smtp(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  CTUI_WM_SMTP_REPLY r = {0};
  char err[128];
  for (char *l = text, *nl; l; l = nl) {
    nl = strchr(l, '\n');
    if (nl) {
      *nl++ = '\0';
    }
    if (ctui_wm_smtp_reply_line(&r, l, err, sizeof err) != 0) {
      break;
    }
  }
  FUZZ_CHECK(strlen(r.text) < sizeof r.text, "a reply's text overran");
  CTUI_WM_SMTP_CAPS c;
  ctui_wm_smtp_caps(&r, &c);
  FUZZ_CHECK(c.size >= 0, "a negative SIZE");
  size_t n;
  char *d = ctui_wm_smtp_data((const char *)data, size, &n);
  FUZZ_CHECK(d && n >= 3 && !memcmp(d + n - 3, ".\r\n", 3) &&
                 (n == 3 || !memcmp(d + n - 5, "\r\n.\r\n", 5)),
             "DATA doesn't end in CRLF . CRLF");
  for (size_t i = 0; d && i + 4 < n; i++) {
    FUZZ_CHECK(memcmp(d + i, "\r\n.\r\n", 5) != 0 || i + 5 == n,
               "a lone dot inside DATA at %zu", i);
  }
  free(d);
  free(text);
}

static void query(const uint8_t *data, size_t size) {
  char *text = fuzz_str(data, size);
  CTUI_WM_QUERY q;
  char err[256];
  /* a fixed "now": relative dates reproduce */
  if (ctui_wm_mail_query_parse(text, 1790762400, &q, err, sizeof err) == 0) {
    FUZZ_CHECK(q.n > 0, "a query without criteria");
    for (int i = 0; i < q.n; i++) {
      FUZZ_CHECK(q.t[i].s && q.t[i].s[0], "an empty token");
      if (q.t[i].kind == CTUI_WM_QUERY_ATOM) {
        FUZZ_CHECK(!strpbrk(q.t[i].s, " \r\n\"(){"), "an atom that isn't one");
      }
    }
    CTUI_BUF b = {0};
    ctui_wm_mail_query_text(&q, &b);
    FUZZ_CHECK(b.s && b.len, "no criteria written");
    free(b.s);
    ctui_wm_mail_query_free(&q);
  }
  free(text);
}

static void compose(const uint8_t *data, size_t size) {
  char *part[4];
  fuzz_split(data, size, part, 4);
  CTUI_WM_MAIL_ADDR *v;
  int n;
  char err[256];
  if (ctui_wm_mail_addrs(part[0], &v, &n, err, sizeof err) == 0) {
    CTUI_BUF b = {0};
    for (int i = 0; i < n; i++) {
      FUZZ_CHECK(strchr(v[i].addr, '@') && !strpbrk(v[i].addr, " <>,\r\n"),
                 "a bad address taken: %s", v[i].addr);
      ctui_wm_mail_addr_format(&v[i], &b);
    }
    free(b.s);
    free(v);
  }
  CTUI_WM_MAIL_OUT o = {.from_name = "Fuzz Ö",
                        .from_addr = "me@example.test",
                        .to = part[0],
                        .cc = part[1],
                        .subject = part[2],
                        .body = part[3],
                        .in_reply_to = "<a@b>",
                        .references = part[1],
                        .date = 1790000000};
  CTUI_WM_MAIL_BUILT b;
  if (ctui_wm_mail_build(&o, &b, err, sizeof err) == 0) {
    FUZZ_CHECK(b.nrcpt > 0 && strstr(b.msg, "\r\n\r\n"),
               "a mail without recipients or a body");
    /* header lines stay short enough to send: 998 is SMTP's limit */
    size_t line = 0;
    for (size_t i = 0; i < b.len; i++) {
      line = b.msg[i] == '\n' ? 0 : line + (b.msg[i] != '\r');
      FUZZ_CHECK(line <= 998, "a line past 998 at %zu", i);
    }
    ctui_wm_mail_built_free(&b);
  }
  char subj[256];
  ctui_wm_mail_re_subject(part[2], part[1][0] & 1, subj, sizeof subj);
  char *q = ctui_wm_mail_quote(part[3], part[2], 1790000000);
  free(q);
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
