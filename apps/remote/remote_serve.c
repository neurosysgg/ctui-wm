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

static void text(CSERVE_HTTPD_REPLY *rep, int status, const char *t) {
  cserve_httpd_text(rep, status, "text/plain; charset=utf-8", t, strlen(t));
}

void ctui_wm_remote_cgi_of(const CTUI_WM_REMOTE_PEER *peer, CSERVE_CGI *c) {
  *c = (CSERVE_CGI){.argv = (const char *const *)peer->conf->cgi,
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

static void to_ctui(CSERVE_LOG_LEVEL level, const char *line, void *ud) {
  (void)ud;
  ctui_logf(level == CSERVE_LOG_WARN ? E_WRN : E_INF, "[CTUI_WM:REMOTE] - %s\n",
            line);
}

void ctui_wm_remote_log_hook(void) { cserve_log_set(to_ctui, NULL); }

void ctui_wm_remote_handle(const CSERVE_HTTPD_REQ *r, const char *body,
                           CSERVE_HTTPD_REPLY *rep, void *ud) {
  const CTUI_WM_REMOTE_PEER *peer = ud;
  /* a climbing path refused: 400 */
  CSERVE_STATIC st = {.root = peer->conf->root};
  CSERVE_STATIC_ROUTE rt;
  cserve_static_route(&st, r->path, &rt);
  ctui_logf(E_INF, "[CTUI_WM:REMOTE] - %s: %s %s -> %s\n",
            peer->device ? peer->device->name : "?", r->method, r->target,
            rt.kind == CSERVE_STATIC_FILE    ? rt.file
            : rt.kind == CSERVE_STATIC_FRONT ? "index.php"
                                             : "refused");
  switch (rt.kind) {
  case CSERVE_STATIC_BAD:
    text(rep, 400, "a path that climbs out\n");
    break;
  case CSERVE_STATIC_FILE:
    cserve_static_serve(r, &rt, rep);
    break;
  case CSERVE_STATIC_FRONT: {
    CSERVE_CGI c;
    CTUI_WM_REMOTE_EXTRA x;
    ctui_wm_remote_cgi_of(peer, &c);
    ctui_wm_remote_extra(peer, &x);
    cserve_cgi(&c, r, body, x.v, rep);
    break;
  }
  }
}

void ctui_wm_remote_conn(CSERVE_CONN *c, const char *peer,
                         const CTUI_WM_REMOTE_CONF *conf,
                         CSERVE_TLS_SERVER *tls, int port) {
  char err[256], fpr[65];
  CTUI_WM_REMOTE_PEER p = {.conf = conf, .port = port};
  if (cserve_conn_accept_tls(c, tls, err, sizeof err) != 0) {
    /* no certificate, or another CA's: what a phone that isn't set up
     * yet looks like, so always said */
    ctui_logf(E_WRN, "[CTUI_WM:REMOTE] - %s: handshake refused: %s\n", peer,
              err);
    cserve_conn_close(c);
    return;
  }
  if (cserve_conn_peer_cert(c, p.cn, sizeof p.cn, fpr) != 0 ||
      !(p.device = ctui_wm_remote_device(conf, fpr))) {
    ctui_logf(E_WRN,
              "[CTUI_WM:REMOTE] - %s: certificate \"%s\" (%s) isn't one of "
              "the devices\n",
              peer, p.cn, fpr);
    cserve_conn_close(c);
    return;
  }
  CSERVE_HTTPD h = {.handler = ctui_wm_remote_handle,
                    .ud = &p,
                    .server = "ctui-remote",
                    .idle_ms = 30000,
                    .timeout_ms = 30000};
  cserve_httpd_serve(&h, c, peer);
}
