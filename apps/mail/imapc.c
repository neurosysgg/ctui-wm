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

static void deadline(CTUI_WM_IMAPC *imap) {
  cserve_conn_deadline(imap->conn, cserve_net_now() + imap->timeout_ms);
}

int ctui_wm_imapc_read(CTUI_WM_IMAPC *imap, char *err, size_t err_cap) {
  imap->in.len = 0;
  for (;;) {
    const char *line;
    ssize_t got =
        cserve_conn_line(imap->conn, &line, LINE_MAX_BYTES, err, err_cap);

    if (got < 0) {
      return -1;
    }

    long long lit = ctui_wm_imap_literal(line, (size_t)got);
    ctui_buf_add(&imap->in, line, (size_t)got);

    if (lit < 0) {
      return 0;
    }

    if (lit > LITERAL_MAX) {
      snprintf(err, err_cap, "a literal of %lld bytes", lit);
      return -1;
    }

    ctui_buf_add(&imap->in, "\r\n", 2);
    size_t at = imap->in.len;

    if (imap->in.cap - at <= (size_t)lit) {
      char *grown = realloc(imap->in.s, at + (size_t)lit + 1);
      if (!grown) {
        snprintf(err, err_cap, "out of memory");
        return -1;
      }

      imap->in.s = grown;
      imap->in.cap = at + (size_t)lit + 1;
    }

    if (cserve_conn_bytes(imap->conn, imap->in.s + at, (size_t)lit, err,
                          err_cap) != 0) {
      return -1;
    }

    imap->in.len += (size_t)lit;
    imap->in.s[imap->in.len] = '\0';
  }
}

/* the capabilities in a list of atoms (from index `from`) as imap->caps */
static void set_caps(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_VAL *val,
                     int from) {
  size_t off = 0;
  imap->caps[off++] = ' ';

  for (int i = from; i < val->n; i++) {
    const char *cur = ctui_wm_imap_str(&val->items[i]);
    size_t len = cur ? strlen(cur) : 0;

    if (!len || off + len + 2 > sizeof imap->caps) {
      continue;
    }

    for (size_t k = 0; k < len; k++) {
      imap->caps[off++] = (char)toupper((unsigned char)cur[k]);
    }

    imap->caps[off++] = ' ';
  }

  imap->caps[off] = '\0';
}

/* what every response may bring: capabilities, a COPYUID */
static void note(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp) {
  if (resp->code.n > 0 && ctui_wm_imap_is(&resp->code.items[0], "CAPABILITY")) {
    set_caps(imap, &resp->code, 1);
  }

  else if (resp->code.n == 4 &&
           ctui_wm_imap_is(&resp->code.items[0], "COPYUID")) {
    const char *src = ctui_wm_imap_str(&resp->code.items[2]);
    const char *dst = ctui_wm_imap_str(&resp->code.items[3]);
    long long value = ctui_wm_imap_num(&resp->code.items[1]);

    if (src && dst && value > 0) {
      imap->copy_validity = value;
      imap->copy_src.len = imap->copy_dst.len = 0;
      ctui_buf_add(&imap->copy_src, src, strlen(src));
      ctui_buf_add(&imap->copy_dst, dst, strlen(dst));
    }
  }

  else if (!resp->status[0] && resp->data.n > 0 &&
           ctui_wm_imap_is(&resp->data.items[0], "CAPABILITY")) {
    set_caps(imap, &resp->data, 1);
  }
}

int ctui_wm_imapc_has(const CTUI_WM_IMAPC *imap, const char *cap) {
  char want[128];
  size_t len = strlen(cap);

  if (len + 3 > sizeof want) {
    return 0;
  }

  want[0] = ' ';
  for (size_t i = 0; i < len; i++) {
    want[i + 1] = (char)toupper((unsigned char)cap[i]);
  }

  want[len + 1] = ' ';
  want[len + 2] = '\0';
  return strstr(imap->caps, want) != NULL;
}

static int send_all(CTUI_WM_IMAPC *imap, const char *buf, size_t len, char *err,
                    size_t err_cap) {
  deadline(imap);
  return cserve_conn_write(imap->conn, buf, len, err, err_cap);
}

/* responses read up to tag's: 0 for OK, -1 with why in err. A "+" gets
 * cont (NULL: an empty line, which cancels a SASL exchange) */
static int finish(CTUI_WM_IMAPC *imap, const char *tag, const char *cont,
                  char *err, size_t err_cap) {
  for (;;) {
    deadline(imap);
    if (ctui_wm_imapc_read(imap, err, err_cap) != 0) {
      return -1;
    }

    CTUI_WM_IMAP_RESP resp;
    if (ctui_wm_imap_parse(imap->in.s, imap->in.len, &resp, err, err_cap) !=
        0) {
      ctui_logf(E_WRN,
                "[CTUI_WM:MAIL] - %s: a response that doesn't parse: %s\n",
                imap->host, err);
      return -1;
    }

    note(imap, &resp);
    if (!strcmp(resp.tag, "+")) {
      ctui_wm_imap_free(&resp);
      const char *line = cont ? cont : "";

      if (send_all(imap, line, strlen(line), err, err_cap) != 0 ||
          send_all(imap, "\r\n", 2, err, err_cap) != 0) {
        return -1;
      }

      cont = NULL;
      continue;
    }

    if (!strcmp(resp.tag, tag)) {
      int ok = !strcmp(resp.status, "OK");
      if (!ok) {
        snprintf(err, err_cap, "%s %s", resp.status[0] ? resp.status : "?",
                 resp.text);
      }

      ctui_wm_imap_free(&resp);
      return ok ? 0 : -1;
    }

    if (!strcmp(resp.tag, "*") && !strcmp(resp.status, "BYE")) {
      snprintf(err, err_cap, "the server hung up: %s", resp.text);
      ctui_wm_imap_free(&resp);
      return -1;
    }

    if (imap->untagged) {
      imap->untagged(imap, &resp, imap->ud);
    }

    ctui_wm_imap_free(&resp);
  }
}

/* "aN VERB ..." sent (logged by its verb only); tag filled */
static int start(CTUI_WM_IMAPC *imap, char *tag, size_t tag_cap,
                 const char *cmd, size_t len, char *err, size_t err_cap) {
  snprintf(tag, tag_cap, "a%u", ++imap->tag);
  size_t verb = strcspn(cmd, " \r\n");
  ctui_logf(E_DBG, "[CTUI_WM:MAIL] - %s: %s %.*s\n", imap->host, tag, (int)verb,
            cmd);
  char head[80];
  int written = snprintf(head, sizeof head, "%s ", tag);

  return send_all(imap, head, (size_t)written, err, err_cap) != 0 ||
                 send_all(imap, cmd, len, err, err_cap) != 0 ||
                 send_all(imap, "\r\n", 2, err, err_cap) != 0
             ? -1
             : 0;
}

int ctui_wm_imapc_cmd(CTUI_WM_IMAPC *imap, char *err, size_t err_cap,
                      const char *fmt, ...) {
  CTUI_BUF buf = {0};
  va_list ap;
  va_start(ap, fmt);
  char small[1024];
  int written = vsnprintf(small, sizeof small, fmt, ap);

  va_end(ap);
  if (written < 0) {
    snprintf(err, err_cap, "a bad command");
    return -1;
  }

  if ((size_t)written >= sizeof small) {
    buf.s = malloc((size_t)written + 1);
    if (!buf.s) {
      snprintf(err, err_cap, "out of memory");
      return -1;
    }

    va_start(ap, fmt);
    vsnprintf(buf.s, (size_t)written + 1, fmt, ap);
    va_end(ap);
  }

  const char *cmd = buf.s ? buf.s : small;
  if (strpbrk(cmd, "\r\n")) {
    free(buf.s);
    snprintf(err, err_cap, "a line break in a command");
    return -1;
  }

  char tag[16];
  int rc = start(imap, tag, sizeof tag, cmd, (size_t)written, err, err_cap) == 0
               ? finish(imap, tag, NULL, err, err_cap)
               : -1;

  free(buf.s);
  return rc;
}

int ctui_wm_imapc_open(CTUI_WM_IMAPC *imap, const char *host, int port,
                       CTUI_WM_MAIL_TLS tls, int timeout_ms, char *err,
                       size_t err_cap) {
  memset(imap, 0, sizeof *imap);
  snprintf(imap->host, sizeof imap->host, "%s", host);
  imap->timeout_ms = timeout_ms;
  CSERVE_URL url = {.tls = tls == CTUI_WM_MAIL_TLS_ON, .path = "/"};

  if (snprintf(url.host, sizeof url.host, "%s", host) >= (int)sizeof url.host) {
    snprintf(err, err_cap, "%s: the host name is too long", host);
    return -1;
  }

  snprintf(url.port, sizeof url.port, "%d", port);
  imap->conn =
      cserve_conn_open(&url, cserve_net_now() + timeout_ms, err, err_cap);

  if (!imap->conn) {
    return -1;
  }

  deadline(imap);
  CTUI_WM_IMAP_RESP resp;

  if (ctui_wm_imapc_read(imap, err, err_cap) != 0 ||
      ctui_wm_imap_parse(imap->in.s, imap->in.len, &resp, err, err_cap) != 0) {
    ctui_wm_imapc_close(imap);
    return -1;
  }

  int ok = !strcmp(resp.tag, "*") && !strcmp(resp.status, "OK");
  if (!ok) {
    snprintf(err, err_cap, "%s: greeted with %s %s", host,
             resp.status[0] ? resp.status : resp.tag, resp.text);
  }

  note(imap, &resp);
  ctui_wm_imap_free(&resp);

  if (!ok) {
    ctui_wm_imapc_close(imap);
    return -1;
  }

  if (tls == CTUI_WM_MAIL_TLS_STARTTLS) {
    if (ctui_wm_imapc_cmd(imap, err, err_cap, "STARTTLS") != 0 ||
        cserve_conn_starttls(imap->conn, host, err, err_cap) != 0) {
      ctui_wm_imapc_close(imap);
      return -1;
    }

    imap->caps[0] = '\0'; /* what came before TLS isn't to be trusted */
  }

  if (!imap->caps[0] &&
      ctui_wm_imapc_cmd(imap, err, err_cap, "CAPABILITY") != 0) {
    ctui_wm_imapc_close(imap);
    return -1;
  }

  return 0;
}

/* AUTHENTICATE mech with its one message (b64): 0, or -1 */
static int sasl(CTUI_WM_IMAPC *imap, const char *mech, const char *b64,
                char *err, size_t err_cap) {
  char tag[16];
  CTUI_BUF cmd = {0};
  int has_initial = ctui_wm_imapc_has(imap, "SASL-IR");
  ctui_buf_printf(&cmd, "AUTHENTICATE %s%s%s", mech, has_initial ? " " : "",
                  has_initial ? b64 : "");
  int rc =
      cmd.s ? start(imap, tag, sizeof tag, cmd.s, cmd.len, err, err_cap) : -1;

  if (cmd.s) {
    explicit_bzero(cmd.s, cmd.len);
    free(cmd.s);
  }

  /* with SASL-IR a "+" is the server's error (XOAUTH2's JSON): an empty
   * line gets the tagged NO */
  return rc == 0 ? finish(imap, tag, has_initial ? NULL : b64, err, err_cap)
                 : -1;
}

int ctui_wm_imapc_login(CTUI_WM_IMAPC *imap, CTUI_WM_MAIL_AUTH auth,
                        const char *user, const char *secret, char *err,
                        size_t err_cap) {
  CTUI_BUF raw = {0};
  const char *mech = NULL;

  if (auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    if (!ctui_wm_imapc_has(imap, "AUTH=XOAUTH2")) {
      snprintf(err, err_cap, "%s: no XOAUTH2", imap->host);
      return -1;
    }

    mech = "XOAUTH2";
    ctui_buf_printf(&raw, "user=%s\001auth=Bearer %s\001\001", user, secret);
  }

  else if (auth == CTUI_WM_MAIL_AUTH_PASSWORD &&
           ctui_wm_imapc_has(imap, "AUTH=PLAIN")) {
    mech = "PLAIN";
    ctui_buf_add(&raw, "\0", 1);
    ctui_buf_add(&raw, user, strlen(user));
    ctui_buf_add(&raw, "\0", 1);
    ctui_buf_add(&raw, secret, strlen(secret));
  }

  int rc;
  if (mech) {
    char *b64 = raw.s ? ctui_wm_mail_b64_encode(raw.s, raw.len) : NULL;
    rc = b64 ? sasl(imap, mech, b64, err, err_cap) : -1;

    if (!b64) {
      snprintf(err, err_cap, "out of memory");
    }

    else {
      explicit_bzero(b64, strlen(b64));
      free(b64);
    }
  }

  else if (auth != CTUI_WM_MAIL_AUTH_PASSWORD) {
    snprintf(err, err_cap, "%s: an unsupported way to log in", imap->host);
    rc = -1;
  }

  else if (ctui_wm_imapc_has(imap, "LOGINDISABLED")) {
    snprintf(err, err_cap, "%s: LOGIN disabled and no AUTH=PLAIN", imap->host);
    rc = -1;
  }

  else {
    ctui_buf_add(&raw, "LOGIN ", 6);
    char tag[16];
    int quoted = ctui_wm_imap_quote(&raw, user) == 0;

    ctui_buf_add(&raw, " ", 1);
    if (!quoted || ctui_wm_imap_quote(&raw, secret) != 0) {
      snprintf(err, err_cap, "LOGIN can't send the user or password (8-bit)");
      rc = -1;
    }

    else {
      rc = start(imap, tag, sizeof tag, raw.s, raw.len, err, err_cap) == 0
               ? finish(imap, tag, NULL, err, err_cap)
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
  if (!ctui_wm_imapc_has(imap, "IMAP4REV1") &&
      !ctui_wm_imapc_has(imap, "IMAP4REV2")) {
    return ctui_wm_imapc_cmd(imap, err, err_cap, "CAPABILITY");
  }

  return 0;
}

typedef struct {
  CTUI_WM_IMAPC_STATUS *st;
  CTUI_WM_IMAPC_UNTAGGED prev;
  void *prev_ud;
} STATUS_CB;

static void on_status(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                      void *ctx) {
  STATUS_CB *status_cb = ctx;
  if (resp->data.n >= 3 && ctui_wm_imap_is(&resp->data.items[0], "STATUS")) {
    const CTUI_WM_IMAP_VAL *item = &resp->data.items[2];
    status_cb->st->messages =
        ctui_wm_imap_num(ctui_wm_imap_item(item, "MESSAGES"));
    status_cb->st->unseen = ctui_wm_imap_num(ctui_wm_imap_item(item, "UNSEEN"));
    status_cb->st->uidnext =
        ctui_wm_imap_num(ctui_wm_imap_item(item, "UIDNEXT"));
    status_cb->st->uidvalidity =
        ctui_wm_imap_num(ctui_wm_imap_item(item, "UIDVALIDITY"));
  }

  else if (status_cb->prev) {
    status_cb->prev(imap, resp, status_cb->prev_ud);
  }
}

int ctui_wm_imapc_status(CTUI_WM_IMAPC *imap, const char *mailbox,
                         CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap) {
  *st = (CTUI_WM_IMAPC_STATUS){-1, -1, -1, -1, -1};
  CTUI_BUF name = {0};

  if (ctui_wm_imap_quote(&name, mailbox) != 0) {
    free(name.s);
    snprintf(err, err_cap, "%s: a mailbox name to encode", mailbox);
    return -1;
  }

  STATUS_CB status_cb = {st, imap->untagged, imap->ud};
  imap->untagged = on_status;
  imap->ud = &status_cb;
  int rc = ctui_wm_imapc_cmd(imap, err, err_cap,
                             "STATUS %s (MESSAGES UNSEEN UIDNEXT UIDVALIDITY)",
                             name.s);

  imap->untagged = status_cb.prev;
  imap->ud = status_cb.prev_ud;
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

static int chained(CTUI_WM_IMAPC *imap, CTUI_WM_IMAPC_UNTAGGED fn, CHAIN *chain,
                   char *err, size_t err_cap, const char *cmd) {
  chain->prev = imap->untagged;
  chain->prev_ud = imap->ud;
  imap->untagged = fn;
  imap->ud = chain;
  int rc = ctui_wm_imapc_cmd(imap, err, err_cap, "%s", cmd);

  imap->untagged = chain->prev;
  imap->ud = chain->prev_ud;
  return rc;
}

static void pass(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                 CHAIN *chain) {
  if (chain->prev) {
    chain->prev(imap, resp, chain->prev_ud);
  }
}

static void on_examine(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                       void *ctx) {
  CHAIN *chain = ctx;
  CTUI_WM_IMAPC_STATUS *st = chain->out;

  if (resp->code.n >= 2) {
    if (ctui_wm_imap_is(&resp->code.items[0], "UIDNEXT")) {
      st->uidnext = ctui_wm_imap_num(&resp->code.items[1]);
    }

    else if (ctui_wm_imap_is(&resp->code.items[0], "UIDVALIDITY")) {
      st->uidvalidity = ctui_wm_imap_num(&resp->code.items[1]);
    }

    else if (ctui_wm_imap_is(&resp->code.items[0], "HIGHESTMODSEQ")) {
      st->modseq = ctui_wm_imap_num(&resp->code.items[1]);
    }
  }

  else if (resp->code.n == 1 &&
           ctui_wm_imap_is(&resp->code.items[0], "NOMODSEQ")) {
    st->modseq = 0;
  }

  else if (resp->data.n >= 2 &&
           ctui_wm_imap_is(&resp->data.items[1], "EXISTS")) {
    st->messages = ctui_wm_imap_num(&resp->data.items[0]);
  }

  pass(imap, resp, chain);
}

/* a mailbox name quoted into a command after verb: a new string, or NULL
 * (why in err) */
static char *with_mailbox(const char *verb, const char *mailbox, char *err,
                          size_t err_cap) {
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, verb, strlen(verb));
  ctui_buf_add(&buf, " ", 1);

  if (ctui_wm_imap_quote(&buf, mailbox) != 0) {
    free(buf.s);
    snprintf(err, err_cap, "%s: a mailbox name to encode", mailbox);
    return NULL;
  }

  return buf.s;
}

static int open_box(CTUI_WM_IMAPC *imap, const char *verb, const char *mailbox,
                    CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap) {
  *st = (CTUI_WM_IMAPC_STATUS){-1, -1, -1, -1, -1};
  char *cmd = with_mailbox(verb, mailbox, err, err_cap);

  if (!cmd) {
    return -1;
  }

  CHAIN chain = {.out = st};
  int rc = chained(imap, on_examine, &chain, err, err_cap, cmd);

  free(cmd);
  return rc;
}

int ctui_wm_imapc_examine(CTUI_WM_IMAPC *imap, const char *mailbox,
                          CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap) {
  return open_box(imap, "EXAMINE", mailbox, st, err, err_cap);
}

int ctui_wm_imapc_select(CTUI_WM_IMAPC *imap, const char *mailbox,
                         CTUI_WM_IMAPC_STATUS *st, char *err, size_t err_cap) {
  return open_box(imap, "SELECT", mailbox, st, err, err_cap);
}

typedef struct {
  unsigned *uids;
  int n, cap, oom;
} UIDS;

/* ESEARCH's answer (RFC 4731): * ESEARCH (TAG "a3") UID ALL 4:9,12 */
static void on_esearch(const CTUI_WM_IMAP_RESP *resp, UIDS *uids) {
  for (int i = 1; i + 1 < resp->data.n; i++) {
    if (ctui_wm_imap_is(&resp->data.items[i], "ALL")) {
      const char *set = ctui_wm_imap_str(&resp->data.items[i + 1]);
      unsigned *all;
      int count;

      if (!set || ctui_wm_imap_set_parse(set, CTUI_WM_IMAPC_MAX_UIDS, &all,
                                         &count) != 0) {
        uids->oom = 1; /* a set that isn't one, or too big: failed */
        return;
      }

      free(uids->uids);
      uids->uids = all;
      uids->n = uids->cap = count;

      return;
    }
  }
}

static void on_search(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                      void *ctx) {
  CHAIN *chain = ctx;
  UIDS *uids = chain->out;

  if (resp->data.n >= 1 && ctui_wm_imap_is(&resp->data.items[0], "ESEARCH")) {
    on_esearch(resp, uids);
    return;
  }

  if (resp->data.n < 1 || !ctui_wm_imap_is(&resp->data.items[0], "SEARCH")) {
    pass(imap, resp, chain);
    return;
  }

  for (int i = 1; i < resp->data.n; i++) {
    long long value = ctui_wm_imap_num(&resp->data.items[i]);
    if (value <= 0 || value > 0xFFFFFFFFll) {
      continue;
    }

    if (uids->n == uids->cap) {
      int cap = uids->cap ? uids->cap * 2 : 64;
      unsigned *grown = realloc(uids->uids, (size_t)cap * sizeof *grown);

      if (!grown) {
        uids->oom = 1;
        return;
      }

      uids->uids = grown;
      uids->cap = cap;
    }

    uids->uids[uids->n++] = (unsigned)value;
  }
}

static int cmp_uid(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a;
  unsigned y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}

int ctui_wm_imapc_search(CTUI_WM_IMAPC *imap, const char *criteria,
                         unsigned **uids, int *count, char *err,
                         size_t err_cap) {
  *uids = NULL;
  *count = 0;
  char cmd[512];
  snprintf(cmd, sizeof cmd, "UID SEARCH %s%s",
           ctui_wm_imapc_has(imap, "ESEARCH") ? "RETURN (ALL) " : "", criteria);
  UIDS uid_list = {0};
  CHAIN chain = {.out = &uid_list};

  if (chained(imap, on_search, &chain, err, err_cap, cmd) != 0 ||
      uid_list.oom) {
    if (uid_list.oom) {
      snprintf(err, err_cap, "a search answer too big or broken");
    }

    free(uid_list.uids);
    return -1;
  }

  if (uid_list.n) {
    qsort(uid_list.uids, (size_t)uid_list.n, sizeof *uid_list.uids, cmp_uid);
  }

  *uids = uid_list.uids;
  *count = uid_list.n;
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

static int wait_cont(CTUI_WM_IMAPC *imap, const char *tag, char *err,
                     size_t err_cap) {
  for (;;) {
    deadline(imap);
    CTUI_WM_IMAP_RESP resp;

    if (ctui_wm_imapc_read(imap, err, err_cap) != 0 ||
        ctui_wm_imap_parse(imap->in.s, imap->in.len, &resp, err, err_cap) !=
            0) {
      return -1;
    }

    note(imap, &resp);
    int rc = 1;

    if (!strcmp(resp.tag, "+")) {
      rc = 0;
    }

    else if (!strcmp(resp.tag, tag) ||
             (!strcmp(resp.tag, "*") && !strcmp(resp.status, "BYE"))) {
      snprintf(err, err_cap, "%s %s", resp.status[0] ? resp.status : "?",
               resp.text);
      rc = -1;
    }

    else if (imap->untagged) {
      imap->untagged(imap, &resp, imap->ud);
    }

    ctui_wm_imap_free(&resp);
    if (rc <= 0) {
      return rc;
    }
  }
}

static int send_segs(CTUI_WM_IMAPC *imap, const SEG *seg, int count, char *tag,
                     size_t tag_cap, char *err, size_t err_cap) {
  snprintf(tag, tag_cap, "a%u", ++imap->tag);
  size_t verb = strcspn(seg[0].s, " ");
  ctui_logf(E_DBG, "[CTUI_WM:MAIL] - %s: %s %.*s\n", imap->host, tag, (int)verb,
            seg[0].s);
  char head[80];
  int written = snprintf(head, sizeof head, "%s ", tag);

  if (send_all(imap, head, (size_t)written, err, err_cap) != 0) {
    return -1;
  }

  int plus = ctui_wm_imapc_has(imap, "LITERAL+");
  int minus = ctui_wm_imapc_has(imap, "LITERAL-");

  for (int i = 0; i < count; i++) {
    if (seg[i].literal) {
      int nonsync = plus || (minus && seg[i].n <= 4096);
      char lit[40];
      int lit_len = snprintf(lit, sizeof lit, "{%zu%s}\r\n", seg[i].n,
                             nonsync ? "+" : "");

      if (send_all(imap, lit, (size_t)lit_len, err, err_cap) != 0 ||
          (!nonsync && wait_cont(imap, tag, err, err_cap) != 0)) {
        return -1;
      }
    }

    if (send_all(imap, seg[i].s, seg[i].n, err, err_cap) != 0) {
      return -1;
    }
  }

  return send_all(imap, "\r\n", 2, err, err_cap);
}

int ctui_wm_imapc_search_q(CTUI_WM_IMAPC *imap, const CTUI_WM_QUERY *query,
                           unsigned **uids, int *count, char *err,
                           size_t err_cap) {
  *uids = NULL;
  *count = 0;

  if (!query->n) {
    snprintf(err, err_cap, "nothing to search for");
    return -1;
  }

  /* the words between literals as plain text, each literal a piece */
  CTUI_BUF text = {0};
  size_t *cut = calloc((size_t)query->n * 2 + 2, sizeof *cut);
  SEG *seg = calloc((size_t)query->n * 2 + 2, sizeof *seg);

  if (!cut || !seg) {
    free(cut);
    free(seg);
    snprintf(err, err_cap, "out of memory");

    return -1;
  }

  int ns = 0;
  ctui_buf_printf(&text, "UID SEARCH %s%s",
                  ctui_wm_imapc_has(imap, "ESEARCH") ? "RETURN (ALL) " : "",
                  query->utf8 ? "CHARSET UTF-8 " : "");
  size_t from = 0;

  for (int i = 0; i < query->n; i++) {
    const char *str = query->t[i].s;
    if (i) {
      ctui_buf_add(&text, " ", 1);
    }

    if (query->t[i].kind == CTUI_WM_QUERY_ATOM) {
      ctui_buf_add(&text, str, strlen(str));
    }

    else if (ctui_wm_imap_quote(&text, str) != 0) {
      /* the text so far a piece, then the literal */
      cut[ns] = from;
      seg[ns++] = (SEG){NULL, text.len - from, 0};
      seg[ns++] = (SEG){str, strlen(str), 1};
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

  UIDS uid_list = {0};
  CHAIN chain = {.out = &uid_list, .prev = imap->untagged, .prev_ud = imap->ud};

  imap->untagged = on_search;
  imap->ud = &chain;
  char tag[16];

  rc = send_segs(imap, seg, ns, tag, sizeof tag, err, err_cap) == 0
           ? finish(imap, tag, NULL, err, err_cap)
           : -1;
  imap->untagged = chain.prev;
  imap->ud = chain.prev_ud;

  if (rc == 0 && uid_list.oom) {
    snprintf(err, err_cap, "a search answer too big or broken");
    rc = -1;
  }

  if (rc != 0) {
    free(uid_list.uids);
    goto out;
  }

  if (uid_list.n) {
    qsort(uid_list.uids, (size_t)uid_list.n, sizeof *uid_list.uids, cmp_uid);
  }

  *uids = uid_list.uids;
  *count = uid_list.n;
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

static void header_into(const CTUI_WM_IMAP_VAL *val, char *out, size_t cap) {
  const char *text = val ? ctui_wm_imap_str(val) : NULL;
  CTUI_BUF buf = {0};

  if (text) {
    ctui_wm_mail_header_text(text, strlen(text), &buf);
  }

  /* cut at a character's start */
  size_t size = buf.len < cap - 1 ? buf.len : cap - 1;
  while (size > 0 && size < buf.len &&
         ((unsigned char)buf.s[size] & 0xC0) == 0x80) {
    size--;
  }

  if (size) {
    memcpy(out, buf.s, size);
  }

  out[size] = '\0';
  free(buf.s);
}

static void on_fetch(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                     void *ctx) {
  CHAIN *chain = ctx;
  ENVS *envs = chain->out;

  if (resp->data.n < 3 || !ctui_wm_imap_is(&resp->data.items[1], "FETCH") ||
      resp->data.items[2].kind != CTUI_WM_IMAP_LIST) {
    pass(imap, resp, chain);
    return;
  }

  const CTUI_WM_IMAP_VAL *item = &resp->data.items[2];
  long long uid = ctui_wm_imap_num(ctui_wm_imap_item(item, "UID"));
  const CTUI_WM_IMAP_VAL *env = ctui_wm_imap_item(item, "ENVELOPE");

  if (uid <= 0 || uid > 0xFFFFFFFFll || !env ||
      env->kind != CTUI_WM_IMAP_LIST || env->n < 3 || envs->got >= envs->room) {
    return;
  }

  CTUI_WM_IMAPC_ENVELOPE *envelope = &envs->out[envs->got++];
  memset(envelope, 0, sizeof *envelope);
  envelope->uid = (unsigned)uid;
  header_into(&env->items[1], envelope->subject, sizeof envelope->subject);
  /* from: ((name adl mailbox host) ...), the first one */
  const CTUI_WM_IMAP_VAL *from = &env->items[2];

  if (from->kind == CTUI_WM_IMAP_LIST && from->n > 0 &&
      from->items[0].kind == CTUI_WM_IMAP_LIST && from->items[0].n >= 4) {
    const CTUI_WM_IMAP_VAL *val = from->items[0].items;
    header_into(&val[0], envelope->from, sizeof envelope->from);

    if (!envelope->from[0]) {
      const char *mb = ctui_wm_imap_str(&val[2]);
      const char *host = ctui_wm_imap_str(&val[3]);
      char addr[512];

      snprintf(addr, sizeof addr, "%s%s%s", mb ? mb : "",
               host && *host ? "@" : "", host ? host : "");
      header_into(&(CTUI_WM_IMAP_VAL){.kind = CTUI_WM_IMAP_STRING,
                                      .s = addr,
                                      .len = strlen(addr)},
                  envelope->from, sizeof envelope->from);
    }
  }
}

int ctui_wm_imapc_envelopes(CTUI_WM_IMAPC *imap, const unsigned *uids,
                            int count, CTUI_WM_IMAPC_ENVELOPE *out, int *got,
                            char *err, size_t err_cap) {
  *got = 0;
  if (count <= 0) {
    return 0;
  }

  CTUI_BUF cmd = {0};
  ctui_buf_add(&cmd, "UID FETCH ", 10);

  for (int i = 0; i < count; i++) {
    char num[16];
    int written = snprintf(num, sizeof num, "%s%u", i ? "," : "", uids[i]);

    ctui_buf_add(&cmd, num, (size_t)written);
  }

  ctui_buf_add(&cmd, " (UID ENVELOPE)", 15);
  ENVS envs = {out, count, 0};
  CHAIN chain = {.out = &envs};
  int rc = chained(imap, on_fetch, &chain, err, err_cap, cmd.s);

  free(cmd.s);
  *got = envs.got;
  return rc;
}

/* --- the reader's --- */

typedef struct {
  CTUI_WM_MAIL_FOLDER *f;
  int n, cap, oom;
} FOLDERS;

static void on_list(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                    void *ctx) {
  CHAIN *chain = ctx;
  FOLDERS *folders = chain->out;
  CTUI_WM_MAIL_FOLDER folder;

  if (!ctui_wm_mail_folder_from(resp, &folder)) {
    pass(imap, resp, chain);
    return;
  }

  for (int i = 0; i < folders->n; i++) {
    if (!strcmp(folders->f[i].name, folder.name)) {
      return; /* listed twice */
    }
  }

  if (folders->n == folders->cap) {
    int cap = folders->cap ? folders->cap * 2 : 32;
    CTUI_WM_MAIL_FOLDER *mail_folder =
        realloc(folders->f, (size_t)cap * sizeof *mail_folder);

    if (!mail_folder) {
      folders->oom = 1;
      return;
    }

    folders->f = mail_folder;
    folders->cap = cap;
  }

  folders->f[folders->n++] = folder;
}

int ctui_wm_imapc_list(CTUI_WM_IMAPC *imap, CTUI_WM_MAIL_FOLDER **out,
                       int *count, char *err, size_t err_cap) {
  *out = NULL;
  *count = 0;
  FOLDERS folders = {0};
  CHAIN chain = {.out = &folders};
  const char *cmd = ctui_wm_imapc_has(imap, "SPECIAL-USE")
                        ? "LIST \"\" \"*\" RETURN (SPECIAL-USE)"
                        : "LIST \"\" \"*\"";

  if (chained(imap, on_list, &chain, err, err_cap, cmd) != 0 || folders.oom) {
    if (folders.oom) {
      snprintf(err, err_cap, "out of memory");
    }

    free(folders.f);
    return -1;
  }

  ctui_wm_mail_folders_sort(folders.f, folders.n);
  *out = folders.f;
  *count = folders.n;

  return 0;
}

typedef struct {
  CTUI_WM_IMAPC_SUMMARY_FN fn;
  void *ud;
} SUMS;

/* "* N FETCH (...)": N and the list, else NULL */
static const CTUI_WM_IMAP_VAL *fetch_of(const CTUI_WM_IMAP_RESP *resp,
                                        long long *seq) {
  if (strcmp(resp->tag, "*") != 0 || resp->data.n < 3 ||
      !ctui_wm_imap_is(&resp->data.items[1], "FETCH") ||
      resp->data.items[2].kind != CTUI_WM_IMAP_LIST) {
    return NULL;
  }

  *seq = ctui_wm_imap_num(&resp->data.items[0]);
  return &resp->data.items[2];
}

static void on_summary(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                       void *ctx) {
  CHAIN *chain = ctx;
  SUMS *sums = chain->out;
  long long seq;
  const CTUI_WM_IMAP_VAL *val = fetch_of(resp, &seq);
  CTUI_WM_MAIL_SUMMARY summary;

  if (val && ctui_wm_mail_summary(seq, val, &summary)) {
    sums->fn(&summary, sums->ud);
  }

  else {
    pass(imap, resp, chain); /* a flag change pushed meanwhile */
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

int ctui_wm_imapc_summaries(CTUI_WM_IMAPC *imap, const char *set,
                            CTUI_WM_IMAPC_SUMMARY_FN fn, void *ctx, char *err,
                            size_t err_cap) {
  if (!set_ok(set, err, err_cap)) {
    return -1;
  }

  CTUI_BUF cmd = {0};
  ctui_buf_printf(
      &cmd, "UID FETCH %s (UID FLAGS ENVELOPE INTERNALDATE RFC822.SIZE)", set);
  SUMS sums = {fn, ctx};
  CHAIN chain = {.out = &sums};
  int rc = cmd.s ? chained(imap, on_summary, &chain, err, err_cap, cmd.s) : -1;

  if (!cmd.s) {
    snprintf(err, err_cap, "out of memory");
  }

  free(cmd.s);
  return rc;
}

/* --- resync (RFC 7162) --- */

int ctui_wm_imapc_enable_qresync(CTUI_WM_IMAPC *imap, char *err,
                                 size_t err_cap) {
  if (!ctui_wm_imapc_has(imap, "QRESYNC")) {
    return 0;
  }

  if (ctui_wm_imapc_cmd(imap, err, err_cap, "ENABLE QRESYNC") != 0) {
    return -1;
  }

  imap->qresync = 1;
  return 0;
}

typedef struct {
  const CTUI_WM_IMAPC_SYNC *cb;
  CTUI_WM_IMAPC_STATUS *st; /* SELECT's, else NULL */
} SYNC;

/* a FETCH with UID and FLAGS, or a VANISHED (EARLIER), to the callbacks;
 * the rest on (SELECT's codes into st first) */
static void on_sync(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                    void *ctx) {
  CHAIN *chain = ctx;
  SYNC *y = chain->out;
  const CTUI_WM_IMAPC_SYNC *callbacks = y->cb;
  long long seq;
  const CTUI_WM_IMAP_VAL *val = fetch_of(resp, &seq);

  if (val) {
    long long uid = ctui_wm_imap_num(ctui_wm_imap_item(val, "UID"));
    const CTUI_WM_IMAP_VAL *flags = ctui_wm_imap_item(val, "FLAGS");

    if (uid > 0 && uid <= 0xFFFFFFFFll && flags && callbacks &&
        callbacks->flags) {
      callbacks->flags((unsigned)uid, ctui_wm_mail_flags(flags), callbacks->ud);
      return;
    }
  }

  else if (!strcmp(resp->tag, "*") && resp->data.n == 3 &&
           ctui_wm_imap_is(&resp->data.items[0], "VANISHED") &&
           resp->data.items[1].kind == CTUI_WM_IMAP_LIST &&
           resp->data.items[1].n == 1 &&
           ctui_wm_imap_is(&resp->data.items[1].items[0], "EARLIER")) {
    const char *set = ctui_wm_imap_str(&resp->data.items[2]);
    unsigned *uids;
    int count;

    if (set && ctui_wm_imap_set_parse(set, CTUI_WM_IMAPC_MAX_UIDS, &uids,
                                      &count) == 0) {
      if (callbacks && callbacks->vanished && count) {
        callbacks->vanished(uids, count, callbacks->ud);
      }

      free(uids);
    }

    return;
  }

  if (y->st) {
    on_examine(
        imap, resp,
        &(CHAIN){.prev = chain->prev, .prev_ud = chain->prev_ud, .out = y->st});
    return;
  }

  pass(imap, resp, chain);
}

int ctui_wm_imapc_select_since(CTUI_WM_IMAPC *imap, const char *mailbox,
                               long long validity, long long modseq,
                               CTUI_WM_IMAPC_STATUS *st,
                               const CTUI_WM_IMAPC_SYNC *callbacks, char *err,
                               size_t err_cap) {
  *st = (CTUI_WM_IMAPC_STATUS){-1, -1, -1, -1, -1};
  char *cmd = with_mailbox("SELECT", mailbox, err, err_cap);

  if (!cmd) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, cmd, strlen(cmd));
  free(cmd);

  if (imap->qresync && validity > 0 && modseq > 0) {
    ctui_buf_printf(&buf, " (QRESYNC (%lld %lld))", validity, modseq);
  }

  else if (imap->qresync || ctui_wm_imapc_has(imap, "CONDSTORE")) {
    ctui_buf_add(&buf, " (CONDSTORE)", 12);
  }

  if (!buf.s) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  SYNC y = {callbacks, st};
  CHAIN chain = {.out = &y};
  int rc = chained(imap, on_sync, &chain, err, err_cap, buf.s);

  free(buf.s);
  return rc;
}

int ctui_wm_imapc_flags(CTUI_WM_IMAPC *imap, const char *set, long long since,
                        const CTUI_WM_IMAPC_SYNC *callbacks, char *err,
                        size_t err_cap) {
  if (!set_ok(set, err, err_cap)) {
    return -1;
  }

  CTUI_BUF cmd = {0};
  ctui_buf_printf(&cmd, "UID FETCH %s (UID FLAGS)", set);

  if (since > 0) {
    ctui_buf_printf(&cmd, " (CHANGEDSINCE %lld)", since);
  }

  if (!cmd.s) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  SYNC y = {callbacks, NULL};
  CHAIN chain = {.out = &y};
  int rc = chained(imap, on_sync, &chain, err, err_cap, cmd.s);

  free(cmd.s);
  return rc;
}

typedef struct {
  unsigned uid;
  CTUI_WM_MAIL_HEAD *h;
  int got;
} HEAD;

static void on_head(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                    void *ctx) {
  CHAIN *chain = ctx;
  HEAD *head = chain->out;
  long long seq;
  const CTUI_WM_IMAP_VAL *val = fetch_of(resp, &seq);

  if (!val || head->got ||
      ctui_wm_imap_num(ctui_wm_imap_item(val, "UID")) != (long long)head->uid ||
      !ctui_wm_imap_item(val, "BODYSTRUCTURE")) {
    pass(imap, resp, chain);
    return;
  }

  head->got = ctui_wm_mail_head(val, head->h) == 0;
}

int ctui_wm_imapc_head(CTUI_WM_IMAPC *imap, unsigned uid, CTUI_WM_MAIL_HEAD *h,
                       char *err, size_t err_cap) {
  memset(h, 0, sizeof *h);
  char cmd[96];
  snprintf(cmd, sizeof cmd,
           "UID FETCH %u (UID ENVELOPE INTERNALDATE BODYSTRUCTURE)", uid);
  HEAD head = {uid, h, 0};
  CHAIN chain = {.out = &head};

  if (chained(imap, on_head, &chain, err, err_cap, cmd) != 0) {
    ctui_wm_mail_head_free(h);
    return -1;
  }

  if (!head.got) {
    snprintf(err, err_cap, "no such message (UID %u)", uid);
    return -1;
  }

  return 0;
}

typedef struct {
  unsigned uid;
  const char *const *secs;
  int n;
  CTUI_BUF *out;
} SECS;

static void on_sections(CTUI_WM_IMAPC *imap, const CTUI_WM_IMAP_RESP *resp,
                        void *ctx) {
  CHAIN *chain = ctx;
  SECS *sections = chain->out;
  long long seq;
  const CTUI_WM_IMAP_VAL *val = fetch_of(resp, &seq);

  if (!val || ctui_wm_imap_num(ctui_wm_imap_item(val, "UID")) !=
                  (long long)sections->uid) {
    pass(imap, resp, chain);
    return;
  }

  /* BODY[1.2] or BODY[1.2]<0> and its value */
  for (int i = 0; i + 1 < val->n; i += 2) {
    const CTUI_WM_IMAP_VAL *item = &val->items[i];
    const CTUI_WM_IMAP_VAL *imap_val = &val->items[i + 1];

    if (item->kind != CTUI_WM_IMAP_ATOM ||
        strncasecmp(item->s, "BODY[", 5) != 0 ||
        imap_val->kind == CTUI_WM_IMAP_LIST) {
      continue;
    }

    for (int j = 0; j < sections->n; j++) {
      size_t text_len = strlen(sections->secs[j]);
      if (!strncasecmp(item->s + 5, sections->secs[j], text_len) &&
          item->s[5 + text_len] == ']') {
        sections->out[j].len = 0;
        ctui_buf_add(&sections->out[j], imap_val->s ? imap_val->s : "",
                     imap_val->s ? imap_val->len : 0);
        ctui_buf_add(&sections->out[j], "", 0);
      }
    }
  }
}

int ctui_wm_imapc_sections(CTUI_WM_IMAPC *imap, unsigned uid,
                           const char *const *secs, int count, long long max,
                           CTUI_BUF *out, char *err, size_t err_cap) {
  CTUI_BUF cmd = {0};
  ctui_buf_printf(&cmd, "UID FETCH %u (UID", uid);

  for (int i = 0; i < count; i++) {
    /* a section is digits and dots, or a word (HEADER, TEXT) */
    if (!secs[i][0] ||
        secs[i][strspn(secs[i], "0123456789.ABCDEFGHIJKLMNOPQRSTUVWXYZ")]) {
      free(cmd.s);
      snprintf(err, err_cap, "a bad section");
      return -1;
    }

    if (max > 0) {
      ctui_buf_printf(&cmd, " BODY.PEEK[%s]<0.%lld>", secs[i], max);
    }

    else {
      ctui_buf_printf(&cmd, " BODY.PEEK[%s]", secs[i]);
    }
  }

  ctui_buf_add(&cmd, ")", 1);
  SECS sections = {uid, secs, count, out};
  CHAIN chain = {.out = &sections};
  int rc = cmd.s ? chained(imap, on_sections, &chain, err, err_cap, cmd.s) : -1;

  free(cmd.s);
  return rc;
}

int ctui_wm_imapc_store(CTUI_WM_IMAPC *imap, unsigned uid, int add,
                        const char *flags, char *err, size_t err_cap) {
  char set[16];
  snprintf(set, sizeof set, "%u", uid);
  return ctui_wm_imapc_store_set(imap, set, add, flags, err, err_cap);
}

int ctui_wm_imapc_store_set(CTUI_WM_IMAPC *imap, const char *set, int add,
                            const char *flags, char *err, size_t err_cap) {
  if (strpbrk(flags, "()\r\n\"")) {
    snprintf(err, err_cap, "bad flags");
    return -1;
  }

  if (!set_ok(set, err, err_cap)) {
    return -1;
  }

  return ctui_wm_imapc_cmd(imap, err, err_cap,
                           "UID STORE %s %cFLAGS.SILENT (%s)", set,
                           add ? '+' : '-', flags);
}

void ctui_wm_imapc_copyuid_free(CTUI_WM_IMAPC_COPYUID *copyuid) {
  free(copyuid->src);
  free(copyuid->dst);
  memset(copyuid, 0, sizeof *copyuid);
}

/* the \Deleted messages in set gone: UID EXPUNGE set, else EXPUNGE */
static int expunge_set(CTUI_WM_IMAPC *imap, const char *set, char *err,
                       size_t err_cap) {
  if (ctui_wm_imapc_has(imap, "UIDPLUS")) {
    return ctui_wm_imapc_cmd(imap, err, err_cap, "UID EXPUNGE %s", set);
  }

  return ctui_wm_imapc_cmd(imap, err, err_cap, "EXPUNGE");
}

int ctui_wm_imapc_move(CTUI_WM_IMAPC *imap, const char *set, const char *dest,
                       CTUI_WM_IMAPC_COPYUID *copyuid, char *err,
                       size_t err_cap) {
  if (copyuid) {
    memset(copyuid, 0, sizeof *copyuid);
  }

  if (!set_ok(set, err, err_cap)) {
    return -1;
  }

  CTUI_BUF name = {0};
  if (ctui_wm_imap_quote(&name, dest) != 0) {
    free(name.s);
    snprintf(err, err_cap, "%s: a mailbox name to encode", dest);
    return -1;
  }

  imap->copy_validity = -1;
  int rc;

  if (ctui_wm_imapc_has(imap, "MOVE")) {
    rc = ctui_wm_imapc_cmd(imap, err, err_cap, "UID MOVE %s %s", set, name.s);
  }

  else {
    rc = ctui_wm_imapc_cmd(imap, err, err_cap, "UID COPY %s %s", set, name.s);
    if (rc == 0) {
      rc = ctui_wm_imapc_store_set(imap, set, 1, "\\Deleted", err, err_cap);
    }

    if (rc == 0) {
      rc = expunge_set(imap, set, err, err_cap);
    }
  }

  free(name.s);
  if (rc == 0 && copyuid && imap->copy_validity > 0 && imap->copy_src.s &&
      imap->copy_dst.s) {
    unsigned *src_uids = NULL;
    unsigned *dst_uids = NULL;
    int arg_count = 0;
    int box_count = 0;

    if (ctui_wm_imap_set_parse(imap->copy_src.s, CTUI_WM_IMAPC_MAX_UIDS,
                               &src_uids, &arg_count) == 0 &&
        ctui_wm_imap_set_parse(imap->copy_dst.s, CTUI_WM_IMAPC_MAX_UIDS,
                               &dst_uids, &box_count) == 0 &&
        arg_count == box_count && arg_count > 0) {
      copyuid->validity = imap->copy_validity;
      copyuid->src = src_uids;
      copyuid->dst = dst_uids;
      copyuid->n = arg_count;
    }

    else {
      free(src_uids);
      free(dst_uids);
    }
  }

  return rc;
}

int ctui_wm_imapc_expunge(CTUI_WM_IMAPC *imap, const char *set, char *err,
                          size_t err_cap) {
  if (ctui_wm_imapc_store_set(imap, set, 1, "\\Deleted", err, err_cap) != 0) {
    return -1;
  }

  return expunge_set(imap, set, err, err_cap);
}

int ctui_wm_imapc_append(CTUI_WM_IMAPC *imap, const char *mailbox,
                         const char *flags, const char *msg, size_t text_len,
                         char *err, size_t err_cap) {
  if (strpbrk(flags, "()\r\n\"") || strlen(msg) != text_len) {
    snprintf(err, err_cap, "bad flags, or a NUL in the message");
    return -1;
  }

  CTUI_BUF cmd = {0};
  ctui_buf_add(&cmd, "APPEND ", 7);

  if (ctui_wm_imap_quote(&cmd, mailbox) != 0) {
    free(cmd.s);
    snprintf(err, err_cap, "a mailbox name APPEND can't send");
    return -1;
  }

  ctui_buf_printf(&cmd, " (%s) {%zu}", flags, text_len);
  char tag[16];
  /* the literal goes as the answer to the server's "+" */
  int rc =
      cmd.s && start(imap, tag, sizeof tag, cmd.s, cmd.len, err, err_cap) == 0
          ? finish(imap, tag, msg, err, err_cap)
          : -1;

  free(cmd.s);
  return rc;
}

/* --- IDLE --- */

int ctui_wm_imapc_idle_begin(CTUI_WM_IMAPC *imap, char *err, size_t err_cap) {
  char tag[16];
  if (start(imap, tag, sizeof tag, "IDLE", 4, err, err_cap) != 0) {
    return -1;
  }

  for (;;) {
    deadline(imap);
    CTUI_WM_IMAP_RESP resp;

    if (ctui_wm_imapc_read(imap, err, err_cap) != 0 ||
        ctui_wm_imap_parse(imap->in.s, imap->in.len, &resp, err, err_cap) !=
            0) {
      return -1;
    }

    note(imap, &resp);
    int rc = 1;

    if (!strcmp(resp.tag, "+")) {
      snprintf(imap->idle_tag, sizeof imap->idle_tag, "%s", tag);
      rc = 0;
    }

    else if (!strcmp(resp.tag, tag) ||
             (!strcmp(resp.tag, "*") && !strcmp(resp.status, "BYE"))) {
      snprintf(err, err_cap, "IDLE: %s %s", resp.status[0] ? resp.status : "?",
               resp.text);
      rc = -1;
    }

    else if (imap->untagged) {
      imap->untagged(imap, &resp, imap->ud);
    }

    ctui_wm_imap_free(&resp);
    if (rc <= 0) {
      return rc;
    }
  }
}

int ctui_wm_imapc_idle_wait(CTUI_WM_IMAPC *imap, int wake_fd, long until,
                            char *err, size_t err_cap) {
  for (;;) {
    if (!cserve_conn_pending(imap->conn)) {
      long left = until - cserve_net_now();
      if (left <= 0) {
        return 0;
      }

      struct pollfd poll_fds[2] = {{cserve_conn_fd(imap->conn), POLLIN, 0},
                                   {wake_fd, POLLIN, 0}};
      int ready = poll(poll_fds, wake_fd >= 0 ? 2 : 1,
                       left > 60000 ? 60000 : (int)left);

      if (ready < 0 && errno != EINTR) {
        snprintf(err, err_cap, "poll: %s", strerror(errno));
        return -1;
      }

      if (ready > 0 && wake_fd >= 0 && poll_fds[1].revents) {
        return 2;
      }

      if (ready <= 0 || !poll_fds[0].revents) {
        continue;
      }
    }

    deadline(imap);
    CTUI_WM_IMAP_RESP resp;

    if (ctui_wm_imapc_read(imap, err, err_cap) != 0 ||
        ctui_wm_imap_parse(imap->in.s, imap->in.len, &resp, err, err_cap) !=
            0) {
      return -1;
    }

    note(imap, &resp);
    int rc = -2; /* go on waiting */

    if (!strcmp(resp.tag, "*") && !strcmp(resp.status, "BYE")) {
      snprintf(err, err_cap, "the server hung up: %s", resp.text);
      rc = -1;
    }

    else if (imap->idle_tag[0] && !strcmp(resp.tag, imap->idle_tag)) {
      /* the server ended IDLE itself */
      imap->idle_tag[0] = '\0';
      if (strcmp(resp.status, "OK") != 0) {
        snprintf(err, err_cap, "IDLE: %s %s", resp.status, resp.text);
        rc = -1;
      }

      else {
        rc = 1;
      }
    }

    else if (!strcmp(resp.tag, "*") && !resp.status[0]) {
      if (imap->untagged) {
        imap->untagged(imap, &resp, imap->ud);
      }

      rc = 1;
    }

    ctui_wm_imap_free(&resp);
    if (rc != -2) {
      return rc;
    }
  }
}

int ctui_wm_imapc_idle_done(CTUI_WM_IMAPC *imap, char *err, size_t err_cap) {
  if (!imap->idle_tag[0]) {
    return 0;
  }

  char tag[16];
  snprintf(tag, sizeof tag, "%s", imap->idle_tag);
  imap->idle_tag[0] = '\0';

  if (send_all(imap, "DONE\r\n", 6, err, err_cap) != 0) {
    return -1;
  }

  return finish(imap, tag, NULL, err, err_cap);
}

void ctui_wm_imapc_close(CTUI_WM_IMAPC *imap) {
  if (imap->conn) {
    char err[128];
    char tag[16];
    int keep = imap->timeout_ms;

    imap->timeout_ms = 2000;
    if (imap->idle_tag[0]) {
      ctui_wm_imapc_idle_done(imap, err, sizeof err);
    }

    if (start(imap, tag, sizeof tag, "LOGOUT", 6, err, sizeof err) == 0) {
      finish(imap, tag, NULL, err, sizeof err);
    }

    imap->timeout_ms = keep;
    cserve_conn_close(imap->conn);
  }

  free(imap->in.s);
  free(imap->copy_src.s);
  free(imap->copy_dst.s);
  memset(imap, 0, sizeof *imap);
}
