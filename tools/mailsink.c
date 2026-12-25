/* mailsink: a dev mail server that catches what it's sent (PLAN.md
 * "Sending, planned", c0). SMTP in -- on a plain port with STARTTLS when
 * given a certificate, and TLS from the first byte on another -- every
 * mail kept as DIR/N.eml plus its envelope in DIR/N.json; the caught
 * mails as web pages. Nothing is ever relayed. On plugins/net's server
 * side (listen.h, httpd.h).
 *
 *   tools/mailsink [--dir DIR] [--host 127.0.0.1] [--smtp 2525]
 *                  [--smtps 4650] [--http 8025] [--cert F --key F]
 *                  [--user U --pass P] [--require-tls] [--max-size N]
 *
 * --user/--pass: AUTH PLAIN/LOGIN must name them and MAIL needs AUTH
 * first (XOAUTH2 takes any token for the user); without them AUTH takes
 * anything and isn't required. --require-tls: AUTH and MAIL only after
 * STARTTLS. A recipient whose local part is "reject" is refused (550), a
 * failure path to look at. DIR defaults to $XDG_RUNTIME_DIR/mailsink.
 * Certificates: tools/certs. */
#define _GNU_SOURCE
#include "b64.h"
#include "conn.h"
#include "httpd.h"
#include "listen.h"

#include "json/json.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LINE_MAX_SMTP 4096
#define RCPT_MAX 100

static struct {
  char dir[4096];
  const char *user, *pass;
  int require_tls;
  long long max_size;
  CSERVE_TLS_SERVER *tls;
  pthread_mutex_t lock;
  int next; /* the next mail's number */
} G = {.max_size = 25 << 20, .lock = PTHREAD_MUTEX_INITIALIZER};

static int g_stop[2] = {-1, -1};

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
  char line[1024];
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  time_t now = time(NULL);
  struct tm tm;
  localtime_r(&now, &tm);
  fprintf(stderr, "%02d:%02d:%02d %s\n", tm.tm_hour, tm.tm_min, tm.tm_sec,
          line);
}

/* --- keeping a mail --- */

typedef struct {
  char peer[64], helo[256], auth[320];
  char from[512];
  int mail; /* MAIL went through ("<>" is a sender too) */
  char *to[RCPT_MAX];
  int nto;
  int tls;
} ENVELOPE;

static void envelope_reset(ENVELOPE *envelope) {
  for (int i = 0; i < envelope->nto; i++) {
    free(envelope->to[i]);
  }

  envelope->nto = 0;
  envelope->mail = 0;
  envelope->from[0] = '\0';
}

static int write_file(const char *path, const char *data, size_t len) {
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

  if (fd < 0) {
    return -1;
  }

  while (len > 0) {
    ssize_t w = write(fd, data, len);
    if (w < 0 && errno == EINTR) {
      continue;
    }

    if (w <= 0) {
      close(fd);
      unlink(tmp);
      return -1;
    }

    data += w;
    len -= (size_t)w;
  }

  close(fd);
  return rename(tmp, path);
}

/* the mail (data, `text_len` bytes) and its envelope into DIR: its number, or
 * -1 */
static int keep(const ENVELOPE *envelope, const char *data, size_t text_len) {
  pthread_mutex_lock(&G.lock);
  int num = G.next++;
  pthread_mutex_unlock(&G.lock);
  char path[4200];

  snprintf(path, sizeof path, "%s/%d.eml", G.dir, num);
  if (write_file(path, data, text_len) != 0) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"n\": %d, \"time\": %lld, \"size\": %zu, ", num,
                  (long long)time(NULL), text_len);
  ctui_buf_add(&buf, "\"from\": ", 8);
  ctui_json_quote(&buf, envelope->from);
  ctui_buf_add(&buf, ", \"to\": [", 9);

  for (int i = 0; i < envelope->nto; i++) {
    if (i) {
      ctui_buf_add(&buf, ", ", 2);
    }

    ctui_json_quote(&buf, envelope->to[i]);
  }

  ctui_buf_add(&buf, "], \"auth\": ", 11);
  ctui_json_quote(&buf, envelope->auth);
  ctui_buf_add(&buf, ", \"helo\": ", 10);
  ctui_json_quote(&buf, envelope->helo);
  ctui_buf_add(&buf, ", \"peer\": ", 10);
  ctui_json_quote(&buf, envelope->peer);
  ctui_buf_printf(&buf, ", \"tls\": %s}\n", envelope->tls ? "true" : "false");
  snprintf(path, sizeof path, "%s/%d.json", G.dir, num);
  int ok = write_file(path, buf.s, buf.len);

  free(buf.s);
  return ok == 0 ? num : -1;
}

/* the highest N.eml in DIR, plus one */
static int scan_next(void) {
  DIR *folder = opendir(G.dir);
  int next = 1;
  struct dirent *entry;

  while (folder && (entry = readdir(folder))) {
    int number = atoi(entry->d_name);
    if (number >= next && strstr(entry->d_name, ".eml")) {
      next = number + 1;
    }
  }

  if (folder) {
    closedir(folder);
  }

  return next;
}

/* --- SMTP --- */

typedef struct {
  CSERVE_CONN *c;
  ENVELOPE e;
  int helo, authed, errors;
  char err[256];
} SESSION;

static int reply(SESSION *session, const char *text) {
  size_t len = strlen(text);
  char buf[1024];

  snprintf(buf, sizeof buf, "%s\r\n", text);
  return cserve_conn_write(session->c, buf, len + 2, session->err,
                           sizeof session->err);
}

/* the address inside "<...>" after a verb's colon ("FROM:<a@b> SIZE=1"):
 * copied into out, the rest (parameters) returned, or NULL */
static const char *path_arg(const char *arg, char *out, size_t cap) {
  arg += strspn(arg, " ");
  if (*arg != '<') {
    return NULL;
  }

  const char *end = strchr(arg, '>');
  if (!end || (size_t)(end - arg - 1) >= cap) {
    return NULL;
  }

  memcpy(out, arg + 1, (size_t)(end - arg - 1));
  out[end - arg - 1] = '\0';
  return end + 1;
}

/* a line of base64 decoded (NUL-terminated) into out: its length, or -1 */
static long unbase64(const char *in, char *out, size_t cap) {
  size_t len = strlen(in);
  if (len / 4 * 3 + 3 >= cap) {
    return -1;
  }

  size_t slot = ctui_wm_mail_b64_decode(in, len, (unsigned char *)out);
  out[slot] = '\0';
  return (long)slot;
}

/* the client's next line: its length and text in *line, or -1 */
static ssize_t next_line(SESSION *session, const char **line) {
  cserve_conn_deadline(session->c, cserve_net_now() + 300000);
  return cserve_conn_line(session->c, line, LINE_MAX_SMTP, session->err,
                          sizeof session->err);
}

static int auth_check(SESSION *session, const char *user, const char *pass) {
  if (G.user && (strcmp(user, G.user) != 0 || !pass ||
                 strcmp(pass, G.pass ? G.pass : "") != 0)) {
    say("%s AUTH as \"%s\" refused", session->e.peer, user);
    return reply(session, "535 5.7.8 Authentication credentials invalid");
  }

  snprintf(session->e.auth, sizeof session->e.auth, "%s", user);
  session->authed = 1;
  say("%s AUTH as \"%s\"", session->e.peer, user);

  return reply(session, "235 2.7.0 Authentication successful");
}

static int do_auth(SESSION *session, const char *arg) {
  char mech[32] = "";
  sscanf(arg, "%31s", mech);
  const char *init = arg + strlen(mech);
  init += strspn(init, " ");
  char buf[LINE_MAX_SMTP];
  const char *line;

  if (session->authed) {
    return reply(session, "503 5.5.1 Already authenticated");
  }

  if (strcasecmp(mech, "PLAIN") == 0) {
    if (!*init) {
      if (reply(session, "334 ") != 0 || next_line(session, &line) < 0) {
        return -1;
      }

      init = line;
    }

    if (strcmp(init, "*") == 0) {
      return reply(session, "501 5.0.0 Authentication cancelled");
    }

    /* authzid NUL authcid NUL password */
    long number = unbase64(init, buf, sizeof buf);
    const char *authz = buf;
    const char *user = number >= 0 ? memchr(buf, '\0', (size_t)number) : NULL;
    const char *pass =
        user ? memchr(user + 1, '\0', (size_t)(buf + number - user - 1)) : NULL;

    if (!user || !pass) {
      return reply(session, "501 5.5.2 Cannot decode the response");
    }

    (void)authz;
    return auth_check(session, user + 1, pass + 1);
  }

  if (strcasecmp(mech, "LOGIN") == 0) {
    char user[320];
    char pass[320];

    if (*init) {
      if (unbase64(init, user, sizeof user) < 0) {
        return reply(session, "501 5.5.2 Cannot decode the response");
      }
    }

    else {
      if (reply(session, "334 VXNlcm5hbWU6") != 0 ||
          next_line(session, &line) < 0) {
        return -1;
      }

      if (unbase64(line, user, sizeof user) < 0) {
        return reply(session, "501 5.5.2 Cannot decode the response");
      }
    }

    if (reply(session, "334 UGFzc3dvcmQ6") != 0 ||
        next_line(session, &line) < 0) {
      return -1;
    }

    if (strcmp(line, "*") == 0) {
      return reply(session, "501 5.0.0 Authentication cancelled");
    }

    if (unbase64(line, pass, sizeof pass) < 0) {
      return reply(session, "501 5.5.2 Cannot decode the response");
    }

    int rc = auth_check(session, user, pass);
    explicit_bzero(pass, sizeof pass);
    return rc;
  }

  if (strcasecmp(mech, "XOAUTH2") == 0) {
    if (!*init) {
      if (reply(session, "334 ") != 0 || next_line(session, &line) < 0) {
        return -1;
      }

      init = line;
    }

    /* "user=U\1auth=Bearer T\1\1": any token is taken for the user */
    long decoded_len = unbase64(init, buf, sizeof buf);
    if (decoded_len < 0 || strncmp(buf, "user=", 5) != 0 ||
        !strstr(buf, "\1auth=Bearer ")) {
      return reply(session, "501 5.5.2 Cannot decode the response");
    }

    char *soh = strchr(buf, '\1');
    *soh = '\0';

    if (G.user && strcmp(buf + 5, G.user) != 0) {
      say("%s XOAUTH2 as \"%s\" refused", session->e.peer, buf + 5);
      return reply(session, "535 5.7.8 Authentication credentials invalid");
    }

    snprintf(session->e.auth, sizeof session->e.auth, "%s", buf + 5);
    session->authed = 1;
    say("%s XOAUTH2 as \"%s\"", session->e.peer, buf + 5);

    return reply(session, "235 2.7.0 Authentication successful");
  }

  return reply(session, "504 5.5.4 Unrecognized authentication type");
}

/* DATA's lines up to the lone ".", unstuffed: 0 (reply sent), -1 */
static int do_data(SESSION *session) {
  if (reply(session, "354 End data with <CR><LF>.<CR><LF>") != 0) {
    return -1;
  }

  CTUI_BUF buf = {0};
  int big = 0;

  for (;;) {
    const char *line;
    ssize_t got = next_line(session, &line);

    if (got < 0) {
      free(buf.s);
      return -1;
    }

    if (got == 1 && line[0] == '.') {
      break;
    }

    if (line[0] == '.') {
      line++;
      got--;
    }

    if (big || (long long)buf.len + got + 2 > G.max_size) {
      big = 1;
      continue;
    }

    ctui_buf_add(&buf, line, (size_t)got);
    ctui_buf_add(&buf, "\r\n", 2);
  }

  int reply_rc;
  if (big) {
    say("%s a mail over %lld bytes refused", session->e.peer, G.max_size);
    reply_rc = reply(session, "552 5.3.4 Message too big");
  }

  else {
    int num = keep(&session->e, buf.s ? buf.s : "", buf.len);
    char text[128];

    if (num < 0) {
      say("%s couldn't keep a mail: %s", session->e.peer, strerror(errno));
      reply_rc = reply(session, "451 4.3.0 Couldn't keep it");
    }

    else {
      say("%s mail %d from <%s> to %d recipient(s), %zu bytes", session->e.peer,
          num, session->e.from, session->e.nto, buf.len);
      snprintf(text, sizeof text, "250 2.0.0 Ok: queued as %d", num);
      reply_rc = reply(session, text);
    }
  }

  free(buf.s);
  envelope_reset(&session->e);
  return reply_rc;
}

static int ehlo(SESSION *session, const char *name) {
  snprintf(session->e.helo, sizeof session->e.helo, "%s", name);
  session->helo = 1;
  envelope_reset(&session->e);
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "250-mailsink greets %s\r\n", name);
  ctui_buf_printf(&buf, "250-SIZE %lld\r\n", G.max_size);
  ctui_buf_add(&buf, "250-8BITMIME\r\n250-SMTPUTF8\r\n", 28);
  ctui_buf_add(&buf, "250-ENHANCEDSTATUSCODES\r\n", 25);

  if (G.tls && !cserve_conn_tls(session->c)) {
    ctui_buf_add(&buf, "250-STARTTLS\r\n", 14);
  }

  ctui_buf_add(&buf, "250 AUTH PLAIN LOGIN XOAUTH2\r\n", 30);
  int rc = cserve_conn_write(session->c, buf.s, buf.len, session->err,
                             sizeof session->err);

  free(buf.s);
  return rc;
}

/* one command: 0 to go on, 1 to end the session (QUIT), -1 on failure */
static int command(SESSION *session, char *line) {
  char *arg = line + strcspn(line, " ");
  if (*arg) {
    *arg++ = '\0';
  }

  const char *verb = line;
  int tls_ok = !G.require_tls || cserve_conn_tls(session->c);

  if (strcasecmp(verb, "EHLO") == 0) {
    return ehlo(session, *arg ? arg : "(nobody)");
  }

  if (strcasecmp(verb, "HELO") == 0) {
    snprintf(session->e.helo, sizeof session->e.helo, "%s", arg);
    session->helo = 1;
    return reply(session, "250 mailsink");
  }

  if (strcasecmp(verb, "QUIT") == 0) {
    reply(session, "221 2.0.0 Bye");
    return 1;
  }

  if (strcasecmp(verb, "NOOP") == 0) {
    return reply(session, "250 2.0.0 Ok");
  }

  if (strcasecmp(verb, "RSET") == 0) {
    envelope_reset(&session->e);
    return reply(session, "250 2.0.0 Ok");
  }

  if (strcasecmp(verb, "VRFY") == 0) {
    return reply(session, "252 2.1.5 Send some mail, I'll try my best");
  }

  if (!session->helo) {
    session->errors++;
    return reply(session, "503 5.5.1 EHLO first");
  }

  if (strcasecmp(verb, "STARTTLS") == 0) {
    if (!G.tls || cserve_conn_tls(session->c)) {
      return reply(session, "502 5.5.1 Not now");
    }

    if (reply(session, "220 2.0.0 Ready to start TLS") != 0) {
      return -1;
    }

    if (cserve_conn_accept_tls(session->c, G.tls, session->err,
                               sizeof session->err) != 0) {
      say("%s STARTTLS failed: %s", session->e.peer, session->err);
      return -1;
    }

    /* RFC 3207: everything known before is forgotten */
    session->e.tls = 1;
    session->helo = 0;
    session->authed = 0;
    session->e.auth[0] = '\0';
    envelope_reset(&session->e);

    return 0;
  }

  if (strcasecmp(verb, "AUTH") == 0) {
    if (!tls_ok) {
      return reply(session, "538 5.7.11 Encryption required for requested "
                            "authentication mechanism");
    }

    return do_auth(session, arg);
  }

  if (strcasecmp(verb, "MAIL") == 0) {
    if (!tls_ok) {
      return reply(session, "530 5.7.0 Must issue a STARTTLS command first");
    }

    if (G.user && !session->authed) {
      return reply(session, "530 5.7.0 Authentication required");
    }

    if (session->e.mail) {
      return reply(session, "503 5.5.1 Nested MAIL command");
    }

    const char *params =
        strncasecmp(arg, "FROM:", 5) == 0
            ? path_arg(arg + 5, session->e.from, sizeof session->e.from)
            : NULL;
    if (!params) {
      session->errors++;
      return reply(session, "501 5.5.4 Syntax: MAIL FROM:<address>");
    }

    const char *size = strcasestr(params, "SIZE=");
    if (size && atoll(size + 5) > G.max_size) {
      session->e.from[0] = '\0';
      return reply(session, "552 5.3.4 Message size exceeds fixed limit");
    }

    session->e.mail = 1;
    return reply(session, "250 2.1.0 Ok");
  }

  if (strcasecmp(verb, "RCPT") == 0) {
    char to[512];
    if (!session->e.mail) {
      return reply(session, "503 5.5.1 MAIL first");
    }

    const char *params = strncasecmp(arg, "TO:", 3) == 0
                             ? path_arg(arg + 3, to, sizeof to)
                             : NULL;
    if (!params || !to[0]) {
      session->errors++;
      return reply(session, "501 5.5.4 Syntax: RCPT TO:<address>");
    }

    if (session->e.nto == RCPT_MAX) {
      return reply(session, "452 4.5.3 Too many recipients");
    }

    if (strncasecmp(to, "reject@", 7) == 0) {
      say("%s RCPT <%s> refused (as asked)", session->e.peer, to);
      return reply(session, "550 5.1.1 Recipient address rejected: as asked");
    }

    char *copy = strdup(to);
    if (!copy) {
      return reply(session, "452 4.3.1 Out of memory");
    }

    session->e.to[session->e.nto++] = copy;
    return reply(session, "250 2.1.5 Ok");
  }

  if (strcasecmp(verb, "DATA") == 0) {
    if (!session->e.nto) {
      return reply(session, "554 5.5.1 No valid recipients");
    }

    return do_data(session);
  }

  session->errors++;
  return reply(session, "500 5.5.2 Command not recognized");
}

static void smtp_session(CSERVE_CONN *conn, const char *peer, int implicit) {
  SESSION *session = calloc(1, sizeof *session);
  if (!session) {
    cserve_conn_close(conn);
    return;
  }

  session->c = conn;
  snprintf(session->e.peer, sizeof session->e.peer, "%s", peer);
  say("%s connected (SMTP%s)", peer, implicit ? "S" : "");

  if (implicit) {
    if (cserve_conn_accept_tls(conn, G.tls, session->err,
                               sizeof session->err) != 0) {
      say("%s TLS failed: %s", peer, session->err);
      goto done;
    }

    session->e.tls = 1;
  }

  if (reply(session,
            "220 mailsink ESMTP (catches everything, relays nothing)") != 0) {
    goto done;
  }

  for (;;) {
    const char *line;
    ssize_t got = next_line(session, &line);

    if (got < 0) {
      break;
    }

    char copy[LINE_MAX_SMTP + 1];
    memcpy(copy, line, (size_t)got + 1);
    int rc = command(session, copy);

    if (rc != 0) {
      break;
    }

    if (session->errors >= 10) {
      reply(session, "421 4.7.0 Too many errors");
      break;
    }
  }

  say("%s gone", peer);
done:
  envelope_reset(&session->e);
  cserve_conn_close(conn);
  free(session);
}

static void on_smtp(CSERVE_CONN *conn, const char *peer, void *ctx) {
  (void)ctx;
  smtp_session(conn, peer, 0);
}

static void on_smtps(CSERVE_CONN *conn, const char *peer, void *ctx) {
  (void)ctx;
  smtp_session(conn, peer, 1);
}

/* --- the web pages --- */

static const char *STYLE =
    "<style>body{font:14px/1.4 system-ui,sans-serif;margin:16px;"
    "color:#222;background:#fafafa}a{color:#6040b0}"
    "table{border-collapse:collapse;width:100%}td,th{text-align:left;"
    "padding:4px 8px;border-bottom:1px solid #ddd;vertical-align:top}"
    "pre{white-space:pre-wrap;word-break:break-all;background:#fff;"
    "padding:8px;border:1px solid #ddd}.dim{color:#888}"
    "@media(prefers-color-scheme:dark){body{color:#ddd;background:#1c1b22}"
    "a{color:#b09af0}td,th{border-color:#333}pre{background:#111;"
    "border-color:#333}}</style>";

/* a file into a new string (at most max bytes), or NULL */
static char *slurp(const char *path, size_t max, size_t *len) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }

  char *text = malloc(max + 1);
  size_t got = text ? fread(text, 1, max, file) : 0;

  fclose(file);
  if (text) {
    text[got] = '\0';
  }

  if (len) {
    *len = got;
  }

  return text;
}

/* a header's value (unfolded, as sent: encoded words stay) from a mail's
 * head, into out */
static void header(const char *mail, const char *name, char *out, size_t cap) {
  out[0] = '\0';
  size_t nl = strlen(name);

  for (const char *cur = mail;
       *cur && !(cur[0] == '\r' && cur[1] == '\n') && *cur != '\n';) {
    if (strncasecmp(cur, name, nl) == 0 && cur[nl] == ':') {
      const char *value = cur + nl + 1;
      size_t off = 0;

      for (; *value; value++) {
        if (*value == '\r' || *value == '\n') {
          const char *header_name =
              value + (value[0] == '\r' && value[1] == '\n' ? 2 : 1);
          if (*header_name != ' ' && *header_name != '\t') {
            break;
          }

          value = header_name - 1;
          continue;
        }

        if (off + 1 < cap) {
          out[off++] = *value;
        }
      }

      out[off] = '\0';
      char *text = out + strspn(out, " \t");

      memmove(out, text, strlen(text) + 1);
      return;
    }

    const char *next = strchr(cur, '\n');
    if (!next) {
      break;
    }

    cur = next + 1;
  }
}

static int cmp_desc(const void *a, const void *b) {
  return *(const int *)b - *(const int *)a;
}

/* `text` into b, HTML-escaped (c-serve's escape, over a CTUI_BUF) */
static void buf_add(void *buf, const char *text, size_t len) {
  ctui_buf_add(buf, text, len);
}
static void escape(CTUI_BUF *buf, const char *text) {
  cserve_httpd_escape(buf_add, buf, text);
}

static void page_list(CSERVE_HTTPD_REPLY *httpd_reply) {
  int nums[4096];
  int total = 0;
  DIR *folder = opendir(G.dir);
  struct dirent *entry;

  while (folder && (entry = readdir(folder)) && total < 4096) {
    size_t text_len = strlen(entry->d_name);
    if (text_len > 5 && strcmp(entry->d_name + text_len - 5, ".json") == 0) {
      nums[total++] = atoi(entry->d_name);
    }
  }

  if (folder) {
    closedir(folder);
  }

  qsort(nums, (size_t)total, sizeof *nums, cmp_desc);
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf,
                  "<!doctype html><meta charset=utf-8>"
                  "<meta name=viewport content='width=device-width'>"
                  "<meta http-equiv=refresh content=5>"
                  "<title>mailsink (%d)</title>%s<h1>mailsink</h1>"
                  "<p class=dim>%d caught in ",
                  total, STYLE, total);
  escape(&buf, G.dir);
  ctui_buf_add(&buf, " &middot; refreshes every 5 s</p>", 33);

  if (total) {
    ctui_buf_printf(&buf, "%s",
                    "<form method=post action=/clear><button>Clear all"
                    "</button></form><table><tr><th>#<th>When<th>From"
                    "<th>To<th>Subject<th>Size<th>Via</tr>");
  }

  for (int i = 0; i < total; i++) {
    char path[4200];
    snprintf(path, sizeof path, "%s/%d.json", G.dir, nums[i]);
    char *js = slurp(path, 1 << 16, NULL);
    char jerr[128];
    CTUI_JSON *json = js ? ctui_json_parse(js, jerr, sizeof jerr) : NULL;

    free(js);
    snprintf(path, sizeof path, "%s/%d.eml", G.dir, nums[i]);
    char *mail = slurp(path, 1 << 16, NULL);
    char subject[512] = "";
    char when[32] = "?";

    if (mail) {
      header(mail, "Subject", subject, sizeof subject);
    }

    free(mail);
    time_t now_time = (time_t)ctui_json_num(ctui_json_get(json, "time"), 0);
    struct tm tm;
    localtime_r(&now_time, &tm);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
    ctui_buf_printf(&buf, "<tr><td><a href=/m/%d>%d</a><td>%s<td>", nums[i],
                    nums[i], when);
    escape(&buf, ctui_json_str(ctui_json_get(json, "from"), ""));
    ctui_buf_add(&buf, "<td>", 4);
    const CTUI_JSON *to = ctui_json_get(json, "to");

    for (int k = 0; to && k < to->count; k++) {
      if (k) {
        ctui_buf_add(&buf, "<br>", 4);
      }

      escape(&buf, ctui_json_str(&to->items[k], ""));
    }

    ctui_buf_printf(&buf, "<td><a href=/m/%d>", nums[i]);
    escape(&buf, subject[0] ? subject : "(no subject)");
    const char *auth = ctui_json_str(ctui_json_get(json, "auth"), "");

    ctui_buf_printf(&buf, "</a><td>%.0f B<td>%s%s",
                    ctui_json_num(ctui_json_get(json, "size"), 0),
                    ctui_json_bool(ctui_json_get(json, "tls"), 0) ? "TLS"
                                                                  : "plain",
                    auth[0] ? ", AUTH " : "");
    escape(&buf, auth);
    ctui_buf_add(&buf, "</tr>", 5);
    ctui_json_free(json);
  }

  if (total) {
    ctui_buf_add(&buf, "</table>", 8);
  }

  cserve_httpd_take(httpd_reply, 200, "text/html; charset=utf-8", buf.s,
                    buf.len);
}

static void page_mail(int num, int raw, CSERVE_HTTPD_REPLY *httpd_reply) {
  char path[4200];
  snprintf(path, sizeof path, "%s/%d.eml", G.dir, num);
  size_t len = 0;
  char *mail = slurp(path, (size_t)G.max_size, &len);

  if (!mail) {
    cserve_httpd_text(httpd_reply, 404, "text/plain; charset=utf-8",
                      "no such mail\n", 13);
    return;
  }

  if (raw) {
    httpd_reply->status = 200;
    httpd_reply->type = "text/plain; charset=utf-8";
    httpd_reply->body = mail;
    httpd_reply->len = len;
    httpd_reply->owned = 1;
    snprintf(httpd_reply->headers, sizeof httpd_reply->headers,
             "Content-Disposition: inline; filename=\"%d.eml\"\r\n", num);

    return;
  }

  snprintf(path, sizeof path, "%s/%d.json", G.dir, num);
  char *js = slurp(path, 1 << 16, NULL);
  char jerr[128];
  CTUI_JSON *json = js ? ctui_json_parse(js, jerr, sizeof jerr) : NULL;
  free(js);
  char subject[512];
  header(mail, "Subject", subject, sizeof subject);
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf,
                  "<!doctype html><meta charset=utf-8>"
                  "<meta name=viewport content='width=device-width'>"
                  "<title>mailsink #%d</title>%s<p><a href=/>&larr; all</a>"
                  " &middot; <a href=/m/%d.eml>raw</a></p><h2>",
                  num, STYLE, num);
  escape(&buf, subject[0] ? subject : "(no subject)");
  ctui_buf_add(&buf, "</h2><table>", 12);
  static const char *const KEYS[] = {"from", "auth", "helo", "peer"};

  for (size_t k = 0; k < sizeof KEYS / sizeof *KEYS; k++) {
    ctui_buf_printf(&buf, "<tr><th>envelope %s<td>", KEYS[k]);
    escape(&buf, ctui_json_str(ctui_json_get(json, KEYS[k]), ""));
  }

  ctui_buf_add(&buf, "<tr><th>envelope to<td>", 23);
  const CTUI_JSON *to = ctui_json_get(json, "to");

  for (int k = 0; to && k < to->count; k++) {
    if (k) {
      ctui_buf_add(&buf, "<br>", 4);
    }

    escape(&buf, ctui_json_str(&to->items[k], ""));
  }

  ctui_buf_printf(&buf, "<tr><th>via<td>%s</table><pre>",
                  ctui_json_bool(ctui_json_get(json, "tls"), 0) ? "TLS"
                                                                : "plain");
  escape(&buf, mail);
  ctui_buf_add(&buf, "</pre>", 6);
  ctui_json_free(json);
  free(mail);
  cserve_httpd_take(httpd_reply, 200, "text/html; charset=utf-8", buf.s,
                    buf.len);
}

static void clear_all(void) {
  DIR *folder = opendir(G.dir);
  struct dirent *entry;

  while (folder && (entry = readdir(folder))) {
    size_t len = strlen(entry->d_name);
    if (len > 4 &&
        (strcmp(entry->d_name + len - 4, ".eml") == 0 ||
         (len > 5 && strcmp(entry->d_name + len - 5, ".json") == 0))) {
      char path[4400];
      snprintf(path, sizeof path, "%s/%s", G.dir, entry->d_name);
      unlink(path);
    }
  }

  if (folder) {
    closedir(folder);
  }

  say("cleared");
}

static void on_request(const CSERVE_HTTPD_REQ *req, const char *body,
                       CSERVE_HTTPD_REPLY *httpd_reply, void *ctx) {
  (void)body;
  (void)ctx;
  int get = strcmp(req->method, "GET") == 0 || strcmp(req->method, "HEAD") == 0;
  int num = 0;
  char tail[16] = "";

  if (strcmp(req->path, "/clear") == 0 && strcmp(req->method, "POST") == 0) {
    clear_all();
    httpd_reply->status = 303;
    snprintf(httpd_reply->headers, sizeof httpd_reply->headers,
             "Location: /\r\n");

    return;
  }

  if (!get) {
    cserve_httpd_text(httpd_reply, 405, "text/plain; charset=utf-8",
                      "GET, HEAD, or POST /clear\n", 26);
    snprintf(httpd_reply->headers, sizeof httpd_reply->headers,
             "Allow: GET, HEAD, POST\r\n");
    return;
  }

  if (strcmp(req->path, "/") == 0) {
    page_list(httpd_reply);
  }

  else if (sscanf(req->path, "/m/%d%15s", &num, tail) >= 1 && num > 0 &&
           (!tail[0] || strcmp(tail, ".eml") == 0)) {
    page_mail(num, tail[0] != '\0', httpd_reply);
  }

  else {
    cserve_httpd_text(httpd_reply, 404, "text/plain; charset=utf-8",
                      "not here\n", 9);
  }
}

static void on_http(CSERVE_CONN *conn, const char *peer, void *ctx) {
  (void)ctx;
  CSERVE_HTTPD h = {.handler = on_request, .server = "mailsink"};

  cserve_httpd_serve(&h, conn, peer);
}

/* --- main --- */

static void on_signal(int sig) {
  (void)sig;
  ssize_t w = write(g_stop[1], "x", 1);

  (void)w;
}

static int usage(void) {
  fprintf(stderr,
          "usage: mailsink [--dir DIR] [--host ADDR] [--smtp PORT] "
          "[--smtps PORT] [--http PORT]\n"
          "                [--cert FILE --key FILE] [--user U --pass P] "
          "[--require-tls] [--max-size BYTES]\n"
          "(a port of 0 turns it off; --smtps needs --cert)\n");
  return 2;
}

int main(int argc, char **argv) {
  const char *host = "127.0.0.1";
  const char *cert = NULL;
  const char *key = NULL;
  int smtp = 2525;
  int smtps = 4650;
  int http = 8025;
  const char *value = getenv("XDG_RUNTIME_DIR");

  if (value && *value) {
    snprintf(G.dir, sizeof G.dir, "%s/mailsink", value);
  }

  else {
    snprintf(G.dir, sizeof G.dir, "/tmp/mailsink-%d", (int)getuid());
  }

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    const char *val = i + 1 < argc ? argv[i + 1] : NULL;

    if (strcmp(arg, "--require-tls") == 0) {
      G.require_tls = 1;
      continue;
    }

    if (!val) {
      return usage();
    }

    i++;
    if (strcmp(arg, "--dir") == 0) {
      snprintf(G.dir, sizeof G.dir, "%s", val);
    }

    else if (strcmp(arg, "--host") == 0) {
      host = val;
    }

    else if (strcmp(arg, "--smtp") == 0) {
      smtp = atoi(val);
    }

    else if (strcmp(arg, "--smtps") == 0) {
      smtps = atoi(val);
    }

    else if (strcmp(arg, "--http") == 0) {
      http = atoi(val);
    }

    else if (strcmp(arg, "--cert") == 0) {
      cert = val;
    }

    else if (strcmp(arg, "--key") == 0) {
      key = val;
    }

    else if (strcmp(arg, "--user") == 0) {
      G.user = val;
    }

    else if (strcmp(arg, "--pass") == 0) {
      G.pass = val;
    }

    else if (strcmp(arg, "--max-size") == 0) {
      G.max_size = atoll(val);
    }

    else {
      return usage();
    }
  }

  if (!cert != !key) {
    return usage();
  }

  char err[256];
  if (cert) {
    G.tls = cserve_tls_server_new(cert, key, NULL, err, sizeof err);
    if (!G.tls) {
      fprintf(stderr, "mailsink: %s\n", err);
      return 1;
    }
  }

  else {
    smtps = 0;
  }

  if (mkdir(G.dir, 0700) != 0 && errno != EEXIST) {
    fprintf(stderr, "mailsink: %s: %s\n", G.dir, strerror(errno));
    return 1;
  }

  G.next = scan_next();
  if (pipe2(g_stop, O_CLOEXEC) != 0) {
    return 1;
  }

  signal(SIGPIPE, SIG_IGN);
  struct sigaction action = {.sa_handler = on_signal};

  sigaction(SIGINT, &action, NULL);
  sigaction(SIGTERM, &action, NULL);
  CSERVE_LISTEN *listeners[3];
  int count = 0;

  struct {
    int port;
    CSERVE_LISTEN_FN fn;
    const char *what;
  } want[] = {{smtp, on_smtp, "SMTP (STARTTLS when given a cert)"},
              {smtps, on_smtps, "SMTP over TLS"},
              {http, on_http, "HTTP"}};
  for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
    if (want[i].port <= 0) {
      continue;
    }

    listeners[count] = cserve_listen_new(host, want[i].port, want[i].fn, NULL,
                                         err, sizeof err);
    if (!listeners[count]) {
      fprintf(stderr, "mailsink: %s\n", err);
      return 1;
    }

    say("%s on %s:%d", want[i].what, host, listeners[count]->port);
    count++;
  }

  say("keeping mail in %s (next: %d)%s", G.dir, G.next,
      G.user ? ", AUTH required" : "");
  int ret = cserve_listen_serve(listeners, count, g_stop[0], err, sizeof err);

  if (ret != 0) {
    fprintf(stderr, "mailsink: %s\n", err);
  }

  for (int i = 0; i < count; i++) {
    cserve_listen_free(listeners[i]);
  }

  /* connections still running have a moment to finish */
  for (int i = 0; i < 20 && cserve_listen_active() > 0; i++) {
    usleep(50000);
  }

  cserve_tls_server_free(G.tls);
  say("stopped");
  return ret ? 1 : 0;
}
