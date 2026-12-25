#define _DEFAULT_SOURCE /* strncasecmp() */
#include "smtp.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int ctui_wm_smtp_reply_line(CTUI_WM_SMTP_REPLY *reply, const char *line,
                            char *err, size_t err_cap) {
  if (!isdigit((unsigned char)line[0]) || !isdigit((unsigned char)line[1]) ||
      !isdigit((unsigned char)line[2]) ||
      (line[3] != ' ' && line[3] != '-' && line[3] != '\0')) {
    snprintf(err, err_cap, "not an SMTP reply: \"%.60s\"", line);
    return -1;
  }

  int code = (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');
  if (code < 200 && code != 0) {
    /* 1yz isn't used by SMTP */
    snprintf(err, err_cap, "not an SMTP reply code: %d", code);
    return -1;
  }

  if (reply->lines && code != reply->code) {
    snprintf(err, err_cap, "a reply's code changed (%d, then %d)", reply->code,
             code);
    return -1;
  }

  reply->code = code;
  const char *text = line[3] ? line + 4 : line + 3;
  /* an enhanced status code leads the text: class.subject.detail, its
   * class the reply's first digit (RFC 3463) */
  const char *cur = text;

  if (*cur == line[0] && cur[1] == '.') {
    size_t len = strspn(cur, "0123456789.");
    if (len >= 5 && len < sizeof reply->enh && (cur[len] == ' ' || !cur[len])) {
      if (!reply->lines) {
        memcpy(reply->enh, cur, len);
        reply->enh[len] = '\0';
      }

      text = cur + len + (cur[len] == ' ');
    }
  }

  size_t have = strlen(reply->text);
  snprintf(reply->text + have, sizeof reply->text - have, "%s%s",
           reply->lines ? "\n" : "", text);
  reply->lines++;
  reply->done = line[3] != '-';

  return reply->done;
}

void ctui_wm_smtp_caps(const CTUI_WM_SMTP_REPLY *reply,
                       CTUI_WM_SMTP_CAPS *caps) {
  memset(caps, 0, sizeof *caps);
  const char *line = strchr(reply->text, '\n');

  while (line) {
    line++;
    size_t len = strcspn(line, "\n");
    char keyword[64];
    size_t text_len = strcspn(line, " \n");
    snprintf(keyword, sizeof keyword, "%.*s",
             (int)(text_len < sizeof keyword ? text_len : sizeof keyword - 1),
             line);
    const char *arg = line + text_len + (line[text_len] == ' ');

    if (!strcasecmp(keyword, "STARTTLS")) {
      caps->starttls = 1;
    }

    else if (!strcasecmp(keyword, "8BITMIME")) {
      caps->eightbit = 1;
    }

    else if (!strcasecmp(keyword, "SMTPUTF8")) {
      caps->smtputf8 = 1;
    }

    else if (!strcasecmp(keyword, "PIPELINING")) {
      caps->pipelining = 1;
    }

    else if (!strcasecmp(keyword, "ENHANCEDSTATUSCODES")) {
      caps->enhanced = 1;
    }

    else if (!strcasecmp(keyword, "SIZE")) {
      caps->size = line[text_len] == ' ' ? strtoll(arg, NULL, 10) : 0;
      caps->size = caps->size > 0 ? caps->size : 0;
    }

    else if (!strncasecmp(keyword, "AUTH", 4) &&
             (!keyword[4] || keyword[4] == '=')) {
      /* "AUTH PLAIN LOGIN", or old servers' "AUTH=PLAIN LOGIN" */
      for (const char *msg = line + 5; msg < line + len;) {
        msg += strspn(msg, " =");
        size_t match_len = strcspn(msg, " =\n");

        if (match_len == 5 && !strncasecmp(msg, "PLAIN", 5)) {
          caps->auth |= CTUI_WM_SMTP_AUTH_PLAIN;
        }

        else if (match_len == 5 && !strncasecmp(msg, "LOGIN", 5)) {
          caps->auth |= CTUI_WM_SMTP_AUTH_LOGIN;
        }

        else if (match_len == 7 && !strncasecmp(msg, "XOAUTH2", 7)) {
          caps->auth |= CTUI_WM_SMTP_AUTH_XOAUTH2;
        }

        msg += match_len ? match_len : 1;
      }
    }

    line = strchr(line, '\n');
  }
}

char *ctui_wm_smtp_data(const char *msg, size_t len, size_t *out) {
  /* each byte becomes two at most (a line break CRLF, a leading dot
   * doubled), then CRLF "." CRLF and the NUL */
  char *buf = malloc(2 * len + 6);
  if (!buf) {
    return NULL;
  }

  size_t off = 0;
  int bol = 1;

  for (size_t i = 0; i < len; i++) {
    char ch = msg[i];
    if (bol && ch == '.') {
      buf[off++] = '.';
    }

    if (ch == '\r' && i + 1 < len && msg[i + 1] == '\n') {
      continue; /* the LF after it writes the CRLF */
    }

    if (ch == '\n' || ch == '\r') {
      buf[off++] = '\r';
      buf[off++] = '\n';
      bol = 1;
      continue;
    }

    buf[off++] = ch;
    bol = 0;
  }

  if (!bol) {
    buf[off++] = '\r';
    buf[off++] = '\n';
  }

  memcpy(buf + off, ".\r\n", 4);
  *out = off + 3;
  return buf;
}

int ctui_wm_smtp_8bit(const char *text, size_t len) {
  for (size_t i = 0; i < len; i++) {
    if ((unsigned char)text[i] >= 0x80) {
      return 1;
    }
  }

  return 0;
}
