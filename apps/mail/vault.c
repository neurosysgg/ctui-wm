/* strcasecmp() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "vault.h"

#include "oauth.h"
#include "profile.h" /* plugins/moz's */

#include "base/config.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int ctui_wm_mail_thunderbird(char *out, size_t cap, char *err, size_t err_cap) {
  const char *home = getenv("HOME");
  const char *roots[] = {"%s/.thunderbird",
                         "%s/.var/app/org.mozilla.Thunderbird/.thunderbird"};
  char root[4096];
  for (size_t i = 0; home && i < sizeof roots / sizeof *roots; i++) {
    snprintf(root, sizeof root, roots[i], home);
    if (ctui_wm_moz_profile(root, out, cap, err, err_cap) == 0) {
      return 0;
    }
  }
  snprintf(err, err_cap, "no Thunderbird profile (~/.thunderbird)");
  return -1;
}

int ctui_wm_mail_vault_open(CTUI_WM_MAIL_VAULT *v, const CTUI_WM_MOZ_OPS *ops,
                            const char *profile, const char *password,
                            char *err, size_t err_cap) {
  memset(v, 0, sizeof *v);
  v->ops = ops;
  snprintf(v->profile, sizeof v->profile, "%s", profile);
  int rc = ops->open(profile, err, err_cap);
  if (rc == 1) {
    if (!password) {
      snprintf(err, err_cap, "Thunderbird's primary password is needed");
      ops->close();
      return 1;
    }
    rc = ops->unlock(password, err, err_cap);
  }
  if (rc != 0) {
    ops->close();
    return -1;
  }
  char path[4200];
  snprintf(path, sizeof path, "%s/logins.json", profile);
  char *text = ctui_wm_config_read(path);
  if (!text) {
    snprintf(err, err_cap, "%s: can't read it", path);
    ops->close();
    return -1;
  }
  char perr[256];
  rc = ctui_wm_moz_logins_parse(text, &v->logins, &v->n, perr, sizeof perr);
  free(text);
  if (rc != 0) {
    snprintf(err, err_cap, "%s: %s", path, perr);
    ops->close();
    return -1;
  }
  v->users = calloc(v->n ? (size_t)v->n : 1, sizeof *v->users);
  if (!v->users) {
    snprintf(err, err_cap, "out of memory");
    ctui_wm_mail_vault_close(v);
    return -1;
  }
  for (int i = 0; i < v->n; i++) {
    v->users[i] = ops->decrypt(v->logins[i].enc_user, perr, sizeof perr);
    if (!v->users[i]) {
      ctui_logf(E_WRN, "[CTUI_WM:MAIL] - %s's login %d (%s): its user: %s\n",
                profile, i, v->logins[i].origin, perr);
    }
  }
  ctui_logf(E_INF, "[CTUI_WM:MAIL] - %s: %d logins\n", profile, v->n);
  return 0;
}

void ctui_wm_mail_vault_close(CTUI_WM_MAIL_VAULT *v) {
  if (v->ops) {
    v->ops->close();
  }
  for (int i = 0; v->users && i < v->n; i++) {
    free(v->users[i]);
  }
  free(v->users);
  ctui_wm_moz_logins_free(v->logins, v->n);
  memset(v, 0, sizeof *v);
}

int ctui_wm_mail_vault_find(const CTUI_WM_MAIL_VAULT *v,
                            const CTUI_WM_MAIL_SERVER *s) {
  char origin[300];
  const char *scope = NULL;
  if (s->auth == CTUI_WM_MAIL_AUTH_OAUTH2) {
    const CTUI_WM_MAIL_OAUTH *o = ctui_wm_mail_oauth_for(s->host);
    scope = o ? ctui_wm_mail_oauth_scope(o, s->type) : NULL;
    if (!scope) {
      return -1;
    }
    snprintf(origin, sizeof origin, "oauth://%s", o->issuer);
  } else if (s->auth == CTUI_WM_MAIL_AUTH_PASSWORD) {
    snprintf(origin, sizeof origin, "%s://%s", s->type, s->host);
  } else {
    return -1;
  }
  for (int i = 0; i < v->n; i++) {
    const CTUI_WM_MOZ_LOGIN *l = &v->logins[i];
    /* host names are case-insensitive; Thunderbird writes them lower */
    if (strcasecmp(l->origin, origin) != 0 || !v->users[i] ||
        strcmp(v->users[i], s->user) != 0) {
      continue;
    }
    if (!scope || ctui_wm_moz_realm_has(l->realm, scope)) {
      return i;
    }
  }
  return -1;
}

char *ctui_wm_mail_vault_secret(const CTUI_WM_MAIL_VAULT *v, int i, char *err,
                                size_t err_cap) {
  if (i < 0 || i >= v->n) {
    snprintf(err, err_cap, "no such login");
    return NULL;
  }
  return v->ops->decrypt(v->logins[i].enc_pass, err, err_cap);
}
