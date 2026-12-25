/* explicit_bzero() is a GNU/BSD extension, not C11 */
#define _DEFAULT_SOURCE

#include "check.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_mail_token_clear(CTUI_WM_MAIL_TOKEN *token) {
  if (token->access) {
    explicit_bzero(token->access, strlen(token->access));
    free(token->access);
  }

  *token = (CTUI_WM_MAIL_TOKEN){0};
}

int ctui_wm_mail_login(const CTUI_WM_MAIL_ACCOUNT *account, const char *secret,
                       const char *scope, const CTUI_WM_MAIL_OAUTH *oauth,
                       int timeout_ms, CTUI_WM_MAIL_TOKEN *tok,
                       CTUI_WM_IMAPC *imapc, int *refreshed, int *rotated,
                       char *err, size_t err_cap) {
  const CTUI_WM_MAIL_SERVER *server = &account->in;
  if (strcmp(server->type, "imap") != 0) {
    snprintf(err, err_cap, "%s: not IMAP", server->type);
    return -1;
  }

  const char *pass = secret;
  if (server->auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    if (!oauth) {
      oauth = ctui_wm_mail_oauth_for(server->host);
    }

    if (!oauth) {
      snprintf(err, err_cap, "%s: no known OAuth2 provider", server->host);
      return -1;
    }

    if (!tok->access || tok->until - cserve_net_now() < 5 * 60 * 1000) {
      ctui_wm_mail_token_clear(tok);
      int expires = 0;
      int rot = 0;
      long started = cserve_net_now();

      if (ctui_wm_mail_oauth_refresh(oauth, secret, scope, timeout_ms,
                                     &tok->access, &expires, &rot, err,
                                     err_cap) != 0) {
        return -1;
      }

      tok->until = started + (long)expires * 1000;
      if (refreshed) {
        *refreshed = 1;
      }

      if (rotated) {
        *rotated = rot;
      }

      ctui_logf(E_INF, "[CTUI_WM:MAIL] - %s: an access token for %d s%s\n",
                account->id, expires,
                rot ? " (and a new refresh token, not kept)" : "");
    }

    pass = tok->access;
  }

  if (ctui_wm_imapc_open(imapc, server->host, server->port, server->tls,
                         timeout_ms, err, err_cap) != 0) {
    return -1;
  }

  if (ctui_wm_imapc_login(imapc, server->auth, server->user, pass, err,
                          err_cap) != 0) {
    /* a token the server refuses is no use next time either */
    if (server->auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
      ctui_wm_mail_token_clear(tok);
    }

    ctui_wm_imapc_close(imapc);
    return -1;
  }

  return 0;
}

void ctui_wm_mail_check(const CTUI_WM_MAIL_ACCOUNT *account, const char *secret,
                        const char *scope, const CTUI_WM_MAIL_OAUTH *oauth,
                        int timeout_ms, CTUI_WM_MAIL_CHECK *out) {
  memset(out, 0, sizeof *out);
  out->messages = out->unseen = -1;
  long started = cserve_net_now();
  CTUI_WM_MAIL_TOKEN tok = {0};
  CTUI_WM_IMAPC imapc;
  CTUI_WM_IMAPC_STATUS st;

  if (ctui_wm_mail_login(account, secret, scope, oauth, timeout_ms, &tok,
                         &imapc, &out->refreshed, &out->rotated, out->err,
                         sizeof out->err) == 0) {
    if (ctui_wm_imapc_status(&imapc, "INBOX", &st, out->err, sizeof out->err) ==
        0) {
      out->ok = 1;
      out->messages = st.messages;
      out->unseen = st.unseen;
    }

    ctui_wm_imapc_close(&imapc);
  }

  ctui_wm_mail_token_clear(&tok);
  out->ms = cserve_net_now() - started;
  ctui_logf(out->ok ? E_INF : E_WRN, "[CTUI_WM:MAIL] %s: %s", account->id,
            out->ok ? "checked" : out->err);
}
