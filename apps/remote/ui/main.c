/* ctui-remote: the phone's way in (server_remote_control.md). Mutual TLS
 * on the configured addresses; a device whose certificate isn't pinned
 * is let go before any HTTP; the rest is remote_serve.c's. */
#define _GNU_SOURCE
#include "remote_server.h"

#include "listen.h"
#include "tls.h"

#include "base/config.h"

#include "ctui.h"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* a listener's: whose, and on which port */
typedef struct REMOTE REMOTE;
typedef struct {
  const REMOTE *r;
  const CSERVE_LISTEN *l;
} LISTENER;

/* the server: its config, its certificates, its listeners'; one, made in
 * main() (the connections' threads read it until the process ends) */
struct REMOTE {
  CTUI_WM_REMOTE_CONF conf;
  CSERVE_TLS_SERVER *tls;
  LISTENER at[CTUI_WM_REMOTE_LISTEN];
};

/* the signal handler's pipe: a handler gets no userdata, so it stays a
 * global */
static int g_stop[2] = {-1, -1};

static void on_conn(CSERVE_CONN *c, const char *peer, void *ud) {
  const LISTENER *at = ud;
  ctui_wm_remote_conn(c, peer, &at->r->conf, at->r->tls, at->l->port);
}

static void on_signal(int sig) {
  (void)sig;
  ssize_t w = write(g_stop[1], "x", 1);
  (void)w;
}

static int usage(FILE *f) {
  fprintf(f, "usage: ctui-remote [-c CONFIG] [-v]   serve the config's "
             "\"remote\"\n"
             "       ctui-remote check [-c CONFIG]  check it, list the "
             "devices\n");
  return f == stderr ? 2 : 0;
}

/* the config's "remote" object into conf: 0, or -1 (said) */
static int load(CTUI_WM_REMOTE_CONF *conf, const char *path) {
  char err[512];
  char *text = ctui_wm_config_read(path);
  if (!text) {
    fprintf(stderr, "ctui-remote: %s: can't read it\n", path);
    return -1;
  }
  CTUI_JSON *doc = ctui_json_parse(text, err, sizeof err);
  free(text);
  if (!doc) {
    fprintf(stderr, "ctui-remote: %s: %s\n", path, err);
    return -1;
  }
  const CTUI_JSON *o = ctui_json_get(doc, "remote");
  int ret = o ? ctui_wm_remote_conf(o, conf, err, sizeof err) : -1;
  if (!o) {
    snprintf(err, sizeof err, "no \"remote\" object");
  }
  ctui_json_free(doc);
  if (ret != 0) {
    fprintf(stderr, "ctui-remote: %s: %s\n", path, err);
  }
  return ret;
}

/* whether argv0 can be run (a path, or found on $PATH) */
static int runnable(const char *argv0) {
  if (!argv0) {
    return 0;
  }
  if (strchr(argv0, '/')) {
    return access(argv0, X_OK) == 0;
  }
  const char *path = getenv("PATH");
  for (const char *p = path ? path : ""; *p;) {
    size_t n = strcspn(p, ":");
    char full[4096];
    snprintf(full, sizeof full, "%.*s/%s", (int)n, p, argv0);
    if (n && access(full, X_OK) == 0) {
      return 1;
    }
    p += n + (p[n] == ':');
  }
  return 0;
}

static int check(REMOTE *r) {
  char err[256];
  int bad = 0;
  r->tls = cserve_tls_server_new(r->conf.cert, r->conf.key, r->conf.ca, err,
                                 sizeof err);
  if (!r->tls) {
    printf("certificates: %s\n  (tools/certs ca DIR, server DIR NAME..., "
           "client DIR NAME)\n",
           err);
    bad = 1;
  } else {
    printf("certificates: %s, %s, client CA %s\n", r->conf.cert, r->conf.key,
           r->conf.ca);
  }
  cserve_tls_server_free(r->tls);
  r->tls = NULL;
  for (int i = 0; i < r->conf.n_listen; i++) {
    printf("listen: %s port %d\n", r->conf.listen[i], r->conf.port);
  }
  char index[PATH_MAX + 16];
  snprintf(index, sizeof index, "%s/index.php", r->conf.root);
  int has_index = access(index, R_OK) == 0;
  printf("root: %s%s\n", r->conf.root, has_index ? "" : " (no index.php)");
  bad |= !has_index;
  printf("cgi:");
  for (int i = 0; r->conf.cgi[i]; i++) {
    printf(" %s", r->conf.cgi[i]);
  }
  int cgi_ok = runnable(r->conf.cgi[0]);
  printf("%s\n", cgi_ok ? "" : " (not found: pacman -S php-cgi)");
  bad |= !cgi_ok;
  if (r->conf.n_devices == 0) {
    printf("devices: none -- nobody gets in\n");
  }
  for (int i = 0; i < r->conf.n_devices; i++) {
    printf("device: %s %s\n", r->conf.devices[i].name, r->conf.devices[i].fpr);
  }
  return bad;
}

int main(int argc, char **argv) {
  static REMOTE state;
  REMOTE *r = &state;
  const char *config = NULL;
  int verbosity = E_WRN | E_ERR, checking = 0;
  for (int i = 1; i < argc; i++) {
    if (i == 1 && strcmp(argv[i], "check") == 0) {
      checking = 1;
    } else if (strcmp(argv[i], "-v") == 0) {
      verbosity = E_ALL;
    } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
      config = argv[++i];
    } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
      return usage(stdout);
    } else {
      return usage(stderr);
    }
  }
  if (!config) {
    config = ctui_wm_config_default_path();
  }
  if (load(&r->conf, config) != 0) {
    return 1;
  }
  if (checking) {
    return check(r);
  }
  ctui_log_init(verbosity);
  ctui_wm_remote_log_hook();
  char err[256];
  r->tls = cserve_tls_server_new(r->conf.cert, r->conf.key, r->conf.ca, err,
                                 sizeof err);
  if (!r->tls) {
    fprintf(stderr, "ctui-remote: %s\n", err);
    return 1;
  }
  if (pipe2(g_stop, O_CLOEXEC) != 0) {
    return 1;
  }
  signal(SIGPIPE, SIG_IGN);
  struct sigaction sa = {.sa_handler = on_signal};
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGTERM, &sa, NULL);
  CSERVE_LISTEN *ls[CTUI_WM_REMOTE_LISTEN];
  int n = 0, ret = 1;
  for (int i = 0; i < r->conf.n_listen; i++) {
    ls[n] = cserve_listen_new(r->conf.listen[i], r->conf.port, on_conn, NULL,
                              err, sizeof err);
    if (!ls[n]) {
      fprintf(stderr, "ctui-remote: %s\n", err);
      goto out;
    }
    r->at[n] = (LISTENER){r, ls[n]};
    ls[n]->ud = &r->at[n];
    ctui_logf(E_INF, "[CTUI_WM:REMOTE] - on %s port %d, %d device(s)\n",
              r->conf.listen[i], ls[n]->port, r->conf.n_devices);
    n++;
  }
  ret = cserve_listen_serve(ls, n, g_stop[0], err, sizeof err) != 0;
  if (ret) {
    fprintf(stderr, "ctui-remote: %s\n", err);
  }
out:
  for (int i = 0; i < n; i++) {
    cserve_listen_free(ls[i]);
  }
  /* connections still running have a moment to finish */
  for (int i = 0; i < 20 && cserve_listen_active() > 0; i++) {
    usleep(50000);
  }
  cserve_tls_server_free(r->tls);
  return ret;
}
