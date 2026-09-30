/* strncasecmp(), explicit_bzero() */
#define _DEFAULT_SOURCE

#include "imapc.h"

#include "b64.h"
#include "mime.h"

#include "ctui.h"

#include <ctype.h>
#include <errno.h>
#include <poll.h>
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

/* what every response may bring: capabilities, a COPYUID */
static void note(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r) {
  if (r->code.n > 0 && ctui_wm_imap_is(&r->code.items[0], "CAPABILITY")) {
    set_caps(s, &r->code, 1);
  } else if (r->code.n == 4 && ctui_wm_imap_is(&r->code.items[0], "COPYUID")) {
    const char *src = ctui_wm_imap_str(&r->code.items[2]);
    const char *dst = ctui_wm_imap_str(&r->code.items[3]);
    long long v = ctui_wm_imap_num(&r->code.items[1]);
    if (src && dst && v > 0) {
      s->copy_validity = v;
      s->copy_src.len = s->copy_dst.len = 0;
      ctui_wm_buf_add(&s->copy_src, src, strlen(src));
      ctui_wm_buf_add(&s->copy_dst, dst, strlen(dst));
    }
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
      ctui_logf(E_WRN,
                "[CTUI_WM:MAIL] - %s: a response that doesn't parse: %s\n",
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
  ctui_logf(E_DBG, "[CTUI_WM:MAIL] - %s: %s %.*s\n", s->host, tag, (int)verb,
            cmd);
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
  s->conn = ctui_wm_conn_open(&u, ctui_wm_net_now() + timeout_ms, err, err_cap);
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
static int sasl(CTUI_WM_IMAPC *s, const char *mech, const char *b64, char *err,
                size_t err_cap) {
  char tag[16];
  CTUI_WM_BUF cmd = {0};
  int ir = ctui_wm_imapc_has(s, "SASL-IR");
  ctui_wm_buf_printf(&cmd, "AUTHENTICATE %s%s%s", mech, ir ? " " : "",
                     ir ? b64 : "");
  int rc = cmd.s ? start(s, tag, sizeof tag, cmd.s, cmd.len, err, err_cap) : -1;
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
    ctui_wm_buf_printf(&raw, "user=%s\001auth=Bearer %s\001\001", user, secret);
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
  if (!ctui_wm_imapc_has(s, "IMAP4REV1") &&
      !ctui_wm_imapc_has(s, "IMAP4REV2")) {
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
    cb->st->uidvalidity = ctui_wm_imap_num(ctui_wm_imap_item(l, "UIDVALIDITY"));
  } else if (cb->prev) {
    cb->prev(s, r, cb->prev_ud);
  }
}

int ctui_wm_imapc_status(CTUI_WM_IMAPC *s, const char *mailbox,
                         CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap) {
  *st = (CTUI_WM_IMAPC_STATUS){-1, -1, -1, -1, -1};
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

/* --- EXAMINE, SEARCH, FETCH --- */

/* one command with its own untagged handler in front of the session's */
typedef struct {
  CTUI_WM_IMAPC_UNTAGGED prev;
  void *prev_ud;
  void *out;
} CHAIN;

static int chained(CTUI_WM_IMAPC *s, CTUI_WM_IMAPC_UNTAGGED fn, CHAIN *c,
                   char *err, size_t err_cap, const char *cmd) {
  c->prev = s->untagged;
  c->prev_ud = s->ud;
  s->untagged = fn;
  s->ud = c;
  int rc = ctui_wm_imapc_cmd(s, err, err_cap, "%s", cmd);
  s->untagged = c->prev;
  s->ud = c->prev_ud;
  return rc;
}

static void pass(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, CHAIN *c) {
  if (c->prev) {
    c->prev(s, r, c->prev_ud);
  }
}

static void on_examine(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, void *ud) {
  CHAIN *c = ud;
  CTUI_WM_IMAPC_STATUS *st = c->out;
  if (r->code.n >= 2) {
    if (ctui_wm_imap_is(&r->code.items[0], "UIDNEXT")) {
      st->uidnext = ctui_wm_imap_num(&r->code.items[1]);
    } else if (ctui_wm_imap_is(&r->code.items[0], "UIDVALIDITY")) {
      st->uidvalidity = ctui_wm_imap_num(&r->code.items[1]);
    } else if (ctui_wm_imap_is(&r->code.items[0], "HIGHESTMODSEQ")) {
      st->modseq = ctui_wm_imap_num(&r->code.items[1]);
    }
  } else if (r->code.n == 1 && ctui_wm_imap_is(&r->code.items[0], "NOMODSEQ")) {
    st->modseq = 0;
  } else if (r->data.n >= 2 && ctui_wm_imap_is(&r->data.items[1], "EXISTS")) {
    st->messages = ctui_wm_imap_num(&r->data.items[0]);
  }
  pass(s, r, c);
}

/* a mailbox name quoted into a command after verb: a new string, or NULL
 * (why in err) */
static char *with_mailbox(const char *verb, const char *mailbox, char *err,
                          size_t err_cap) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, verb, strlen(verb));
  ctui_wm_buf_add(&b, " ", 1);
  if (ctui_wm_imap_quote(&b, mailbox) != 0) {
    free(b.s);
    snprintf(err, err_cap, "%s: a mailbox name to encode", mailbox);
    return NULL;
  }
  return b.s;
}

static int open_box(CTUI_WM_IMAPC *s, const char *verb, const char *mailbox,
                    CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap) {
  *st = (CTUI_WM_IMAPC_STATUS){-1, -1, -1, -1, -1};
  char *cmd = with_mailbox(verb, mailbox, err, err_cap);
  if (!cmd) {
    return -1;
  }
  CHAIN c = {.out = st};
  int rc = chained(s, on_examine, &c, err, err_cap, cmd);
  free(cmd);
  return rc;
}

int ctui_wm_imapc_examine(CTUI_WM_IMAPC *s, const char *mailbox,
                          CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap) {
  return open_box(s, "EXAMINE", mailbox, st, err, err_cap);
}

int ctui_wm_imapc_select(CTUI_WM_IMAPC *s, const char *mailbox,
                         CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap) {
  return open_box(s, "SELECT", mailbox, st, err, err_cap);
}

typedef struct {
  unsigned *uids;
  int n, cap, oom;
} UIDS;

/* ESEARCH's answer (RFC 4731): * ESEARCH (TAG "a3") UID ALL 4:9,12 */
static void on_esearch(const CTUI_WM_IMAP_RESP *r, UIDS *u) {
  for (int i = 1; i + 1 < r->data.n; i++) {
    if (ctui_wm_imap_is(&r->data.items[i], "ALL")) {
      const char *set = ctui_wm_imap_str(&r->data.items[i + 1]);
      unsigned *all;
      int n;
      if (!set ||
          ctui_wm_imap_set_parse(set, CTUI_WM_IMAPC_MAX_UIDS, &all, &n) != 0) {
        u->oom = 1; /* a set that isn't one, or too big: failed */
        return;
      }
      free(u->uids);
      u->uids = all;
      u->n = u->cap = n;
      return;
    }
  }
}

static void on_search(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, void *ud) {
  CHAIN *c = ud;
  UIDS *u = c->out;
  if (r->data.n >= 1 && ctui_wm_imap_is(&r->data.items[0], "ESEARCH")) {
    on_esearch(r, u);
    return;
  }
  if (r->data.n < 1 || !ctui_wm_imap_is(&r->data.items[0], "SEARCH")) {
    pass(s, r, c);
    return;
  }
  for (int i = 1; i < r->data.n; i++) {
    long long v = ctui_wm_imap_num(&r->data.items[i]);
    if (v <= 0 || v > 0xFFFFFFFFll) {
      continue;
    }
    if (u->n == u->cap) {
      int cap = u->cap ? u->cap * 2 : 64;
      unsigned *g = realloc(u->uids, (size_t)cap * sizeof *g);
      if (!g) {
        u->oom = 1;
        return;
      }
      u->uids = g;
      u->cap = cap;
    }
    u->uids[u->n++] = (unsigned)v;
  }
}

static int cmp_uid(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}

int ctui_wm_imapc_search(CTUI_WM_IMAPC *s, const char *criteria,
                         unsigned **uids, int *n, char *err, size_t err_cap) {
  *uids = NULL;
  *n = 0;
  char cmd[512];
  snprintf(cmd, sizeof cmd, "UID SEARCH %s%s",
           ctui_wm_imapc_has(s, "ESEARCH") ? "RETURN (ALL) " : "", criteria);
  UIDS u = {0};
  CHAIN c = {.out = &u};
  if (chained(s, on_search, &c, err, err_cap, cmd) != 0 || u.oom) {
    if (u.oom) {
      snprintf(err, err_cap, "a search answer too big or broken");
    }
    free(u.uids);
    return -1;
  }
  if (u.n) {
    qsort(u.uids, (size_t)u.n, sizeof *u.uids, cmp_uid);
  }
  *uids = u.uids;
  *n = u.n;
  return 0;
}

/* a command sent in pieces, the literal ones as {N+} where the server
 * takes those (LITERAL+; LITERAL- up to 4096 bytes), else as {N} after
 * which the server's "+" is waited for; tag filled. Responses meanwhile go
 * to the untagged handler. 0, or -1 */
typedef struct {
  const char *s;
  size_t n;
  int literal;
} SEG;

static int wait_cont(CTUI_WM_IMAPC *s, const char *tag, char *err,
                     size_t err_cap) {
  for (;;) {
    deadline(s);
    CTUI_WM_IMAP_RESP r;
    if (ctui_wm_imapc_read(s, err, err_cap) != 0 ||
        ctui_wm_imap_parse(s->in.s, s->in.len, &r, err, err_cap) != 0) {
      return -1;
    }
    note(s, &r);
    int rc = 1;
    if (!strcmp(r.tag, "+")) {
      rc = 0;
    } else if (!strcmp(r.tag, tag) ||
               (!strcmp(r.tag, "*") && !strcmp(r.status, "BYE"))) {
      snprintf(err, err_cap, "%s %s", r.status[0] ? r.status : "?", r.text);
      rc = -1;
    } else if (s->untagged) {
      s->untagged(s, &r, s->ud);
    }
    ctui_wm_imap_free(&r);
    if (rc <= 0) {
      return rc;
    }
  }
}

static int send_segs(CTUI_WM_IMAPC *s, const SEG *seg, int n, char *tag,
                     size_t tag_cap, char *err, size_t err_cap) {
  snprintf(tag, tag_cap, "a%u", ++s->tag);
  size_t verb = strcspn(seg[0].s, " ");
  ctui_logf(E_DBG, "[CTUI_WM:MAIL] - %s: %s %.*s\n", s->host, tag, (int)verb,
            seg[0].s);
  char head[80];
  int hl = snprintf(head, sizeof head, "%s ", tag);
  if (send_all(s, head, (size_t)hl, err, err_cap) != 0) {
    return -1;
  }
  int plus = ctui_wm_imapc_has(s, "LITERAL+");
  int minus = ctui_wm_imapc_has(s, "LITERAL-");
  for (int i = 0; i < n; i++) {
    if (seg[i].literal) {
      int nonsync = plus || (minus && seg[i].n <= 4096);
      char lit[40];
      int ll = snprintf(lit, sizeof lit, "{%zu%s}\r\n", seg[i].n,
                        nonsync ? "+" : "");
      if (send_all(s, lit, (size_t)ll, err, err_cap) != 0 ||
          (!nonsync && wait_cont(s, tag, err, err_cap) != 0)) {
        return -1;
      }
    }
    if (send_all(s, seg[i].s, seg[i].n, err, err_cap) != 0) {
      return -1;
    }
  }
  return send_all(s, "\r\n", 2, err, err_cap);
}

int ctui_wm_imapc_search_q(CTUI_WM_IMAPC *s, const CTUI_WM_QUERY *q,
                           unsigned **uids, int *n, char *err, size_t err_cap) {
  *uids = NULL;
  *n = 0;
  if (!q->n) {
    snprintf(err, err_cap, "nothing to search for");
    return -1;
  }
  /* the words between literals as plain text, each literal a piece */
  CTUI_WM_BUF text = {0};
  size_t *cut = calloc((size_t)q->n * 2 + 2, sizeof *cut);
  SEG *seg = calloc((size_t)q->n * 2 + 2, sizeof *seg);
  if (!cut || !seg) {
    free(cut);
    free(seg);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  int ns = 0;
  ctui_wm_buf_printf(&text, "UID SEARCH %s%s",
                     ctui_wm_imapc_has(s, "ESEARCH") ? "RETURN (ALL) " : "",
                     q->utf8 ? "CHARSET UTF-8 " : "");
  size_t from = 0;
  for (int i = 0; i < q->n; i++) {
    const char *t = q->t[i].s;
    if (i) {
      ctui_wm_buf_add(&text, " ", 1);
    }
    if (q->t[i].kind == CTUI_WM_QUERY_ATOM) {
      ctui_wm_buf_add(&text, t, strlen(t));
    } else if (ctui_wm_imap_quote(&text, t) != 0) {
      /* the text so far a piece, then the literal */
      cut[ns] = from;
      seg[ns++] = (SEG){NULL, text.len - from, 0};
      seg[ns++] = (SEG){t, strlen(t), 1};
      from = text.len;
    }
  }
  cut[ns] = from;
  seg[ns++] = (SEG){NULL, text.len - from, 0};
  int rc = -1;
  if (!text.s) {
    snprintf(err, err_cap, "out of memory");
    goto out;
  }
  for (int i = 0; i < ns; i++) {
    if (!seg[i].literal) {
      seg[i].s = text.s + cut[i];
    }
  }
  UIDS u = {0};
  CHAIN c = {.out = &u, .prev = s->untagged, .prev_ud = s->ud};
  s->untagged = on_search;
  s->ud = &c;
  char tag[16];
  rc = send_segs(s, seg, ns, tag, sizeof tag, err, err_cap) == 0
           ? finish(s, tag, NULL, err, err_cap)
           : -1;
  s->untagged = c.prev;
  s->ud = c.prev_ud;
  if (rc == 0 && u.oom) {
    snprintf(err, err_cap, "a search answer too big or broken");
    rc = -1;
  }
  if (rc != 0) {
    free(u.uids);
    goto out;
  }
  if (u.n) {
    qsort(u.uids, (size_t)u.n, sizeof *u.uids, cmp_uid);
  }
  *uids = u.uids;
  *n = u.n;
out:
  free(text.s);
  free(cut);
  free(seg);
  return rc;
}

typedef struct {
  CTUI_WM_IMAPC_ENVELOPE *out;
  int room, got;
} ENVS;

static void header_into(const CTUI_WM_IMAP_VAL *v, char *out, size_t cap) {
  const char *t = v ? ctui_wm_imap_str(v) : NULL;
  CTUI_WM_BUF b = {0};
  if (t) {
    ctui_wm_mail_header_text(t, strlen(t), &b);
  }
  /* cut at a character's start */
  size_t n = b.len < cap - 1 ? b.len : cap - 1;
  while (n > 0 && n < b.len && ((unsigned char)b.s[n] & 0xC0) == 0x80) {
    n--;
  }
  if (n) {
    memcpy(out, b.s, n);
  }
  out[n] = '\0';
  free(b.s);
}

static void on_fetch(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, void *ud) {
  CHAIN *c = ud;
  ENVS *e = c->out;
  if (r->data.n < 3 || !ctui_wm_imap_is(&r->data.items[1], "FETCH") ||
      r->data.items[2].kind != CTUI_WM_IMAP_LIST) {
    pass(s, r, c);
    return;
  }
  const CTUI_WM_IMAP_VAL *l = &r->data.items[2];
  long long uid = ctui_wm_imap_num(ctui_wm_imap_item(l, "UID"));
  const CTUI_WM_IMAP_VAL *env = ctui_wm_imap_item(l, "ENVELOPE");
  if (uid <= 0 || uid > 0xFFFFFFFFll || !env ||
      env->kind != CTUI_WM_IMAP_LIST || env->n < 3 || e->got >= e->room) {
    return;
  }
  CTUI_WM_IMAPC_ENVELOPE *o = &e->out[e->got++];
  memset(o, 0, sizeof *o);
  o->uid = (unsigned)uid;
  header_into(&env->items[1], o->subject, sizeof o->subject);
  /* from: ((name adl mailbox host) ...), the first one */
  const CTUI_WM_IMAP_VAL *from = &env->items[2];
  if (from->kind == CTUI_WM_IMAP_LIST && from->n > 0 &&
      from->items[0].kind == CTUI_WM_IMAP_LIST && from->items[0].n >= 4) {
    const CTUI_WM_IMAP_VAL *a = from->items[0].items;
    header_into(&a[0], o->from, sizeof o->from);
    if (!o->from[0]) {
      const char *mb = ctui_wm_imap_str(&a[2]), *host = ctui_wm_imap_str(&a[3]);
      char addr[512];
      snprintf(addr, sizeof addr, "%s%s%s", mb ? mb : "",
               host && *host ? "@" : "", host ? host : "");
      header_into(&(CTUI_WM_IMAP_VAL){.kind = CTUI_WM_IMAP_STRING,
                                      .s = addr,
                                      .len = strlen(addr)},
                  o->from, sizeof o->from);
    }
  }
}

int ctui_wm_imapc_envelopes(CTUI_WM_IMAPC *s, const unsigned *uids, int n,
                            CTUI_WM_IMAPC_ENVELOPE *out, int *got, char *err,
                            size_t err_cap) {
  *got = 0;
  if (n <= 0) {
    return 0;
  }
  CTUI_WM_BUF cmd = {0};
  ctui_wm_buf_add(&cmd, "UID FETCH ", 10);
  for (int i = 0; i < n; i++) {
    char num[16];
    int k = snprintf(num, sizeof num, "%s%u", i ? "," : "", uids[i]);
    ctui_wm_buf_add(&cmd, num, (size_t)k);
  }
  ctui_wm_buf_add(&cmd, " (UID ENVELOPE)", 15);
  ENVS e = {out, n, 0};
  CHAIN c = {.out = &e};
  int rc = chained(s, on_fetch, &c, err, err_cap, cmd.s);
  free(cmd.s);
  *got = e.got;
  return rc;
}

/* --- the reader's --- */

typedef struct {
  CTUI_WM_MAIL_FOLDER *f;
  int n, cap, oom;
} FOLDERS;

static void on_list(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, void *ud) {
  CHAIN *c = ud;
  FOLDERS *fs = c->out;
  CTUI_WM_MAIL_FOLDER f;
  if (!ctui_wm_mail_folder_from(r, &f)) {
    pass(s, r, c);
    return;
  }
  for (int i = 0; i < fs->n; i++) {
    if (!strcmp(fs->f[i].name, f.name)) {
      return; /* listed twice */
    }
  }
  if (fs->n == fs->cap) {
    int cap = fs->cap ? fs->cap * 2 : 32;
    CTUI_WM_MAIL_FOLDER *g = realloc(fs->f, (size_t)cap * sizeof *g);
    if (!g) {
      fs->oom = 1;
      return;
    }
    fs->f = g;
    fs->cap = cap;
  }
  fs->f[fs->n++] = f;
}

int ctui_wm_imapc_list(CTUI_WM_IMAPC *s, CTUI_WM_MAIL_FOLDER **out, int *n,
                       char *err, size_t err_cap) {
  *out = NULL;
  *n = 0;
  FOLDERS fs = {0};
  CHAIN c = {.out = &fs};
  const char *cmd = ctui_wm_imapc_has(s, "SPECIAL-USE")
                        ? "LIST \"\" \"*\" RETURN (SPECIAL-USE)"
                        : "LIST \"\" \"*\"";
  if (chained(s, on_list, &c, err, err_cap, cmd) != 0 || fs.oom) {
    if (fs.oom) {
      snprintf(err, err_cap, "out of memory");
    }
    free(fs.f);
    return -1;
  }
  ctui_wm_mail_folders_sort(fs.f, fs.n);
  *out = fs.f;
  *n = fs.n;
  return 0;
}

typedef struct {
  CTUI_WM_IMAPC_SUMMARY_FN fn;
  void *ud;
} SUMS;

/* "* N FETCH (...)": N and the list, else NULL */
static const CTUI_WM_IMAP_VAL *fetch_of(const CTUI_WM_IMAP_RESP *r,
                                        long long *seq) {
  if (strcmp(r->tag, "*") != 0 || r->data.n < 3 ||
      !ctui_wm_imap_is(&r->data.items[1], "FETCH") ||
      r->data.items[2].kind != CTUI_WM_IMAP_LIST) {
    return NULL;
  }
  *seq = ctui_wm_imap_num(&r->data.items[0]);
  return &r->data.items[2];
}

static void on_summary(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, void *ud) {
  CHAIN *c = ud;
  SUMS *sm = c->out;
  long long seq;
  const CTUI_WM_IMAP_VAL *l = fetch_of(r, &seq);
  CTUI_WM_MAIL_SUMMARY m;
  if (l && ctui_wm_mail_summary(seq, l, &m)) {
    sm->fn(&m, sm->ud);
  } else {
    pass(s, r, c); /* a flag change pushed meanwhile */
  }
}

/* set is only digits, ':' and ',' (it goes into a command as it is) */
static int set_ok(const char *set, char *err, size_t err_cap) {
  if (!set[0] || set[strspn(set, "0123456789:,*")]) {
    snprintf(err, err_cap, "no messages \"%.40s\"", set);
    return 0;
  }
  return 1;
}

int ctui_wm_imapc_summaries(CTUI_WM_IMAPC *s, const char *set,
                            CTUI_WM_IMAPC_SUMMARY_FN fn, void *ud, char *err,
                            size_t err_cap) {
  if (!set_ok(set, err, err_cap)) {
    return -1;
  }
  CTUI_WM_BUF cmd = {0};
  ctui_wm_buf_printf(
      &cmd, "UID FETCH %s (UID FLAGS ENVELOPE INTERNALDATE RFC822.SIZE)", set);
  SUMS sm = {fn, ud};
  CHAIN c = {.out = &sm};
  int rc = cmd.s ? chained(s, on_summary, &c, err, err_cap, cmd.s) : -1;
  if (!cmd.s) {
    snprintf(err, err_cap, "out of memory");
  }
  free(cmd.s);
  return rc;
}

/* --- resync (RFC 7162) --- */

int ctui_wm_imapc_enable_qresync(CTUI_WM_IMAPC *s, char *err, size_t err_cap) {
  if (!ctui_wm_imapc_has(s, "QRESYNC")) {
    return 0;
  }
  if (ctui_wm_imapc_cmd(s, err, err_cap, "ENABLE QRESYNC") != 0) {
    return -1;
  }
  s->qresync = 1;
  return 0;
}

typedef struct {
  const CTUI_WM_IMAPC_SYNC *cb;
  CTUI_WM_IMAPC_STATUS *st; /* SELECT's, else NULL */
} SYNC;

/* a FETCH with UID and FLAGS, or a VANISHED (EARLIER), to the callbacks;
 * the rest on (SELECT's codes into st first) */
static void on_sync(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, void *ud) {
  CHAIN *c = ud;
  SYNC *y = c->out;
  const CTUI_WM_IMAPC_SYNC *cb = y->cb;
  long long seq;
  const CTUI_WM_IMAP_VAL *l = fetch_of(r, &seq);
  if (l) {
    long long uid = ctui_wm_imap_num(ctui_wm_imap_item(l, "UID"));
    const CTUI_WM_IMAP_VAL *flags = ctui_wm_imap_item(l, "FLAGS");
    if (uid > 0 && uid <= 0xFFFFFFFFll && flags && cb && cb->flags) {
      cb->flags((unsigned)uid, ctui_wm_mail_flags(flags), cb->ud);
      return;
    }
  } else if (!strcmp(r->tag, "*") && r->data.n == 3 &&
             ctui_wm_imap_is(&r->data.items[0], "VANISHED") &&
             r->data.items[1].kind == CTUI_WM_IMAP_LIST &&
             r->data.items[1].n == 1 &&
             ctui_wm_imap_is(&r->data.items[1].items[0], "EARLIER")) {
    const char *set = ctui_wm_imap_str(&r->data.items[2]);
    unsigned *uids;
    int n;
    if (set &&
        ctui_wm_imap_set_parse(set, CTUI_WM_IMAPC_MAX_UIDS, &uids, &n) == 0) {
      if (cb && cb->vanished && n) {
        cb->vanished(uids, n, cb->ud);
      }
      free(uids);
    }
    return;
  }
  if (y->st) {
    on_examine(s, r,
               &(CHAIN){.prev = c->prev, .prev_ud = c->prev_ud, .out = y->st});
    return;
  }
  pass(s, r, c);
}

int ctui_wm_imapc_select_since(CTUI_WM_IMAPC *s, const char *mailbox,
                               long long validity, long long modseq,
                               CTUI_WM_IMAPC_STATUS *st,
                               const CTUI_WM_IMAPC_SYNC *cb, char *err,
                               size_t err_cap) {
  *st = (CTUI_WM_IMAPC_STATUS){-1, -1, -1, -1, -1};
  char *cmd = with_mailbox("SELECT", mailbox, err, err_cap);
  if (!cmd) {
    return -1;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, cmd, strlen(cmd));
  free(cmd);
  if (s->qresync && validity > 0 && modseq > 0) {
    ctui_wm_buf_printf(&b, " (QRESYNC (%lld %lld))", validity, modseq);
  } else if (s->qresync || ctui_wm_imapc_has(s, "CONDSTORE")) {
    ctui_wm_buf_add(&b, " (CONDSTORE)", 12);
  }
  if (!b.s) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  SYNC y = {cb, st};
  CHAIN c = {.out = &y};
  int rc = chained(s, on_sync, &c, err, err_cap, b.s);
  free(b.s);
  return rc;
}

int ctui_wm_imapc_flags(CTUI_WM_IMAPC *s, const char *set, long long since,
                        const CTUI_WM_IMAPC_SYNC *cb, char *err,
                        size_t err_cap) {
  if (!set_ok(set, err, err_cap)) {
    return -1;
  }
  CTUI_WM_BUF cmd = {0};
  ctui_wm_buf_printf(&cmd, "UID FETCH %s (UID FLAGS)", set);
  if (since > 0) {
    ctui_wm_buf_printf(&cmd, " (CHANGEDSINCE %lld)", since);
  }
  if (!cmd.s) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  SYNC y = {cb, NULL};
  CHAIN c = {.out = &y};
  int rc = chained(s, on_sync, &c, err, err_cap, cmd.s);
  free(cmd.s);
  return rc;
}

typedef struct {
  unsigned uid;
  CTUI_WM_MAIL_HEAD *h;
  int got;
} HEAD;

static void on_head(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r, void *ud) {
  CHAIN *c = ud;
  HEAD *hd = c->out;
  long long seq;
  const CTUI_WM_IMAP_VAL *l = fetch_of(r, &seq);
  if (!l || hd->got ||
      ctui_wm_imap_num(ctui_wm_imap_item(l, "UID")) != (long long)hd->uid ||
      !ctui_wm_imap_item(l, "BODYSTRUCTURE")) {
    pass(s, r, c);
    return;
  }
  hd->got = ctui_wm_mail_head(l, hd->h) == 0;
}

int ctui_wm_imapc_head(CTUI_WM_IMAPC *s, unsigned uid, CTUI_WM_MAIL_HEAD *h,
                       char *err, size_t err_cap) {
  memset(h, 0, sizeof *h);
  char cmd[96];
  snprintf(cmd, sizeof cmd,
           "UID FETCH %u (UID ENVELOPE INTERNALDATE BODYSTRUCTURE)", uid);
  HEAD hd = {uid, h, 0};
  CHAIN c = {.out = &hd};
  if (chained(s, on_head, &c, err, err_cap, cmd) != 0) {
    ctui_wm_mail_head_free(h);
    return -1;
  }
  if (!hd.got) {
    snprintf(err, err_cap, "no such message (UID %u)", uid);
    return -1;
  }
  return 0;
}

typedef struct {
  unsigned uid;
  const char *const *secs;
  int n;
  CTUI_WM_BUF *out;
} SECS;

static void on_sections(CTUI_WM_IMAPC *s, const CTUI_WM_IMAP_RESP *r,
                        void *ud) {
  CHAIN *c = ud;
  SECS *sc = c->out;
  long long seq;
  const CTUI_WM_IMAP_VAL *l = fetch_of(r, &seq);
  if (!l ||
      ctui_wm_imap_num(ctui_wm_imap_item(l, "UID")) != (long long)sc->uid) {
    pass(s, r, c);
    return;
  }
  /* BODY[1.2] or BODY[1.2]<0> and its value */
  for (int i = 0; i + 1 < l->n; i += 2) {
    const CTUI_WM_IMAP_VAL *k = &l->items[i], *v = &l->items[i + 1];
    if (k->kind != CTUI_WM_IMAP_ATOM || strncasecmp(k->s, "BODY[", 5) != 0 ||
        v->kind == CTUI_WM_IMAP_LIST) {
      continue;
    }
    for (int j = 0; j < sc->n; j++) {
      size_t sl = strlen(sc->secs[j]);
      if (!strncasecmp(k->s + 5, sc->secs[j], sl) && k->s[5 + sl] == ']') {
        sc->out[j].len = 0;
        ctui_wm_buf_add(&sc->out[j], v->s ? v->s : "", v->s ? v->len : 0);
        ctui_wm_buf_add(&sc->out[j], "", 0);
      }
    }
  }
}

int ctui_wm_imapc_sections(CTUI_WM_IMAPC *s, unsigned uid,
                           const char *const *secs, int n, long long max,
                           CTUI_WM_BUF *out, char *err, size_t err_cap) {
  CTUI_WM_BUF cmd = {0};
  ctui_wm_buf_printf(&cmd, "UID FETCH %u (UID", uid);
  for (int i = 0; i < n; i++) {
    /* a section is digits and dots, or a word (HEADER, TEXT) */
    if (!secs[i][0] ||
        secs[i][strspn(secs[i], "0123456789.ABCDEFGHIJKLMNOPQRSTUVWXYZ")]) {
      free(cmd.s);
      snprintf(err, err_cap, "a bad section");
      return -1;
    }
    if (max > 0) {
      ctui_wm_buf_printf(&cmd, " BODY.PEEK[%s]<0.%lld>", secs[i], max);
    } else {
      ctui_wm_buf_printf(&cmd, " BODY.PEEK[%s]", secs[i]);
    }
  }
  ctui_wm_buf_add(&cmd, ")", 1);
  SECS sc = {uid, secs, n, out};
  CHAIN c = {.out = &sc};
  int rc = cmd.s ? chained(s, on_sections, &c, err, err_cap, cmd.s) : -1;
  free(cmd.s);
  return rc;
}

int ctui_wm_imapc_store(CTUI_WM_IMAPC *s, unsigned uid, int add,
                        const char *flags, char *err, size_t err_cap) {
  char set[16];
  snprintf(set, sizeof set, "%u", uid);
  return ctui_wm_imapc_store_set(s, set, add, flags, err, err_cap);
}

int ctui_wm_imapc_store_set(CTUI_WM_IMAPC *s, const char *set, int add,
                            const char *flags, char *err, size_t err_cap) {
  if (strpbrk(flags, "()\r\n\"")) {
    snprintf(err, err_cap, "bad flags");
    return -1;
  }
  if (!set_ok(set, err, err_cap)) {
    return -1;
  }
  return ctui_wm_imapc_cmd(s, err, err_cap, "UID STORE %s %cFLAGS.SILENT (%s)",
                           set, add ? '+' : '-', flags);
}

void ctui_wm_imapc_copyuid_free(CTUI_WM_IMAPC_COPYUID *cu) {
  free(cu->src);
  free(cu->dst);
  memset(cu, 0, sizeof *cu);
}

/* the \Deleted messages in set gone: UID EXPUNGE set, else EXPUNGE */
static int expunge_set(CTUI_WM_IMAPC *s, const char *set, char *err,
                       size_t err_cap) {
  if (ctui_wm_imapc_has(s, "UIDPLUS")) {
    return ctui_wm_imapc_cmd(s, err, err_cap, "UID EXPUNGE %s", set);
  }
  return ctui_wm_imapc_cmd(s, err, err_cap, "EXPUNGE");
}

int ctui_wm_imapc_move(CTUI_WM_IMAPC *s, const char *set, const char *dest,
                       CTUI_WM_IMAPC_COPYUID *cu, char *err, size_t err_cap) {
  if (cu) {
    memset(cu, 0, sizeof *cu);
  }
  if (!set_ok(set, err, err_cap)) {
    return -1;
  }
  CTUI_WM_BUF name = {0};
  if (ctui_wm_imap_quote(&name, dest) != 0) {
    free(name.s);
    snprintf(err, err_cap, "%s: a mailbox name to encode", dest);
    return -1;
  }
  s->copy_validity = -1;
  int rc;
  if (ctui_wm_imapc_has(s, "MOVE")) {
    rc = ctui_wm_imapc_cmd(s, err, err_cap, "UID MOVE %s %s", set, name.s);
  } else {
    rc = ctui_wm_imapc_cmd(s, err, err_cap, "UID COPY %s %s", set, name.s);
    if (rc == 0) {
      rc = ctui_wm_imapc_store_set(s, set, 1, "\\Deleted", err, err_cap);
    }
    if (rc == 0) {
      rc = expunge_set(s, set, err, err_cap);
    }
  }
  free(name.s);
  if (rc == 0 && cu && s->copy_validity > 0 && s->copy_src.s && s->copy_dst.s) {
    unsigned *a = NULL, *b = NULL;
    int na = 0, nb = 0;
    if (ctui_wm_imap_set_parse(s->copy_src.s, CTUI_WM_IMAPC_MAX_UIDS, &a,
                               &na) == 0 &&
        ctui_wm_imap_set_parse(s->copy_dst.s, CTUI_WM_IMAPC_MAX_UIDS, &b,
                               &nb) == 0 &&
        na == nb && na > 0) {
      cu->validity = s->copy_validity;
      cu->src = a;
      cu->dst = b;
      cu->n = na;
    } else {
      free(a);
      free(b);
    }
  }
  return rc;
}

int ctui_wm_imapc_expunge(CTUI_WM_IMAPC *s, const char *set, char *err,
                          size_t err_cap) {
  if (ctui_wm_imapc_store_set(s, set, 1, "\\Deleted", err, err_cap) != 0) {
    return -1;
  }
  return expunge_set(s, set, err, err_cap);
}

int ctui_wm_imapc_append(CTUI_WM_IMAPC *s, const char *mailbox,
                         const char *flags, const char *msg, size_t n,
                         char *err, size_t err_cap) {
  if (strpbrk(flags, "()\r\n\"") || strlen(msg) != n) {
    snprintf(err, err_cap, "bad flags, or a NUL in the message");
    return -1;
  }
  CTUI_WM_BUF cmd = {0};
  ctui_wm_buf_add(&cmd, "APPEND ", 7);
  if (ctui_wm_imap_quote(&cmd, mailbox) != 0) {
    free(cmd.s);
    snprintf(err, err_cap, "a mailbox name APPEND can't send");
    return -1;
  }
  ctui_wm_buf_printf(&cmd, " (%s) {%zu}", flags, n);
  char tag[16];
  /* the literal goes as the answer to the server's "+" */
  int rc = cmd.s && start(s, tag, sizeof tag, cmd.s, cmd.len, err, err_cap) == 0
               ? finish(s, tag, msg, err, err_cap)
               : -1;
  free(cmd.s);
  return rc;
}

/* --- IDLE --- */

int ctui_wm_imapc_idle_begin(CTUI_WM_IMAPC *s, char *err, size_t err_cap) {
  char tag[16];
  if (start(s, tag, sizeof tag, "IDLE", 4, err, err_cap) != 0) {
    return -1;
  }
  for (;;) {
    deadline(s);
    CTUI_WM_IMAP_RESP r;
    if (ctui_wm_imapc_read(s, err, err_cap) != 0 ||
        ctui_wm_imap_parse(s->in.s, s->in.len, &r, err, err_cap) != 0) {
      return -1;
    }
    note(s, &r);
    int rc = 1;
    if (!strcmp(r.tag, "+")) {
      snprintf(s->idle_tag, sizeof s->idle_tag, "%s", tag);
      rc = 0;
    } else if (!strcmp(r.tag, tag) ||
               (!strcmp(r.tag, "*") && !strcmp(r.status, "BYE"))) {
      snprintf(err, err_cap, "IDLE: %s %s", r.status[0] ? r.status : "?",
               r.text);
      rc = -1;
    } else if (s->untagged) {
      s->untagged(s, &r, s->ud);
    }
    ctui_wm_imap_free(&r);
    if (rc <= 0) {
      return rc;
    }
  }
}

int ctui_wm_imapc_idle_wait(CTUI_WM_IMAPC *s, int wake_fd, long until,
                            char *err, size_t err_cap) {
  for (;;) {
    if (!ctui_wm_conn_pending(s->conn)) {
      long left = until - ctui_wm_net_now();
      if (left <= 0) {
        return 0;
      }
      struct pollfd p[2] = {{ctui_wm_conn_fd(s->conn), POLLIN, 0},
                            {wake_fd, POLLIN, 0}};
      int r = poll(p, wake_fd >= 0 ? 2 : 1, left > 60000 ? 60000 : (int)left);
      if (r < 0 && errno != EINTR) {
        snprintf(err, err_cap, "poll: %s", strerror(errno));
        return -1;
      }
      if (r > 0 && wake_fd >= 0 && p[1].revents) {
        return 2;
      }
      if (r <= 0 || !p[0].revents) {
        continue;
      }
    }
    deadline(s);
    CTUI_WM_IMAP_RESP r;
    if (ctui_wm_imapc_read(s, err, err_cap) != 0 ||
        ctui_wm_imap_parse(s->in.s, s->in.len, &r, err, err_cap) != 0) {
      return -1;
    }
    note(s, &r);
    int rc = -2; /* go on waiting */
    if (!strcmp(r.tag, "*") && !strcmp(r.status, "BYE")) {
      snprintf(err, err_cap, "the server hung up: %s", r.text);
      rc = -1;
    } else if (s->idle_tag[0] && !strcmp(r.tag, s->idle_tag)) {
      /* the server ended IDLE itself */
      s->idle_tag[0] = '\0';
      if (strcmp(r.status, "OK") != 0) {
        snprintf(err, err_cap, "IDLE: %s %s", r.status, r.text);
        rc = -1;
      } else {
        rc = 1;
      }
    } else if (!strcmp(r.tag, "*") && !r.status[0]) {
      if (s->untagged) {
        s->untagged(s, &r, s->ud);
      }
      rc = 1;
    }
    ctui_wm_imap_free(&r);
    if (rc != -2) {
      return rc;
    }
  }
}

int ctui_wm_imapc_idle_done(CTUI_WM_IMAPC *s, char *err, size_t err_cap) {
  if (!s->idle_tag[0]) {
    return 0;
  }
  char tag[16];
  snprintf(tag, sizeof tag, "%s", s->idle_tag);
  s->idle_tag[0] = '\0';
  if (send_all(s, "DONE\r\n", 6, err, err_cap) != 0) {
    return -1;
  }
  return finish(s, tag, NULL, err, err_cap);
}

void ctui_wm_imapc_close(CTUI_WM_IMAPC *s) {
  if (s->conn) {
    char err[128], tag[16];
    int keep = s->timeout_ms;
    s->timeout_ms = 2000;
    if (s->idle_tag[0]) {
      ctui_wm_imapc_idle_done(s, err, sizeof err);
    }
    if (start(s, tag, sizeof tag, "LOGOUT", 6, err, sizeof err) == 0) {
      finish(s, tag, NULL, err, sizeof err);
    }
    s->timeout_ms = keep;
    ctui_wm_conn_close(s->conn);
  }
  free(s->in.s);
  free(s->copy_src.s);
  free(s->copy_dst.s);
  memset(s, 0, sizeof *s);
}
