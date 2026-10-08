#ifndef CTUI_WM_REMOTE_SERVER_H
#define CTUI_WM_REMOTE_SERVER_H

#include "httpd.h"
#include "tls.h"

#include "json/json.h"

#include <limits.h>
#include <stddef.h>

/* ctui-remote (server_remote_control.md): a contained HTTPS server for the
 * phone. Mutual TLS is the auth -- a device presents a client certificate
 * from our CA whose fingerprint the config pins, or no HTTP is ever read
 * -- then a request is a static file from the web root or, for anything
 * else, the front controller (index.php) run as CGI under the user. The
 * server knows nothing of ctui-wm: PHP talks to the hub. */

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

/* --- the routing (remote_route.c): .htaccess's rules as code --- */

typedef enum {
  CTUI_WM_REMOTE_FILE, /* a file served as it is */
  CTUI_WM_REMOTE_CGI,  /* the front controller */
  CTUI_WM_REMOTE_BAD,  /* refused (400: a path that climbs out) */
} CTUI_WM_REMOTE_KIND;

typedef struct {
  CTUI_WM_REMOTE_KIND kind;
  char file[PATH_MAX]; /* FILE: its real path */
  int immutable;       /* asked for under a build stamp (v-1234abcd) */
} CTUI_WM_REMOTE_ROUTE;

/* path (decoded, from the request) under root: a real, regular file
 * inside root (symlinks resolved) that isn't PHP and has no dot-segment
 * is a FILE (/assets/{js,css}/v-XXXXXXXX/ stripped first: immutable);
 * the rest goes to the CGI; ".." is BAD */
void ctui_wm_remote_route(const char *root, const char *path,
                          CTUI_WM_REMOTE_ROUTE *out);
/* a file name's Content-Type, by its extension */
const char *ctui_wm_remote_mime(const char *file);
/* its Cache-Control ("" for none) */
const char *ctui_wm_remote_cache(const char *file, int immutable);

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
void ctui_wm_remote_conn(CTUI_WM_CONN *c, const char *peer,
                         const CTUI_WM_REMOTE_CONF *conf,
                         CTUI_WM_TLS_SERVER *tls, int port);

/* httpd.h's handler: ud is a CTUI_WM_REMOTE_PEER */
void ctui_wm_remote_handle(const CTUI_WM_HTTPD_REQ *r, const char *body,
                           CTUI_WM_HTTPD_REPLY *rep, void *ud);

/* --- CGI (remote_cgi.c) --- */

/* the CGI's environment for r from peer: "K=V" strings (malloc'd, the
 * array NULL-terminated; free with ctui_wm_remote_env_free()), or NULL */
char **ctui_wm_remote_env(const CTUI_WM_REMOTE_PEER *peer,
                          const CTUI_WM_HTTPD_REQ *r);
void ctui_wm_remote_env_free(char **env);

/* a CGI reply's head in buf[0, len): 0 while it isn't whole yet; its
 * length (the body starts there) with rep's status, type and headers set;
 * -1 when it's broken (why in err). Status: (or Location: alone, a 302)
 * sets the status, else 200; hop-by-hop headers and Content-Length are
 * dropped (the body is streamed). */
long ctui_wm_remote_cgi_head(const char *buf, size_t len,
                             CTUI_WM_HTTPD_REPLY *rep, char *type,
                             size_t type_cap, char *err, size_t err_cap);

/* the front controller run for r: rep filled, its body streamed from the
 * CGI (or an error page) */
void ctui_wm_remote_cgi(const CTUI_WM_REMOTE_PEER *peer,
                        const CTUI_WM_HTTPD_REQ *r, const char *body,
                        CTUI_WM_HTTPD_REPLY *rep);

#endif
