/* ctui-remote (apps/remote): its config, what its CGI is told of the
 * device, and the server whole -- mutual TLS with the test PKI, a shell
 * script standing in for php-cgi. The routing and the CGI themselves are
 * c-serve's, tested there (c-serve/tests/static_test.c, cgi_test.c). */
/* mkdtemp/setenv/symlink are POSIX, not C11 */
#define _GNU_SOURCE

#include "remote/remote_server.h"

#include "conn.h"
#include "httpd.h"
#include "listen.h"
#include "tls.h"

#include "ctui.h"
#include "ctui_test.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PHONE "966a2e84f718869bc9e7aa391fd56ee27c40c8c171f6051253214d90aff67ce9"

static char g_dir[] = "/tmp/ctui-wm-remote-XXXXXX";
static char g_root[PATH_MAX];

static void put(const char *rel, const char *text) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/%s", g_dir, rel);
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}

/* text as a config's "remote" object into c: what conf() returns */
static int conf(const char *text, CTUI_WM_REMOTE_CONF *c, char *err,
                size_t cap) {
  CTUI_JSON *o = ctui_json_parse(text, err, cap);
  int ret = o ? ctui_wm_remote_conf(o, c, err, cap) : -2;
  ctui_json_free(o);
  return ret;
}

static void test_conf(void) {
  CTUI_WM_REMOTE_CONF c;
  char err[256], text[2048];
  snprintf(text, sizeof text,
           "{\"listen\": \"127.0.0.1\", \"root\": \"%s\", \"devices\": "
           "{\"phone\": \"96:6A:2E:84:F7:18:86:9B:C9:E7:AA:39:1F:D5:6E:E2:"
           "7C:40:C8:C1:71:F6:05:12:53:21:4D:90:AF:F6:7C:E9\"}}",
           g_root);
  setenv("XDG_CONFIG_HOME", "/cfg", 1);
  int ok = conf(text, &c, err, sizeof err) == 0;
  CTUI_TEST_ASSERT(ok && c.n_listen == 1 && !strcmp(c.listen[0], "127.0.0.1") &&
                       c.port == 8443 && !strcmp(c.root, g_root) &&
                       !strcmp(c.cert, "/cfg/ctui-wm/remote/server.crt") &&
                       !strcmp(c.ca, "/cfg/ctui-wm/remote/ca.crt") &&
                       !strcmp(c.cgi[0], "php-cgi") && !c.cgi[1] &&
                       c.head_ms == 30000 && c.idle_ms == 120000,
                   "a config: one address, the defaults (%s)", ok ? "" : err);
  CTUI_TEST_ASSERT(ok && c.n_devices == 1 &&
                       ctui_wm_remote_device(&c, PHONE) == &c.devices[0] &&
                       !strcmp(c.devices[0].fpr, PHONE),
                   "a device's fingerprint: colons and capitals taken");
  CTUI_TEST_ASSERT(!ctui_wm_remote_device(&c, PHONE "00") &&
                       !ctui_wm_remote_device(&c, "") &&
                       !ctui_wm_remote_device(&c, NULL),
                   "another fingerprint is no device");

  snprintf(text, sizeof text,
           "{\"listen\": [\"127.0.0.1\", \"::1\"], \"port\": 9443, "
           "\"root\": \"%s\", \"certs\": \"/c\", \"cgi\": [\"/bin/sh\", "
           "\"x.sh\"], \"idle_ms\": 500}",
           g_root);
  ok = conf(text, &c, err, sizeof err) == 0;
  CTUI_TEST_ASSERT(
      ok && c.n_listen == 2 && c.port == 9443 &&
          !strcmp(c.key, "/c/server.key") && !strcmp(c.cgi[0], "/bin/sh") &&
          !strcmp(c.cgi[1], "x.sh") && !c.cgi[2] && c.idle_ms == 500 &&
          c.n_devices == 0,
      "a config: two addresses, the CGI's argv (%s)", ok ? "" : err);

  struct {
    const char *text, *why;
  } BAD[] = {
      {"{\"root\": \"/\"}", "listen"},
      {"{\"listen\": [], \"root\": \"/\"}", "listen"},
      {"{\"listen\": \"x\", \"root\": \"/\", \"bogus\": 1}", "bogus"},
      {"{\"listen\": \"x\"}", "root"},
      {"{\"listen\": \"x\", \"root\": \"/nonexistent/ctui\"}", "not found"},
      {"{\"listen\": \"x\", \"root\": \"/\", \"port\": 70000}", "port"},
      {"{\"listen\": \"x\", \"root\": \"/\", \"devices\": {\"p\": \"abc\"}}",
       "\"p\""},
      {"{\"listen\": \"x\", \"root\": \"/\", \"devices\": [\"p\"]}", "devices"},
      {"{\"listen\": \"x\", \"root\": \"/\", \"cgi\": []}", "cgi"},
      {"{\"listen\": \"x\", \"root\": \"/\", \"head_ms\": 0}", "head_ms"},
  };
  for (size_t i = 0; i < sizeof BAD / sizeof *BAD; i++) {
    CTUI_TEST_ASSERT(conf(BAD[i].text, &c, err, sizeof err) == -1 &&
                         strstr(err, BAD[i].why),
                     "refused, named: %s", err);
  }
}

static int has(char **env, const char *kv) {
  for (int i = 0; env && env[i]; i++) {
    if (!strcmp(env[i], kv)) {
      return 1;
    }
  }
  return 0;
}

static int has_key(char **env, const char *k) {
  size_t n = strlen(k);
  for (int i = 0; env && env[i]; i++) {
    if (!strncmp(env[i], k, n) && env[i][n] == '=') {
      return 1;
    }
  }
  return 0;
}

static void test_env(void) {
  CTUI_WM_REMOTE_CONF c = {.port = 8443};
  snprintf(c.root, sizeof c.root, "/srv/r");
  CTUI_WM_REMOTE_DEVICE d = {.name = "phone", .fpr = PHONE};
  CTUI_WM_REMOTE_PEER peer = {.conf = &c, .device = &d, .port = 8443};
  snprintf(peer.cn, sizeof peer.cn, "phone-cn");
  char buf[1024];
  snprintf(buf, sizeof buf,
           "POST /media/play?x=1 HTTP/1.1\nHost: [fd00::5]:8443\n"
           "Content-Type: application/json\nContent-Length: 2\n"
           "Cookie: a=1\nCookie: b=2\nAccept: a\nAccept: b\n"
           "X-Under_Score: no\nProxy: http://evil\nUser-Agent: Phone\n");
  CSERVE_HTTPD_REQ r;
  char err[128];
  int parsed = cserve_httpd_parse(buf, &r, err, sizeof err) == 0;
  r.peer = "[fd00::7]:51234";
  setenv("CTUI_WM_REMOTE_LEAK", "1", 1);
  setenv("XDG_RUNTIME_DIR", "/run/user/1000", 1);
  CSERVE_CGI cgi;
  CTUI_WM_REMOTE_EXTRA x;
  ctui_wm_remote_cgi_of(&peer, &cgi);
  ctui_wm_remote_extra(&peer, &x);
  char **env = parsed ? cserve_cgi_env(&cgi, &r, x.v) : NULL;
  CTUI_TEST_ASSERT(
      env && has(env, "REQUEST_METHOD=POST") &&
          has(env, "REQUEST_URI=/media/play?x=1") &&
          has(env, "QUERY_STRING=x=1") && has(env, "SERVER_NAME=[fd00::5]") &&
          has(env, "SERVER_PORT=8443") &&
          has(env, "SERVER_PROTOCOL=HTTP/1.1") &&
          has(env, "SCRIPT_FILENAME=/srv/r/index.php") &&
          has(env, "DOCUMENT_ROOT=/srv/r") && has(env, "REDIRECT_STATUS=200") &&
          has(env, "REMOTE_ADDR=fd00::7") && has(env, "REMOTE_PORT=51234") &&
          has(env, "CONTENT_LENGTH=2") &&
          has(env, "CONTENT_TYPE=application/json"),
      "the CGI's request variables");
  CTUI_TEST_ASSERT(env && has(env, "HTTPS=on") &&
                       has(env, "SERVER_SOFTWARE=ctui-remote") &&
                       has(env, "SSL_CLIENT_VERIFY=SUCCESS") &&
                       has(env, "SSL_CLIENT_S_DN_CN=phone-cn") &&
                       has(env, "SSL_CLIENT_FINGERPRINT=" PHONE) &&
                       has(env, "REMOTE_USER=phone"),
                   "the handshake's result, as mod_ssl names it");
  CTUI_TEST_ASSERT(
      env && has(env, "HTTP_COOKIE=a=1; b=2") && has(env, "HTTP_ACCEPT=a, b") &&
          has(env, "HTTP_USER_AGENT=Phone") &&
          has(env, "HTTP_HOST=[fd00::5]:8443") &&
          !has_key(env, "HTTP_X_UNDER_SCORE") && !has_key(env, "HTTP_PROXY") &&
          !has_key(env, "HTTP_CONTENT_TYPE"),
      "the headers: repeats joined, '_' names and Proxy dropped");
  CTUI_TEST_ASSERT(env && has(env, "XDG_RUNTIME_DIR=/run/user/1000") &&
                       !has_key(env, "CTUI_WM_REMOTE_LEAK"),
                   "ours: only the kept few");
  cserve_cgi_env_free(env);
  unsetenv("CTUI_WM_REMOTE_LEAK");
}

/* --- the server whole --- */

typedef struct {
  CTUI_WM_REMOTE_CONF conf;
  CSERVE_TLS_SERVER *tls;
  CSERVE_LISTEN *ls;
  int stop[2];
  pthread_t th;
} SRV;

static SRV g_srv;

static void on_conn(CSERVE_CONN *c, const char *peer, void *ud) {
  SRV *s = ud;
  ctui_wm_remote_conn(c, peer, &s->conf, s->tls, s->ls->port);
}

static void *serve_run(void *arg) {
  SRV *s = arg;
  char err[128];
  cserve_listen_serve(&s->ls, 1, s->stop[0], err, sizeof err);
  return NULL;
}

/* req sent as cert's device, everything back until the server closes
 * into got (malloc'd, NUL-terminated; "" when the handshake or the first
 * read failed) */
static char *ask(const char *cert, const char *key, const char *req,
                 size_t req_len) {
  char err[256];
  CSERVE_TLS_CLIENT *cl = cserve_tls_client_new("tests/data/pki/ca.crt", cert,
                                                key, err, sizeof err);
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a = {.sin_family = AF_INET,
                          .sin_port = htons((uint16_t)g_srv.ls->port),
                          .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  size_t cap = 1 << 20, len = 0;
  char *got = calloc(1, cap);
  if (cl && got && fd >= 0 &&
      connect(fd, (struct sockaddr *)&a, sizeof a) == 0) {
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    long dl = cserve_net_now() + 5000;
    CSERVE_TLS *t =
        cserve_tls_connect(fd, "localhost", cl, dl, err, sizeof err);
    if (t && cserve_tls_write(t, req, req_len, dl, err, sizeof err) == 0) {
      ssize_t r;
      while ((r = cserve_tls_read(t, got + len, cap - 1 - len, dl, err,
                                  sizeof err)) > 0) {
        len += (size_t)r;
      }
    }
    cserve_tls_close(t);
  }
  if (fd >= 0) {
    close(fd);
  }
  cserve_tls_client_free(cl);
  return got;
}

static char *get(const char *target, const char *extra) {
  char req[1024];
  int n = snprintf(req, sizeof req,
                   "GET %s HTTP/1.1\r\nHost: localhost\r\n%sConnection: "
                   "close\r\n\r\n",
                   target, extra);
  return ask("tests/data/pki/phone.crt", "tests/data/pki/phone.key", req,
             (size_t)n);
}

/* the body of a reply (after its head) */
static const char *body_of(const char *got) {
  const char *b = strstr(got, "\r\n\r\n");
  return b ? b + 4 : "";
}

static const char *CGI_SH =
    "#!/bin/sh\n"
    "case \"$REQUEST_URI\" in\n"
    "/env*) printf 'Content-Type: text/plain\\r\\n\\r\\n'\n"
    "  echo \"$REMOTE_USER|$SSL_CLIENT_S_DN_CN|$HTTPS|$SCRIPT_FILENAME|"
    "$(pwd)\" ;;\n"
    "/post*) printf 'Content-Type: text/plain\\r\\nX-Len: %s\\r\\n\\r\\n' "
    "\"$CONTENT_LENGTH\"; cat ;;\n"
    "/slow*) printf 'Content-Type: text/plain\\r\\n\\r\\n'; echo one; "
    "sleep 0.3; echo two ;;\n"
    "/missing*) printf 'Status: 404 Not Found\\r\\nContent-Type: "
    "text/plain\\r\\n\\r\\nno such page' ;;\n"
    "/broken*) echo 'not a header' ;;\n"
    "/quiet*) sleep 5 ;;\n"
    "esac\n";

static int start(void) {
  char err[256], text[2048];
  put("cgi.sh", CGI_SH);
  put("outside.txt", "secret");
  put("public/app.css", "body{}");
  put("public/assets/js/main.js", "go()");
  snprintf(text, sizeof text,
           "{\"listen\": \"127.0.0.1\", \"port\": 1, \"root\": \"%s\", "
           "\"certs\": \"tests/data/pki\", \"devices\": {\"phone\": \"%s\"}, "
           "\"cgi\": [\"/bin/sh\", \"%s/cgi.sh\"], \"head_ms\": 1000}",
           g_root, PHONE, g_dir);
  if (conf(text, &g_srv.conf, err, sizeof err) != 0) {
    CTUI_TEST_ASSERT(0, "the server's config (%s)", err);
    return -1;
  }
  g_srv.tls = cserve_tls_server_new(
      "tests/data/pki/server.crt", "tests/data/pki/server.key",
      "tests/data/pki/client-ca.crt", err, sizeof err);
  g_srv.ls =
      cserve_listen_new("127.0.0.1", 0, on_conn, &g_srv, err, sizeof err);
  if (!g_srv.tls || !g_srv.ls || pipe(g_srv.stop) != 0) {
    CTUI_TEST_ASSERT(0, "the server (%s)", err);
    return -1;
  }
  pthread_create(&g_srv.th, NULL, serve_run, &g_srv);
  return 0;
}

static void stop(void) {
  ssize_t w = write(g_srv.stop[1], "x", 1);
  (void)w;
  pthread_join(g_srv.th, NULL);
  for (int i = 0; i < 100 && cserve_listen_active() > 0; i++) {
    nanosleep(&(struct timespec){0, 20000000}, NULL);
  }
  CTUI_TEST_ASSERT(cserve_listen_active() == 0, "every connection done");
  cserve_listen_free(g_srv.ls);
  cserve_tls_server_free(g_srv.tls);
  close(g_srv.stop[0]);
  close(g_srv.stop[1]);
}

static void test_server(void) {
  if (start() != 0) {
    return;
  }
  char *got = get("/app.css", "");
  CTUI_TEST_ASSERT(strstr(got, "HTTP/1.1 200 OK\r\n") &&
                       strstr(got, "Content-Type: text/css; charset=utf-8") &&
                       strstr(got, "Cache-Control: public, max-age=3600") &&
                       strstr(got, "Content-Length: 6\r\n") &&
                       !strcmp(body_of(got), "body{}"),
                   "the phone: a static file, its type and cache tier");
  char etag[80] = "", extra[160];
  const char *e = strstr(got, "ETag: ");
  if (e) {
    snprintf(etag, sizeof etag, "%.*s", (int)strcspn(e + 6, "\r"), e + 6);
  }
  free(got);
  snprintf(extra, sizeof extra, "If-None-Match: \"x\", %s\r\n", etag);
  got = get("/app.css", extra);
  CTUI_TEST_ASSERT(etag[0] && strstr(got, "HTTP/1.1 304 Not Modified") &&
                       !*body_of(got),
                   "its ETag again: 304, no body (%s)", etag);
  free(got);
  got = get("/assets/js/v-0123abcd/main.js", "");
  CTUI_TEST_ASSERT(strstr(got, "immutable") && !strcmp(body_of(got), "go()"),
                   "a stamped asset: the file, kept a year");
  free(got);
  got = get("/sub/../../outside.txt", "");
  CTUI_TEST_ASSERT(strstr(got, " 400 ") && !strstr(got, "secret"),
                   "a path climbing out: 400");
  free(got);

  got = get("/env", "");
  char want[PATH_MAX * 2 + 64];
  snprintf(want, sizeof want, "phone|phone|on|%s/index.php|%s\n", g_root,
           g_root);
  CTUI_TEST_ASSERT(strstr(got, "Transfer-Encoding: chunked") &&
                       strstr(got, want),
                   "the CGI: who's asking, where it runs (%s)", body_of(got));
  free(got);

  /* bigger than a pipe holds both ways: fed while read */
  size_t big = 300000;
  char *req = malloc(big + 256);
  int hn = snprintf(req, 256,
                    "POST /post HTTP/1.1\r\nHost: localhost\r\nContent-Length: "
                    "%zu\r\nConnection: close\r\n\r\n",
                    big);
  for (size_t i = 0; i < big; i++) {
    req[hn + (int)i] = (char)('a' + i % 26);
  }
  got = ask("tests/data/pki/phone.crt", "tests/data/pki/phone.key", req,
            (size_t)hn + big);
  /* the chunks joined back */
  size_t joined = 0, ok = 1;
  const char *p = body_of(got);
  for (;;) {
    unsigned long n = strtoul(p, (char **)&p, 16);
    if (strncmp(p, "\r\n", 2)) {
      ok = 0;
      break;
    }
    p += 2;
    if (n == 0) {
      break;
    }
    for (unsigned long i = 0; i < n && ok; i++) {
      ok = p[i] == (char)('a' + (joined + i) % 26);
    }
    joined += n;
    p += n + 2;
  }
  CTUI_TEST_ASSERT(strstr(got, "X-Len: 300000\r\n") && ok && joined == big,
                   "a 300 KB POST through the CGI and back (%zu)", joined);
  free(req);
  free(got);

  long t0 = cserve_net_now();
  got = get("/slow", "");
  CTUI_TEST_ASSERT(strstr(got, "\r\n4\r\none\n\r\n4\r\ntwo\n\r\n0\r\n\r\n") &&
                       cserve_net_now() - t0 >= 250,
                   "a CGI's body as it comes: a chunk per piece");
  free(got);
  got = get("/missing", "");
  CTUI_TEST_ASSERT(strstr(got, "HTTP/1.1 404 Not Found") &&
                       strstr(got, "no such page"),
                   "the CGI's Status");
  free(got);
  got = get("/broken", "");
  CTUI_TEST_ASSERT(strstr(got, "HTTP/1.1 502 ") && strstr(got, "head"),
                   "a broken head: 502");
  free(got);
  got = get("/nothing", "");
  CTUI_TEST_ASSERT(strstr(got, "HTTP/1.1 502 ") &&
                       strstr(got, "without a reply"),
                   "a CGI that says nothing: 502");
  free(got);
  t0 = cserve_net_now();
  got = get("/quiet", "");
  CTUI_TEST_ASSERT(strstr(got, "HTTP/1.1 504 ") && cserve_net_now() - t0 < 3000,
                   "one that doesn't answer: 504 at head_ms, killed");
  free(got);

  got = ask("tests/data/pki/stranger.crt", "tests/data/pki/stranger.key",
            "GET /app.css HTTP/1.1\r\nHost: x\r\n\r\n", 34);
  CTUI_TEST_ASSERT(!*got, "a stranger's certificate: nothing back");
  free(got);
  /* our CA's certificate, but not one of the devices (revoked) */
  g_srv.conf.devices[0].fpr[0] =
      g_srv.conf.devices[0].fpr[0] == '0' ? '1' : '0';
  got = get("/app.css", "");
  CTUI_TEST_ASSERT(!*got, "a device no longer pinned: closed before any HTTP");
  free(got);
  g_srv.conf.devices[0].fpr[0] = PHONE[0];
  char *saved = g_srv.conf.cgi[0];
  g_srv.conf.cgi[0] = "/nonexistent/php-cgi";
  got = get("/env", "");
  CTUI_TEST_ASSERT(strstr(got, "HTTP/1.1 502 ") && strstr(got, "php-cgi"),
                   "no CGI program: 502, named");
  free(got);
  g_srv.conf.cgi[0] = saved;
  stop();
}

int main(void) {
  ctui_log_init(E_ERR);
  ctui_wm_remote_log_hook();
  signal(SIGPIPE, SIG_IGN);
  if (!mkdtemp(g_dir)) {
    CTUI_TEST_ASSERT(0, "a scratch dir");
    return ctui_test_summary();
  }
  char pub[PATH_MAX];
  snprintf(pub, sizeof pub, "%s/public", g_dir);
  mkdir(pub, 0700);
  snprintf(pub, sizeof pub, "%s/public/assets", g_dir);
  mkdir(pub, 0700);
  snprintf(pub, sizeof pub, "%s/public/assets/js", g_dir);
  mkdir(pub, 0700);
  snprintf(pub, sizeof pub, "%s/public/sub", g_dir);
  mkdir(pub, 0700);
  snprintf(pub, sizeof pub, "%s/public", g_dir);
  if (!realpath(pub, g_root)) {
    return 1;
  }
  test_conf();
  test_env();
  test_server();
  char rm[PATH_MAX + 16];
  snprintf(rm, sizeof rm, "rm -rf '%s'", g_dir);
  int rc = system(rm);
  (void)rc;
  return ctui_test_summary();
}
