/* strdup(), st_mtim are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "pass.h"

#include "keydb.h"
#include "profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* the open store, one a process (the password slot's calls take no
 * handle; NSS, under the keys, is process-wide anyway): the profile, its
 * logins as last read and which file that was (logins.json is replaced
 * by rename: a new inode), whether its key database is open (1) and
 * unlocked (2) */
static struct {
  char dir[4096];
  CTUI_WM_MOZ_LOGIN *logins;
  int n;
  struct stat st;
  int keys;
} g_store;

/* an origin "scheme://host[:port]" (anything after it ignored) split:
 * the scheme and host+port (default ports dropped), lower case. 0, or -1
 * if it isn't one */
static int split(const char *text, char *scheme, size_t scap, char *host,
                 size_t hcap) {
  const char *sep = strstr(text, "://");
  if (!sep || sep == text || (size_t)(sep - text) >= scap) {
    return -1;
  }

  size_t size = (size_t)(sep - text);
  for (size_t i = 0; i < size; i++) {
    scheme[i] =
        (char)(text[i] >= 'A' && text[i] <= 'Z' ? text[i] + 32 : text[i]);
  }

  scheme[size] = '\0';
  const char *h = sep + 3;
  size_t len = strcspn(h, "/?#\\");

  /* the host follows the userinfo's last '@' */
  for (size_t i = len; i > 0; i--) {
    if (h[i - 1] == '@') {
      h += i;
      len -= i;
      break;
    }
  }

  if (!len || len >= hcap) {
    return -1;
  }

  for (size_t i = 0; i < len; i++) {
    host[i] = (char)(h[i] >= 'A' && h[i] <= 'Z' ? h[i] + 32 : h[i]);
  }

  host[len] = '\0';
  const char *dflt = !strcmp(scheme, "https")  ? ":443"
                     : !strcmp(scheme, "http") ? ":80"
                                               : NULL;
  size_t text_len = dflt ? strlen(dflt) : 0;

  if (dflt && len > text_len && !strcmp(host + len - text_len, dflt)) {
    host[len - text_len] = '\0';
  }

  return 0;
}

/* how saved origin a fits page origin b: 2 the same, 1 an http a on an
 * https b of the same host, 0 not */
static int fits(const char *a, const char *b) {
  char a_scheme[16];
  char a_host[512];
  char b_scheme[16];
  char b_host[512];

  if (split(a, a_scheme, sizeof a_scheme, a_host, sizeof a_host) != 0 ||
      split(b, b_scheme, sizeof b_scheme, b_host, sizeof b_host) != 0 ||
      strcmp(a_host, b_host) != 0) {
    return 0;
  }

  return !strcmp(a_scheme, b_scheme)                               ? 2
         : !strcmp(a_scheme, "http") && !strcmp(b_scheme, "https") ? 1
                                                                   : 0;
}

int ctui_wm_moz_pass_match(const CTUI_WM_MOZ_LOGIN *login, const char *origin,
                           const char *action) {
  if (!login->action) {
    return 0;
  }

  int how = fits(login->origin, origin);
  char text[16];
  char h[512];

  if (how && action &&
      split(login->action, text, sizeof text, h, sizeof h) == 0 &&
      !fits(login->action, action)) {
    return 0;
  }

  return how;
}

static void drop_logins(void) {
  ctui_wm_moz_logins_free(g_store.logins, g_store.n);
  g_store.logins = NULL;
  g_store.n = 0;
}

/* logins.json read again if it isn't the one read last: 0, or -1 with
 * why in err (none there is no logins, as a new profile has) */
static int reload(char *err, size_t err_cap) {
  char path[4200];
  struct stat file_info;

  snprintf(path, sizeof path, "%s/logins.json", g_store.dir);
  if (stat(path, &file_info) != 0) {
    drop_logins();
    memset(&g_store.st, 0, sizeof g_store.st);
    return 0;
  }

  if (file_info.st_ino == g_store.st.st_ino &&
      file_info.st_size == g_store.st.st_size &&
      file_info.st_mtim.tv_sec == g_store.st.st_mtim.tv_sec &&
      file_info.st_mtim.tv_nsec == g_store.st.st_mtim.tv_nsec) {
    return 0;
  }

  FILE *file = fopen(path, "rb");
  char *text = file && file_info.st_size < (64 << 20)
                   ? malloc((size_t)file_info.st_size + 1)
                   : NULL;
  size_t got = text ? fread(text, 1, (size_t)file_info.st_size, file) : 0;

  if (file) {
    fclose(file);
  }

  if (!text) {
    snprintf(err, err_cap, "%s: can't read it", path);
    return -1;
  }

  text[got] = '\0';
  CTUI_WM_MOZ_LOGIN *login = NULL;
  int count = 0;
  int rc = ctui_wm_moz_logins_parse(text, &login, &count, err, err_cap);

  free(text);
  if (rc != 0) {
    return -1;
  }

  drop_logins();
  g_store.logins = login;
  g_store.n = count;
  g_store.st = file_info;

  return 0;
}

int ctui_wm_moz_pass_open(const char *source, char *err, size_t err_cap) {
  ctui_wm_moz_pass_close();
  char path[4200];
  struct stat file_info;

  snprintf(path, sizeof path, "%s/key4.db", source);
  if (stat(path, &file_info) == 0) {
    snprintf(g_store.dir, sizeof g_store.dir, "%s", source);
  }

  else if (ctui_wm_moz_profile(source, g_store.dir, sizeof g_store.dir, err,
                               err_cap) != 0) {
    g_store.dir[0] = '\0';
    return -1;
  }

  if (reload(err, err_cap) != 0) {
    g_store.dir[0] = '\0';
    return -1;
  }

  return 0;
}

int ctui_wm_moz_pass_count(const char *origin) {
  char err[256];
  if (!g_store.dir[0] || reload(err, sizeof err) != 0) {
    return 0;
  }

  int count = 0;
  for (int i = 0; i < g_store.n; i++) {
    count += ctui_wm_moz_pass_match(&g_store.logins[i], origin, NULL) > 0;
  }

  return count;
}

/* the key database open and unlocked: 0, 1 (the primary password
 * first), -1 */
static int keys(char *err, size_t err_cap) {
  if (g_store.keys == 2) {
    return 0;
  }

  if (g_store.keys == 1) {
    return 1;
  }

  int rc = ctui_wm_moz_keydb_open(g_store.dir, err, err_cap);
  if (rc < 0) {
    return -1;
  }

  g_store.keys = rc == 1 ? 1 : 2;
  return rc;
}

int ctui_wm_moz_pass_unlock(const char *password, char *err, size_t err_cap) {
  if (!g_store.dir[0]) {
    snprintf(err, err_cap, "no store open");
    return -1;
  }

  int rc = keys(err, err_cap);
  if (rc <= 0) {
    return rc;
  }

  if (ctui_wm_moz_keydb_unlock(password, err, err_cap) != 0) {
    return -1;
  }

  g_store.keys = 2;
  return 0;
}

static void free_one(CTUI_WM_PASS_LOGIN *login) {
  free(login->id);
  free(login->origin);
  free(login->user);
  free(login->user_field);
  free(login->pass_field);
}

void ctui_wm_moz_pass_logins_free(CTUI_WM_PASS_LOGIN *login, int count) {
  for (int i = 0; i < count; i++) {
    free_one(&login[i]);
  }

  free(login);
}

/* the order find() hands them out in: the site's own first, then the
 * most recently used */
typedef struct {
  CTUI_WM_PASS_LOGIN l;
  int how;
} FOUND;

static int by_fit(const void *a, const void *b) {
  const FOUND *x = a;
  const FOUND *y = b;

  if (x->how != y->how) {
    return y->how - x->how;
  }

  if (x->l.used != y->l.used) {
    return (x->l.used < y->l.used) - (x->l.used > y->l.used);
  }

  /* never used (imported ones): by name, then the store's id (qsort
   * isn't stable) */
  int order = strcmp(x->l.user ? x->l.user : "", y->l.user ? y->l.user : "");
  return order ? order : strcmp(x->l.id ? x->l.id : "", y->l.id ? y->l.id : "");
}

int ctui_wm_moz_pass_find(const char *origin, const char *action,
                          CTUI_WM_PASS_LOGIN **out, int *count, char *err,
                          size_t err_cap) {
  *out = NULL;
  *count = 0;

  if (!g_store.dir[0]) {
    snprintf(err, err_cap, "no store open");
    return -1;
  }

  if (reload(err, err_cap) != 0) {
    return -1;
  }

  int rc = keys(err, err_cap);
  if (rc != 0) {
    return rc;
  }

  FOUND *found = calloc(g_store.n ? (size_t)g_store.n : 1, sizeof *found);
  if (!found) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  int slot = 0;
  int failed = 0;

  for (int i = 0; i < g_store.n; i++) {
    const CTUI_WM_MOZ_LOGIN *login = &g_store.logins[i];
    int how = ctui_wm_moz_pass_match(login, origin, action);

    if (!how) {
      continue;
    }

    char *user = ctui_wm_moz_keydb_decrypt(login->enc_user, err, err_cap);
    if (!user) {
      failed++;
      continue;
    }

    found[slot] = (FOUND){{strdup(login->guid), strdup(login->origin), user,
                           strdup(login->user_field), strdup(login->pass_field),
                           login->used},
                          how};
    if (!found[slot].l.id || !found[slot].l.origin ||
        !found[slot].l.user_field || !found[slot].l.pass_field) {
      free_one(&found[slot].l);
      continue;
    }

    slot++;
  }

  if (!slot && failed) {
    free(found);
    return -1;
  }

  qsort(found, (size_t)slot, sizeof *found, by_fit);
  /* an http login for a user the site's own already has: Firefox shows
   * the https one only */
  int match_count = 0;

  for (int i = 0; i < slot; i++) {
    int dup = 0;
    for (int j = 0; j < match_count && found[i].how == 1 && !dup; j++) {
      dup = found[j].how == 2 && !strcmp(found[j].l.user, found[i].l.user);
    }

    if (dup) {
      free_one(&found[i].l);
    }

    else {
      found[match_count++] = found[i];
    }
  }

  CTUI_WM_PASS_LOGIN *pass_login =
      malloc((match_count ? (size_t)match_count : 1) * sizeof *pass_login);
  if (!pass_login) {
    for (int i = 0; i < match_count; i++) {
      free_one(&found[i].l);
    }

    free(found);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  for (int i = 0; i < match_count; i++) {
    pass_login[i] = found[i].l;
  }

  free(found);
  *out = pass_login;
  *count = match_count;

  return 0;
}

char *ctui_wm_moz_pass_secret(const char *id, char *err, size_t err_cap) {
  if (!g_store.dir[0]) {
    snprintf(err, err_cap, "no store open");
    return NULL;
  }

  if (reload(err, err_cap) != 0) {
    return NULL;
  }

  int rc = keys(err, err_cap);
  if (rc != 0) {
    if (rc == 1) {
      snprintf(err, err_cap, "locked: the primary password first");
    }

    return NULL;
  }

  for (int i = 0; i < g_store.n; i++) {
    if (*id && !strcmp(g_store.logins[i].guid, id)) {
      return ctui_wm_moz_keydb_decrypt(g_store.logins[i].enc_pass, err,
                                       err_cap);
    }
  }

  snprintf(err, err_cap, "that login is gone");
  return NULL;
}

void ctui_wm_moz_pass_close(void) {
  if (g_store.keys) {
    ctui_wm_moz_keydb_close();
    g_store.keys = 0;
  }

  drop_logins();
  memset(&g_store.st, 0, sizeof g_store.st);
  g_store.dir[0] = '\0';
}
