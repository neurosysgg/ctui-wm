/* ctui-remote's requests: a static file, or the front controller (both
 * c-serve's), for a pinned device */
/* PATH_MAX (remote_server.h) is POSIX, not C11 */
#define _GNU_SOURCE
#include "remote_server.h"

#include "conn.h"
#include "log.h"
#include "static.h"

#include "ctui.h"

#include <stdio.h>
#include <string.h>

static void text(CSERVE_HTTPD_REPLY *reply, int status, const char *text) {
  cserve_httpd_text(reply, status, "text/plain; charset=utf-8", text,
                    strlen(text));
}

void ctui_wm_remote_cgi_of(const CTUI_WM_REMOTE_PEER *peer, CSERVE_CGI *cgi) {
  *cgi = (CSERVE_CGI){.argv = (const char *const *)peer->conf->cgi,
                      .root = peer->conf->root,
                      .script = "index.php",
                      .software = "ctui-remote",
                      .port = peer->port,
                      .https = 1,
                      .head_ms = peer->conf->head_ms,
                      .idle_ms = peer->conf->idle_ms};
}

void ctui_wm_remote_extra(const CTUI_WM_REMOTE_PEER *peer,
                          CTUI_WM_REMOTE_EXTRA *x) {
  memset(x, 0, sizeof *x);
  if (!peer->device) {
    return;
  }

  snprintf(x->store[0], sizeof x->store[0], "SSL_CLIENT_VERIFY=SUCCESS");
  snprintf(x->store[1], sizeof x->store[1], "SSL_CLIENT_S_DN_CN=%s", peer->cn);
  snprintf(x->store[2], sizeof x->store[2], "SSL_CLIENT_FINGERPRINT=%s",
           peer->device->fpr);
  snprintf(x->store[3], sizeof x->store[3], "REMOTE_USER=%s",
           peer->device->name);

  for (int i = 0; i < 4; i++) {
    x->v[i] = x->store[i];
  }
}

static void to_ctui(CSERVE_LOG_LEVEL level, const char *line, void *ctx) {
  (void)ctx;
  ctui_logf(level == CSERVE_LOG_WARN ? E_WRN : E_INF, "[CTUI_WM:REMOTE] - %s\n",
            line);
}

void ctui_wm_remote_log_hook(void) { cserve_log_set(to_ctui, NULL); }

void ctui_wm_remote_handle(const CSERVE_HTTPD_REQ *req, const char *body,
                           CSERVE_HTTPD_REPLY *reply, void *ctx) {
  const CTUI_WM_REMOTE_PEER *peer = ctx;
  /* a climbing path refused: 400 */
  CSERVE_STATIC st = {.root = peer->conf->root};
  CSERVE_STATIC_ROUTE route;
  cserve_static_route(&st, req->path, &route);
  ctui_logf(E_INF, "[CTUI_WM:REMOTE] - %s: %s %s -> %s\n",
            peer->device ? peer->device->name : "?", req->method, req->target,
            route.kind == CSERVE_STATIC_FILE    ? route.file
            : route.kind == CSERVE_STATIC_FRONT ? "index.php"
                                                : "refused");

  switch (route.kind) {
  case CSERVE_STATIC_BAD:
    text(reply, 400, "a path that climbs out\n");
    break;
  case CSERVE_STATIC_FILE:
    cserve_static_serve(req, &route, reply);
    break;
  case CSERVE_STATIC_FRONT: {
    CSERVE_CGI cgi;
    CTUI_WM_REMOTE_EXTRA x;

    ctui_wm_remote_cgi_of(peer, &cgi);
    ctui_wm_remote_extra(peer, &x);
    cserve_cgi(&cgi, req, body, x.v, reply);
    break;
  }
  }
}

void ctui_wm_remote_conn(CSERVE_CONN *conn, const char *peer,
                         const CTUI_WM_REMOTE_CONF *conf,
                         CSERVE_TLS_SERVER *tls, int port) {
  char err[256];
  char fpr[65];
  CTUI_WM_REMOTE_PEER remote_peer = {.conf = conf, .port = port};

  if (cserve_conn_accept_tls(conn, tls, err, sizeof err) != 0) {
    /* no certificate, or another CA's: what a phone that isn't set up
     * yet looks like, so always said */
    ctui_logf(E_WRN, "[CTUI_WM:REMOTE] - %s: handshake refused: %s\n", peer,
              err);
    cserve_conn_close(conn);
    return;
  }

  if (cserve_conn_peer_cert(conn, remote_peer.cn, sizeof remote_peer.cn, fpr) !=
          0 ||
      !(remote_peer.device = ctui_wm_remote_device(conf, fpr))) {
    ctui_logf(E_WRN,
              "[CTUI_WM:REMOTE] - %s: certificate \"%s\" (%s) isn't one of "
              "the devices\n",
              peer, remote_peer.cn, fpr);
    cserve_conn_close(conn);
    return;
  }

  CSERVE_HTTPD h = {.handler = ctui_wm_remote_handle,
                    .ud = &remote_peer,
                    .server = "ctui-remote",
                    .idle_ms = 30000,
                    .timeout_ms = 30000};
  cserve_httpd_serve(&h, conn, peer);
}
