#define _DEFAULT_SOURCE /* explicit_bzero() */
#include "smtpc.h"

#include "b64.h"

#include "json/buf.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_MAX_SMTP 4096

static void deadline(CTUI_WM_SMTPC *smtp) {
  cserve_conn_deadline(smtp->conn, cserve_net_now() + smtp->timeout_ms);
}

/* the next whole reply into smtp->last: 0, or -1 with why in err */
static int reply(CTUI_WM_SMTPC *smtp, char *err, size_t err_cap) {
  memset(&smtp->last, 0, sizeof smtp->last);
  deadline(smtp);

  for (;;) {
    const char *line;
    if (cserve_conn_line(smtp->conn, &line, LINE_MAX_SMTP, err, err_cap) < 0) {
      return -1;
    }

    int rc = ctui_wm_smtp_reply_line(&smtp->last, line, err, err_cap);
    if (rc < 0) {
      return -1;
    }

    if (rc == 1) {
      return 0;
    }
  }
}

/* the reply's words as the error: "HOST: 550 5.1.1 text" */
static int refused(CTUI_WM_SMTPC *smtp, const char *what, char *err,
                   size_t err_cap) {
  char text[512];
  snprintf(text, sizeof text, "%s", smtp->last.text);

  for (char *c = text; *c; c++) {
    *c = *c == '\n' ? ' ' : *c;
  }

  snprintf(err, err_cap, "%s: %s: %d%s%s %s", smtp->host, what, smtp->last.code,
           smtp->last.enh[0] ? " " : "", smtp->last.enh, text);
  return -1;
}

/* a command line (without CRLF) sent, its reply read: 0 when the reply's
 * code is in [lo, hi], else -1 with it in err (what: its name there) */
static int cmd(CTUI_WM_SMTPC *smtp, const char *what, int lo, int hi, char *err,
               size_t err_cap, const char *line, size_t len) {
  deadline(smtp);
  memset(&smtp->last, 0, sizeof smtp->last); /* code 0: the connection failed */
  char *buf = malloc(len + 2);

  if (!buf) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  memcpy(buf, line, len);
  memcpy(buf + len, "\r\n", 2);
  int w = cserve_conn_write(smtp->conn, buf, len + 2, err, err_cap);

  explicit_bzero(buf, len + 2);
  free(buf);

  if (w != 0 || reply(smtp, err, err_cap) != 0) {
    return -1;
  }

  if (smtp->last.code < lo || smtp->last.code > hi) {
    return refused(smtp, what, err, err_cap);
  }

  return 0;
}

static int cmdf(CTUI_WM_SMTPC *smtp, const char *what, int lo, int hi,
                char *err, size_t err_cap, const char *fmt, ...)
    __attribute__((format(printf, 7, 8)));
static int cmdf(CTUI_WM_SMTPC *smtp, const char *what, int lo, int hi,
                char *err, size_t err_cap, const char *fmt, ...) {
  char line[1024];
  va_list ap;
  va_start(ap, fmt);
  int written = vsnprintf(line, sizeof line, fmt, ap);

  va_end(ap);
  if (written < 0 || (size_t)written >= sizeof line) {
    snprintf(err, err_cap, "%s: the command is too long", what);
    return -1;
  }

  return cmd(smtp, what, lo, hi, err, err_cap, line, (size_t)written);
}

static int ehlo(CTUI_WM_SMTPC *smtp, const char *helo, char *err,
                size_t err_cap) {
  if (cmdf(smtp, "EHLO", 250, 250, err, err_cap, "EHLO %s", helo) != 0) {
    return -1;
  }

  ctui_wm_smtp_caps(&smtp->last, &smtp->caps);
  return 0;
}

int ctui_wm_smtpc_open(CTUI_WM_SMTPC *smtp, const char *host, int port,
                       CTUI_WM_MAIL_TLS tls, const char *helo, int timeout_ms,
                       char *err, size_t err_cap) {
  memset(smtp, 0, sizeof *smtp);
  snprintf(smtp->host, sizeof smtp->host, "%s", host);
  smtp->timeout_ms = timeout_ms;
  CSERVE_URL url = {.tls = tls == CTUI_WM_MAIL_TLS_ON, .path = "/"};

  if (snprintf(url.host, sizeof url.host, "%s", host) >= (int)sizeof url.host) {
    snprintf(err, err_cap, "%s: the host name is too long", host);
    return -1;
  }

  snprintf(url.port, sizeof url.port, "%d", port);
  smtp->conn =
      cserve_conn_open(&url, cserve_net_now() + timeout_ms, err, err_cap);

  if (!smtp->conn) {
    return -1;
  }

  if (reply(smtp, err, err_cap) != 0) {
    ctui_wm_smtpc_close(smtp);
    return -1;
  }

  if (smtp->last.code != 220) {
    refused(smtp, "greeted with", err, err_cap);
    ctui_wm_smtpc_close(smtp);
    return -1;
  }

  if (ehlo(smtp, helo, err, err_cap) != 0) {
    ctui_wm_smtpc_close(smtp);
    return -1;
  }

  if (tls == CTUI_WM_MAIL_TLS_STARTTLS) {
    if (!smtp->caps.starttls) {
      snprintf(err, err_cap,
               "%s: no STARTTLS offered (not sending in the "
               "clear)",
               host);
      ctui_wm_smtpc_close(smtp);
      return -1;
    }

    if (cmdf(smtp, "STARTTLS", 220, 220, err, err_cap, "STARTTLS") != 0 ||
        cserve_conn_starttls(smtp->conn, host, err, err_cap) != 0 ||
        ehlo(smtp, helo, err, err_cap) != 0) {
      ctui_wm_smtpc_close(smtp);
      return -1;
    }
  }

  return 0;
}

/* AUTH mech with its initial response (b64): 235, or -1. A 334 challenge
 * to XOAUTH2 is the server's error in JSON: an empty line answers it,
 * then the failure comes. */
static int sasl(CTUI_WM_SMTPC *smtp, const char *mech, const char *b64,
                char *err, size_t err_cap) {
  CTUI_BUF line = {0};
  ctui_buf_printf(&line, "AUTH %s %s", mech, b64);

  if (!line.s) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  int rc = cmd(smtp, "AUTH", 235, 334, err, err_cap, line.s, line.len);
  explicit_bzero(line.s, line.len);
  free(line.s);

  if (rc == 0 && smtp->last.code == 334) {
    return cmd(smtp, "AUTH", 235, 235, err, err_cap, "", 0);
  }

  if (rc == 0 && smtp->last.code != 235) {
    return refused(smtp, "AUTH", err, err_cap);
  }

  return rc;
}

/* AUTH LOGIN: the user, then the password, each on its own 334 */
static int login(CTUI_WM_SMTPC *smtp, const char *user, const char *secret,
                 char *err, size_t err_cap) {
  char *url = ctui_wm_mail_b64_encode(user, strlen(user));
  char *cur = ctui_wm_mail_b64_encode(secret, strlen(secret));
  int rc = -1;

  if (!url || !cur) {
    snprintf(err, err_cap, "out of memory");
  }

  else if (cmdf(smtp, "AUTH", 334, 334, err, err_cap, "AUTH LOGIN") == 0 &&
           cmd(smtp, "AUTH", 334, 334, err, err_cap, url, strlen(url)) == 0 &&
           cmd(smtp, "AUTH", 235, 235, err, err_cap, cur, strlen(cur)) == 0) {
    rc = 0;
  }

  if (cur) {
    explicit_bzero(cur, strlen(cur));
  }

  free(url);
  free(cur);
  return rc;
}

int ctui_wm_smtpc_login(CTUI_WM_SMTPC *smtp, CTUI_WM_MAIL_AUTH auth,
                        const char *user, const char *secret, char *err,
                        size_t err_cap) {
  if (auth == CTUI_WM_MAIL_AUTH_NONE) {
    return 0;
  }

  CTUI_BUF raw = {0};
  const char *mech = NULL;

  if (auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    if (!(smtp->caps.auth & CTUI_WM_SMTP_AUTH_XOAUTH2)) {
      snprintf(err, err_cap, "%s: no XOAUTH2", smtp->host);
      return -1;
    }

    mech = "XOAUTH2";
    ctui_buf_printf(&raw, "user=%s\001auth=Bearer %s\001\001", user, secret);
  }

  else if (auth != CTUI_WM_MAIL_AUTH_PASSWORD) {
    snprintf(err, err_cap, "%s: an unsupported way to log in", smtp->host);
    return -1;
  }

  else if (smtp->caps.auth & CTUI_WM_SMTP_AUTH_PLAIN) {
    mech = "PLAIN";
    ctui_buf_add(&raw, "\0", 1);
    ctui_buf_add(&raw, user, strlen(user));
    ctui_buf_add(&raw, "\0", 1);
    ctui_buf_add(&raw, secret, strlen(secret));
  }

  else if (smtp->caps.auth & CTUI_WM_SMTP_AUTH_LOGIN) {
    return login(smtp, user, secret, err, err_cap);
  }

  else {
    snprintf(err, err_cap, "%s: offers no way to log in with a password",
             smtp->host);
    return -1;
  }

  char *b64 = raw.s ? ctui_wm_mail_b64_encode(raw.s, raw.len) : NULL;
  if (raw.s) {
    explicit_bzero(raw.s, raw.len);
    free(raw.s);
  }

  if (!b64) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  int rc = sasl(smtp, mech, b64, err, err_cap);
  explicit_bzero(b64, strlen(b64));
  free(b64);

  return rc;
}

int ctui_wm_smtpc_send(CTUI_WM_SMTPC *smtp, const char *from,
                       const char *const *rcpts, int nrcpt, const char *msg,
                       size_t text_len, char *err, size_t err_cap) {
  if (nrcpt <= 0) {
    snprintf(err, err_cap, "no recipients");
    return -1;
  }

  if (smtp->caps.size && (long long)text_len > smtp->caps.size) {
    snprintf(err, err_cap, "%s: takes %lld bytes at most, the mail is %zu",
             smtp->host, smtp->caps.size, text_len);
    return -1;
  }

  int utf8 = ctui_wm_smtp_8bit(from, strlen(from));
  for (int i = 0; i < nrcpt; i++) {
    utf8 |= ctui_wm_smtp_8bit(rcpts[i], strlen(rcpts[i]));
  }

  if (utf8 && !smtp->caps.smtputf8) {
    snprintf(err, err_cap,
             "%s: an address with non-ASCII letters, and the "
             "server has no SMTPUTF8",
             smtp->host);
    return -1;
  }

  int eight = ctui_wm_smtp_8bit(msg, text_len);
  char params[64] = "";

  if (smtp->caps.size) {
    snprintf(params, sizeof params, " SIZE=%zu", text_len);
  }

  if (eight && smtp->caps.eightbit) {
    strncat(params, " BODY=8BITMIME", sizeof params - strlen(params) - 1);
  }

  if (utf8) {
    strncat(params, " SMTPUTF8", sizeof params - strlen(params) - 1);
  }

  if (cmdf(smtp, "MAIL FROM", 250, 250, err, err_cap, "MAIL FROM:<%s>%s", from,
           params) != 0) {
    return -1;
  }

  CTUI_BUF bad = {0};
  for (int i = 0; i < nrcpt; i++) {
    char why[512];
    if (cmdf(smtp, "RCPT TO", 250, 251, why, sizeof why, "RCPT TO:<%s>",
             rcpts[i]) == 0) {
      continue;
    }

    if (!smtp->last.code) {
      /* the connection itself failed */
      snprintf(err, err_cap, "%s", why);
      free(bad.s);
      return -1;
    }

    char *text = strstr(why, "RCPT TO: ");
    ctui_buf_printf(&bad, "%s<%s> refused (%s)", bad.len ? "; " : "", rcpts[i],
                    text ? text + 9 : why);
  }

  if (bad.len) {
    snprintf(err, err_cap, "%s: %s", smtp->host, bad.s);
    free(bad.s);
    char ignore[128];

    cmdf(smtp, "RSET", 250, 250, ignore, sizeof ignore, "RSET");
    return -1;
  }

  if (cmdf(smtp, "DATA", 354, 354, err, err_cap, "DATA") != 0) {
    return -1;
  }

  size_t dir_len;
  char *data = ctui_wm_smtp_data(msg, text_len, &dir_len);

  if (!data) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  /* a big mail: its own deadline, a second per 64 KiB on top */
  cserve_conn_deadline(smtp->conn, cserve_net_now() + smtp->timeout_ms +
                                       (long)(dir_len >> 16) * 1000);
  int w = cserve_conn_write(smtp->conn, data, dir_len, err, err_cap);

  free(data);
  if (w != 0 || reply(smtp, err, err_cap) != 0) {
    return -1;
  }

  if (smtp->last.code != 250) {
    return refused(smtp, "DATA", err, err_cap);
  }

  return 0;
}

void ctui_wm_smtpc_close(CTUI_WM_SMTPC *smtp) {
  if (smtp->conn) {
    cserve_conn_deadline(smtp->conn, cserve_net_now() + 1000);
    char err[128];

    if (cserve_conn_write(smtp->conn, "QUIT\r\n", 6, err, sizeof err) == 0) {
      reply(smtp, err, sizeof err);
    }

    cserve_conn_close(smtp->conn);
  }

  memset(smtp, 0, sizeof *smtp);
}
