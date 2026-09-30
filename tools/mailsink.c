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

#include "base/json.h"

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
  CTUI_WM_TLS_SERVER *tls;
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

static void envelope_reset(ENVELOPE *e) {
  for (int i = 0; i < e->nto; i++) {
    free(e->to[i]);
  }
  e->nto = 0;
  e->mail = 0;
  e->from[0] = '\0';
}

static int write_file(const char *path, const char *data, size_t n) {
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) {
    return -1;
  }
  while (n > 0) {
    ssize_t w = write(fd, data, n);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      close(fd);
      unlink(tmp);
      return -1;
    }
    data += w;
    n -= (size_t)w;
  }
  close(fd);
  return rename(tmp, path);
}

/* the mail (data, n bytes) and its envelope into DIR: its number, or -1 */
static int keep(const ENVELOPE *e, const char *data, size_t n) {
  pthread_mutex_lock(&G.lock);
  int num = G.next++;
  pthread_mutex_unlock(&G.lock);
  char path[4200];
  snprintf(path, sizeof path, "%s/%d.eml", G.dir, num);
  if (write_file(path, data, n) != 0) {
    return -1;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "{\"n\": %d, \"time\": %lld, \"size\": %zu, ", num,
                     (long long)time(NULL), n);
  ctui_wm_buf_add(&b, "\"from\": ", 8);
  ctui_wm_json_quote(&b, e->from);
  ctui_wm_buf_add(&b, ", \"to\": [", 9);
  for (int i = 0; i < e->nto; i++) {
    if (i) {
      ctui_wm_buf_add(&b, ", ", 2);
    }
    ctui_wm_json_quote(&b, e->to[i]);
  }
  ctui_wm_buf_add(&b, "], \"auth\": ", 11);
  ctui_wm_json_quote(&b, e->auth);
  ctui_wm_buf_add(&b, ", \"helo\": ", 10);
  ctui_wm_json_quote(&b, e->helo);
  ctui_wm_buf_add(&b, ", \"peer\": ", 10);
  ctui_wm_json_quote(&b, e->peer);
  ctui_wm_buf_printf(&b, ", \"tls\": %s}\n", e->tls ? "true" : "false");
  snprintf(path, sizeof path, "%s/%d.json", G.dir, num);
  int ok = write_file(path, b.s, b.len);
  free(b.s);
  return ok == 0 ? num : -1;
}

/* the highest N.eml in DIR, plus one */
static int scan_next(void) {
  DIR *d = opendir(G.dir);
  int next = 1;
  struct dirent *de;
  while (d && (de = readdir(d))) {
    int n = atoi(de->d_name);
    if (n >= next && strstr(de->d_name, ".eml")) {
      next = n + 1;
    }
  }
  if (d) {
    closedir(d);
  }
  return next;
}

/* --- SMTP --- */

typedef struct {
  CTUI_WM_CONN *c;
  ENVELOPE e;
  int helo, authed, errors;
  char err[256];
} SESSION;

static int reply(SESSION *s, const char *text) {
  size_t n = strlen(text);
  char buf[1024];
  snprintf(buf, sizeof buf, "%s\r\n", text);
  return ctui_wm_conn_write(s->c, buf, n + 2, s->err, sizeof s->err);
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
  size_t n = strlen(in);
  if (n / 4 * 3 + 3 >= cap) {
    return -1;
  }
  size_t k = ctui_wm_mail_b64_decode(in, n, (unsigned char *)out);
  out[k] = '\0';
  return (long)k;
}

/* the client's next line: its length and text in *line, or -1 */
static ssize_t next_line(SESSION *s, const char **line) {
  ctui_wm_conn_deadline(s->c, ctui_wm_net_now() + 300000);
  return ctui_wm_conn_line(s->c, line, LINE_MAX_SMTP, s->err, sizeof s->err);
}

static int auth_check(SESSION *s, const char *user, const char *pass) {
  if (G.user && (strcmp(user, G.user) != 0 || !pass ||
                 strcmp(pass, G.pass ? G.pass : "") != 0)) {
    say("%s AUTH as \"%s\" refused", s->e.peer, user);
    return reply(s, "535 5.7.8 Authentication credentials invalid");
  }
  snprintf(s->e.auth, sizeof s->e.auth, "%s", user);
  s->authed = 1;
  say("%s AUTH as \"%s\"", s->e.peer, user);
  return reply(s, "235 2.7.0 Authentication successful");
}

static int do_auth(SESSION *s, const char *arg) {
  char mech[32] = "";
  sscanf(arg, "%31s", mech);
  const char *init = arg + strlen(mech);
  init += strspn(init, " ");
  char buf[LINE_MAX_SMTP];
  const char *line;
  if (s->authed) {
    return reply(s, "503 5.5.1 Already authenticated");
  }
  if (strcasecmp(mech, "PLAIN") == 0) {
    if (!*init) {
      if (reply(s, "334 ") != 0 || next_line(s, &line) < 0) {
        return -1;
      }
      init = line;
    }
    if (strcmp(init, "*") == 0) {
      return reply(s, "501 5.0.0 Authentication cancelled");
    }
    /* authzid NUL authcid NUL password */
    long n = unbase64(init, buf, sizeof buf);
    const char *authz = buf;
    const char *user = n >= 0 ? memchr(buf, '\0', (size_t)n) : NULL;
    const char *pass = user ? memchr(user + 1, '\0', (size_t)(buf + n - user - 1))
                            : NULL;
    if (!user || !pass) {
      return reply(s, "501 5.5.2 Cannot decode the response");
    }
    (void)authz;
    return auth_check(s, user + 1, pass + 1);
  }
  if (strcasecmp(mech, "LOGIN") == 0) {
    char user[320], pass[320];
    if (*init) {
      if (unbase64(init, user, sizeof user) < 0) {
        return reply(s, "501 5.5.2 Cannot decode the response");
      }
    } else {
      if (reply(s, "334 VXNlcm5hbWU6") != 0 || next_line(s, &line) < 0) {
        return -1;
      }
      if (unbase64(line, user, sizeof user) < 0) {
        return reply(s, "501 5.5.2 Cannot decode the response");
      }
    }
    if (reply(s, "334 UGFzc3dvcmQ6") != 0 || next_line(s, &line) < 0) {
      return -1;
    }
    if (strcmp(line, "*") == 0) {
      return reply(s, "501 5.0.0 Authentication cancelled");
    }
    if (unbase64(line, pass, sizeof pass) < 0) {
      return reply(s, "501 5.5.2 Cannot decode the response");
    }
    int r = auth_check(s, user, pass);
    explicit_bzero(pass, sizeof pass);
    return r;
  }
  if (strcasecmp(mech, "XOAUTH2") == 0) {
    if (!*init) {
      if (reply(s, "334 ") != 0 || next_line(s, &line) < 0) {
        return -1;
      }
      init = line;
    }
    /* "user=U\1auth=Bearer T\1\1": any token is taken for the user */
    long n = unbase64(init, buf, sizeof buf);
    if (n < 0 || strncmp(buf, "user=", 5) != 0 || !strstr(buf, "\1auth=Bearer ")) {
      return reply(s, "501 5.5.2 Cannot decode the response");
    }
    char *soh = strchr(buf, '\1');
    *soh = '\0';
    if (G.user && strcmp(buf + 5, G.user) != 0) {
      say("%s XOAUTH2 as \"%s\" refused", s->e.peer, buf + 5);
      return reply(s, "535 5.7.8 Authentication credentials invalid");
    }
    snprintf(s->e.auth, sizeof s->e.auth, "%s", buf + 5);
    s->authed = 1;
    say("%s XOAUTH2 as \"%s\"", s->e.peer, buf + 5);
    return reply(s, "235 2.7.0 Authentication successful");
  }
  return reply(s, "504 5.5.4 Unrecognized authentication type");
}

/* DATA's lines up to the lone ".", unstuffed: 0 (reply sent), -1 */
static int do_data(SESSION *s) {
  if (reply(s, "354 End data with <CR><LF>.<CR><LF>") != 0) {
    return -1;
  }
  CTUI_WM_BUF m = {0};
  int big = 0;
  for (;;) {
    const char *line;
    ssize_t n = next_line(s, &line);
    if (n < 0) {
      free(m.s);
      return -1;
    }
    if (n == 1 && line[0] == '.') {
      break;
    }
    if (line[0] == '.') {
      line++;
      n--;
    }
    if (big || (long long)(m.len + (size_t)n + 2) > G.max_size) {
      big = 1;
      continue;
    }
    ctui_wm_buf_add(&m, line, (size_t)n);
    ctui_wm_buf_add(&m, "\r\n", 2);
  }
  int r;
  if (big) {
    say("%s a mail over %lld bytes refused", s->e.peer, G.max_size);
    r = reply(s, "552 5.3.4 Message too big");
  } else {
    int num = keep(&s->e, m.s ? m.s : "", m.len);
    char text[128];
    if (num < 0) {
      say("%s couldn't keep a mail: %s", s->e.peer, strerror(errno));
      r = reply(s, "451 4.3.0 Couldn't keep it");
    } else {
      say("%s mail %d from <%s> to %d recipient(s), %zu bytes", s->e.peer,
          num, s->e.from, s->e.nto, m.len);
      snprintf(text, sizeof text, "250 2.0.0 Ok: queued as %d", num);
      r = reply(s, text);
    }
  }
  free(m.s);
  envelope_reset(&s->e);
  return r;
}

static int ehlo(SESSION *s, const char *name) {
  snprintf(s->e.helo, sizeof s->e.helo, "%s", name);
  s->helo = 1;
  envelope_reset(&s->e);
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b, "250-mailsink greets %s\r\n", name);
  ctui_wm_buf_printf(&b, "250-SIZE %lld\r\n", G.max_size);
  ctui_wm_buf_add(&b, "250-8BITMIME\r\n250-SMTPUTF8\r\n", 28);
  ctui_wm_buf_add(&b, "250-ENHANCEDSTATUSCODES\r\n", 25);
  if (G.tls && !ctui_wm_conn_tls(s->c)) {
    ctui_wm_buf_add(&b, "250-STARTTLS\r\n", 14);
  }
  ctui_wm_buf_add(&b, "250 AUTH PLAIN LOGIN XOAUTH2\r\n", 30);
  int r = ctui_wm_conn_write(s->c, b.s, b.len, s->err, sizeof s->err);
  free(b.s);
  return r;
}

/* one command: 0 to go on, 1 to end the session (QUIT), -1 on failure */
static int command(SESSION *s, char *line) {
  char *arg = line + strcspn(line, " ");
  if (*arg) {
    *arg++ = '\0';
  }
  const char *verb = line;
  int tls_ok = !G.require_tls || ctui_wm_conn_tls(s->c);
  if (strcasecmp(verb, "EHLO") == 0) {
    return ehlo(s, *arg ? arg : "(nobody)");
  }
  if (strcasecmp(verb, "HELO") == 0) {
    snprintf(s->e.helo, sizeof s->e.helo, "%s", arg);
    s->helo = 1;
    return reply(s, "250 mailsink");
  }
  if (strcasecmp(verb, "QUIT") == 0) {
    reply(s, "221 2.0.0 Bye");
    return 1;
  }
  if (strcasecmp(verb, "NOOP") == 0) {
    return reply(s, "250 2.0.0 Ok");
  }
  if (strcasecmp(verb, "RSET") == 0) {
    envelope_reset(&s->e);
    return reply(s, "250 2.0.0 Ok");
  }
  if (strcasecmp(verb, "VRFY") == 0) {
    return reply(s, "252 2.1.5 Send some mail, I'll try my best");
  }
  if (!s->helo) {
    s->errors++;
    return reply(s, "503 5.5.1 EHLO first");
  }
  if (strcasecmp(verb, "STARTTLS") == 0) {
    if (!G.tls || ctui_wm_conn_tls(s->c)) {
      return reply(s, "502 5.5.1 Not now");
    }
    if (reply(s, "220 2.0.0 Ready to start TLS") != 0) {
      return -1;
    }
    if (ctui_wm_conn_accept_tls(s->c, G.tls, s->err, sizeof s->err) != 0) {
      say("%s STARTTLS failed: %s", s->e.peer, s->err);
      return -1;
    }
    /* RFC 3207: everything known before is forgotten */
    s->e.tls = 1;
    s->helo = 0;
    s->authed = 0;
    s->e.auth[0] = '\0';
    envelope_reset(&s->e);
    return 0;
  }
  if (strcasecmp(verb, "AUTH") == 0) {
    if (!tls_ok) {
      return reply(s, "538 5.7.11 Encryption required for requested "
                      "authentication mechanism");
    }
    return do_auth(s, arg);
  }
  if (strcasecmp(verb, "MAIL") == 0) {
    if (!tls_ok) {
      return reply(s, "530 5.7.0 Must issue a STARTTLS command first");
    }
    if (G.user && !s->authed) {
      return reply(s, "530 5.7.0 Authentication required");
    }
    if (s->e.mail) {
      return reply(s, "503 5.5.1 Nested MAIL command");
    }
    const char *params = strncasecmp(arg, "FROM:", 5) == 0
                             ? path_arg(arg + 5, s->e.from, sizeof s->e.from)
                             : NULL;
    if (!params) {
      s->errors++;
      return reply(s, "501 5.5.4 Syntax: MAIL FROM:<address>");
    }
    const char *size = strcasestr(params, "SIZE=");
    if (size && atoll(size + 5) > G.max_size) {
      s->e.from[0] = '\0';
      return reply(s, "552 5.3.4 Message size exceeds fixed limit");
    }
    s->e.mail = 1;
    return reply(s, "250 2.1.0 Ok");
  }
  if (strcasecmp(verb, "RCPT") == 0) {
    char to[512];
    if (!s->e.mail) {
      return reply(s, "503 5.5.1 MAIL first");
    }
    const char *params = strncasecmp(arg, "TO:", 3) == 0
                             ? path_arg(arg + 3, to, sizeof to)
                             : NULL;
    if (!params || !to[0]) {
      s->errors++;
      return reply(s, "501 5.5.4 Syntax: RCPT TO:<address>");
    }
    if (s->e.nto == RCPT_MAX) {
      return reply(s, "452 4.5.3 Too many recipients");
    }
    if (strncasecmp(to, "reject@", 7) == 0) {
      say("%s RCPT <%s> refused (as asked)", s->e.peer, to);
      return reply(s, "550 5.1.1 Recipient address rejected: as asked");
    }
    char *copy = strdup(to);
    if (!copy) {
      return reply(s, "452 4.3.1 Out of memory");
    }
    s->e.to[s->e.nto++] = copy;
    return reply(s, "250 2.1.5 Ok");
  }
  if (strcasecmp(verb, "DATA") == 0) {
    if (!s->e.nto) {
      return reply(s, "554 5.5.1 No valid recipients");
    }
    return do_data(s);
  }
  s->errors++;
  return reply(s, "500 5.5.2 Command not recognized");
}

static void smtp_session(CTUI_WM_CONN *c, const char *peer, int implicit) {
  SESSION *s = calloc(1, sizeof *s);
  if (!s) {
    ctui_wm_conn_close(c);
    return;
  }
  s->c = c;
  snprintf(s->e.peer, sizeof s->e.peer, "%s", peer);
  say("%s connected (SMTP%s)", peer, implicit ? "S" : "");
  if (implicit) {
    if (ctui_wm_conn_accept_tls(c, G.tls, s->err, sizeof s->err) != 0) {
      say("%s TLS failed: %s", peer, s->err);
      goto done;
    }
    s->e.tls = 1;
  }
  if (reply(s, "220 mailsink ESMTP (catches everything, relays nothing)") !=
      0) {
    goto done;
  }
  for (;;) {
    const char *line;
    ssize_t n = next_line(s, &line);
    if (n < 0) {
      break;
    }
    char copy[LINE_MAX_SMTP + 1];
    memcpy(copy, line, (size_t)n + 1);
    int r = command(s, copy);
    if (r != 0) {
      break;
    }
    if (s->errors >= 10) {
      reply(s, "421 4.7.0 Too many errors");
      break;
    }
  }
  say("%s gone", peer);
done:
  envelope_reset(&s->e);
  ctui_wm_conn_close(c);
  free(s);
}

static void on_smtp(CTUI_WM_CONN *c, const char *peer, void *ud) {
  (void)ud;
  smtp_session(c, peer, 0);
}

static void on_smtps(CTUI_WM_CONN *c, const char *peer, void *ud) {
  (void)ud;
  smtp_session(c, peer, 1);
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
  FILE *f = fopen(path, "rb");
  if (!f) {
    return NULL;
  }
  char *s = malloc(max + 1);
  size_t n = s ? fread(s, 1, max, f) : 0;
  fclose(f);
  if (s) {
    s[n] = '\0';
  }
  if (len) {
    *len = n;
  }
  return s;
}

/* a header's value (unfolded, as sent: encoded words stay) from a mail's
 * head, into out */
static void header(const char *mail, const char *name, char *out, size_t cap) {
  out[0] = '\0';
  size_t nl = strlen(name);
  for (const char *p = mail; *p && !(p[0] == '\r' && p[1] == '\n') &&
                             *p != '\n';) {
    if (strncasecmp(p, name, nl) == 0 && p[nl] == ':') {
      const char *v = p + nl + 1;
      size_t o = 0;
      for (; *v; v++) {
        if (*v == '\r' || *v == '\n') {
          const char *n = v + (v[0] == '\r' && v[1] == '\n' ? 2 : 1);
          if (*n != ' ' && *n != '\t') {
            break;
          }
          v = n - 1;
          continue;
        }
        if (o + 1 < cap) {
          out[o++] = *v;
        }
      }
      out[o] = '\0';
      char *t = out + strspn(out, " \t");
      memmove(out, t, strlen(t) + 1);
      return;
    }
    const char *nx = strchr(p, '\n');
    if (!nx) {
      break;
    }
    p = nx + 1;
  }
}

static int cmp_desc(const void *a, const void *b) {
  return *(const int *)b - *(const int *)a;
}

static void page_list(CTUI_WM_HTTPD_REPLY *rep) {
  int nums[4096], n = 0;
  DIR *d = opendir(G.dir);
  struct dirent *de;
  while (d && (de = readdir(d)) && n < 4096) {
    size_t l = strlen(de->d_name);
    if (l > 5 && strcmp(de->d_name + l - 5, ".json") == 0) {
      nums[n++] = atoi(de->d_name);
    }
  }
  if (d) {
    closedir(d);
  }
  qsort(nums, (size_t)n, sizeof *nums, cmp_desc);
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b,
                     "<!doctype html><meta charset=utf-8>"
                     "<meta name=viewport content='width=device-width'>"
                     "<meta http-equiv=refresh content=5>"
                     "<title>mailsink (%d)</title>%s<h1>mailsink</h1>"
                     "<p class=dim>%d caught in ",
                     n, STYLE, n);
  ctui_wm_httpd_escape(&b, G.dir);
  ctui_wm_buf_add(&b, " &middot; refreshes every 5 s</p>", 33);
  if (n) {
    ctui_wm_buf_printf(&b, "%s",
                       "<form method=post action=/clear><button>Clear all"
                       "</button></form><table><tr><th>#<th>When<th>From"
                       "<th>To<th>Subject<th>Size<th>Via</tr>");
  }
  for (int i = 0; i < n; i++) {
    char path[4200];
    snprintf(path, sizeof path, "%s/%d.json", G.dir, nums[i]);
    char *js = slurp(path, 1 << 16, NULL);
    char jerr[128];
    CTUI_WM_JSON *j = js ? ctui_wm_json_parse(js, jerr, sizeof jerr) : NULL;
    free(js);
    snprintf(path, sizeof path, "%s/%d.eml", G.dir, nums[i]);
    char *mail = slurp(path, 1 << 16, NULL);
    char subject[512] = "", when[32] = "?";
    if (mail) {
      header(mail, "Subject", subject, sizeof subject);
    }
    free(mail);
    time_t t = (time_t)ctui_wm_json_num(ctui_wm_json_get(j, "time"), 0);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
    ctui_wm_buf_printf(&b, "<tr><td><a href=/m/%d>%d</a><td>%s<td>", nums[i],
                       nums[i], when);
    ctui_wm_httpd_escape(&b, ctui_wm_json_str(ctui_wm_json_get(j, "from"), ""));
    ctui_wm_buf_add(&b, "<td>", 4);
    const CTUI_WM_JSON *to = ctui_wm_json_get(j, "to");
    for (int k = 0; to && k < to->count; k++) {
      if (k) {
        ctui_wm_buf_add(&b, "<br>", 4);
      }
      ctui_wm_httpd_escape(&b, ctui_wm_json_str(&to->items[k], ""));
    }
    ctui_wm_buf_printf(&b, "<td><a href=/m/%d>", nums[i]);
    ctui_wm_httpd_escape(&b, subject[0] ? subject : "(no subject)");
    const char *auth = ctui_wm_json_str(ctui_wm_json_get(j, "auth"), "");
    ctui_wm_buf_printf(&b, "</a><td>%.0f B<td>%s%s",
                       ctui_wm_json_num(ctui_wm_json_get(j, "size"), 0),
                       ctui_wm_json_bool(ctui_wm_json_get(j, "tls"), 0)
                           ? "TLS"
                           : "plain",
                       auth[0] ? ", AUTH " : "");
    ctui_wm_httpd_escape(&b, auth);
    ctui_wm_buf_add(&b, "</tr>", 5);
    ctui_wm_json_free(j);
  }
  if (n) {
    ctui_wm_buf_add(&b, "</table>", 8);
  }
  ctui_wm_httpd_take(rep, 200, "text/html; charset=utf-8", &b);
}

static void page_mail(int num, int raw, CTUI_WM_HTTPD_REPLY *rep) {
  char path[4200];
  snprintf(path, sizeof path, "%s/%d.eml", G.dir, num);
  size_t len = 0;
  char *mail = slurp(path, (size_t)G.max_size, &len);
  if (!mail) {
    ctui_wm_httpd_text(rep, 404, "text/plain; charset=utf-8", "no such mail\n",
                       13);
    return;
  }
  if (raw) {
    rep->status = 200;
    rep->type = "text/plain; charset=utf-8";
    rep->body = mail;
    rep->len = len;
    rep->owned = 1;
    snprintf(rep->headers, sizeof rep->headers,
             "Content-Disposition: inline; filename=\"%d.eml\"\r\n", num);
    return;
  }
  snprintf(path, sizeof path, "%s/%d.json", G.dir, num);
  char *js = slurp(path, 1 << 16, NULL);
  char jerr[128];
  CTUI_WM_JSON *j = js ? ctui_wm_json_parse(js, jerr, sizeof jerr) : NULL;
  free(js);
  char subject[512];
  header(mail, "Subject", subject, sizeof subject);
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b,
                     "<!doctype html><meta charset=utf-8>"
                     "<meta name=viewport content='width=device-width'>"
                     "<title>mailsink #%d</title>%s<p><a href=/>&larr; all</a>"
                     " &middot; <a href=/m/%d.eml>raw</a></p><h2>",
                     num, STYLE, num);
  ctui_wm_httpd_escape(&b, subject[0] ? subject : "(no subject)");
  ctui_wm_buf_add(&b, "</h2><table>", 12);
  static const char *const KEYS[] = {"from", "auth", "helo", "peer"};
  for (size_t k = 0; k < sizeof KEYS / sizeof *KEYS; k++) {
    ctui_wm_buf_printf(&b, "<tr><th>envelope %s<td>", KEYS[k]);
    ctui_wm_httpd_escape(&b, ctui_wm_json_str(ctui_wm_json_get(j, KEYS[k]), ""));
  }
  ctui_wm_buf_add(&b, "<tr><th>envelope to<td>", 23);
  const CTUI_WM_JSON *to = ctui_wm_json_get(j, "to");
  for (int k = 0; to && k < to->count; k++) {
    if (k) {
      ctui_wm_buf_add(&b, "<br>", 4);
    }
    ctui_wm_httpd_escape(&b, ctui_wm_json_str(&to->items[k], ""));
  }
  ctui_wm_buf_printf(&b, "<tr><th>via<td>%s</table><pre>",
                     ctui_wm_json_bool(ctui_wm_json_get(j, "tls"), 0) ? "TLS"
                                                                      : "plain");
  ctui_wm_httpd_escape(&b, mail);
  ctui_wm_buf_add(&b, "</pre>", 6);
  ctui_wm_json_free(j);
  free(mail);
  ctui_wm_httpd_take(rep, 200, "text/html; charset=utf-8", &b);
}

static void clear_all(void) {
  DIR *d = opendir(G.dir);
  struct dirent *de;
  while (d && (de = readdir(d))) {
    size_t l = strlen(de->d_name);
    if (l > 4 && (strcmp(de->d_name + l - 4, ".eml") == 0 ||
                  (l > 5 && strcmp(de->d_name + l - 5, ".json") == 0))) {
      char path[4400];
      snprintf(path, sizeof path, "%s/%s", G.dir, de->d_name);
      unlink(path);
    }
  }
  if (d) {
    closedir(d);
  }
  say("cleared");
}

static void on_request(const CTUI_WM_HTTPD_REQ *r, const char *body,
                       CTUI_WM_HTTPD_REPLY *rep, void *ud) {
  (void)body;
  (void)ud;
  int get = strcmp(r->method, "GET") == 0 || strcmp(r->method, "HEAD") == 0;
  int num = 0;
  char tail[16] = "";
  if (strcmp(r->path, "/clear") == 0 && strcmp(r->method, "POST") == 0) {
    clear_all();
    rep->status = 303;
    snprintf(rep->headers, sizeof rep->headers, "Location: /\r\n");
    return;
  }
  if (!get) {
    ctui_wm_httpd_text(rep, 405, "text/plain; charset=utf-8",
                       "GET, HEAD, or POST /clear\n", 26);
    snprintf(rep->headers, sizeof rep->headers, "Allow: GET, HEAD, POST\r\n");
    return;
  }
  if (strcmp(r->path, "/") == 0) {
    page_list(rep);
  } else if (sscanf(r->path, "/m/%d%15s", &num, tail) >= 1 && num > 0 &&
             (!tail[0] || strcmp(tail, ".eml") == 0)) {
    page_mail(num, tail[0] != '\0', rep);
  } else {
    ctui_wm_httpd_text(rep, 404, "text/plain; charset=utf-8", "not here\n", 9);
  }
}

static void on_http(CTUI_WM_CONN *c, const char *peer, void *ud) {
  (void)ud;
  CTUI_WM_HTTPD h = {.handler = on_request, .server = "mailsink"};
  ctui_wm_httpd_serve(&h, c, peer);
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
  const char *host = "127.0.0.1", *cert = NULL, *key = NULL;
  int smtp = 2525, smtps = 4650, http = 8025;
  const char *rt = getenv("XDG_RUNTIME_DIR");
  if (rt && *rt) {
    snprintf(G.dir, sizeof G.dir, "%s/mailsink", rt);
  } else {
    snprintf(G.dir, sizeof G.dir, "/tmp/mailsink-%d", (int)getuid());
  }
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    const char *v = i + 1 < argc ? argv[i + 1] : NULL;
    if (strcmp(a, "--require-tls") == 0) {
      G.require_tls = 1;
      continue;
    }
    if (!v) {
      return usage();
    }
    i++;
    if (strcmp(a, "--dir") == 0) {
      snprintf(G.dir, sizeof G.dir, "%s", v);
    } else if (strcmp(a, "--host") == 0) {
      host = v;
    } else if (strcmp(a, "--smtp") == 0) {
      smtp = atoi(v);
    } else if (strcmp(a, "--smtps") == 0) {
      smtps = atoi(v);
    } else if (strcmp(a, "--http") == 0) {
      http = atoi(v);
    } else if (strcmp(a, "--cert") == 0) {
      cert = v;
    } else if (strcmp(a, "--key") == 0) {
      key = v;
    } else if (strcmp(a, "--user") == 0) {
      G.user = v;
    } else if (strcmp(a, "--pass") == 0) {
      G.pass = v;
    } else if (strcmp(a, "--max-size") == 0) {
      G.max_size = atoll(v);
    } else {
      return usage();
    }
  }
  if (!cert != !key) {
    return usage();
  }
  char err[256];
  if (cert) {
    G.tls = ctui_wm_tls_server_new(cert, key, NULL, err, sizeof err);
    if (!G.tls) {
      fprintf(stderr, "mailsink: %s\n", err);
      return 1;
    }
  } else {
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
  struct sigaction sa = {.sa_handler = on_signal};
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGTERM, &sa, NULL);
  CTUI_WM_LISTEN *ls[3];
  int n = 0;
  struct {
    int port;
    CTUI_WM_LISTEN_FN fn;
    const char *what;
  } want[] = {{smtp, on_smtp, "SMTP (STARTTLS when given a cert)"},
              {smtps, on_smtps, "SMTP over TLS"},
              {http, on_http, "HTTP"}};
  for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
    if (want[i].port <= 0) {
      continue;
    }
    ls[n] = ctui_wm_listen_new(host, want[i].port, want[i].fn, NULL, err,
                               sizeof err);
    if (!ls[n]) {
      fprintf(stderr, "mailsink: %s\n", err);
      return 1;
    }
    say("%s on %s:%d", want[i].what, host, ls[n]->port);
    n++;
  }
  say("keeping mail in %s (next: %d)%s", G.dir, G.next,
      G.user ? ", AUTH required" : "");
  int ret = ctui_wm_listen_serve(ls, n, g_stop[0], err, sizeof err);
  if (ret != 0) {
    fprintf(stderr, "mailsink: %s\n", err);
  }
  for (int i = 0; i < n; i++) {
    ctui_wm_listen_free(ls[i]);
  }
  /* connections still running have a moment to finish */
  for (int i = 0; i < 20 && ctui_wm_listen_active() > 0; i++) {
    usleep(50000);
  }
  ctui_wm_tls_server_free(G.tls);
  say("stopped");
  return ret ? 1 : 0;
}
