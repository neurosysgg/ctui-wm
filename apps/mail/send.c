#define _DEFAULT_SOURCE /* explicit_bzero(), gethostname() */
#include "send.h"

#include "smtpc.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* what EHLO says we are: the machine's name when it's a full one, else
 * an address literal (RFC 5321 4.1.4) */
static void helo_name(char *out, size_t cap) {
  char host[256] = "";
  if (gethostname(host, sizeof host - 1) == 0 && strchr(host, '.') &&
      host[0] != '.') {
    snprintf(out, cap, "%s", host);
  } else {
    snprintf(out, cap, "[127.0.0.1]");
  }
}

void ctui_wm_mail_send(CTUI_WM_MAIL_SEND *s) {
  const CTUI_WM_MAIL_SERVER *srv = &s->a->smtp;
  long t0 = ctui_wm_net_now();
  int timeout = s->timeout_ms > 0 ? s->timeout_ms : 30000;
  s->ok = 0;
  s->err[0] = s->reply[0] = '\0';
  if (!srv->type[0]) {
    snprintf(s->err, sizeof s->err, "%s has no outgoing server",
             s->a->name);
    return;
  }
  char *token = NULL;
  const char *secret = s->secret ? s->secret : "";
  if (srv->auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    const CTUI_WM_MAIL_OAUTH *o =
        s->oauth ? s->oauth : ctui_wm_mail_oauth_for(srv->host);
    int expires = 0, rotated = 0;
    if (!o) {
      snprintf(s->err, sizeof s->err, "%s: no OAuth2 provider known",
               srv->host);
      return;
    }
    if (ctui_wm_mail_oauth_refresh(o, secret, s->scope ? s->scope : "",
                                   timeout, &token, &expires, &rotated,
                                   s->err, sizeof s->err) != 0) {
      return;
    }
    secret = token;
  }
  char helo[256];
  helo_name(helo, sizeof helo);
  CTUI_WM_SMTPC c;
  const char *user = srv->user[0] ? srv->user : s->a->email;
  if (ctui_wm_smtpc_open(&c, srv->host, srv->port, srv->tls, helo, timeout,
                         s->err, sizeof s->err) == 0) {
    if (ctui_wm_smtpc_login(&c, srv->auth, user, secret, s->err,
                            sizeof s->err) == 0 &&
        ctui_wm_smtpc_send(&c, s->a->email, (const char *const *)s->b->rcpt,
                           s->b->nrcpt, s->b->msg, s->b->len, s->err,
                           sizeof s->err) == 0) {
      s->ok = 1;
      snprintf(s->reply, sizeof s->reply, "%s%s%s", c.last.enh,
               c.last.enh[0] ? " " : "", c.last.text);
    }
    ctui_wm_smtpc_close(&c);
  }
  if (token) {
    explicit_bzero(token, strlen(token));
    free(token);
  }
  s->ms = ctui_wm_net_now() - t0;
  ctui_logf(E_INF, "[CTUI_WM:MAIL] - sent through %s:%d: %s (%ld ms)\n",
            srv->host, srv->port, s->ok ? "ok" : "failed", s->ms);
}
