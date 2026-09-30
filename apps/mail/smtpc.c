#define _DEFAULT_SOURCE /* explicit_bzero() */
#include "smtpc.h"

#include "b64.h"

#include "base/json.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_MAX_SMTP 4096

static void deadline(CTUI_WM_SMTPC *s) {
  ctui_wm_conn_deadline(s->conn, ctui_wm_net_now() + s->timeout_ms);
}

/* the next whole reply into s->last: 0, or -1 with why in err */
static int reply(CTUI_WM_SMTPC *s, char *err, size_t err_cap) {
  memset(&s->last, 0, sizeof s->last);
  deadline(s);
  for (;;) {
    const char *line;
    if (ctui_wm_conn_line(s->conn, &line, LINE_MAX_SMTP, err, err_cap) < 0) {
      return -1;
    }
    int r = ctui_wm_smtp_reply_line(&s->last, line, err, err_cap);
    if (r < 0) {
      return -1;
    }
    if (r == 1) {
      return 0;
    }
  }
}

/* the reply's words as the error: "HOST: 550 5.1.1 text" */
static int refused(CTUI_WM_SMTPC *s, const char *what, char *err,
                   size_t err_cap) {
  char text[512];
  snprintf(text, sizeof text, "%s", s->last.text);
  for (char *c = text; *c; c++) {
    *c = *c == '\n' ? ' ' : *c;
  }
  snprintf(err, err_cap, "%s: %s: %d%s%s %s", s->host, what, s->last.code,
           s->last.enh[0] ? " " : "", s->last.enh, text);
  return -1;
}

/* a command line (without CRLF) sent, its reply read: 0 when the reply's
 * code is in [lo, hi], else -1 with it in err (what: its name there) */
static int cmd(CTUI_WM_SMTPC *s, const char *what, int lo, int hi, char *err,
               size_t err_cap, const char *line, size_t n) {
  deadline(s);
  memset(&s->last, 0, sizeof s->last); /* code 0: the connection failed */
  char *buf = malloc(n + 2);
  if (!buf) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  memcpy(buf, line, n);
  memcpy(buf + n, "\r\n", 2);
  int w = ctui_wm_conn_write(s->conn, buf, n + 2, err, err_cap);
  explicit_bzero(buf, n + 2);
  free(buf);
  if (w != 0 || reply(s, err, err_cap) != 0) {
    return -1;
  }
  if (s->last.code < lo || s->last.code > hi) {
    return refused(s, what, err, err_cap);
  }
  return 0;
}

static int cmdf(CTUI_WM_SMTPC *s, const char *what, int lo, int hi, char *err,
                size_t err_cap, const char *fmt, ...)
    __attribute__((format(printf, 7, 8)));
static int cmdf(CTUI_WM_SMTPC *s, const char *what, int lo, int hi, char *err,
                size_t err_cap, const char *fmt, ...) {
  char line[1024];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= sizeof line) {
    snprintf(err, err_cap, "%s: the command is too long", what);
    return -1;
  }
  return cmd(s, what, lo, hi, err, err_cap, line, (size_t)n);
}

static int ehlo(CTUI_WM_SMTPC *s, const char *helo, char *err,
                size_t err_cap) {
  if (cmdf(s, "EHLO", 250, 250, err, err_cap, "EHLO %s", helo) != 0) {
    return -1;
  }
  ctui_wm_smtp_caps(&s->last, &s->caps);
  return 0;
}

int ctui_wm_smtpc_open(CTUI_WM_SMTPC *s, const char *host, int port,
                       CTUI_WM_MAIL_TLS tls, const char *helo, int timeout_ms,
                       char *err, size_t err_cap) {
  memset(s, 0, sizeof *s);
  snprintf(s->host, sizeof s->host, "%s", host);
  s->timeout_ms = timeout_ms;
  CTUI_WM_URL u = {.tls = tls == CTUI_WM_MAIL_TLS_ON, .path = "/"};
  if (snprintf(u.host, sizeof u.host, "%s", host) >= (int)sizeof u.host) {
    snprintf(err, err_cap, "%s: the host name is too long", host);
    return -1;
  }
  snprintf(u.port, sizeof u.port, "%d", port);
  s->conn = ctui_wm_conn_open(&u, ctui_wm_net_now() + timeout_ms, err, err_cap);
  if (!s->conn) {
    return -1;
  }
  if (reply(s, err, err_cap) != 0) {
    ctui_wm_smtpc_close(s);
    return -1;
  }
  if (s->last.code != 220) {
    refused(s, "greeted with", err, err_cap);
    ctui_wm_smtpc_close(s);
    return -1;
  }
  if (ehlo(s, helo, err, err_cap) != 0) {
    ctui_wm_smtpc_close(s);
    return -1;
  }
  if (tls == CTUI_WM_MAIL_TLS_STARTTLS) {
    if (!s->caps.starttls) {
      snprintf(err, err_cap, "%s: no STARTTLS offered (not sending in the "
                             "clear)",
               host);
      ctui_wm_smtpc_close(s);
      return -1;
    }
    if (cmdf(s, "STARTTLS", 220, 220, err, err_cap, "STARTTLS") != 0 ||
        ctui_wm_conn_starttls(s->conn, host, err, err_cap) != 0 ||
        ehlo(s, helo, err, err_cap) != 0) {
      ctui_wm_smtpc_close(s);
      return -1;
    }
  }
  return 0;
}

/* AUTH mech with its initial response (b64): 235, or -1. A 334 challenge
 * to XOAUTH2 is the server's error in JSON: an empty line answers it,
 * then the failure comes. */
static int sasl(CTUI_WM_SMTPC *s, const char *mech, const char *b64,
                char *err, size_t err_cap) {
  CTUI_WM_BUF line = {0};
  ctui_wm_buf_printf(&line, "AUTH %s %s", mech, b64);
  if (!line.s) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  int rc = cmd(s, "AUTH", 235, 334, err, err_cap, line.s, line.len);
  explicit_bzero(line.s, line.len);
  free(line.s);
  if (rc == 0 && s->last.code == 334) {
    return cmd(s, "AUTH", 235, 235, err, err_cap, "", 0);
  }
  if (rc == 0 && s->last.code != 235) {
    return refused(s, "AUTH", err, err_cap);
  }
  return rc;
}

/* AUTH LOGIN: the user, then the password, each on its own 334 */
static int login(CTUI_WM_SMTPC *s, const char *user, const char *secret,
                 char *err, size_t err_cap) {
  char *u = ctui_wm_mail_b64_encode(user, strlen(user));
  char *p = ctui_wm_mail_b64_encode(secret, strlen(secret));
  int rc = -1;
  if (!u || !p) {
    snprintf(err, err_cap, "out of memory");
  } else if (cmdf(s, "AUTH", 334, 334, err, err_cap, "AUTH LOGIN") == 0 &&
             cmd(s, "AUTH", 334, 334, err, err_cap, u, strlen(u)) == 0 &&
             cmd(s, "AUTH", 235, 235, err, err_cap, p, strlen(p)) == 0) {
    rc = 0;
  }
  if (p) {
    explicit_bzero(p, strlen(p));
  }
  free(u);
  free(p);
  return rc;
}

int ctui_wm_smtpc_login(CTUI_WM_SMTPC *s, CTUI_WM_MAIL_AUTH auth,
                        const char *user, const char *secret, char *err,
                        size_t err_cap) {
  if (auth == CTUI_WM_MAIL_AUTH_NONE) {
    return 0;
  }
  CTUI_WM_BUF raw = {0};
  const char *mech = NULL;
  if (auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    if (!(s->caps.auth & CTUI_WM_SMTP_AUTH_XOAUTH2)) {
      snprintf(err, err_cap, "%s: no XOAUTH2", s->host);
      return -1;
    }
    mech = "XOAUTH2";
    ctui_wm_buf_printf(&raw, "user=%s\001auth=Bearer %s\001\001", user, secret);
  } else if (auth != CTUI_WM_MAIL_AUTH_PASSWORD) {
    snprintf(err, err_cap, "%s: an unsupported way to log in", s->host);
    return -1;
  } else if (s->caps.auth & CTUI_WM_SMTP_AUTH_PLAIN) {
    mech = "PLAIN";
    ctui_wm_buf_add(&raw, "\0", 1);
    ctui_wm_buf_add(&raw, user, strlen(user));
    ctui_wm_buf_add(&raw, "\0", 1);
    ctui_wm_buf_add(&raw, secret, strlen(secret));
  } else if (s->caps.auth & CTUI_WM_SMTP_AUTH_LOGIN) {
    return login(s, user, secret, err, err_cap);
  } else {
    snprintf(err, err_cap, "%s: offers no way to log in with a password",
             s->host);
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
  int rc = sasl(s, mech, b64, err, err_cap);
  explicit_bzero(b64, strlen(b64));
  free(b64);
  return rc;
}

int ctui_wm_smtpc_send(CTUI_WM_SMTPC *s, const char *from,
                       const char *const *rcpts, int nrcpt, const char *msg,
                       size_t n, char *err, size_t err_cap) {
  if (nrcpt <= 0) {
    snprintf(err, err_cap, "no recipients");
    return -1;
  }
  if (s->caps.size && (long long)n > s->caps.size) {
    snprintf(err, err_cap, "%s: takes %lld bytes at most, the mail is %zu",
             s->host, s->caps.size, n);
    return -1;
  }
  int utf8 = ctui_wm_smtp_8bit(from, strlen(from));
  for (int i = 0; i < nrcpt; i++) {
    utf8 |= ctui_wm_smtp_8bit(rcpts[i], strlen(rcpts[i]));
  }
  if (utf8 && !s->caps.smtputf8) {
    snprintf(err, err_cap, "%s: an address with non-ASCII letters, and the "
                           "server has no SMTPUTF8",
             s->host);
    return -1;
  }
  int eight = ctui_wm_smtp_8bit(msg, n);
  char params[64] = "";
  if (s->caps.size) {
    snprintf(params, sizeof params, " SIZE=%zu", n);
  }
  if (eight && s->caps.eightbit) {
    strncat(params, " BODY=8BITMIME", sizeof params - strlen(params) - 1);
  }
  if (utf8) {
    strncat(params, " SMTPUTF8", sizeof params - strlen(params) - 1);
  }
  if (cmdf(s, "MAIL FROM", 250, 250, err, err_cap, "MAIL FROM:<%s>%s", from,
           params) != 0) {
    return -1;
  }
  CTUI_WM_BUF bad = {0};
  for (int i = 0; i < nrcpt; i++) {
    char why[512];
    if (cmdf(s, "RCPT TO", 250, 251, why, sizeof why, "RCPT TO:<%s>",
             rcpts[i]) == 0) {
      continue;
    }
    if (!s->last.code) { /* the connection itself failed */
      snprintf(err, err_cap, "%s", why);
      free(bad.s);
      return -1;
    }
    char *text = strstr(why, "RCPT TO: ");
    ctui_wm_buf_printf(&bad, "%s<%s> refused (%s)", bad.len ? "; " : "",
                       rcpts[i], text ? text + 9 : why);
  }
  if (bad.len) {
    snprintf(err, err_cap, "%s: %s", s->host, bad.s);
    free(bad.s);
    char ignore[128];
    cmdf(s, "RSET", 250, 250, ignore, sizeof ignore, "RSET");
    return -1;
  }
  if (cmdf(s, "DATA", 354, 354, err, err_cap, "DATA") != 0) {
    return -1;
  }
  size_t dn;
  char *data = ctui_wm_smtp_data(msg, n, &dn);
  if (!data) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  /* a big mail: its own deadline, a second per 64 KiB on top */
  ctui_wm_conn_deadline(s->conn, ctui_wm_net_now() + s->timeout_ms +
                                     (long)(dn >> 16) * 1000);
  int w = ctui_wm_conn_write(s->conn, data, dn, err, err_cap);
  free(data);
  if (w != 0 || reply(s, err, err_cap) != 0) {
    return -1;
  }
  if (s->last.code != 250) {
    return refused(s, "DATA", err, err_cap);
  }
  return 0;
}

void ctui_wm_smtpc_close(CTUI_WM_SMTPC *s) {
  if (s->conn) {
    ctui_wm_conn_deadline(s->conn, ctui_wm_net_now() + 1000);
    char err[128];
    if (ctui_wm_conn_write(s->conn, "QUIT\r\n", 6, err, sizeof err) == 0) {
      reply(s, err, sizeof err);
    }
    ctui_wm_conn_close(s->conn);
  }
  memset(s, 0, sizeof *s);
}
