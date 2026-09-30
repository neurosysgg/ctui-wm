#define _DEFAULT_SOURCE /* strncasecmp() */
#include "smtp.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int ctui_wm_smtp_reply_line(CTUI_WM_SMTP_REPLY *r, const char *line, char *err,
                            size_t err_cap) {
  if (!isdigit((unsigned char)line[0]) || !isdigit((unsigned char)line[1]) ||
      !isdigit((unsigned char)line[2]) ||
      (line[3] != ' ' && line[3] != '-' && line[3] != '\0')) {
    snprintf(err, err_cap, "not an SMTP reply: \"%.60s\"", line);
    return -1;
  }
  int code = (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');
  if (code < 200 && code != 0) { /* 1yz isn't used by SMTP */
    snprintf(err, err_cap, "not an SMTP reply code: %d", code);
    return -1;
  }
  if (r->lines && code != r->code) {
    snprintf(err, err_cap, "a reply's code changed (%d, then %d)", r->code,
             code);
    return -1;
  }
  r->code = code;
  const char *t = line[3] ? line + 4 : line + 3;
  /* an enhanced status code leads the text: class.subject.detail, its
   * class the reply's first digit (RFC 3463) */
  const char *p = t;
  if (*p == line[0] && p[1] == '.') {
    size_t n = strspn(p, "0123456789.");
    if (n >= 5 && n < sizeof r->enh && (p[n] == ' ' || !p[n])) {
      if (!r->lines) {
        memcpy(r->enh, p, n);
        r->enh[n] = '\0';
      }
      t = p + n + (p[n] == ' ');
    }
  }
  size_t have = strlen(r->text);
  snprintf(r->text + have, sizeof r->text - have, "%s%s", r->lines ? "\n" : "",
           t);
  r->lines++;
  r->done = line[3] != '-';
  return r->done;
}

void ctui_wm_smtp_caps(const CTUI_WM_SMTP_REPLY *r, CTUI_WM_SMTP_CAPS *c) {
  memset(c, 0, sizeof *c);
  const char *line = strchr(r->text, '\n');
  while (line) {
    line++;
    size_t n = strcspn(line, "\n");
    char kw[64];
    size_t k = strcspn(line, " \n");
    snprintf(kw, sizeof kw, "%.*s", (int)(k < sizeof kw ? k : sizeof kw - 1),
             line);
    const char *arg = line + k + (line[k] == ' ');
    if (!strcasecmp(kw, "STARTTLS")) {
      c->starttls = 1;
    } else if (!strcasecmp(kw, "8BITMIME")) {
      c->eightbit = 1;
    } else if (!strcasecmp(kw, "SMTPUTF8")) {
      c->smtputf8 = 1;
    } else if (!strcasecmp(kw, "PIPELINING")) {
      c->pipelining = 1;
    } else if (!strcasecmp(kw, "ENHANCEDSTATUSCODES")) {
      c->enhanced = 1;
    } else if (!strcasecmp(kw, "SIZE")) {
      c->size = line[k] == ' ' ? strtoll(arg, NULL, 10) : 0;
      c->size = c->size > 0 ? c->size : 0;
    } else if (!strncasecmp(kw, "AUTH", 4) && (!kw[4] || kw[4] == '=')) {
      /* "AUTH PLAIN LOGIN", or old servers' "AUTH=PLAIN LOGIN" */
      for (const char *m = line + 5; m < line + n;) {
        m += strspn(m, " =");
        size_t ml = strcspn(m, " =\n");
        if (ml == 5 && !strncasecmp(m, "PLAIN", 5)) {
          c->auth |= CTUI_WM_SMTP_AUTH_PLAIN;
        } else if (ml == 5 && !strncasecmp(m, "LOGIN", 5)) {
          c->auth |= CTUI_WM_SMTP_AUTH_LOGIN;
        } else if (ml == 7 && !strncasecmp(m, "XOAUTH2", 7)) {
          c->auth |= CTUI_WM_SMTP_AUTH_XOAUTH2;
        }
        m += ml ? ml : 1;
      }
    }
    line = strchr(line, '\n');
  }
}

char *ctui_wm_smtp_data(const char *msg, size_t n, size_t *out) {
  /* each byte becomes two at most (a line break CRLF, a leading dot
   * doubled), then CRLF "." CRLF and the NUL */
  char *d = malloc(2 * n + 6);
  if (!d) {
    return NULL;
  }
  size_t o = 0;
  int bol = 1;
  for (size_t i = 0; i < n; i++) {
    char c = msg[i];
    if (bol && c == '.') {
      d[o++] = '.';
    }
    if (c == '\r' && i + 1 < n && msg[i + 1] == '\n') {
      continue; /* the LF after it writes the CRLF */
    }
    if (c == '\n' || c == '\r') {
      d[o++] = '\r';
      d[o++] = '\n';
      bol = 1;
      continue;
    }
    d[o++] = c;
    bol = 0;
  }
  if (!bol) {
    d[o++] = '\r';
    d[o++] = '\n';
  }
  memcpy(d + o, ".\r\n", 4);
  *out = o + 3;
  return d;
}

int ctui_wm_smtp_8bit(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if ((unsigned char)s[i] >= 0x80) {
      return 1;
    }
  }
  return 0;
}
