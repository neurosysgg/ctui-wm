/* strncasecmp(), explicit_bzero() */
#define _DEFAULT_SOURCE

#include "imapc.h"

#include "b64.h"

#include "ctui.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* a long UID SEARCH answer is one line; a message is a literal */
#define LINE_MAX_BYTES (16u << 20)
#define LITERAL_MAX ((long long)64 << 20)

static void deadline(CTUI_WM_IMAPC *s) {
  ctui_wm_conn_deadline(s->conn, ctui_wm_net_now() + s->timeout_ms);
}

int ctui_wm_imapc_read(CTUI_WM_IMAPC *s, char *err, size_t err_cap) {
  s->in.len = 0;
  for (;;) {
    const char *line;
    ssize_t n = ctui_wm_conn_line(s->conn, &line, LINE_MAX_BYTES, err, err_cap);
    if (n < 0) {
      return -1;
    }
    long long lit = ctui_wm_imap_literal(line, (size_t)n);
    ctui_wm_buf_add(&s->in, line, (size_t)n);
    if (lit < 0) {
      return 0;
    }
    if (lit > LITERAL_MAX) {
      snprintf(err, err_cap, "a literal of %lld bytes", lit);
      return -1;
    }
    ctui_wm_buf_add(&s->in, "\r\n", 2);
    size_t at = s->in.len;
    if (s->in.cap - at <= (size_t)lit) {
      char *grown = realloc(s->in.s, at + (size_t)lit + 1);
      if (!grown) {
        snprintf(err, err_cap, "out of memory");
        return -1;
      }
      s->in.s = grown;
      s->in.cap = at + (size_t)lit + 1;
    }
    if (ctui_wm_conn_bytes(s->conn, s->in.s + at, (size_t)lit, err, err_cap) !=
        0) {
      return -1;
    }
    s->in.len += (size_t)lit;
    s->in.s[s->in.len] = '\0';
  }
}

/* the capabilities in a list of atoms (from index `from`) as s->caps */
static void set_caps(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_VAL *v, int from) {
  size_t o = 0;
  s->caps[o++] = ' ';
  for (int i = from; i < v->n; i++) {
    const char *c = ctui_wm_imap_str(&v->items[i]);
    size_t len = c ? strlen(c) : 0;
    if (!len || o + len + 2 > sizeof s->caps) {
      continue;
    }
    for (size_t k = 0; k < len; k++) {
      s->caps[o++] = (char)toupper((unsigned char)c[k]);
    }
    s->caps[o++] = ' ';
  }
  s->caps[o] = '\0';
}

/* what every response may bring: capabilities */
static void note(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r) {
  if (r->code.n > 0 && ctui_wm_imap_is(&r->code.items[0], "CAPABILITY")) {
    set_caps(s, &r->code, 1);
  } else if (!r->status[0] && r->data.n > 0 &&
             ctui_wm_imap_is(&r->data.items[0], "CAPABILITY")) {
    set_caps(s, &r->data, 1);
  }
}

int ctui_wm_imapc_has(const CTUI_WM_IMAPC *s, const char *cap) {
  char want[128];
  size_t n = strlen(cap);
  if (n + 3 > sizeof want) {
    return 0;
  }
  want[0] = ' ';
  for (size_t i = 0; i < n; i++) {
    want[i + 1] = (char)toupper((unsigned char)cap[i]);
  }
  want[n + 1] = ' ';
  want[n + 2] = '\0';
  return strstr(s->caps, want) != NULL;
}

static int send_all(CTUI_WM_IMAPC *s, const char *buf, size_t n, char *err,
                    size_t err_cap) {
  deadline(s);
  return ctui_wm_conn_write(s->conn, buf, n, err, err_cap);
}

/* responses read up to tag's: 0 for OK, -1 with why in err. A "+" gets
 * cont (NULL: an empty line, which cancels a SASL exchange) */
static int finish(CTUI_WM_IMAPC *s, const char *tag, const char *cont,
                  char *err, size_t err_cap) {
  for (;;) {
    deadline(s);
    if (ctui_wm_imapc_read(s, err, err_cap) != 0) {
      return -1;
    }
    CTUI_WM_IMAP_RESP r;
    if (ctui_wm_imap_parse(s->in.s, s->in.len, &r, err, err_cap) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:MAIL] %s: a response that doesn't parse: %s",
                s->host, err);
      return -1;
    }
    note(s, &r);
    if (!strcmp(r.tag, "+")) {
      ctui_wm_imap_free(&r);
      const char *line = cont ? cont : "";
      if (send_all(s, line, strlen(line), err, err_cap) != 0 ||
          send_all(s, "\r\n", 2, err, err_cap) != 0) {
        return -1;
      }
      cont = NULL;
      continue;
    }
    if (!strcmp(r.tag, tag)) {
      int ok = !strcmp(r.status, "OK");
      if (!ok) {
        snprintf(err, err_cap, "%s %s", r.status[0] ? r.status : "?", r.text);
      }
      ctui_wm_imap_free(&r);
      return ok ? 0 : -1;
    }
    if (!strcmp(r.tag, "*") && !strcmp(r.status, "BYE")) {
      snprintf(err, err_cap, "the server hung up: %s", r.text);
      ctui_wm_imap_free(&r);
      return -1;
    }
    if (s->untagged) {
      s->untagged(s, &r, s->ud);
    }
    ctui_wm_imap_free(&r);
  }
}

/* "aN VERB ..." sent (logged by its verb only); tag filled */
static int start(CTUI_WM_IMAPC *s, char *tag, size_t tag_cap, const char *cmd,
                 size_t n, char *err, size_t err_cap) {
  snprintf(tag, tag_cap, "a%u", ++s->tag);
  size_t verb = strcspn(cmd, " \r\n");
  ctui_logf(E_DBG, "[CTUI_WM:MAIL] %s: %s %.*s", s->host, tag, (int)verb, cmd);
  char head[80];
  int hl = snprintf(head, sizeof head, "%s ", tag);
  return send_all(s, head, (size_t)hl, err, err_cap) != 0 ||
                 send_all(s, cmd, n, err, err_cap) != 0 ||
                 send_all(s, "\r\n", 2, err, err_cap) != 0
             ? -1
             : 0;
}

int ctui_wm_imapc_cmd(CTUI_WM_IMAPC *s, char *err, size_t err_cap,
                      const char *fmt, ...) {
  CTUI_WM_BUF b = {0};
  va_list ap;
  va_start(ap, fmt);
  char small[1024];
  int n = vsnprintf(small, sizeof small, fmt, ap);
  va_end(ap);
  if (n < 0) {
    snprintf(err, err_cap, "a bad command");
    return -1;
  }
  if ((size_t)n >= sizeof small) {
    b.s = malloc((size_t)n + 1);
    if (!b.s) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
    va_start(ap, fmt);
    vsnprintf(b.s, (size_t)n + 1, fmt, ap);
    va_end(ap);
  }
  const char *cmd = b.s ? b.s : small;
  if (strpbrk(cmd, "\r\n")) {
    free(b.s);
    snprintf(err, err_cap, "a line break in a command");
    return -1;
  }
  char tag[16];
  int rc = start(s, tag, sizeof tag, cmd, (size_t)n, err, err_cap) == 0
               ? finish(s, tag, NULL, err, err_cap)
               : -1;
  free(b.s);
  return rc;
}

int ctui_wm_imapc_open(CTUI_WM_IMAPC *s, const char *host, int port,
                       CTUI_WM_MAIL_TLS tls, int timeout_ms, char *err,
                       size_t err_cap) {
  memset(s, 0, sizeof *s);
  snprintf(s->host, sizeof s->host, "%s", host);
  s->timeout_ms = timeout_ms;
  CTUI_WM_URL u = {.tls = tls == CTUI_WM_MAIL_TLS_ON, .path = "/"};
  if (snprintf(u.host, sizeof u.host, "%s", host) >= (int)sizeof u.host) {
    snprintf(err, err_cap, "%s: the host name is too long", host);
    return -1;
  }
  snprintf(u.port, sizeof u.port, "%d", port);
  s->conn = ctui_wm_conn_open(&u, ctui_wm_net_now() + timeout_ms, err,
                              err_cap);
  if (!s->conn) {
    return -1;
  }
  deadline(s);
  CTUI_WM_IMAP_RESP r;
  if (ctui_wm_imapc_read(s, err, err_cap) != 0 ||
      ctui_wm_imap_parse(s->in.s, s->in.len, &r, err, err_cap) != 0) {
    ctui_wm_imapc_close(s);
    return -1;
  }
  int ok = !strcmp(r.tag, "*") && !strcmp(r.status, "OK");
  if (!ok) {
    snprintf(err, err_cap, "%s: greeted with %s %s", host,
             r.status[0] ? r.status : r.tag, r.text);
  }
  note(s, &r);
  ctui_wm_imap_free(&r);
  if (!ok) {
    ctui_wm_imapc_close(s);
    return -1;
  }
  if (tls == CTUI_WM_MAIL_TLS_STARTTLS) {
    if (ctui_wm_imapc_cmd(s, err, err_cap, "STARTTLS") != 0 ||
        ctui_wm_conn_starttls(s->conn, host, err, err_cap) != 0) {
      ctui_wm_imapc_close(s);
      return -1;
    }
    s->caps[0] = '\0'; /* what came before TLS isn't to be trusted */
  }
  if (!s->caps[0] && ctui_wm_imapc_cmd(s, err, err_cap, "CAPABILITY") != 0) {
    ctui_wm_imapc_close(s);
    return -1;
  }
  return 0;
}

/* AUTHENTICATE mech with its one message (b64): 0, or -1 */
static int sasl(CTUI_WM_IMAPC *s, const char *mech, const char *b64,
                char *err, size_t err_cap) {
  char tag[16];
  CTUI_WM_BUF cmd = {0};
  int ir = ctui_wm_imapc_has(s, "SASL-IR");
  ctui_wm_buf_printf(&cmd, "AUTHENTICATE %s%s%s", mech, ir ? " " : "",
                     ir ? b64 : "");
  int rc = cmd.s ? start(s, tag, sizeof tag, cmd.s, cmd.len, err, err_cap)
                 : -1;
  if (cmd.s) {
    explicit_bzero(cmd.s, cmd.len);
    free(cmd.s);
  }
  /* with SASL-IR a "+" is the server's error (XOAUTH2's JSON): an empty
   * line gets the tagged NO */
  return rc == 0 ? finish(s, tag, ir ? NULL : b64, err, err_cap) : -1;
}

int ctui_wm_imapc_login(CTUI_WM_IMAPC *s, CTUI_WM_MAIL_AUTH auth,
                        const char *user, const char *secret, char *err,
                        size_t err_cap) {
  CTUI_WM_BUF raw = {0};
  const char *mech = NULL;
  if (auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    if (!ctui_wm_imapc_has(s, "AUTH=XOAUTH2")) {
      snprintf(err, err_cap, "%s: no XOAUTH2", s->host);
      return -1;
    }
    mech = "XOAUTH2";
    ctui_wm_buf_printf(&raw, "user=%s\001auth=Bearer %s\001\001", user,
                       secret);
  } else if (auth == CTUI_WM_MAIL_AUTH_PASSWORD &&
             ctui_wm_imapc_has(s, "AUTH=PLAIN")) {
    mech = "PLAIN";
    ctui_wm_buf_add(&raw, "\0", 1);
    ctui_wm_buf_add(&raw, user, strlen(user));
    ctui_wm_buf_add(&raw, "\0", 1);
    ctui_wm_buf_add(&raw, secret, strlen(secret));
  }
  int rc;
  if (mech) {
    char *b64 = raw.s ? ctui_wm_mail_b64_encode(raw.s, raw.len) : NULL;
    rc = b64 ? sasl(s, mech, b64, err, err_cap) : -1;
    if (!b64) {
      snprintf(err, err_cap, "out of memory");
    } else {
      explicit_bzero(b64, strlen(b64));
      free(b64);
    }
  } else if (auth != CTUI_WM_MAIL_AUTH_PASSWORD) {
    snprintf(err, err_cap, "%s: an unsupported way to log in", s->host);
    rc = -1;
  } else if (ctui_wm_imapc_has(s, "LOGINDISABLED")) {
    snprintf(err, err_cap, "%s: LOGIN disabled and no AUTH=PLAIN", s->host);
    rc = -1;
  } else {
    ctui_wm_buf_add(&raw, "LOGIN ", 6);
    char tag[16];
    int quoted = ctui_wm_imap_quote(&raw, user) == 0;
    ctui_wm_buf_add(&raw, " ", 1);
    if (!quoted || ctui_wm_imap_quote(&raw, secret) != 0) {
      snprintf(err, err_cap, "LOGIN can't send the user or password (8-bit)");
      rc = -1;
    } else {
      rc = start(s, tag, sizeof tag, raw.s, raw.len, err, err_cap) == 0
               ? finish(s, tag, NULL, err, err_cap)
               : -1;
    }
  }
  if (raw.s) {
    explicit_bzero(raw.s, raw.len);
    free(raw.s);
  }
  if (rc != 0) {
    return -1;
  }
  /* servers may offer more once logged in (and not say so in the OK) */
  if (!ctui_wm_imapc_has(s, "IMAP4REV1") && !ctui_wm_imapc_has(s, "IMAP4REV2")) {
    return ctui_wm_imapc_cmd(s, err, err_cap, "CAPABILITY");
  }
  return 0;
}

typedef struct {
  CTUI_WM_IMAPC_STATUS *st;
  CTUI_WM_IMAPC_UNTAGGED prev;
  void *prev_ud;
} STATUS_CB;

static void on_status(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, void *ud) {
  STATUS_CB *cb = ud;
  if (r->data.n >= 3 && ctui_wm_imap_is(&r->data.items[0], "STATUS")) {
    const CTUI_WM_IMAP_VAL *l = &r->data.items[2];
    cb->st->messages = ctui_wm_imap_num(ctui_wm_imap_item(l, "MESSAGES"));
    cb->st->unseen = ctui_wm_imap_num(ctui_wm_imap_item(l, "UNSEEN"));
    cb->st->uidnext = ctui_wm_imap_num(ctui_wm_imap_item(l, "UIDNEXT"));
    cb->st->uidvalidity =
        ctui_wm_imap_num(ctui_wm_imap_item(l, "UIDVALIDITY"));
  } else if (cb->prev) {
    cb->prev(s, r, cb->prev_ud);
  }
}

int ctui_wm_imapc_status(CTUI_WM_IMAPC *s, const char *mailbox,
                         CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap) {
  *st = (CTUI_WM_IMAPC_STATUS){-1, -1, -1, -1};
  CTUI_WM_BUF name = {0};
  if (ctui_wm_imap_quote(&name, mailbox) != 0) {
    free(name.s);
    snprintf(err, err_cap, "%s: a mailbox name to encode", mailbox);
    return -1;
  }
  STATUS_CB cb = {st, s->untagged, s->ud};
  s->untagged = on_status;
  s->ud = &cb;
  int rc = ctui_wm_imapc_cmd(s, err, err_cap,
                             "STATUS %s (MESSAGES UNSEEN UIDNEXT UIDVALIDITY)",
                             name.s);
  s->untagged = cb.prev;
  s->ud = cb.prev_ud;
  free(name.s);
  return rc;
}

void ctui_wm_imapc_close(CTUI_WM_IMAPC *s) {
  if (s->conn) {
    char err[128], tag[16];
    int keep = s->timeout_ms;
    s->timeout_ms = 2000;
    if (start(s, tag, sizeof tag, "LOGOUT", 6, err, sizeof err) == 0) {
      finish(s, tag, NULL, err, sizeof err);
    }
    s->timeout_ms = keep;
    ctui_wm_conn_close(s->conn);
  }
  free(s->in.s);
  memset(s, 0, sizeof *s);
}
