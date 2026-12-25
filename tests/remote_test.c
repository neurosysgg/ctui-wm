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
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

/* text as a config's "remote" object into `remote_conf`: what conf() returns */
static int conf(const char *text, CTUI_WM_REMOTE_CONF *remote_conf, char *err,
                size_t cap) {
  CTUI_JSON *object = ctui_json_parse(text, err, cap);
  int ret = object ? ctui_wm_remote_conf(object, remote_conf, err, cap) : -2;

  ctui_json_free(object);
  return ret;
}

static void test_conf(void) {
  CTUI_WM_REMOTE_CONF remote_conf;
  char err[256];
  char text[2048];

  snprintf(text, sizeof text,
           "{\"listen\": \"127.0.0.1\", \"root\": \"%s\", \"devices\": "
           "{\"phone\": \"96:6A:2E:84:F7:18:86:9B:C9:E7:AA:39:1F:D5:6E:E2:"
           "7C:40:C8:C1:71:F6:05:12:53:21:4D:90:AF:F6:7C:E9\"}}",
           g_root);
  setenv("XDG_CONFIG_HOME", "/cfg", 1);
  int ok = conf(text, &remote_conf, err, sizeof err) == 0;

  CTUI_TEST_ASSERT(
      ok && remote_conf.n_listen == 1 &&
          !strcmp(remote_conf.listen[0], "127.0.0.1") &&
          remote_conf.port == 8443 && !strcmp(remote_conf.root, g_root) &&
          !strcmp(remote_conf.cert, "/cfg/ctui-wm/remote/server.crt") &&
          !strcmp(remote_conf.ca, "/cfg/ctui-wm/remote/ca.crt") &&
          !strcmp(remote_conf.cgi[0], "php-cgi") && !remote_conf.cgi[1] &&
          remote_conf.head_ms == 30000 && remote_conf.idle_ms == 120000,
      "a config: one address, the defaults (%s)", ok ? "" : err);
  CTUI_TEST_ASSERT(ok && remote_conf.n_devices == 1 &&
                       ctui_wm_remote_device(&remote_conf, PHONE) ==
                           &remote_conf.devices[0] &&
                       !strcmp(remote_conf.devices[0].fpr, PHONE),
                   "a device's fingerprint: colons and capitals taken");
  CTUI_TEST_ASSERT(!ctui_wm_remote_device(&remote_conf, PHONE "00") &&
                       !ctui_wm_remote_device(&remote_conf, "") &&
                       !ctui_wm_remote_device(&remote_conf, NULL),
                   "another fingerprint is no device");

  snprintf(text, sizeof text,
           "{\"listen\": [\"127.0.0.1\", \"::1\"], \"port\": 9443, "
           "\"root\": \"%s\", \"certs\": \"/c\", \"cgi\": [\"/bin/sh\", "
           "\"x.sh\"], \"idle_ms\": 500}",
           g_root);
  ok = conf(text, &remote_conf, err, sizeof err) == 0;
  CTUI_TEST_ASSERT(
      ok && remote_conf.n_listen == 2 && remote_conf.port == 9443 &&
          !strcmp(remote_conf.key, "/c/server.key") &&
          !strcmp(remote_conf.cgi[0], "/bin/sh") &&
          !strcmp(remote_conf.cgi[1], "x.sh") && !remote_conf.cgi[2] &&
          remote_conf.idle_ms == 500 && remote_conf.n_devices == 0,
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
    CTUI_TEST_ASSERT(conf(BAD[i].text, &remote_conf, err, sizeof err) == -1 &&
                         strstr(err, BAD[i].why),
                     "refused, named: %s", err);
  }
}

static int has(char **env, const char *pair_text) {
  for (int i = 0; env && env[i]; i++) {
    if (!strcmp(env[i], pair_text)) {
      return 1;
    }
  }

  return 0;
}

static int has_key(char **env, const char *key) {
  size_t len = strlen(key);
  for (int i = 0; env && env[i]; i++) {
    if (!strncmp(env[i], key, len) && env[i][len] == '=') {
      return 1;
    }
  }

  return 0;
}

static void test_env(void) {
  CTUI_WM_REMOTE_CONF remote_conf = {.port = 8443};
  snprintf(remote_conf.root, sizeof remote_conf.root, "/srv/r");
  CTUI_WM_REMOTE_DEVICE remote_device = {.name = "phone", .fpr = PHONE};
  CTUI_WM_REMOTE_PEER peer = {
      .conf = &remote_conf, .device = &remote_device, .port = 8443};
  snprintf(peer.cn, sizeof peer.cn, "phone-cn");
  char buf[1024];
  snprintf(buf, sizeof buf,
           "POST /media/play?x=1 HTTP/1.1\nHost: [fd00::5]:8443\n"
           "Content-Type: application/json\nContent-Length: 2\n"
           "Cookie: a=1\nCookie: b=2\nAccept: a\nAccept: b\n"
           "X-Under_Score: no\nProxy: http://evil\nUser-Agent: Phone\n");
  CSERVE_HTTPD_REQ req;
  char err[128];
  int parsed = cserve_httpd_parse(buf, &req, err, sizeof err) == 0;

  req.peer = "[fd00::7]:51234";
  setenv("CTUI_WM_REMOTE_LEAK", "1", 1);
  setenv("XDG_RUNTIME_DIR", "/run/user/1000", 1);
  CSERVE_CGI cgi;
  CTUI_WM_REMOTE_EXTRA x;

  ctui_wm_remote_cgi_of(&peer, &cgi);
  ctui_wm_remote_extra(&peer, &x);
  char **env = parsed ? cserve_cgi_env(&cgi, &req, x.v) : NULL;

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

static void on_conn(CSERVE_CONN *conn, const char *peer, void *ctx) {
  SRV *srv = ctx;
  ctui_wm_remote_conn(conn, peer, &srv->conf, srv->tls, srv->ls->port);
}

static void *serve_run(void *arg) {
  SRV *srv = arg;
  char err[128];

  cserve_listen_serve(&srv->ls, 1, srv->stop[0], err, sizeof err);
  return NULL;
}

/* req sent as cert's device, everything back until the server closes
 * into got (malloc'd, NUL-terminated; "" when the handshake or the first
 * read failed) */
static char *ask(const char *cert, const char *key, const char *req,
                 size_t req_len) {
  char err[256];
  CSERVE_TLS_CLIENT *client = cserve_tls_client_new("tests/data/pki/ca.crt",
                                                    cert, key, err, sizeof err);
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in addr = {.sin_family = AF_INET,
                             .sin_port = htons((uint16_t)g_srv.ls->port),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  size_t cap = 1 << 20;
  size_t len = 0;
  char *got = calloc(1, cap);

  if (client && got && fd >= 0 &&
      connect(fd, (struct sockaddr *)&addr, sizeof addr) == 0) {
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    long deadline = cserve_net_now() + 5000;
    CSERVE_TLS *tls =
        cserve_tls_connect(fd, "localhost", client, deadline, err, sizeof err);

    if (tls &&
        cserve_tls_write(tls, req, req_len, deadline, err, sizeof err) == 0) {
      ssize_t received;
      while ((received = cserve_tls_read(tls, got + len, cap - 1 - len,
                                         deadline, err, sizeof err)) > 0) {
        len += (size_t)received;
      }
    }

    cserve_tls_close(tls);
  }

  if (fd >= 0) {
    close(fd);
  }

  cserve_tls_client_free(client);
  return got;
}

static char *get(const char *target, const char *extra) {
  char req[1024];
  int written = snprintf(req, sizeof req,
                         "GET %s HTTP/1.1\r\nHost: localhost\r\n%sConnection: "
                         "close\r\n\r\n",
                         target, extra);
  return ask("tests/data/pki/phone.crt", "tests/data/pki/phone.key", req,
             (size_t)written);
}

/* the body of a reply (after its head) */
static const char *body_of(const char *got) {
  const char *buf = strstr(got, "\r\n\r\n");
  return buf ? buf + 4 : "";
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
  char err[256];
  char text[2048];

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
  char etag[80] = "";
  char extra[160];
  const char *end = strstr(got, "ETag: ");

  if (end) {
    snprintf(etag, sizeof etag, "%.*s", (int)strcspn(end + 6, "\r"), end + 6);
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
  int written =
      snprintf(req, 256,
               "POST /post HTTP/1.1\r\nHost: localhost\r\nContent-Length: "
               "%zu\r\nConnection: close\r\n\r\n",
               big);

  for (size_t i = 0; i < big; i++) {
    req[written + (int)i] = (char)('a' + i % 26);
  }

  got = ask("tests/data/pki/phone.crt", "tests/data/pki/phone.key", req,
            (size_t)written + big);
  /* the chunks joined back */
  size_t joined = 0;
  size_t ok = 1;
  const char *cur = body_of(got);

  for (;;) {
    unsigned long number = strtoul(cur, (char **)&cur, 16);
    if (strncmp(cur, "\r\n", 2)) {
      ok = 0;
      break;
    }

    cur += 2;
    if (number == 0) {
      break;
    }

    for (unsigned long i = 0; i < number && ok; i++) {
      ok = cur[i] == (char)('a' + (joined + i) % 26);
    }

    joined += number;
    cur += number + 2;
  }

  CTUI_TEST_ASSERT(strstr(got, "X-Len: 300000\r\n") && ok && joined == big,
                   "a 300 KB POST through the CGI and back (%zu)", joined);
  free(req);
  free(got);

  long started = cserve_net_now();
  got = get("/slow", "");
  CTUI_TEST_ASSERT(strstr(got, "\r\n4\r\none\n\r\n4\r\ntwo\n\r\n0\r\n\r\n") &&
                       cserve_net_now() - started >= 250,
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
  started = cserve_net_now();
  got = get("/quiet", "");
  CTUI_TEST_ASSERT(strstr(got, "HTTP/1.1 504 ") &&
                       cserve_net_now() - started < 3000,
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

  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/public", g_dir);
  mkdir(path, 0700);
  snprintf(path, sizeof path, "%s/public/assets", g_dir);
  mkdir(path, 0700);
  snprintf(path, sizeof path, "%s/public/assets/js", g_dir);
  mkdir(path, 0700);
  snprintf(path, sizeof path, "%s/public/sub", g_dir);
  mkdir(path, 0700);
  snprintf(path, sizeof path, "%s/public", g_dir);

  if (!realpath(path, g_root)) {
    return 1;
  }

  test_conf();
  test_env();
  test_server();
  char remove_cmd[PATH_MAX + 16];
  snprintf(remove_cmd, sizeof remove_cmd, "rm -rf '%s'", g_dir);
  int rc = system(remove_cmd);

  (void)rc;
  return ctui_test_summary();
}
