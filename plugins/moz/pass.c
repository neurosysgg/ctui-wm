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
static int split(const char *s, char *scheme, size_t scap, char *host,
                 size_t hcap) {
  const char *sep = strstr(s, "://");
  if (!sep || sep == s || (size_t)(sep - s) >= scap) {
    return -1;
  }
  size_t n = (size_t)(sep - s);
  for (size_t i = 0; i < n; i++) {
    scheme[i] = (char)(s[i] >= 'A' && s[i] <= 'Z' ? s[i] + 32 : s[i]);
  }
  scheme[n] = '\0';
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
  size_t dl = dflt ? strlen(dflt) : 0;
  if (dflt && len > dl && !strcmp(host + len - dl, dflt)) {
    host[len - dl] = '\0';
  }
  return 0;
}

/* how saved origin a fits page origin b: 2 the same, 1 an http a on an
 * https b of the same host, 0 not */
static int fits(const char *a, const char *b) {
  char sa[16], ha[512], sb[16], hb[512];
  if (split(a, sa, sizeof sa, ha, sizeof ha) != 0 ||
      split(b, sb, sizeof sb, hb, sizeof hb) != 0 || strcmp(ha, hb) != 0) {
    return 0;
  }
  return !strcmp(sa, sb)                               ? 2
         : !strcmp(sa, "http") && !strcmp(sb, "https") ? 1
                                                       : 0;
}

int ctui_wm_moz_pass_match(const CTUI_WM_MOZ_LOGIN *l, const char *origin,
                           const char *action) {
  if (!l->action) {
    return 0;
  }
  int how = fits(l->origin, origin);
  char s[16], h[512];
  if (how && action && split(l->action, s, sizeof s, h, sizeof h) == 0 &&
      !fits(l->action, action)) {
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
  struct stat st;
  snprintf(path, sizeof path, "%s/logins.json", g_store.dir);
  if (stat(path, &st) != 0) {
    drop_logins();
    memset(&g_store.st, 0, sizeof g_store.st);
    return 0;
  }
  if (st.st_ino == g_store.st.st_ino && st.st_size == g_store.st.st_size &&
      st.st_mtim.tv_sec == g_store.st.st_mtim.tv_sec &&
      st.st_mtim.tv_nsec == g_store.st.st_mtim.tv_nsec) {
    return 0;
  }
  FILE *f = fopen(path, "rb");
  char *text =
      f && st.st_size < (64 << 20) ? malloc((size_t)st.st_size + 1) : NULL;
  size_t got = text ? fread(text, 1, (size_t)st.st_size, f) : 0;
  if (f) {
    fclose(f);
  }
  if (!text) {
    snprintf(err, err_cap, "%s: can't read it", path);
    return -1;
  }
  text[got] = '\0';
  CTUI_WM_MOZ_LOGIN *l = NULL;
  int n = 0;
  int rc = ctui_wm_moz_logins_parse(text, &l, &n, err, err_cap);
  free(text);
  if (rc != 0) {
    return -1;
  }
  drop_logins();
  g_store.logins = l;
  g_store.n = n;
  g_store.st = st;
  return 0;
}

int ctui_wm_moz_pass_open(const char *source, char *err, size_t err_cap) {
  ctui_wm_moz_pass_close();
  char path[4200];
  struct stat st;
  snprintf(path, sizeof path, "%s/key4.db", source);
  if (stat(path, &st) == 0) {
    snprintf(g_store.dir, sizeof g_store.dir, "%s", source);
  } else if (ctui_wm_moz_profile(source, g_store.dir, sizeof g_store.dir, err,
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
  int n = 0;
  for (int i = 0; i < g_store.n; i++) {
    n += ctui_wm_moz_pass_match(&g_store.logins[i], origin, NULL) > 0;
  }
  return n;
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

static void free_one(CTUI_WM_PASS_LOGIN *l) {
  free(l->id);
  free(l->origin);
  free(l->user);
  free(l->user_field);
  free(l->pass_field);
}

void ctui_wm_moz_pass_logins_free(CTUI_WM_PASS_LOGIN *l, int n) {
  for (int i = 0; i < n; i++) {
    free_one(&l[i]);
  }
  free(l);
}

/* the order find() hands them out in: the site's own first, then the
 * most recently used */
typedef struct {
  CTUI_WM_PASS_LOGIN l;
  int how;
} FOUND;

static int by_fit(const void *a, const void *b) {
  const FOUND *x = a, *y = b;
  if (x->how != y->how) {
    return y->how - x->how;
  }
  if (x->l.used != y->l.used) {
    return (x->l.used < y->l.used) - (x->l.used > y->l.used);
  }
  /* never used (imported ones): by name, then the store's id (qsort
   * isn't stable) */
  int c = strcmp(x->l.user ? x->l.user : "", y->l.user ? y->l.user : "");
  return c ? c : strcmp(x->l.id ? x->l.id : "", y->l.id ? y->l.id : "");
}

int ctui_wm_moz_pass_find(const char *origin, const char *action,
                          CTUI_WM_PASS_LOGIN **out, int *n, char *err,
                          size_t err_cap) {
  *out = NULL;
  *n = 0;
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
  FOUND *f = calloc(g_store.n ? (size_t)g_store.n : 1, sizeof *f);
  if (!f) {
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  int k = 0, failed = 0;
  for (int i = 0; i < g_store.n; i++) {
    const CTUI_WM_MOZ_LOGIN *s = &g_store.logins[i];
    int how = ctui_wm_moz_pass_match(s, origin, action);
    if (!how) {
      continue;
    }
    char *user = ctui_wm_moz_keydb_decrypt(s->enc_user, err, err_cap);
    if (!user) {
      failed++;
      continue;
    }
    f[k] = (FOUND){{strdup(s->guid), strdup(s->origin), user,
                    strdup(s->user_field), strdup(s->pass_field), s->used},
                   how};
    if (!f[k].l.id || !f[k].l.origin || !f[k].l.user_field ||
        !f[k].l.pass_field) {
      free_one(&f[k].l);
      continue;
    }
    k++;
  }
  if (!k && failed) {
    free(f);
    return -1;
  }
  qsort(f, (size_t)k, sizeof *f, by_fit);
  /* an http login for a user the site's own already has: Firefox shows
   * the https one only */
  int m = 0;
  for (int i = 0; i < k; i++) {
    int dup = 0;
    for (int j = 0; j < m && f[i].how == 1 && !dup; j++) {
      dup = f[j].how == 2 && !strcmp(f[j].l.user, f[i].l.user);
    }
    if (dup) {
      free_one(&f[i].l);
    } else {
      f[m++] = f[i];
    }
  }
  CTUI_WM_PASS_LOGIN *l = malloc((m ? (size_t)m : 1) * sizeof *l);
  if (!l) {
    for (int i = 0; i < m; i++) {
      free_one(&f[i].l);
    }
    free(f);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  for (int i = 0; i < m; i++) {
    l[i] = f[i].l;
  }
  free(f);
  *out = l;
  *n = m;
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
