/* strcasecmp(), explicit_bzero() */
#define _DEFAULT_SOURCE

#include "oauth.h"

#include "omnija.h"

#include "net.h" /* plugins/net's */

#include "json/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define GOOGLE                                                                 \
  .issuer = "accounts.google.com",                                             \
  .token_url = "https://www.googleapis.com/oauth2/v3/token",                   \
  .imap_scope = "https://mail.google.com/",                                    \
  .smtp_scope = "https://mail.google.com/"
#define MICROSOFT                                                              \
  .issuer = "login.microsoftonline.com",                                       \
  .token_url = "https://login.microsoftonline.com/common/oauth2/v2.0/token",   \
  .imap_scope = "https://outlook.office.com/IMAP.AccessAsUser.All",            \
  .smtp_scope = "https://outlook.office.com/SMTP.Send"

static CTUI_WM_MAIL_OAUTH PROVIDERS[] = {
    {.domain = "gmail.com", GOOGLE},
    {.domain = "googlemail.com", GOOGLE},
    {.domain = "office365.com", MICROSOFT},
    {.domain = "outlook.com", MICROSOFT},
    {.domain = "hotmail.com", MICROSOFT},
};

#define NPROV (sizeof PROVIDERS / sizeof *PROVIDERS)

/* p past blanks and comments (JavaScript's) */
static const char *js_skip(const char *p) {
  for (;;) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
      p++;
    }
    if (p[0] == '/' && p[1] == '/') {
      p += strcspn(p, "\n");
    } else if (p[0] == '/' && p[1] == '*') {
      const char *e = strstr(p + 2, "*/");
      p = e ? e + 2 : p + strlen(p);
    } else {
      return p;
    }
  }
}

/* the string literal at p ("..." or '...', no escapes: an id has none) into
 * out: past it, or NULL */
static const char *js_str(const char *p, char *out, size_t cap) {
  char q = *p;
  if (q != '"' && q != '\'') {
    return NULL;
  }
  size_t n = strcspn(p + 1, q == '"' ? "\"\\\n" : "'\\\n");
  if (p[1 + n] != q || n >= cap) {
    return NULL;
  }
  memcpy(out, p + 1, n);
  out[n] = '\0';
  return p + 2 + n;
}

/* key's string value inside the object [p, end): into out, 1, or 0 */
static int js_field(const char *p, const char *end, const char *key, char *out,
                    size_t cap) {
  size_t kl = strlen(key);
  for (const char *k = p; (k = strstr(k, key)) && k < end; k += kl) {
    if (k > p &&
        (k[-1] == '_' || ((k[-1] | 32) >= 'a' && (k[-1] | 32) <= 'z'))) {
      continue;
    }
    const char *v = js_skip(k + kl);
    if (*v != ':') {
      continue;
    }
    v = js_skip(v + 1);
    const char *after = js_str(v, out, cap);
    if (after && after <= end) {
      return 1;
    }
  }
  return 0;
}

/* the end of the object `name: ...` sits in: its closing brace, or the
 * text's end (strings and comments skipped) */
static const char *js_object_end(const char *p) {
  int depth = 0;
  while (*p) {
    const char *s = js_skip(p);
    if (s != p) {
      p = s;
      continue;
    }
    if (*p == '"' || *p == '\'' || *p == '`') {
      char q = *p++;
      while (*p && *p != q) {
        p += *p == '\\' && p[1] ? 2 : 1;
      }
      p += *p ? 1 : 0;
      continue;
    }
    if (*p == '{' || *p == '[') {
      depth++;
    } else if (*p == '}' || *p == ']') {
      if (--depth < 0) {
        return p;
      }
    }
    p++;
  }
  return p;
}

int ctui_wm_mail_oauth_clients(const char *mjs) {
  int got = 0;
  for (size_t i = 0; i < NPROV; i++) {
    CTUI_WM_MAIL_OAUTH *o = &PROVIDERS[i];
    o->client_id[0] = o->client_secret[0] = '\0';
    for (const char *k = mjs; (k = strstr(k, "name")); k += 4) {
      const char *v = js_skip(k + 4);
      char issuer[128];
      if (*v != ':' || !(v = js_str(js_skip(v + 1), issuer, sizeof issuer)) ||
          strcmp(issuer, o->issuer) != 0) {
        continue;
      }
      const char *end = js_object_end(v);
      if (js_field(v, end, "clientId", o->client_id, sizeof o->client_id) &&
          o->client_id[0]) {
        js_field(v, end, "clientSecret", o->client_secret,
                 sizeof o->client_secret);
        got++;
      } else {
        o->client_id[0] = '\0';
      }
      break;
    }
  }
  return got;
}

int ctui_wm_mail_oauth_load(const char *profile, char *err, size_t err_cap) {
  char dir[4096];
  if (ctui_wm_mail_tb_appdir(profile, dir, sizeof dir) != 0) {
    snprintf(err, err_cap,
             "%s/compatibility.ini: no Thunderbird install named (run "
             "Thunderbird once)",
             profile);
    return -1;
  }
  char *mjs = ctui_wm_mail_omni_member(dir, "modules/OAuth2Providers.sys.mjs",
                                       err, err_cap);
  if (!mjs) {
    return -1;
  }
  int got = ctui_wm_mail_oauth_clients(mjs);
  free(mjs);
  if (got == 0) {
    snprintf(err, err_cap, "%s/omni.ja: no OAuth2 client ids found", dir);
    return -1;
  }
  return 0;
}

const CTUI_WM_MAIL_OAUTH *ctui_wm_mail_oauth_for(const char *host) {
  size_t hl = strlen(host);
  for (size_t i = 0; i < NPROV; i++) {
    const char *d = PROVIDERS[i].domain;
    size_t dl = strlen(d);
    if (hl == dl ? !strcasecmp(host, d)
                 : hl > dl && host[hl - dl - 1] == '.' &&
                       !strcasecmp(host + hl - dl, d)) {
      return &PROVIDERS[i];
    }
  }
  return NULL;
}

const char *ctui_wm_mail_oauth_scope(const CTUI_WM_MAIL_OAUTH *o,
                                     const char *type) {
  return !strcmp(type, "imap")   ? o->imap_scope
         : !strcmp(type, "smtp") ? o->smtp_scope
                                 : NULL;
}

/* s form-encoded (application/x-www-form-urlencoded) into b */
static void form_add(CTUI_BUF *b, const char *name, const char *s) {
  if (b->len) {
    ctui_buf_add(b, "&", 1);
  }
  ctui_buf_add(b, name, strlen(name));
  ctui_buf_add(b, "=", 1);
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
        (*p >= '0' && *p <= '9') || strchr("-._~", *p)) {
      ctui_buf_add(b, (const char *)p, 1);
    } else {
      char h[4];
      snprintf(h, sizeof h, "%%%02X", *p);
      ctui_buf_add(b, h, 3);
    }
  }
}

char *ctui_wm_mail_oauth_form(const CTUI_WM_MAIL_OAUTH *o, const char *refresh,
                              const char *scope) {
  CTUI_BUF b = {0};
  form_add(&b, "grant_type", "refresh_token");
  form_add(&b, "client_id", o->client_id);
  if (o->client_secret[0]) {
    form_add(&b, "client_secret", o->client_secret);
  }
  form_add(&b, "refresh_token", refresh);
  if (scope && scope[0]) {
    form_add(&b, "scope", scope);
  }
  return b.s;
}

int ctui_wm_mail_oauth_reply(int status, const char *body, const char *refresh,
                             char **access, int *expires_s, int *rotated,
                             char *err, size_t err_cap) {
  *access = NULL;
  char jerr[128];
  CTUI_JSON *j = ctui_json_parse(body, jerr, sizeof jerr);
  if (!j) {
    snprintf(err, err_cap, "HTTP %d, not JSON (%s)", status, jerr);
    return -1;
  }
  const char *tok = ctui_json_str(ctui_json_get(j, "access_token"), NULL);
  if (status != 200 || !tok || !tok[0]) {
    const char *e = ctui_json_str(ctui_json_get(j, "error"), "no token");
    const char *d = ctui_json_str(ctui_json_get(j, "error_description"), "");
    /* Microsoft's descriptions run to several lines of trace ids */
    snprintf(err, err_cap, "HTTP %d, %s%s%.*s", status, e, d[0] ? ": " : "",
             (int)strcspn(d, "\r\n"), d);
    ctui_json_free(j);
    return -1;
  }
  *access = strdup(tok);
  *expires_s = ctui_json_int(ctui_json_get(j, "expires_in"), 3600);
  const char *next = ctui_json_str(ctui_json_get(j, "refresh_token"), NULL);
  *rotated = next && strcmp(next, refresh) != 0;
  /* the tree held the tokens too */
  CTUI_JSON *t = ctui_json_get(j, "access_token");
  explicit_bzero(t->string, strlen(t->string));
  if (next) {
    t = ctui_json_get(j, "refresh_token");
    explicit_bzero(t->string, strlen(t->string));
  }
  ctui_json_free(j);
  if (!*access) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  return 0;
}

int ctui_wm_mail_oauth_refresh(const CTUI_WM_MAIL_OAUTH *o, const char *refresh,
                               const char *scope, int timeout_ms, char **access,
                               int *expires_s, int *rotated, char *err,
                               size_t err_cap) {
  *access = NULL;
  if (!o->client_id[0]) {
    snprintf(err, err_cap, "%s: no client id (Thunderbird's omni.ja not read)",
             o->issuer);
    return -1;
  }
  char *form = ctui_wm_mail_oauth_form(o, refresh, scope);
  if (!form) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  CSERVE_HTTP_REQ req = {.method = "POST",
                         .url = o->token_url,
                         .content_type = "application/x-www-form-urlencoded",
                         .body = form,
                         .body_len = strlen(form),
                         .timeout_ms = timeout_ms,
                         .max = 1 << 20};
  CSERVE_HTTP_REPLY rep;
  int rc = cserve_net_http(&req, &rep, err, err_cap);
  explicit_bzero(form, strlen(form));
  free(form);
  if (rc != 0) {
    return -1;
  }
  rc = ctui_wm_mail_oauth_reply(rep.status, rep.body, refresh, access,
                                expires_s, rotated, err, err_cap);
  explicit_bzero(rep.body, rep.len);
  free(rep.body);
  return rc;
}
