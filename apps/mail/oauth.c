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

/* `cur` past blanks and comments (JavaScript's) */
static const char *js_skip(const char *cur) {
  for (;;) {
    while (*cur == ' ' || *cur == '\t' || *cur == '\n' || *cur == '\r') {
      cur++;
    }

    if (cur[0] == '/' && cur[1] == '/') {
      cur += strcspn(cur, "\n");
    }

    else if (cur[0] == '/' && cur[1] == '*') {
      const char *end = strstr(cur + 2, "*/");
      cur = end ? end + 2 : cur + strlen(cur);
    }

    else {
      return cur;
    }
  }
}

/* the string literal at `cur` ("..." or '...', no escapes: an id has none) into
 * out: past it, or NULL */
static const char *js_str(const char *cur, char *out, size_t cap) {
  char quote = *cur;
  if (quote != '"' && quote != '\'') {
    return NULL;
  }

  size_t len = strcspn(cur + 1, quote == '"' ? "\"\\\n" : "'\\\n");
  if (cur[1 + len] != quote || len >= cap) {
    return NULL;
  }

  memcpy(out, cur + 1, len);
  out[len] = '\0';
  return cur + 2 + len;
}

/* key's string value inside the object [`cur`, end): into out, 1, or 0 */
static int js_field(const char *cur, const char *end, const char *key,
                    char *out, size_t cap) {
  size_t len = strlen(key);
  for (const char *k = cur; (k = strstr(k, key)) && k < end; k += len) {
    if (k > cur &&
        (k[-1] == '_' || ((k[-1] | 32) >= 'a' && (k[-1] | 32) <= 'z'))) {
      continue;
    }

    const char *value = js_skip(k + len);
    if (*value != ':') {
      continue;
    }

    value = js_skip(value + 1);
    const char *after = js_str(value, out, cap);

    if (after && after <= end) {
      return 1;
    }
  }

  return 0;
}

/* the end of the object `name: ...` sits in: its closing brace, or the
 * text's end (strings and comments skipped) */
static const char *js_object_end(const char *cur) {
  int depth = 0;
  while (*cur) {
    const char *text = js_skip(cur);
    if (text != cur) {
      cur = text;
      continue;
    }

    if (*cur == '"' || *cur == '\'' || *cur == '`') {
      char quote = *cur++;
      while (*cur && *cur != quote) {
        cur += *cur == '\\' && cur[1] ? 2 : 1;
      }

      cur += *cur ? 1 : 0;
      continue;
    }

    if (*cur == '{' || *cur == '[') {
      depth++;
    }

    else if (*cur == '}' || *cur == ']') {
      if (--depth < 0) {
        return cur;
      }
    }

    cur++;
  }

  return cur;
}

int ctui_wm_mail_oauth_clients(const char *mjs) {
  int got = 0;
  for (size_t i = 0; i < NPROV; i++) {
    CTUI_WM_MAIL_OAUTH *oauth = &PROVIDERS[i];
    oauth->client_id[0] = oauth->client_secret[0] = '\0';

    for (const char *k = mjs; (k = strstr(k, "name")); k += 4) {
      const char *value = js_skip(k + 4);
      char issuer[128];

      if (*value != ':' ||
          !(value = js_str(js_skip(value + 1), issuer, sizeof issuer)) ||
          strcmp(issuer, oauth->issuer) != 0) {
        continue;
      }

      const char *end = js_object_end(value);
      if (js_field(value, end, "clientId", oauth->client_id,
                   sizeof oauth->client_id) &&
          oauth->client_id[0]) {
        js_field(value, end, "clientSecret", oauth->client_secret,
                 sizeof oauth->client_secret);
        got++;
      }

      else {
        oauth->client_id[0] = '\0';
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
  size_t len = strlen(host);
  for (size_t i = 0; i < NPROV; i++) {
    const char *domain = PROVIDERS[i].domain;
    size_t text_len = strlen(domain);

    if (len == text_len ? !strcasecmp(host, domain)
                        : len > text_len && host[len - text_len - 1] == '.' &&
                              !strcasecmp(host + len - text_len, domain)) {
      return &PROVIDERS[i];
    }
  }

  return NULL;
}

const char *ctui_wm_mail_oauth_scope(const CTUI_WM_MAIL_OAUTH *oauth,
                                     const char *type) {
  return !strcmp(type, "imap")   ? oauth->imap_scope
         : !strcmp(type, "smtp") ? oauth->smtp_scope
                                 : NULL;
}

/* `text` form-encoded (application/x-www-form-urlencoded) into b */
static void form_add(CTUI_BUF *buf, const char *name, const char *text) {
  if (buf->len) {
    ctui_buf_add(buf, "&", 1);
  }

  ctui_buf_add(buf, name, strlen(name));
  ctui_buf_add(buf, "=", 1);

  for (const unsigned char *bytes = (const unsigned char *)text; *bytes;
       bytes++) {
    if ((*bytes >= 'a' && *bytes <= 'z') || (*bytes >= 'A' && *bytes <= 'Z') ||
        (*bytes >= '0' && *bytes <= '9') || strchr("-._~", *bytes)) {
      ctui_buf_add(buf, (const char *)bytes, 1);
    }

    else {
      char h[4];
      snprintf(h, sizeof h, "%%%02X", *bytes);
      ctui_buf_add(buf, h, 3);
    }
  }
}

char *ctui_wm_mail_oauth_form(const CTUI_WM_MAIL_OAUTH *oauth,
                              const char *refresh, const char *scope) {
  CTUI_BUF buf = {0};
  form_add(&buf, "grant_type", "refresh_token");
  form_add(&buf, "client_id", oauth->client_id);

  if (oauth->client_secret[0]) {
    form_add(&buf, "client_secret", oauth->client_secret);
  }

  form_add(&buf, "refresh_token", refresh);
  if (scope && scope[0]) {
    form_add(&buf, "scope", scope);
  }

  return buf.s;
}

int ctui_wm_mail_oauth_reply(int status, const char *body, const char *refresh,
                             char **access, int *expires_s, int *rotated,
                             char *err, size_t err_cap) {
  *access = NULL;
  char jerr[128];
  CTUI_JSON *json = ctui_json_parse(body, jerr, sizeof jerr);

  if (!json) {
    snprintf(err, err_cap, "HTTP %d, not JSON (%s)", status, jerr);
    return -1;
  }

  const char *tok = ctui_json_str(ctui_json_get(json, "access_token"), NULL);
  if (status != 200 || !tok || !tok[0]) {
    const char *end = ctui_json_str(ctui_json_get(json, "error"), "no token");
    const char *value =
        ctui_json_str(ctui_json_get(json, "error_description"), "");

    /* Microsoft's descriptions run to several lines of trace ids */
    snprintf(err, err_cap, "HTTP %d, %s%s%.*s", status, end,
             value[0] ? ": " : "", (int)strcspn(value, "\r\n"), value);
    ctui_json_free(json);
    return -1;
  }

  *access = strdup(tok);
  *expires_s = ctui_json_int(ctui_json_get(json, "expires_in"), 3600);
  const char *next = ctui_json_str(ctui_json_get(json, "refresh_token"), NULL);
  *rotated = next && strcmp(next, refresh) != 0;
  /* the tree held the tokens too */
  CTUI_JSON *item = ctui_json_get(json, "access_token");

  explicit_bzero(item->string, strlen(item->string));
  if (next) {
    item = ctui_json_get(json, "refresh_token");
    explicit_bzero(item->string, strlen(item->string));
  }

  ctui_json_free(json);
  if (!*access) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  return 0;
}

int ctui_wm_mail_oauth_refresh(const CTUI_WM_MAIL_OAUTH *oauth,
                               const char *refresh, const char *scope,
                               int timeout_ms, char **access, int *expires_s,
                               int *rotated, char *err, size_t err_cap) {
  *access = NULL;
  if (!oauth->client_id[0]) {
    snprintf(err, err_cap, "%s: no client id (Thunderbird's omni.ja not read)",
             oauth->issuer);
    return -1;
  }

  char *form = ctui_wm_mail_oauth_form(oauth, refresh, scope);
  if (!form) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  CSERVE_HTTP_REQ req = {.method = "POST",
                         .url = oauth->token_url,
                         .content_type = "application/x-www-form-urlencoded",
                         .body = form,
                         .body_len = strlen(form),
                         .timeout_ms = timeout_ms,
                         .max = 1 << 20};
  CSERVE_HTTP_REPLY reply;
  int rc = cserve_net_http(&req, &reply, err, err_cap);

  explicit_bzero(form, strlen(form));
  free(form);

  if (rc != 0) {
    return -1;
  }

  rc = ctui_wm_mail_oauth_reply(reply.status, reply.body, refresh, access,
                                expires_s, rotated, err, err_cap);
  explicit_bzero(reply.body, reply.len);
  free(reply.body);

  return rc;
}
