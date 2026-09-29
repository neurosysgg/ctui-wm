/* explicit_bzero() is a GNU/BSD extension, not C11 */
#define _DEFAULT_SOURCE

#include "check.h"

#include "imapc.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_mail_check(const CTUI_WM_MAIL_ACCOUNT *a, const char *secret,
                        const char *scope, const CTUI_WM_MAIL_OAUTH *o,
                        int timeout_ms, CTUI_WM_MAIL_CHECK *out) {
  memset(out, 0, sizeof *out);
  out->messages = out->unseen = -1;
  long t0 = ctui_wm_net_now();
  const CTUI_WM_MAIL_SERVER *s = &a->in;
  char *access = NULL;
  if (strcmp(s->type, "imap") != 0) {
    snprintf(out->err, sizeof out->err, "%s: not IMAP", s->type);
    return;
  }
  if (s->auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    if (!o) {
      o = ctui_wm_mail_oauth_for(s->host);
    }
    int expires = 0;
    if (!o) {
      snprintf(out->err, sizeof out->err, "%s: no known OAuth2 provider",
               s->host);
    } else if (ctui_wm_mail_oauth_refresh(o, secret, scope, timeout_ms,
                                          &access, &expires, &out->rotated,
                                          out->err, sizeof out->err) == 0) {
      out->refreshed = 1;
      ctui_logf(E_INF,
                "[CTUI_WM:MAIL] %s: an access token for %d s%s", a->id,
                expires, out->rotated ? " (and a new refresh token, not kept)"
                                      : "");
    }
    if (!access) {
      out->ms = ctui_wm_net_now() - t0;
      return;
    }
  }
  CTUI_WM_IMAPC c;
  CTUI_WM_IMAPC_STATUS st;
  if (ctui_wm_imapc_open(&c, s->host, s->port, s->tls, timeout_ms, out->err,
                         sizeof out->err) == 0) {
    if (ctui_wm_imapc_login(&c, s->auth, s->user, access ? access : secret,
                            out->err, sizeof out->err) == 0 &&
        ctui_wm_imapc_status(&c, "INBOX", &st, out->err, sizeof out->err) ==
            0) {
      out->ok = 1;
      out->messages = st.messages;
      out->unseen = st.unseen;
    }
    ctui_wm_imapc_close(&c);
  }
  if (access) {
    explicit_bzero(access, strlen(access));
    free(access);
  }
  out->ms = ctui_wm_net_now() - t0;
  ctui_logf(out->ok ? E_INF : E_WRN, "[CTUI_WM:MAIL] %s: %s", a->id,
            out->ok ? "checked" : out->err);
}
