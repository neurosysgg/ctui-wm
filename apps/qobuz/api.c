/* Qobuz's JSON API (api.h) */
#define _POSIX_C_SOURCE 200809L

#include "api.h"

#include "base/md5.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define API "https://www.qobuz.com/api.json/0.2/"
#define WEB "https://www.qobuz.com"

void ctui_wm_qobuz_init(CTUI_WM_QOBUZ *qobuz, const CTUI_WM_NET_OPS *net) {
  memset(qobuz, 0, sizeof *qobuz);
  qobuz->net = net;
  snprintf(qobuz->api, sizeof qobuz->api, "%s", API);
  snprintf(qobuz->web, sizeof qobuz->web, "%s", WEB);
}

static int by_key(const void *a, const void *b) {
  return strcmp(((const CTUI_WM_QOBUZ_PARAM *)a)->k,
                ((const CTUI_WM_QOBUZ_PARAM *)b)->k);
}

void ctui_wm_qobuz_sign(const char *method,
                        const CTUI_WM_QOBUZ_PARAM *qobuz_param, int count,
                        const char *stamp, const char *secret, char out[33]) {
  CTUI_BUF buf = {0};
  for (const char *c = method; *c; c++) {
    if (*c != '/') {
      ctui_buf_add(&buf, c, 1);
    }
  }

  CTUI_WM_QOBUZ_PARAM *sorted =
      count > 0 ? malloc(sizeof *sorted * (size_t)count) : NULL;
  if (sorted) {
    memcpy(sorted, qobuz_param, sizeof *sorted * (size_t)count);
    qsort(sorted, (size_t)count, sizeof *sorted, by_key);

    for (int i = 0; i < count; i++) {
      ctui_buf_add(&buf, sorted[i].k, strlen(sorted[i].k));
      ctui_buf_add(&buf, sorted[i].v, strlen(sorted[i].v));
    }

    free(sorted);
  }

  ctui_buf_add(&buf, stamp, strlen(stamp));
  ctui_buf_add(&buf, secret, strlen(secret));
  ctui_wm_md5_hex(buf.s ? buf.s : "", buf.len, out);
  free(buf.s);
}

/* `text` percent-encoded as encodeURIComponent() does into b */
static void enc(CTUI_BUF *buf, const char *text) {
  for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
    if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
        (*c >= '0' && *c <= '9') || strchr("-_.!~*'()", *c)) {
      ctui_buf_add(buf, (const char *)c, 1);
    }

    else {
      ctui_buf_printf(buf, "%%%02X", *c);
    }
  }
}

static void param(CTUI_BUF *buf, int *first, const char *key,
                  const char *value) {
  ctui_buf_add(buf, *first ? "?" : "&", 1);
  *first = 0;
  enc(buf, key);
  ctui_buf_add(buf, "=", 1);
  enc(buf, value);
}

char *ctui_wm_qobuz_url(const CTUI_WM_QOBUZ *qobuz, const char *method,
                        const CTUI_WM_QOBUZ_PARAM *qobuz_param, int count,
                        int sign, time_t now) {
  const char *slash = strchr(method, '/');
  if (!slash || slash == method || !slash[1] || strchr(slash + 1, '/')) {
    return NULL;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "%s%s", qobuz->api, method);
  int first = 1;

  for (int i = 0; i < count; i++) {
    param(&buf, &first, qobuz_param[i].k, qobuz_param[i].v);
  }

  if (sign) {
    char stamp[32];
    char sig[33];

    snprintf(stamp, sizeof stamp, "%lld", (long long)now);
    ctui_wm_qobuz_sign(method, qobuz_param, count, stamp, qobuz->secret, sig);
    param(&buf, &first, "request_ts", stamp);
    param(&buf, &first, "request_sig", sig);
  }

  return buf.s;
}

char *ctui_wm_qobuz_signin_url(const CTUI_WM_QOBUZ *qobuz,
                               const char *redirect) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "%s/signin/oauth", qobuz->web);
  int first = 1;

  param(&buf, &first, "ext_app_id", qobuz->app_id);
  param(&buf, &first, "redirect_url", redirect);
  return buf.s;
}

static int hexval(int ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

int ctui_wm_qobuz_code(const char *pasted, char *out, size_t cap) {
  while (*pasted == ' ' || *pasted == '\t') {
    pasted++;
  }

  const char *value = NULL;
  if (strchr(pasted, '?') || strchr(pasted, '=')) {
    /* Qobuz's sign-in sends code_autorisation (what the web player
     * reads); plain OAuth's code taken too */
    static const char *const names[] = {"code_autorisation=", "code="};
    for (int k = 0; k < 2 && !value; k++) {
      size_t nl = strlen(names[k]);
      for (const char *text = strchr(pasted, '?') ? strchr(pasted, '?') + 1
                                                  : pasted;
           *text && *text != '#'; text++) {
        if ((text == pasted || text[-1] == '?' || text[-1] == '&') &&
            !strncmp(text, names[k], nl)) {
          value = text + nl;
          break;
        }
      }
    }

    if (!value) {
      return -1;
    }
  }

  else {
    value = pasted;
  }

  size_t count = 0;
  for (const char *text = value; *text && !strchr("&# \t\r\n", *text); text++) {
    int ch = (unsigned char)*text;
    if (ch == '+' && value != pasted) {
      /* a query's '+' is a blank, as URLSearchParams (the web player's
       * reader) has it */
      ch = ' ';
    }

    else if (ch == '%' && hexval(text[1]) >= 0 && hexval(text[2]) >= 0) {
      ch = hexval(text[1]) * 16 + hexval(text[2]);
      text += 2;
    }

    if ((ch < 0x21 && ch != ' ') || ch == 0x7f || count + 1 >= cap) {
      return -1;
    }

    out[count++] = (char)ch;
  }

  out[count] = '\0';
  return count ? 0 : -1;
}

CTUI_JSON *ctui_wm_qobuz_reply(int status, const char *body, int *code,
                               char *err, size_t err_cap) {
  char perr[128];
  CTUI_JSON *json = body ? ctui_json_parse(body, perr, sizeof perr) : NULL;
  int http_code = status;

  if (json && json->type == CTUI_JSON_OBJECT &&
      !strcmp(ctui_json_str(ctui_json_get(json, "status"), ""), "error")) {
    http_code = ctui_json_int(ctui_json_get(json, "code"), status);
    snprintf(err, err_cap, "%d: %s", http_code,
             ctui_json_str(ctui_json_get(json, "message"), "an error"));
  }

  else if (status != 200) {
    snprintf(err, err_cap, "HTTP %d", status);
  }

  else if (!json || json->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "not a JSON object");
    http_code = 0;
  }

  else {
    if (code) {
      *code = 200;
    }

    return json;
  }

  ctui_json_free(json);
  if (code) {
    *code = http_code;
  }

  return NULL;
}

static CTUI_JSON *call(const CTUI_WM_QOBUZ *qobuz, int post, const char *method,
                       const CTUI_WM_QOBUZ_PARAM *qobuz_param, int count,
                       int sign, int *code, char *err, size_t err_cap) {
  if (code) {
    *code = -1;
  }

  char *url =
      ctui_wm_qobuz_url(qobuz, method, qobuz_param, count, sign, time(NULL));
  if (!url) {
    snprintf(err, err_cap, "%s: not a method", method);
    return NULL;
  }

  char app[96];
  char tok[1100];

  snprintf(app, sizeof app, "X-App-Id: %s", qobuz->app_id);
  snprintf(tok, sizeof tok, "X-User-Auth-Token: %s", qobuz->token);
  const char *hdr[] = {app, qobuz->token[0] ? tok : NULL, NULL};
  CSERVE_HTTP_REQ req = {
      .method = post ? "POST" : NULL,
      .url = url,
      .content_type = post ? "application/x-www-form-urlencoded" : NULL,
      .body = post ? "" : NULL,
      .headers = hdr,
      .timeout_ms = qobuz->timeout_ms ? qobuz->timeout_ms : 30000};
  CSERVE_HTTP_REPLY reply = {0};
  char nerr[256];
  CTUI_JSON *json = NULL;

  if (qobuz->net->http(&req, &reply, nerr, sizeof nerr) != 0) {
    /* the URL may hold a signature: name the method, not the URL */
    snprintf(err, err_cap, "%s: %s", method, nerr);
  }

  else {
    char rerr[256];
    json =
        ctui_wm_qobuz_reply(reply.status, reply.body, code, rerr, sizeof rerr);

    if (!json) {
      snprintf(err, err_cap, "%s: %s", method, rerr);
    }
  }

  free(reply.body);
  free(url);
  return json;
}

CTUI_JSON *ctui_wm_qobuz_get(const CTUI_WM_QOBUZ *qobuz, const char *method,
                             const CTUI_WM_QOBUZ_PARAM *qobuz_param, int count,
                             int sign, int *code, char *err, size_t err_cap) {
  return call(qobuz, 0, method, qobuz_param, count, sign, code, err, err_cap);
}

CTUI_JSON *ctui_wm_qobuz_post(const CTUI_WM_QOBUZ *qobuz, const char *method,
                              const CTUI_WM_QOBUZ_PARAM *qobuz_param, int count,
                              int sign, int *code, char *err, size_t err_cap) {
  return call(qobuz, 1, method, qobuz_param, count, sign, code, err, err_cap);
}

CTUI_JSON *ctui_wm_qobuz_get_signed(CTUI_WM_QOBUZ *qobuz, const char *method,
                                    const CTUI_WM_QOBUZ_PARAM *qobuz_param,
                                    int count, int *code, char *err,
                                    size_t err_cap) {
  int http_code;
  CTUI_JSON *json =
      call(qobuz, 0, method, qobuz_param, count, 1, &http_code, err, err_cap);
  /* the next candidate while the signature is refused, until one signed */
  int at = 0;

  for (int i = 0; i < qobuz->ncand; i++) {
    at = !strcmp(qobuz->cand[i], qobuz->secret) ? i : at;
  }

  while (!json && http_code == 400 && !qobuz->signs &&
         strstr(err, "request_sig") && at + 1 < qobuz->ncand) {
    at++;
    snprintf(qobuz->secret, sizeof qobuz->secret, "%s", qobuz->cand[at]);
    json =
        call(qobuz, 0, method, qobuz_param, count, 1, &http_code, err, err_cap);
  }

  if (json && !qobuz->signs) {
    qobuz->signs = at + 1;
  }

  if (code) {
    *code = http_code;
  }

  return json;
}
