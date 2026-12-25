/* ctui-mail's start (load.h). */
/* explicit_bzero() is a GNU/BSD extension, not C11 */
#define _DEFAULT_SOURCE

#include "ui/load.h"

#include "oauth.h"
#include "prefs.h"

#include "base/config.h"
#include "base/plugin.h"

#include "ctui.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

/* the primary password from the terminal, not echoed: a new string, or
 * NULL */
static char *ask_password(void) {
  int fd = open("/dev/tty", O_RDWR | O_CLOEXEC);
  if (fd < 0) {
    return NULL;
  }

  struct termios old;
  struct termios raw;
  int have = tcgetattr(fd, &old) == 0;

  if (have) {
    raw = old;
    raw.c_lflag &= ~(tcflag_t)ECHO;
    tcsetattr(fd, TCSAFLUSH, &raw);
  }

  const char *prompt = "Thunderbird's primary password: ";
  (void)!write(fd, prompt, strlen(prompt));
  char buf[512];
  size_t count = 0;
  char ch;

  while (count + 1 < sizeof buf && read(fd, &ch, 1) == 1 && ch != '\n') {
    buf[count++] = ch;
  }

  buf[count] = '\0';
  (void)!write(fd, "\n", 1);

  if (have) {
    tcsetattr(fd, TCSAFLUSH, &old);
  }

  close(fd);
  char *text = strdup(buf);

  explicit_bzero(buf, sizeof buf);
  return text;
}

int ctui_wm_mail_ui_load(CTUI_WM_MAIL_UI *ui, const char *profile_arg) {
  char err[512];
  memset(ui, 0, sizeof *ui);

  if (profile_arg) {
    snprintf(ui->profile, sizeof ui->profile, "%s", profile_arg);
  }

  else if (ctui_wm_mail_thunderbird(ui->profile, sizeof ui->profile, err,
                                    sizeof err) != 0) {
    fprintf(stderr, "ctui-mail: %s\n", err);
    return -1;
  }

  char path[4200];
  snprintf(path, sizeof path, "%s/prefs.js", ui->profile);
  char *text = ctui_wm_config_read(path);

  if (!text) {
    fprintf(stderr, "ctui-mail: %s: can't read it\n", path);
    return -1;
  }

  CTUI_WM_PREFS prefs;
  int rc = ctui_wm_prefs_parse(text, &prefs);

  free(text);
  if (rc != 0 || ctui_wm_mail_accounts(&prefs, &ui->acc, &ui->n) != 0) {
    fprintf(stderr, "ctui-mail: out of memory\n");
    ctui_wm_prefs_free(&prefs);
    return -1;
  }

  if (prefs.bad) {
    ctui_logf(E_WRN, "[CTUI_WM:MAIL] - %s: %d statements skipped\n", path,
              prefs.bad);
  }

  ctui_wm_prefs_free(&prefs);
  /* OAuth2 accounts refresh with the installed Thunderbird's client ids */
  if (ctui_wm_mail_oauth_load(ui->profile, err, sizeof err) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MAIL] - %s\n", err);
  }

  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load("moz", NULL, err, sizeof err);
  if (!plugin || !plugin->moz) {
    fprintf(stderr, "ctui-mail: the moz plugin: %s\n",
            plugin ? "no key database slot" : err);
    return 0;
  }

  rc = ctui_wm_mail_vault_open(&ui->v, plugin->moz, ui->profile, NULL, err,
                               sizeof err);
  if (rc == 1) {
    char *password = ask_password();
    rc = password ? ctui_wm_mail_vault_open(&ui->v, plugin->moz, ui->profile,
                                            password, err, sizeof err)
                  : -1;

    if (password) {
      explicit_bzero(password, strlen(password));
      free(password);
    }
  }

  ui->have_vault = rc == 0;
  if (!ui->have_vault) {
    fprintf(stderr, "ctui-mail: %s\n", err);
  }

  return 0;
}

void ctui_wm_mail_ui_close_vault(CTUI_WM_MAIL_UI *ui) {
  if (ui->have_vault) {
    ctui_wm_mail_vault_close(&ui->v);
    ui->have_vault = 0;
  }

  ctui_wm_plugin_unload_all();
}

void ctui_wm_mail_ui_unload(CTUI_WM_MAIL_UI *ui) {
  ctui_wm_mail_ui_close_vault(ui);
  free(ui->acc);
  ui->acc = NULL;
}

char *ctui_wm_mail_ui_secret(const CTUI_WM_MAIL_UI *ui,
                             const CTUI_WM_MAIL_ACCOUNT *account, char *scope,
                             size_t scope_cap, char *err, size_t err_cap) {
  return ctui_wm_mail_ui_server_secret(ui, &account->in, scope, scope_cap, err,
                                       err_cap);
}

char *ctui_wm_mail_ui_server_secret(const CTUI_WM_MAIL_UI *ui,
                                    const CTUI_WM_MAIL_SERVER *server,
                                    char *scope, size_t scope_cap, char *err,
                                    size_t err_cap) {
  int found = ctui_wm_mail_vault_find(&ui->v, server);
  if (found < 0) {
    snprintf(err, err_cap, "no saved %s%s",
             server->auth == CTUI_WM_MAIL_AUTH_OAUTH2 ? "token" : "password",
             !strcmp(server->type, "smtp") ? " for sending" : "");
    return NULL;
  }

  snprintf(scope, scope_cap, "%s", ui->v.logins[found].realm);
  return ctui_wm_mail_vault_secret(&ui->v, found, err, err_cap);
}
