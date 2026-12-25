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
  }

  else {
    snprintf(out, cap, "[127.0.0.1]");
  }
}

void ctui_wm_mail_send(CTUI_WM_MAIL_SEND *mail_send) {
  const CTUI_WM_MAIL_SERVER *server = &mail_send->a->smtp;
  long started = cserve_net_now();
  int timeout = mail_send->timeout_ms > 0 ? mail_send->timeout_ms : 30000;

  mail_send->ok = 0;
  mail_send->err[0] = mail_send->reply[0] = '\0';

  if (!server->type[0]) {
    snprintf(mail_send->err, sizeof mail_send->err, "%s has no outgoing server",
             mail_send->a->name);
    return;
  }

  char *token = NULL;
  const char *secret = mail_send->secret ? mail_send->secret : "";

  if (server->auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    const CTUI_WM_MAIL_OAUTH *mail_oauth =
        mail_send->oauth ? mail_send->oauth
                         : ctui_wm_mail_oauth_for(server->host);
    int expires = 0;
    int rotated = 0;

    if (!mail_oauth) {
      snprintf(mail_send->err, sizeof mail_send->err,
               "%s: no OAuth2 provider known", server->host);
      return;
    }

    if (ctui_wm_mail_oauth_refresh(
            mail_oauth, secret, mail_send->scope ? mail_send->scope : "",
            timeout, &token, &expires, &rotated, mail_send->err,
            sizeof mail_send->err) != 0) {
      return;
    }

    secret = token;
  }

  char helo[256];
  helo_name(helo, sizeof helo);
  CTUI_WM_SMTPC smtpc;
  const char *user = server->user[0] ? server->user : mail_send->a->email;

  if (ctui_wm_smtpc_open(&smtpc, server->host, server->port, server->tls, helo,
                         timeout, mail_send->err, sizeof mail_send->err) == 0) {
    if (ctui_wm_smtpc_login(&smtpc, server->auth, user, secret, mail_send->err,
                            sizeof mail_send->err) == 0 &&
        ctui_wm_smtpc_send(&smtpc, mail_send->a->email,
                           (const char *const *)mail_send->b->rcpt,
                           mail_send->b->nrcpt, mail_send->b->msg,
                           mail_send->b->len, mail_send->err,
                           sizeof mail_send->err) == 0) {
      mail_send->ok = 1;
      snprintf(mail_send->reply, sizeof mail_send->reply, "%s%s%s",
               smtpc.last.enh, smtpc.last.enh[0] ? " " : "", smtpc.last.text);
    }

    ctui_wm_smtpc_close(&smtpc);
  }

  if (token) {
    explicit_bzero(token, strlen(token));
    free(token);
  }

  mail_send->ms = cserve_net_now() - started;
  ctui_logf(E_INF, "[CTUI_WM:MAIL] - sent through %s:%d: %s (%ld ms)\n",
            server->host, server->port, mail_send->ok ? "ok" : "failed",
            mail_send->ms);
}
