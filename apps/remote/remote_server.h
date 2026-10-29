#ifndef CTUI_WM_REMOTE_SERVER_H
#define CTUI_WM_REMOTE_SERVER_H

#include "cgi.h"
#include "httpd.h"
#include "tls.h"

#include "json/json.h"

#include <limits.h>
#include <stddef.h>

/* ctui-remote (server_remote_control.md): a contained HTTPS server for the
 * phone. Mutual TLS is the auth -- a device presents a client certificate
 * from our CA whose fingerprint the config pins, or no HTTP is ever read
 * -- then a request is a static file from the web root or, for anything
 * else, the front controller (index.php) run as CGI under the user: both
 * c-serve's (static.h, cgi.h), this the pinning and what PHP is told of
 * the device. The server knows nothing of ctui-wm: PHP talks to the
 * hub. */

#define CTUI_WM_REMOTE_LISTEN 4
#define CTUI_WM_REMOTE_DEVICES 32
#define CTUI_WM_REMOTE_ARGV 16

typedef struct {
  char name[64];
  char fpr[65]; /* SHA-256 of the certificate: 64 lowercase hex digits */
} CTUI_WM_REMOTE_DEVICE;

typedef struct {
  char listen[CTUI_WM_REMOTE_LISTEN][64]; /* addresses ("192.168.1.5", "::") */
  int n_listen;
  int port;            /* 8443 */
  char root[PATH_MAX]; /* the web root (the front controller's directory) */
  char cert[PATH_MAX], key[PATH_MAX], ca[PATH_MAX]; /* from "certs" */
  CTUI_WM_REMOTE_DEVICE devices[CTUI_WM_REMOTE_DEVICES];
  int n_devices;
  char *cgi[CTUI_WM_REMOTE_ARGV + 1]; /* the CGI program's argv (php-cgi) */
  char cgi_store[1024];
  int head_ms; /* a CGI's reply head (30 s) */
  int idle_ms; /* quiet on a CGI's body (120 s: a long-lived push) */
} CTUI_WM_REMOTE_CONF;

/* the config's "remote" object into c: 0, or -1 with why in err. Paths
 * take "~/"; "certs" defaults to $XDG_CONFIG_HOME/ctui-wm/remote (its
 * server.crt, server.key and ca.crt: tools/certs's names). */
int ctui_wm_remote_conf(const CTUI_JSON *o, CTUI_WM_REMOTE_CONF *c, char *err,
                        size_t err_cap);
/* the device whose fingerprint fpr is (any case, ':' between bytes or
 * not), or NULL */
const CTUI_WM_REMOTE_DEVICE *ctui_wm_remote_device(const CTUI_WM_REMOTE_CONF *c,
                                                   const char *fpr);

/* --- the server (remote_serve.c) --- */

/* who is asking: the device the connection's certificate is */
typedef struct {
  const CTUI_WM_REMOTE_CONF *conf;
  const CTUI_WM_REMOTE_DEVICE *device;
  char cn[128]; /* the certificate's common name */
  int port;     /* the port it came in on */
} CTUI_WM_REMOTE_PEER;

/* a connection a listener took (listen.h): the handshake (mutual TLS
 * under tls), then requests served if its certificate is one of conf's
 * devices -- else closed before any HTTP; c closed in the end */
void ctui_wm_remote_conn(CSERVE_CONN *c, const char *peer,
                         const CTUI_WM_REMOTE_CONF *conf,
                         CSERVE_TLS_SERVER *tls, int port);

/* httpd.h's handler: ud is a CTUI_WM_REMOTE_PEER */
void ctui_wm_remote_handle(const CSERVE_HTTPD_REQ *r, const char *body,
                           CSERVE_HTTPD_REPLY *rep, void *ud);

/* the front controller for peer's requests: conf's program and root,
 * the port it came in on, HTTPS on (c->env none) */
void ctui_wm_remote_cgi_of(const CTUI_WM_REMOTE_PEER *peer, CSERVE_CGI *c);

/* the handshake's result as mod_ssl says it (SSLUserName: the device as
 * REMOTE_USER), for cserve_cgi()'s extra: v, NULL-terminated */
typedef struct {
  char store[4][256];
  const char *v[5];
} CTUI_WM_REMOTE_EXTRA;
void ctui_wm_remote_extra(const CTUI_WM_REMOTE_PEER *peer,
                          CTUI_WM_REMOTE_EXTRA *x);

/* c-serve's lines (a CGI that failed) into ctui's log */
void ctui_wm_remote_log_hook(void);

#endif
