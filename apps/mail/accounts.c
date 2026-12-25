#include "accounts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy(char *dst, size_t cap, const char *text) {
  snprintf(dst, cap, "%s", text ? text : "");
}

static CTUI_WM_MAIL_AUTH auth(int method) {
  switch (method) {
  case 2:
  case 3:
  case 4:
    return CTUI_WM_MAIL_AUTH_PASSWORD;
  case 10:
    return CTUI_WM_MAIL_AUTH_OAUTH2;
  case 1:
    return CTUI_WM_MAIL_AUTH_NONE;
  default:
    return CTUI_WM_MAIL_AUTH_OTHER;
  }
}

static int hexdig(char ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

static CTUI_WM_MAIL_TLS tls(int socket_type) {
  return socket_type == 3   ? CTUI_WM_MAIL_TLS_ON
         : socket_type == 2 ? CTUI_WM_MAIL_TLS_STARTTLS
                            : CTUI_WM_MAIL_TLS_NONE;
}

/* mail.server.KEY: 0, or -1 if it's none (Local Folders) or not there */
static int incoming(const CTUI_WM_PREFS *prefs, const char *key,
                    CTUI_WM_MAIL_SERVER *server) {
  const char *type = ctui_wm_prefs_getf(prefs, "mail.server.%s.type", key);
  const char *host = ctui_wm_prefs_getf(prefs, "mail.server.%s.hostname", key);

  if (!type || !host || !host[0] || !strcmp(type, "none")) {
    return -1;
  }

  copy(server->type, sizeof server->type, type);
  copy(server->host, sizeof server->host, host);
  server->tls = tls(ctui_wm_prefs_int(
      ctui_wm_prefs_getf(prefs, "mail.server.%s.socketType", key), 0));
  int pop = !strcmp(type, "pop3");
  int dflt = server->tls == CTUI_WM_MAIL_TLS_ON ? (pop ? 995 : 993)
                                                : (pop ? 110 : 143);

  server->port = ctui_wm_prefs_int(
      ctui_wm_prefs_getf(prefs, "mail.server.%s.port", key), dflt);
  server->method = ctui_wm_prefs_int(
      ctui_wm_prefs_getf(prefs, "mail.server.%s.authMethod", key), 3);
  server->auth = auth(server->method);
  copy(server->user, sizeof server->user,
       ctui_wm_prefs_getf(prefs, "mail.server.%s.userName", key));

  return 0;
}

/* mail.smtpserver.KEY: 0, or -1 if it isn't there */
static int outgoing(const CTUI_WM_PREFS *prefs, const char *key,
                    CTUI_WM_MAIL_SERVER *server) {
  const char *host =
      ctui_wm_prefs_getf(prefs, "mail.smtpserver.%s.hostname", key);
  if (!host) {
    return -1;
  }

  copy(server->type, sizeof server->type, "smtp");
  copy(server->host, sizeof server->host, host);
  /* socketType since Thunderbird 128 or so, try_ssl before */
  const char *st =
      ctui_wm_prefs_getf(prefs, "mail.smtpserver.%s.socketType", key);

  if (!st) {
    st = ctui_wm_prefs_getf(prefs, "mail.smtpserver.%s.try_ssl", key);
  }

  server->tls = tls(ctui_wm_prefs_int(st, 0));
  server->port = ctui_wm_prefs_int(
      ctui_wm_prefs_getf(prefs, "mail.smtpserver.%s.port", key),
      server->tls == CTUI_WM_MAIL_TLS_ON ? 465 : 587);
  server->method = ctui_wm_prefs_int(
      ctui_wm_prefs_getf(prefs, "mail.smtpserver.%s.authMethod", key), 3);
  server->auth = auth(server->method);
  copy(server->user, sizeof server->user,
       ctui_wm_prefs_getf(prefs, "mail.smtpserver.%s.username", key));

  return 0;
}

/* an fcc_folder URI's mailbox ("imap://me%40x.de@imap.x.de/Sent%20Items"
 * -> "Sent Items") into out; "" if it isn't an imap:// one (Local
 * Folders' "mailbox://...") */
static void fcc_folder(const char *uri, char *out, size_t cap) {
  out[0] = '\0';
  if (!uri || strncmp(uri, "imap://", 7) != 0) {
    return;
  }

  const char *path = strchr(uri + 7, '/');
  if (!path) {
    return;
  }

  size_t off = 0;
  for (const char *c = path + 1; *c && off + 1 < cap; c++) {
    int hi;
    int lo;

    if (*c == '%' && (hi = hexdig(c[1])) >= 0 && (lo = hexdig(c[2])) >= 0) {
      out[off++] = (char)(hi << 4 | lo);
      c += 2;
    }

    else {
      out[off++] = *c;
    }
  }

  out[off] = '\0';
}

/* the first item of a comma-separated list into out */
static void first(const char *list, char *out, size_t cap) {
  list += strspn(list, " ");
  size_t len = strcspn(list, ", ");

  snprintf(out, cap, "%.*s", (int)(len < cap ? len : cap - 1), list);
}

int ctui_wm_mail_accounts(const CTUI_WM_PREFS *prefs,
                          CTUI_WM_MAIL_ACCOUNT **out, int *count) {
  *out = NULL;
  *count = 0;
  const char *list = ctui_wm_prefs_get(prefs, "mail.accountmanager.accounts");

  if (!list) {
    return 0;
  }

  /* split at commas and spaces alike (below): room for as many */
  size_t max = 1;
  for (const char *c = list; *c; c++) {
    max += *c == ',' || *c == ' ';
  }

  CTUI_WM_MAIL_ACCOUNT *account = calloc(max, sizeof *account);
  if (!account) {
    return -1;
  }

  int slot = 0;
  for (const char *c = list; *c;) {
    c += strspn(c, ", ");
    size_t len = strcspn(c, ", ");

    if (!len) {
      break;
    }

    CTUI_WM_MAIL_ACCOUNT *acc = &account[slot];
    memset(acc, 0, sizeof *acc);
    snprintf(acc->id, sizeof acc->id, "%.*s",
             (int)(len < sizeof acc->id ? len : sizeof acc->id - 1), c);
    c += len;
    const char *server =
        ctui_wm_prefs_getf(prefs, "mail.account.%s.server", acc->id);

    if (!server || incoming(prefs, server, &acc->in) != 0) {
      continue;
    }

    copy(acc->name, sizeof acc->name,
         ctui_wm_prefs_getf(prefs, "mail.server.%s.name", server));
    const char *ids =
        ctui_wm_prefs_getf(prefs, "mail.account.%s.identities", acc->id);
    char id[64] = "";

    if (ids) {
      first(ids, id, sizeof id);
    }

    const char *smtp = NULL;
    acc->fcc = 1;

    if (id[0]) {
      const char *fcc = ctui_wm_prefs_getf(prefs, "mail.identity.%s.fcc", id);
      acc->fcc = !fcc || strcmp(fcc, "false") != 0;
      fcc_folder(ctui_wm_prefs_getf(prefs, "mail.identity.%s.fcc_folder", id),
                 acc->fcc_folder, sizeof acc->fcc_folder);
      copy(acc->email, sizeof acc->email,
           ctui_wm_prefs_getf(prefs, "mail.identity.%s.useremail", id));
      copy(acc->full_name, sizeof acc->full_name,
           ctui_wm_prefs_getf(prefs, "mail.identity.%s.fullName", id));
      smtp = ctui_wm_prefs_getf(prefs, "mail.identity.%s.smtpServer", id);

      if (!smtp || !smtp[0]) {
        smtp = ctui_wm_prefs_get(prefs, "mail.smtp.defaultserver");
      }
    }

    if (smtp && smtp[0]) {
      outgoing(prefs, smtp, &acc->smtp);
    }

    if (!acc->name[0]) {
      copy(acc->name, sizeof acc->name, acc->email[0] ? acc->email : acc->id);
    }

    slot++;
  }

  *out = account;
  *count = slot;
  return 0;
}

const char *ctui_wm_mail_tls_name(CTUI_WM_MAIL_TLS mail_tls) {
  return mail_tls == CTUI_WM_MAIL_TLS_ON         ? "TLS"
         : mail_tls == CTUI_WM_MAIL_TLS_STARTTLS ? "STARTTLS"
                                                 : "plain";
}

const char *ctui_wm_mail_auth_name(CTUI_WM_MAIL_AUTH mail_auth) {
  return mail_auth == CTUI_WM_MAIL_AUTH_PASSWORD ? "password"
         : mail_auth == CTUI_WM_MAIL_AUTH_OAUTH2 ? "OAuth2"
         : mail_auth == CTUI_WM_MAIL_AUTH_NONE   ? "none"
                                                 : "unsupported";
}
