/* ctui-remote's requests: a static file, or the front controller */
#define _GNU_SOURCE
#include "remote_server.h"

#include "conn.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* a file this big or smaller is read whole (its Content-Length said);
 * past it, streamed */
#define FILE_WHOLE (8 << 20)

static void text(CTUI_WM_HTTPD_REPLY *rep, int status, const char *t) {
  ctui_wm_httpd_text(rep, status, "text/plain; charset=utf-8", t, strlen(t));
}

/* the big file's body, a piece at a time */
static int file_stream(CTUI_WM_HTTPD_OUT *o, void *ud) {
  int fd = (int)(intptr_t)ud;
  char buf[65536];
  ssize_t n;
  int ret = 0;
  while ((n = read(fd, buf, sizeof buf)) != 0) {
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0 || ctui_wm_httpd_out(o, buf, (size_t)n) != 0) {
      ret = -1;
      break;
    }
  }
  close(fd);
  return ret;
}

/* whether an If-None-Match list has etag (or is "*") */
static int matches(const char *list, const char *etag) {
  if (!list) {
    return 0;
  }
  if (strcmp(list, "*") == 0) {
    return 1;
  }
  size_t el = strlen(etag);
  for (const char *p = list; (p = strstr(p, etag)); p += el) {
    char after = p[el];
    if ((p == list || p[-1] == ' ' || p[-1] == ',') &&
        (after == '\0' || after == ',' || after == ' ')) {
      return 1;
    }
  }
  return 0;
}

static void serve_file(const CTUI_WM_HTTPD_REQ *r,
                       const CTUI_WM_REMOTE_ROUTE *rt,
                       CTUI_WM_HTTPD_REPLY *rep) {
  if (strcmp(r->method, "GET") && strcmp(r->method, "HEAD")) {
    text(rep, 405, "GET or HEAD here\n");
    snprintf(rep->headers, sizeof rep->headers, "Allow: GET, HEAD\r\n");
    return;
  }
  int fd = open(rt->file, O_RDONLY | O_CLOEXEC);
  struct stat st;
  if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    if (fd >= 0) {
      close(fd);
    }
    text(rep, 404, "not found\n");
    return;
  }
  char etag[64];
  snprintf(etag, sizeof etag, "W/\"%llx-%llx\"", (unsigned long long)st.st_size,
           (unsigned long long)st.st_mtim.tv_sec * 1000000000ULL +
               (unsigned long long)st.st_mtim.tv_nsec);
  const char *cache = ctui_wm_remote_cache(rt->file, rt->immutable);
  int n = snprintf(rep->headers, sizeof rep->headers,
                   "ETag: %s\r\nX-Content-Type-Options: nosniff\r\n", etag);
  if (*cache && n > 0 && (size_t)n < sizeof rep->headers) {
    snprintf(rep->headers + n, sizeof rep->headers - (size_t)n,
             "Cache-Control: %s\r\n", cache);
  }
  if (matches(ctui_wm_httpd_header(r, "If-None-Match"), etag)) {
    close(fd);
    rep->status = 304;
    return;
  }
  rep->status = 200;
  rep->type = ctui_wm_remote_mime(rt->file);
  if (st.st_size > FILE_WHOLE) {
    rep->stream = file_stream;
    rep->stream_ud = (void *)(intptr_t)fd;
    return;
  }
  char *body = malloc((size_t)st.st_size + 1);
  size_t got = 0;
  while (body && got < (size_t)st.st_size) {
    ssize_t k = read(fd, body + got, (size_t)st.st_size - got);
    if (k < 0 && errno == EINTR) {
      continue;
    }
    if (k <= 0) {
      break;
    }
    got += (size_t)k;
  }
  close(fd);
  if (!body || got != (size_t)st.st_size) {
    free(body);
    rep->headers[0] = '\0';
    text(rep, 500, "the file couldn't be read\n");
    return;
  }
  rep->body = body;
  rep->len = got;
  rep->owned = 1;
}

void ctui_wm_remote_handle(const CTUI_WM_HTTPD_REQ *r, const char *body,
                           CTUI_WM_HTTPD_REPLY *rep, void *ud) {
  const CTUI_WM_REMOTE_PEER *peer = ud;
  CTUI_WM_REMOTE_ROUTE rt;
  ctui_wm_remote_route(peer->conf->root, r->path, &rt);
  ctui_logf(E_INF, "[CTUI_WM:REMOTE] - %s: %s %s -> %s\n",
            peer->device ? peer->device->name : "?", r->method, r->target,
            rt.kind == CTUI_WM_REMOTE_FILE  ? rt.file
            : rt.kind == CTUI_WM_REMOTE_CGI ? "index.php"
                                            : "refused");
  switch (rt.kind) {
  case CTUI_WM_REMOTE_BAD:
    text(rep, 400, "a path that climbs out\n");
    break;
  case CTUI_WM_REMOTE_FILE:
    serve_file(r, &rt, rep);
    break;
  case CTUI_WM_REMOTE_CGI:
    ctui_wm_remote_cgi(peer, r, body, rep);
    break;
  }
}

void ctui_wm_remote_conn(CTUI_WM_CONN *c, const char *peer,
                         const CTUI_WM_REMOTE_CONF *conf,
                         CTUI_WM_TLS_SERVER *tls, int port) {
  char err[256], fpr[65];
  CTUI_WM_REMOTE_PEER p = {.conf = conf, .port = port};
  if (ctui_wm_conn_accept_tls(c, tls, err, sizeof err) != 0) {
    /* no certificate, or another CA's: what a phone that isn't set up
     * yet looks like, so always said */
    ctui_logf(E_WRN, "[CTUI_WM:REMOTE] - %s: handshake refused: %s\n", peer,
              err);
    ctui_wm_conn_close(c);
    return;
  }
  if (ctui_wm_conn_peer_cert(c, p.cn, sizeof p.cn, fpr) != 0 ||
      !(p.device = ctui_wm_remote_device(conf, fpr))) {
    ctui_logf(E_WRN,
              "[CTUI_WM:REMOTE] - %s: certificate \"%s\" (%s) isn't one of "
              "the devices\n",
              peer, p.cn, fpr);
    ctui_wm_conn_close(c);
    return;
  }
  CTUI_WM_HTTPD h = {.handler = ctui_wm_remote_handle,
                     .ud = &p,
                     .server = "ctui-remote",
                     .idle_ms = 30000,
                     .timeout_ms = 30000};
  ctui_wm_httpd_serve(&h, c, peer);
}
