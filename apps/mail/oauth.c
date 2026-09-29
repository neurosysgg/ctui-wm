/* strcasecmp(), explicit_bzero() */
#define _DEFAULT_SOURCE

#include "oauth.h"

#include "net.h" /* plugins/net's */

#include "base/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define GOOGLE                                                                 \
  "accounts.google.com", "https://www.googleapis.com/oauth2/v3/token",         \
      "THUNDERBIRDS-OAUTH-ID.apps.googleusercontent."  \
      "com",                                                                   \
      "THUNDERBIRDS-OAUTH-ID", "https://mail.google.com/",                  \
      "https://mail.google.com/"
#define MICROSOFT                                                              \
  "login.microsoftonline.com",                                                 \
      "https://login.microsoftonline.com/common/oauth2/v2.0/token",            \
      "THUNDERBIRDS-OAUTH-ID", NULL,                            \
      "https://outlook.office.com/IMAP.AccessAsUser.All",                      \
      "https://outlook.office.com/SMTP.Send"

static const CTUI_WM_MAIL_OAUTH PROVIDERS[] = {
    {"gmail.com", GOOGLE},      {"googlemail.com", GOOGLE},
    {"office365.com", MICROSOFT}, {"outlook.com", MICROSOFT},
    {"hotmail.com", MICROSOFT},
};

const CTUI_WM_MAIL_OAUTH *ctui_wm_mail_oauth_for(const char *host) {
  size_t hl = strlen(host);
  for (size_t i = 0; i < sizeof PROVIDERS / sizeof *PROVIDERS; i++) {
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
static void form_add(CTUI_WM_BUF *b, const char *name, const char *s) {
  if (b->len) {
    ctui_wm_buf_add(b, "&", 1);
  }
  ctui_wm_buf_add(b, name, strlen(name));
  ctui_wm_buf_add(b, "=", 1);
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
        (*p >= '0' && *p <= '9') || strchr("-._~", *p)) {
      ctui_wm_buf_add(b, (const char *)p, 1);
    } else {
      char h[4];
      snprintf(h, sizeof h, "%%%02X", *p);
      ctui_wm_buf_add(b, h, 3);
    }
  }
}

char *ctui_wm_mail_oauth_form(const CTUI_WM_MAIL_OAUTH *o, const char *refresh,
                              const char *scope) {
  CTUI_WM_BUF b = {0};
  form_add(&b, "grant_type", "refresh_token");
  form_add(&b, "client_id", o->client_id);
  if (o->client_secret) {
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
  CTUI_WM_JSON *j = ctui_wm_json_parse(body, jerr, sizeof jerr);
  if (!j) {
    snprintf(err, err_cap, "HTTP %d, not JSON (%s)", status, jerr);
    return -1;
  }
  const char *tok =
      ctui_wm_json_str(ctui_wm_json_get(j, "access_token"), NULL);
  if (status != 200 || !tok || !tok[0]) {
    const char *e = ctui_wm_json_str(ctui_wm_json_get(j, "error"), "no token");
    const char *d =
        ctui_wm_json_str(ctui_wm_json_get(j, "error_description"), "");
    /* Microsoft's descriptions run to several lines of trace ids */
    snprintf(err, err_cap, "HTTP %d, %s%s%.*s", status, e, d[0] ? ": " : "",
             (int)strcspn(d, "\r\n"), d);
    ctui_wm_json_free(j);
    return -1;
  }
  *access = strdup(tok);
  *expires_s = ctui_wm_json_int(ctui_wm_json_get(j, "expires_in"), 3600);
  const char *next =
      ctui_wm_json_str(ctui_wm_json_get(j, "refresh_token"), NULL);
  *rotated = next && strcmp(next, refresh) != 0;
  /* the tree held the tokens too */
  CTUI_WM_JSON *t = ctui_wm_json_get(j, "access_token");
  explicit_bzero(t->string, strlen(t->string));
  if (next) {
    t = ctui_wm_json_get(j, "refresh_token");
    explicit_bzero(t->string, strlen(t->string));
  }
  ctui_wm_json_free(j);
  if (!*access) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  return 0;
}

int ctui_wm_mail_oauth_refresh(const CTUI_WM_MAIL_OAUTH *o,
                               const char *refresh, const char *scope,
                               int timeout_ms, char **access, int *expires_s,
                               int *rotated, char *err, size_t err_cap) {
  *access = NULL;
  char *form = ctui_wm_mail_oauth_form(o, refresh, scope);
  if (!form) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  CTUI_WM_HTTP_REQ req = {.method = "POST",
                          .url = o->token_url,
                          .content_type = "application/x-www-form-urlencoded",
                          .body = form,
                          .body_len = strlen(form),
                          .timeout_ms = timeout_ms,
                          .max = 1 << 20};
  CTUI_WM_HTTP_REPLY rep;
  int rc = ctui_wm_net_http(&req, &rep, err, err_cap);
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
