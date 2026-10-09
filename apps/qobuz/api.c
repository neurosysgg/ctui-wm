/* Qobuz's JSON API (api.h) */
#define _POSIX_C_SOURCE 200809L

#include "api.h"

#include "base/md5.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define API "https://www.qobuz.com/api.json/0.2/"
#define WEB "https://www.qobuz.com"

void ctui_wm_qobuz_init(CTUI_WM_QOBUZ *q, const CTUI_WM_NET_OPS *net) {
  memset(q, 0, sizeof *q);
  q->net = net;
  snprintf(q->api, sizeof q->api, "%s", API);
  snprintf(q->web, sizeof q->web, "%s", WEB);
}

static int by_key(const void *a, const void *b) {
  return strcmp(((const CTUI_WM_QOBUZ_PARAM *)a)->k,
                ((const CTUI_WM_QOBUZ_PARAM *)b)->k);
}

void ctui_wm_qobuz_sign(const char *method, const CTUI_WM_QOBUZ_PARAM *p, int n,
                        const char *ts, const char *secret, char out[33]) {
  CTUI_BUF b = {0};
  for (const char *c = method; *c; c++) {
    if (*c != '/') {
      ctui_buf_add(&b, c, 1);
    }
  }
  CTUI_WM_QOBUZ_PARAM *s = n > 0 ? malloc(sizeof *s * (size_t)n) : NULL;
  if (s) {
    memcpy(s, p, sizeof *s * (size_t)n);
    qsort(s, (size_t)n, sizeof *s, by_key);
    for (int i = 0; i < n; i++) {
      ctui_buf_add(&b, s[i].k, strlen(s[i].k));
      ctui_buf_add(&b, s[i].v, strlen(s[i].v));
    }
    free(s);
  }
  ctui_buf_add(&b, ts, strlen(ts));
  ctui_buf_add(&b, secret, strlen(secret));
  ctui_wm_md5_hex(b.s ? b.s : "", b.len, out);
  free(b.s);
}

/* s percent-encoded as encodeURIComponent() does into b */
static void enc(CTUI_BUF *b, const char *s) {
  for (const unsigned char *c = (const unsigned char *)s; *c; c++) {
    if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
        (*c >= '0' && *c <= '9') || strchr("-_.!~*'()", *c)) {
      ctui_buf_add(b, (const char *)c, 1);
    } else {
      ctui_buf_printf(b, "%%%02X", *c);
    }
  }
}

static void param(CTUI_BUF *b, int *first, const char *k, const char *v) {
  ctui_buf_add(b, *first ? "?" : "&", 1);
  *first = 0;
  enc(b, k);
  ctui_buf_add(b, "=", 1);
  enc(b, v);
}

char *ctui_wm_qobuz_url(const CTUI_WM_QOBUZ *q, const char *method,
                        const CTUI_WM_QOBUZ_PARAM *p, int n, int sign,
                        time_t now) {
  const char *slash = strchr(method, '/');
  if (!slash || slash == method || !slash[1] || strchr(slash + 1, '/')) {
    return NULL;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "%s%s", q->api, method);
  int first = 1;
  for (int i = 0; i < n; i++) {
    param(&b, &first, p[i].k, p[i].v);
  }
  if (sign) {
    char ts[32], sig[33];
    snprintf(ts, sizeof ts, "%lld", (long long)now);
    ctui_wm_qobuz_sign(method, p, n, ts, q->secret, sig);
    param(&b, &first, "request_ts", ts);
    param(&b, &first, "request_sig", sig);
  }
  return b.s;
}

char *ctui_wm_qobuz_signin_url(const CTUI_WM_QOBUZ *q, const char *redirect) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "%s/signin/oauth", q->web);
  int first = 1;
  param(&b, &first, "ext_app_id", q->app_id);
  param(&b, &first, "redirect_url", redirect);
  return b.s;
}

static int hexval(int c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

int ctui_wm_qobuz_code(const char *pasted, char *out, size_t cap) {
  while (*pasted == ' ' || *pasted == '\t') {
    pasted++;
  }
  const char *v = NULL;
  if (strchr(pasted, '?') || strchr(pasted, '=')) {
    /* Qobuz's sign-in sends code_autorisation (what the web player
     * reads); plain OAuth's code taken too */
    static const char *const names[] = {"code_autorisation=", "code="};
    for (int k = 0; k < 2 && !v; k++) {
      size_t nl = strlen(names[k]);
      for (const char *s = strchr(pasted, '?') ? strchr(pasted, '?') + 1
                                               : pasted;
           *s && *s != '#'; s++) {
        if ((s == pasted || s[-1] == '?' || s[-1] == '&') &&
            !strncmp(s, names[k], nl)) {
          v = s + nl;
          break;
        }
      }
    }
    if (!v) {
      return -1;
    }
  } else {
    v = pasted;
  }
  size_t n = 0;
  for (const char *s = v; *s && !strchr("&# \t\r\n", *s); s++) {
    int c = (unsigned char)*s;
    if (c == '+' && v != pasted) {
      /* a query's '+' is a blank, as URLSearchParams (the web player's
       * reader) has it */
      c = ' ';
    } else if (c == '%' && hexval(s[1]) >= 0 && hexval(s[2]) >= 0) {
      c = hexval(s[1]) * 16 + hexval(s[2]);
      s += 2;
    }
    if ((c < 0x21 && c != ' ') || c == 0x7f || n + 1 >= cap) {
      return -1;
    }
    out[n++] = (char)c;
  }
  out[n] = '\0';
  return n ? 0 : -1;
}

CTUI_JSON *ctui_wm_qobuz_reply(int status, const char *body, int *code,
                               char *err, size_t err_cap) {
  char perr[128];
  CTUI_JSON *j = body ? ctui_json_parse(body, perr, sizeof perr) : NULL;
  int c = status;
  if (j && j->type == CTUI_JSON_OBJECT &&
      !strcmp(ctui_json_str(ctui_json_get(j, "status"), ""), "error")) {
    c = ctui_json_int(ctui_json_get(j, "code"), status);
    snprintf(err, err_cap, "%d: %s", c,
             ctui_json_str(ctui_json_get(j, "message"), "an error"));
  } else if (status != 200) {
    snprintf(err, err_cap, "HTTP %d", status);
  } else if (!j || j->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "not a JSON object");
    c = 0;
  } else {
    if (code) {
      *code = 200;
    }
    return j;
  }
  ctui_json_free(j);
  if (code) {
    *code = c;
  }
  return NULL;
}

static CTUI_JSON *call(const CTUI_WM_QOBUZ *q, int post, const char *method,
                       const CTUI_WM_QOBUZ_PARAM *p, int n, int sign, int *code,
                       char *err, size_t err_cap) {
  if (code) {
    *code = -1;
  }
  char *url = ctui_wm_qobuz_url(q, method, p, n, sign, time(NULL));
  if (!url) {
    snprintf(err, err_cap, "%s: not a method", method);
    return NULL;
  }
  char app[96], tok[1100];
  snprintf(app, sizeof app, "X-App-Id: %s", q->app_id);
  snprintf(tok, sizeof tok, "X-User-Auth-Token: %s", q->token);
  const char *hdr[] = {app, q->token[0] ? tok : NULL, NULL};
  CTUI_WM_HTTP_REQ req = {.method = post ? "POST" : NULL,
                          .url = url,
                          .content_type =
                              post ? "application/x-www-form-urlencoded" : NULL,
                          .body = post ? "" : NULL,
                          .headers = hdr,
                          .timeout_ms = q->timeout_ms ? q->timeout_ms : 30000};
  CTUI_WM_HTTP_REPLY rep = {0};
  char nerr[256];
  CTUI_JSON *j = NULL;
  if (q->net->http(&req, &rep, nerr, sizeof nerr) != 0) {
    /* the URL may hold a signature: name the method, not the URL */
    snprintf(err, err_cap, "%s: %s", method, nerr);
  } else {
    char rerr[256];
    j = ctui_wm_qobuz_reply(rep.status, rep.body, code, rerr, sizeof rerr);
    if (!j) {
      snprintf(err, err_cap, "%s: %s", method, rerr);
    }
  }
  free(rep.body);
  free(url);
  return j;
}

CTUI_JSON *ctui_wm_qobuz_get(const CTUI_WM_QOBUZ *q, const char *method,
                             const CTUI_WM_QOBUZ_PARAM *p, int n, int sign,
                             int *code, char *err, size_t err_cap) {
  return call(q, 0, method, p, n, sign, code, err, err_cap);
}

CTUI_JSON *ctui_wm_qobuz_post(const CTUI_WM_QOBUZ *q, const char *method,
                              const CTUI_WM_QOBUZ_PARAM *p, int n, int sign,
                              int *code, char *err, size_t err_cap) {
  return call(q, 1, method, p, n, sign, code, err, err_cap);
}

CTUI_JSON *ctui_wm_qobuz_get_signed(CTUI_WM_QOBUZ *q, const char *method,
                                    const CTUI_WM_QOBUZ_PARAM *p, int n,
                                    int *code, char *err, size_t err_cap) {
  int c;
  CTUI_JSON *j = call(q, 0, method, p, n, 1, &c, err, err_cap);
  /* the next candidate while the signature is refused, until one signed */
  int at = 0;
  for (int i = 0; i < q->ncand; i++) {
    at = !strcmp(q->cand[i], q->secret) ? i : at;
  }
  while (!j && c == 400 && !q->signs && strstr(err, "request_sig") &&
         at + 1 < q->ncand) {
    at++;
    snprintf(q->secret, sizeof q->secret, "%s", q->cand[at]);
    j = call(q, 0, method, p, n, 1, &c, err, err_cap);
  }
  if (j && !q->signs) {
    q->signs = at + 1;
  }
  if (code) {
    *code = c;
  }
  return j;
}
