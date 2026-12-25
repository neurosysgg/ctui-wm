/* ctui-mail (PLAN.md "ctui-mail"): Thunderbird's accounts, their
 * credentials borrowed from its profile. `ctui-mail` reads them (the
 * reader: ui/reader_internal.h); `ctui-mail accounts` lists them and says
 * whether each server's secret is there (never the secret itself);
 * `ctui-mail check` logs into each and counts its unread mail; `ctui-mail
 * watch` keeps watching them from the tray (ui/watcher.h). */
/* explicit_bzero() is a GNU/BSD extension, not C11 */
#define _DEFAULT_SOURCE

#include "accounts.h"
#include "check.h"
#include "vault.h"

#include "ui/load.h"
#include "ui/reader_internal.h"
#include "ui/watcher.h"

#include "app/appshell.h"

#include "ctui.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

static void usage(FILE *file) {
  fprintf(file, "usage: ctui-mail [accounts|check|watch] [--profile=DIR]\n"
                "  (none)    read mail: the accounts' folders, their messages\n"
                "  accounts  Thunderbird's mail accounts (its profile, "
                "read-only) and whether\n            each server's password "
                "or OAuth2 token is there (never shown)\n"
                "  check     log into each account, count its unread mail "
                "(INBOX)\n"
                "  watch     stay in the tray: unread counts, a notification "
                "per new mail\n");
}

static void server_line(const CTUI_WM_MAIL_VAULT *vault,
                        const CTUI_WM_MAIL_SERVER *server) {
  char where[300];
  snprintf(where, sizeof where, "%s:%d", server->host, server->port);
  printf("  %-5s %-34s %-9s %-9s", server->type, where,
         ctui_wm_mail_tls_name(server->tls),
         ctui_wm_mail_auth_name(server->auth));

  if (server->auth != CTUI_WM_MAIL_AUTH_PASSWORD &&
      server->auth != CTUI_WM_MAIL_AUTH_OAUTH2) {
    printf("\n");
    return;
  }

  const char *what =
      server->auth == CTUI_WM_MAIL_AUTH_OAUTH2 ? "token" : "password";
  int i = ctui_wm_mail_vault_find(vault, server);

  if (i < 0) {
    printf("%s: missing\n", what);
    return;
  }

  char err[256];
  char *secret = ctui_wm_mail_vault_secret(vault, i, err, sizeof err);

  if (!secret) {
    printf("%s: can't decrypt (%s)\n", what, err);
    return;
  }

  int empty = !secret[0];
  explicit_bzero(secret, strlen(secret));
  free(secret);
  printf("%s: %s\n", what, empty ? "empty" : "found");
}

static int accounts(const char *profile_arg) {
  CTUI_WM_MAIL_UI ui;
  if (ctui_wm_mail_ui_load(&ui, profile_arg) != 0) {
    return 1;
  }

  CTUI_WM_MAIL_VAULT none = {0};
  printf("Thunderbird profile %s: %d account%s\n", ui.profile, ui.n,
         ui.n == 1 ? "" : "s");

  for (int i = 0; i < ui.n; i++) {
    const CTUI_WM_MAIL_ACCOUNT *account = &ui.acc[i];
    printf("\n%s (%s)\n", account->name, account->id);

    if (account->email[0] && strcmp(account->email, account->name) != 0) {
      printf("  from  %s\n", account->email);
    }

    const CTUI_WM_MAIL_SERVER *servers[] = {&account->in, &account->smtp};
    for (int k = 0; k < 2; k++) {
      if (!servers[k]->type[0]) {
        printf("  (no outgoing server)\n");
      }

      else {
        server_line(ui.have_vault ? &ui.v : &none, servers[k]);
      }
    }
  }

  int ok = ui.have_vault;
  ctui_wm_mail_ui_unload(&ui);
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
  JOB *job = arg;
  ctui_wm_mail_check(job->a, job->secret, job->scope, NULL, 30000, &job->out);
  return NULL;
}

static int check(const char *profile_arg) {
  CTUI_WM_MAIL_UI ui;
  if (ctui_wm_mail_ui_load(&ui, profile_arg) != 0) {
    return 1;
  }

  if (!ui.have_vault) {
    ctui_wm_mail_ui_unload(&ui);
    return 1;
  }

  JOB *jobs = calloc(ui.n ? (size_t)ui.n : 1, sizeof *jobs);
  if (!jobs) {
    ctui_wm_mail_ui_unload(&ui);
    return 1;
  }

  /* NSS on this thread only: the secrets first, then the threads */
  for (int i = 0; i < ui.n; i++) {
    JOB *job = &jobs[i];
    job->a = &ui.acc[i];
    job->secret =
        ctui_wm_mail_ui_secret(&ui, job->a, job->scope, sizeof job->scope,
                               job->out.err, sizeof job->out.err);

    if (job->secret) {
      job->started = pthread_create(&job->thread, NULL, check_one, job) == 0;
      if (!job->started) {
        snprintf(job->out.err, sizeof job->out.err, "no thread");
      }
    }
  }

  int failed = 0;
  printf("%-28s %8s %9s %7s\n", "account", "unread", "messages", "time");

  for (int i = 0; i < ui.n; i++) {
    JOB *job = &jobs[i];
    if (job->started) {
      pthread_join(job->thread, NULL);
    }

    if (job->secret) {
      explicit_bzero(job->secret, strlen(job->secret));
      free(job->secret);
    }

    char name[29];
    snprintf(name, sizeof name, "%s", job->a->name);

    if (job->out.ok) {
      printf("%-28s %8lld %9lld %6.1fs%s\n", name, job->out.unseen,
             job->out.messages, (double)job->out.ms / 1000,
             job->out.rotated ? "  (OAuth2: a new refresh token came; "
                                "Thunderbird's stays)"
                              : "");
    }

    else {
      failed++;
      printf("%-28s failed: %s\n", name, job->out.err);
    }
  }

  free(jobs);
  ctui_wm_mail_ui_unload(&ui);
  return failed ? 1 : 0;
}

int main(int argc, char **argv) {
  CTUI_WM_APPSHELL shell;
  if (ctui_wm_appshell_init(&shell, "mail", &argc, argv) != 0) {
    return 2;
  }

  const char *cmd = NULL;
  const char *profile = NULL;

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
      usage(stdout);
      return 0;
    }

    if (!strncmp(arg, "--profile=", 10)) {
      profile = arg + 10;
      continue;
    }

    if (arg[0] == '-' || cmd) {
      usage(stderr);
      return 2;
    }

    cmd = arg;
  }

  if (cmd && !strcmp(cmd, "accounts")) {
    return accounts(profile);
  }

  if (cmd && !strcmp(cmd, "check")) {
    return check(profile);
  }

  if (cmd && !strcmp(cmd, "watch")) {
    return ctui_wm_mail_ui_watch(&shell, profile);
  }

  if (!cmd) {
    return ctui_wm_mail_ui_reader(&shell, profile);
  }

  usage(stderr);
  return 2;
}
