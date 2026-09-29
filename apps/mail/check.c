/* explicit_bzero() is a GNU/BSD extension, not C11 */
#define _DEFAULT_SOURCE

#include "check.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_mail_token_clear(CTUI_WM_MAIL_TOKEN *t) {
  if (t->access) {
    explicit_bzero(t->access, strlen(t->access));
    free(t->access);
  }
  *t = (CTUI_WM_MAIL_TOKEN){0};
}

int ctui_wm_mail_login(const CTUI_WM_MAIL_ACCOUNT *a, const char *secret,
                       const char *scope, const CTUI_WM_MAIL_OAUTH *o,
                       int timeout_ms, CTUI_WM_MAIL_TOKEN *tok,
                       CTUI_WM_IMAPC *c, int *refreshed, int *rotated,
                       char *err, size_t err_cap) {
  const CTUI_WM_MAIL_SERVER *s = &a->in;
  if (strcmp(s->type, "imap") != 0) {
    snprintf(err, err_cap, "%s: not IMAP", s->type);
    return -1;
  }
  const char *pass = secret;
  if (s->auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    if (!o) {
      o = ctui_wm_mail_oauth_for(s->host);
    }
    if (!o) {
      snprintf(err, err_cap, "%s: no known OAuth2 provider", s->host);
      return -1;
    }
    if (!tok->access || tok->until - ctui_wm_net_now() < 5 * 60 * 1000) {
      ctui_wm_mail_token_clear(tok);
      int expires = 0, rot = 0;
      long t0 = ctui_wm_net_now();
      if (ctui_wm_mail_oauth_refresh(o, secret, scope, timeout_ms, &tok->access,
                                     &expires, &rot, err, err_cap) != 0) {
        return -1;
      }
      tok->until = t0 + (long)expires * 1000;
      if (refreshed) {
        *refreshed = 1;
      }
      if (rotated) {
        *rotated = rot;
      }
      ctui_logf(E_INF, "[CTUI_WM:MAIL] - %s: an access token for %d s%s\n",
                a->id, expires,
                rot ? " (and a new refresh token, not kept)" : "");
    }
    pass = tok->access;
  }
  if (ctui_wm_imapc_open(c, s->host, s->port, s->tls, timeout_ms, err,
                         err_cap) != 0) {
    return -1;
  }
  if (ctui_wm_imapc_login(c, s->auth, s->user, pass, err, err_cap) != 0) {
    /* a token the server refuses is no use next time either */
    if (s->auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
      ctui_wm_mail_token_clear(tok);
    }
    ctui_wm_imapc_close(c);
    return -1;
  }
  return 0;
}

void ctui_wm_mail_check(const CTUI_WM_MAIL_ACCOUNT *a, const char *secret,
                        const char *scope, const CTUI_WM_MAIL_OAUTH *o,
                        int timeout_ms, CTUI_WM_MAIL_CHECK *out) {
  memset(out, 0, sizeof *out);
  out->messages = out->unseen = -1;
  long t0 = ctui_wm_net_now();
  CTUI_WM_MAIL_TOKEN tok = {0};
  CTUI_WM_IMAPC c;
  CTUI_WM_IMAPC_STATUS st;
  if (ctui_wm_mail_login(a, secret, scope, o, timeout_ms, &tok, &c,
                         &out->refreshed, &out->rotated, out->err,
                         sizeof out->err) == 0) {
    if (ctui_wm_imapc_status(&c, "INBOX", &st, out->err, sizeof out->err) ==
        0) {
      out->ok = 1;
      out->messages = st.messages;
      out->unseen = st.unseen;
    }
    ctui_wm_imapc_close(&c);
  }
  ctui_wm_mail_token_clear(&tok);
  out->ms = ctui_wm_net_now() - t0;
  ctui_logf(out->ok ? E_INF : E_WRN, "[CTUI_WM:MAIL] %s: %s", a->id,
            out->ok ? "checked" : out->err);
}
