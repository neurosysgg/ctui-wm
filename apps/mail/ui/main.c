/* ctui-mail (PLAN.md "ctui-mail"): Thunderbird's accounts, their
 * credentials borrowed from its profile. `ctui-mail accounts` lists them
 * and says whether each server's secret is there (never the secret
 * itself); `ctui-mail check` logs into each and counts its unread mail.
 * The reader comes with step b. */
/* explicit_bzero() is a GNU/BSD extension, not C11 */
#define _DEFAULT_SOURCE

#include "accounts.h"
#include "check.h"
#include "prefs.h"
#include "vault.h"

#include "app/appshell.h"
#include "base/config.h"
#include "base/plugin.h"

#include "ctui.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

static CTUI_WM_APPSHELL g_sh;

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-mail accounts|check [--profile=DIR]\n"
             "  accounts  Thunderbird's mail accounts (its profile, "
             "read-only) and whether\n            each server's password "
             "or OAuth2 token is there (never shown)\n"
             "  check     log into each account, count its unread mail "
             "(INBOX)\n");
}

/* the primary password from the terminal, not echoed: a new string, or
 * NULL */
static char *ask_password(void) {
  int fd = open("/dev/tty", O_RDWR | O_CLOEXEC);
  if (fd < 0) {
    return NULL;
  }
  struct termios old, raw;
  int have = tcgetattr(fd, &old) == 0;
  if (have) {
    raw = old;
    raw.c_lflag &= ~(tcflag_t)ECHO;
    tcsetattr(fd, TCSAFLUSH, &raw);
  }
  const char *prompt = "Thunderbird's primary password: ";
  (void)!write(fd, prompt, strlen(prompt));
  char buf[512];
  size_t n = 0;
  char c;
  while (n + 1 < sizeof buf && read(fd, &c, 1) == 1 && c != '\n') {
    buf[n++] = c;
  }
  buf[n] = '\0';
  (void)!write(fd, "\n", 1);
  if (have) {
    tcsetattr(fd, TCSAFLUSH, &old);
  }
  close(fd);
  char *s = strdup(buf);
  explicit_bzero(buf, sizeof buf);
  return s;
}

static void server_line(const CTUI_WM_MAIL_VAULT *v,
                        const CTUI_WM_MAIL_SERVER *s) {
  char where[300];
  snprintf(where, sizeof where, "%s:%d", s->host, s->port);
  printf("  %-5s %-34s %-9s %-9s", s->type, where,
         ctui_wm_mail_tls_name(s->tls), ctui_wm_mail_auth_name(s->auth));
  if (s->auth != CTUI_WM_MAIL_AUTH_PASSWORD &&
      s->auth != CTUI_WM_MAIL_AUTH_OAUTH2) {
    printf("\n");
    return;
  }
  const char *what =
      s->auth == CTUI_WM_MAIL_AUTH_OAUTH2 ? "token" : "password";
  int i = ctui_wm_mail_vault_find(v, s);
  if (i < 0) {
    printf("%s: missing\n", what);
    return;
  }
  char err[256];
  char *secret = ctui_wm_mail_vault_secret(v, i, err, sizeof err);
  if (!secret) {
    printf("%s: can't decrypt (%s)\n", what, err);
    return;
  }
  int empty = !secret[0];
  explicit_bzero(secret, strlen(secret));
  free(secret);
  printf("%s: %s\n", what, empty ? "empty" : "found");
}

/* what both commands start from */
typedef struct {
  char profile[4096];
  CTUI_WM_MAIL_ACCOUNT *acc;
  int n;
  CTUI_WM_MAIL_VAULT v;
  int have_vault;
} MAIL;

/* profile's accounts read and its logins opened (asking for a primary
 * password): 0 (have_vault says whether the secrets can be read), or -1
 * (said on stderr) */
static int load(MAIL *m, const char *profile_arg) {
  char err[512];
  memset(m, 0, sizeof *m);
  if (profile_arg) {
    snprintf(m->profile, sizeof m->profile, "%s", profile_arg);
  } else if (ctui_wm_mail_thunderbird(m->profile, sizeof m->profile, err,
                                      sizeof err) != 0) {
    fprintf(stderr, "ctui-mail: %s\n", err);
    return -1;
  }
  char path[4200];
  snprintf(path, sizeof path, "%s/prefs.js", m->profile);
  char *text = ctui_wm_config_read(path);
  if (!text) {
    fprintf(stderr, "ctui-mail: %s: can't read it\n", path);
    return -1;
  }
  CTUI_WM_PREFS prefs;
  int rc = ctui_wm_prefs_parse(text, &prefs);
  free(text);
  if (rc != 0 || ctui_wm_mail_accounts(&prefs, &m->acc, &m->n) != 0) {
    fprintf(stderr, "ctui-mail: out of memory\n");
    ctui_wm_prefs_free(&prefs);
    return -1;
  }
  if (prefs.bad) {
    ctui_logf(E_WRN, "[CTUI_WM:MAIL] %s: %d statements skipped", path,
              prefs.bad);
  }
  ctui_wm_prefs_free(&prefs);

  const CTUI_WM_PLUGIN *p = ctui_wm_plugin_load("moz", NULL, err, sizeof err);
  if (!p || !p->moz) {
    fprintf(stderr, "ctui-mail: the moz plugin: %s\n",
            p ? "no key database slot" : err);
    return 0;
  }
  rc = ctui_wm_mail_vault_open(&m->v, p->moz, m->profile, NULL, err,
                               sizeof err);
  if (rc == 1) {
    char *pw = ask_password();
    rc = pw ? ctui_wm_mail_vault_open(&m->v, p->moz, m->profile, pw, err,
                                      sizeof err)
            : -1;
    if (pw) {
      explicit_bzero(pw, strlen(pw));
      free(pw);
    }
  }
  m->have_vault = rc == 0;
  if (!m->have_vault) {
    fprintf(stderr, "ctui-mail: %s\n", err);
  }
  return 0;
}

static void unload(MAIL *m) {
  if (m->have_vault) {
    ctui_wm_mail_vault_close(&m->v);
  }
  ctui_wm_plugin_unload_all();
  free(m->acc);
}

static int accounts(const char *profile_arg) {
  MAIL m;
  if (load(&m, profile_arg) != 0) {
    return 1;
  }
  CTUI_WM_MAIL_VAULT none = {0};
  printf("Thunderbird profile %s: %d account%s\n", m.profile, m.n,
         m.n == 1 ? "" : "s");
  for (int i = 0; i < m.n; i++) {
    const CTUI_WM_MAIL_ACCOUNT *a = &m.acc[i];
    printf("\n%s (%s)\n", a->name, a->id);
    if (a->email[0] && strcmp(a->email, a->name) != 0) {
      printf("  from  %s\n", a->email);
    }
    const CTUI_WM_MAIL_SERVER *s[] = {&a->in, &a->smtp};
    for (int k = 0; k < 2; k++) {
      if (!s[k]->type[0]) {
        printf("  (no outgoing server)\n");
      } else {
        server_line(m.have_vault ? &m.v : &none, s[k]);
      }
    }
  }
  int ok = m.have_vault;
  unload(&m);
  return ok ? 0 : 1;
}

typedef struct {
  const CTUI_WM_MAIL_ACCOUNT *a;
  char *secret; /* NULL: none found (err says why) */
  char scope[1024];
  CTUI_WM_MAIL_CHECK out;
  pthread_t thread;
  int started;
} JOB;

static void *check_one(void *arg) {
  JOB *j = arg;
  ctui_wm_mail_check(j->a, j->secret, j->scope, NULL, 30000, &j->out);
  return NULL;
}

static int check(const char *profile_arg) {
  MAIL m;
  if (load(&m, profile_arg) != 0) {
    return 1;
  }
  if (!m.have_vault) {
    unload(&m);
    return 1;
  }
  JOB *jobs = calloc(m.n ? (size_t)m.n : 1, sizeof *jobs);
  if (!jobs) {
    unload(&m);
    return 1;
  }
  /* NSS on this thread only: the secrets first, then the threads */
  for (int i = 0; i < m.n; i++) {
    JOB *j = &jobs[i];
    j->a = &m.acc[i];
    int li = ctui_wm_mail_vault_find(&m.v, &j->a->in);
    if (li < 0) {
      snprintf(j->out.err, sizeof j->out.err, "no saved %s",
               j->a->in.auth == CTUI_WM_MAIL_AUTH_OAUTH2 ? "token"
                                                         : "password");
      continue;
    }
    snprintf(j->scope, sizeof j->scope, "%s", m.v.logins[li].realm);
    j->secret = ctui_wm_mail_vault_secret(&m.v, li, j->out.err,
                                          sizeof j->out.err);
    if (j->secret) {
      j->started = pthread_create(&j->thread, NULL, check_one, j) == 0;
      if (!j->started) {
        snprintf(j->out.err, sizeof j->out.err, "no thread");
      }
    }
  }
  int failed = 0;
  printf("%-28s %8s %9s %7s\n", "account", "unread", "messages", "time");
  for (int i = 0; i < m.n; i++) {
    JOB *j = &jobs[i];
    if (j->started) {
      pthread_join(j->thread, NULL);
    }
    if (j->secret) {
      explicit_bzero(j->secret, strlen(j->secret));
      free(j->secret);
    }
    char name[29];
    snprintf(name, sizeof name, "%s", j->a->name);
    if (j->out.ok) {
      printf("%-28s %8lld %9lld %6.1fs%s\n", name, j->out.unseen,
             j->out.messages, (double)j->out.ms / 1000,
             j->out.rotated ? "  (OAuth2: a new refresh token came; "
                              "Thunderbird's stays)"
                            : "");
    } else {
      failed++;
      printf("%-28s failed: %s\n", name, j->out.err);
    }
  }
  free(jobs);
  unload(&m);
  return failed ? 1 : 0;
}

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "mail", &argc, argv) != 0) {
    return 2;
  }
  const char *cmd = NULL, *profile = NULL;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if (!strncmp(a, "--profile=", 10)) {
      profile = a + 10;
      continue;
    }
    if (a[0] == '-' || cmd) {
      usage(stderr);
      return 2;
    }
    cmd = a;
  }
  if (cmd && !strcmp(cmd, "accounts")) {
    return accounts(profile);
  }
  if (cmd && !strcmp(cmd, "check")) {
    return check(profile);
  }
  usage(stderr);
  return 2;
}
