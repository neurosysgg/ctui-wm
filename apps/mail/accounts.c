#include "accounts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy(char *dst, size_t cap, const char *s) {
  snprintf(dst, cap, "%s", s ? s : "");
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

static int hexdig(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

static CTUI_WM_MAIL_TLS tls(int socket_type) {
  return socket_type == 3   ? CTUI_WM_MAIL_TLS_ON
         : socket_type == 2 ? CTUI_WM_MAIL_TLS_STARTTLS
                            : CTUI_WM_MAIL_TLS_NONE;
}

/* mail.server.KEY: 0, or -1 if it's none (Local Folders) or not there */
static int incoming(const CTUI_WM_PREFS *p, const char *key,
                    CTUI_WM_MAIL_SERVER *s) {
  const char *type = ctui_wm_prefs_getf(p, "mail.server.%s.type", key);
  const char *host = ctui_wm_prefs_getf(p, "mail.server.%s.hostname", key);
  if (!type || !host || !host[0] || !strcmp(type, "none")) {
    return -1;
  }
  copy(s->type, sizeof s->type, type);
  copy(s->host, sizeof s->host, host);
  s->tls = tls(ctui_wm_prefs_int(
      ctui_wm_prefs_getf(p, "mail.server.%s.socketType", key), 0));
  int pop = !strcmp(type, "pop3");
  int dflt =
      s->tls == CTUI_WM_MAIL_TLS_ON ? (pop ? 995 : 993) : (pop ? 110 : 143);
  s->port = ctui_wm_prefs_int(ctui_wm_prefs_getf(p, "mail.server.%s.port", key),
                              dflt);
  s->method = ctui_wm_prefs_int(
      ctui_wm_prefs_getf(p, "mail.server.%s.authMethod", key), 3);
  s->auth = auth(s->method);
  copy(s->user, sizeof s->user,
       ctui_wm_prefs_getf(p, "mail.server.%s.userName", key));
  return 0;
}

/* mail.smtpserver.KEY: 0, or -1 if it isn't there */
static int outgoing(const CTUI_WM_PREFS *p, const char *key,
                    CTUI_WM_MAIL_SERVER *s) {
  const char *host = ctui_wm_prefs_getf(p, "mail.smtpserver.%s.hostname", key);
  if (!host) {
    return -1;
  }
  copy(s->type, sizeof s->type, "smtp");
  copy(s->host, sizeof s->host, host);
  /* socketType since Thunderbird 128 or so, try_ssl before */
  const char *st = ctui_wm_prefs_getf(p, "mail.smtpserver.%s.socketType", key);
  if (!st) {
    st = ctui_wm_prefs_getf(p, "mail.smtpserver.%s.try_ssl", key);
  }
  s->tls = tls(ctui_wm_prefs_int(st, 0));
  s->port =
      ctui_wm_prefs_int(ctui_wm_prefs_getf(p, "mail.smtpserver.%s.port", key),
                        s->tls == CTUI_WM_MAIL_TLS_ON ? 465 : 587);
  s->method = ctui_wm_prefs_int(
      ctui_wm_prefs_getf(p, "mail.smtpserver.%s.authMethod", key), 3);
  s->auth = auth(s->method);
  copy(s->user, sizeof s->user,
       ctui_wm_prefs_getf(p, "mail.smtpserver.%s.username", key));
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
  size_t o = 0;
  for (const char *c = path + 1; *c && o + 1 < cap; c++) {
    int hi, lo;
    if (*c == '%' && (hi = hexdig(c[1])) >= 0 && (lo = hexdig(c[2])) >= 0) {
      out[o++] = (char)(hi << 4 | lo);
      c += 2;
    } else {
      out[o++] = *c;
    }
  }
  out[o] = '\0';
}

/* the first item of a comma-separated list into out */
static void first(const char *list, char *out, size_t cap) {
  list += strspn(list, " ");
  size_t n = strcspn(list, ", ");
  snprintf(out, cap, "%.*s", (int)(n < cap ? n : cap - 1), list);
}

int ctui_wm_mail_accounts(const CTUI_WM_PREFS *p, CTUI_WM_MAIL_ACCOUNT **out,
                          int *n) {
  *out = NULL;
  *n = 0;
  const char *list = ctui_wm_prefs_get(p, "mail.accountmanager.accounts");
  if (!list) {
    return 0;
  }
  /* split at commas and spaces alike (below): room for as many */
  size_t max = 1;
  for (const char *c = list; *c; c++) {
    max += *c == ',' || *c == ' ';
  }
  CTUI_WM_MAIL_ACCOUNT *a = calloc(max, sizeof *a);
  if (!a) {
    return -1;
  }
  int k = 0;
  for (const char *c = list; *c;) {
    c += strspn(c, ", ");
    size_t len = strcspn(c, ", ");
    if (!len) {
      break;
    }
    CTUI_WM_MAIL_ACCOUNT *acc = &a[k];
    memset(acc, 0, sizeof *acc);
    snprintf(acc->id, sizeof acc->id, "%.*s",
             (int)(len < sizeof acc->id ? len : sizeof acc->id - 1), c);
    c += len;
    const char *server =
        ctui_wm_prefs_getf(p, "mail.account.%s.server", acc->id);
    if (!server || incoming(p, server, &acc->in) != 0) {
      continue;
    }
    copy(acc->name, sizeof acc->name,
         ctui_wm_prefs_getf(p, "mail.server.%s.name", server));
    const char *ids =
        ctui_wm_prefs_getf(p, "mail.account.%s.identities", acc->id);
    char id[64] = "";
    if (ids) {
      first(ids, id, sizeof id);
    }
    const char *smtp = NULL;
    acc->fcc = 1;
    if (id[0]) {
      const char *fcc = ctui_wm_prefs_getf(p, "mail.identity.%s.fcc", id);
      acc->fcc = !fcc || strcmp(fcc, "false") != 0;
      fcc_folder(ctui_wm_prefs_getf(p, "mail.identity.%s.fcc_folder", id),
                 acc->fcc_folder, sizeof acc->fcc_folder);
      copy(acc->email, sizeof acc->email,
           ctui_wm_prefs_getf(p, "mail.identity.%s.useremail", id));
      copy(acc->full_name, sizeof acc->full_name,
           ctui_wm_prefs_getf(p, "mail.identity.%s.fullName", id));
      smtp = ctui_wm_prefs_getf(p, "mail.identity.%s.smtpServer", id);
      if (!smtp || !smtp[0]) {
        smtp = ctui_wm_prefs_get(p, "mail.smtp.defaultserver");
      }
    }
    if (smtp && smtp[0]) {
      outgoing(p, smtp, &acc->smtp);
    }
    if (!acc->name[0]) {
      copy(acc->name, sizeof acc->name, acc->email[0] ? acc->email : acc->id);
    }
    k++;
  }
  *out = a;
  *n = k;
  return 0;
}

const char *ctui_wm_mail_tls_name(CTUI_WM_MAIL_TLS t) {
  return t == CTUI_WM_MAIL_TLS_ON         ? "TLS"
         : t == CTUI_WM_MAIL_TLS_STARTTLS ? "STARTTLS"
                                          : "plain";
}

const char *ctui_wm_mail_auth_name(CTUI_WM_MAIL_AUTH a) {
  return a == CTUI_WM_MAIL_AUTH_PASSWORD ? "password"
         : a == CTUI_WM_MAIL_AUTH_OAUTH2 ? "OAuth2"
         : a == CTUI_WM_MAIL_AUTH_NONE   ? "none"
                                         : "unsupported";
}
