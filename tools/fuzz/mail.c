/* ctui-mail's parsers of outside input: Thunderbird's prefs.js (and the
 * accounts read from it, each server's OAuth2 provider), its logins.json,
 * an IMAP server's responses (and the literal count a line ends with), a
 * token endpoint's reply, base64, a header's text (encoded words). First
 * byte: 0 = prefs.js, 1 = logins.json, 2 = an IMAP response, 3 = a token
 * reply, 5 = header text, anything else = base64. */
#include "fuzz.h"

#include "logins.h"
#include "mail/accounts.h"
#include "mail/b64.h"
#include "mail/imap.h"
#include "mail/mime.h"
#include "mail/oauth.h"
#include "mail/prefs.h"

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
  CTUI_WM_BUF b = {0};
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
  CTUI_WM_BUF b = {0};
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
  default:
    b64(data + 1, size - 1);
    break;
  }
  return 0;
}
