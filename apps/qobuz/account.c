/* what ctui-qobuz keeps (account.h) */
/* explicit_bzero() */
#define _DEFAULT_SOURCE

#include "account.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int home_path(char *out, size_t cap, const char *env, const char *dflt,
                     const char *rest) {
  const char *x = getenv(env), *home = getenv("HOME");
  int n = x && x[0] == '/'  ? snprintf(out, cap, "%s/%s", x, rest)
          : home && home[0] ? snprintf(out, cap, "%s/%s/%s", home, dflt, rest)
                            : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

int ctui_wm_qobuz_conf_path(char *out, size_t cap) {
  const char *e = getenv("CTUI_WM_QOBUZ");
  if (e && e[0]) {
    return snprintf(out, cap, "%s", e) < (int)cap ? 0 : -1;
  }
  return home_path(out, cap, "XDG_CONFIG_HOME", ".config",
                   "ctui-wm/qobuz.json");
}

int ctui_wm_qobuz_dir(char *out, size_t cap) {
  return home_path(out, cap, "XDG_STATE_HOME", ".local/state", "ctui-qobuz");
}

/* --- files --- */

char *ctui_wm_qobuz_read_file(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    return NULL;
  }
  CTUI_BUF b = {0};
  char buf[8192];
  int bad = 0;
  for (;;) {
    size_t n = fread(buf, 1, sizeof buf, f);
    ctui_buf_add(&b, buf, n);
    if (n < sizeof buf) {
      bad = ferror(f);
      break;
    }
  }
  fclose(f);
  if (bad) {
    free(b.s);
    errno = EIO;
    return NULL;
  }
  if (!b.s) {
    b.s = calloc(1, 1);
  }
  if (len) {
    *len = b.len;
  }
  return b.s;
}

int ctui_wm_qobuz_write_file(const char *path, const char *text, size_t len,
                             int mode) {
  char tmp[4200];
  if (snprintf(tmp, sizeof tmp, "%s.tmp%d", path, (int)getpid()) >=
      (int)sizeof tmp) {
    errno = ENAMETOOLONG;
    return -1;
  }
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
  if (fd < 0) {
    return -1;
  }
  size_t done = 0;
  while (done < len) {
    ssize_t w = write(fd, text + done, len - done);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      int e = errno;
      close(fd);
      unlink(tmp);
      errno = e;
      return -1;
    }
    done += (size_t)w;
  }
  if (fsync(fd) != 0 || close(fd) != 0 || rename(tmp, path) != 0) {
    int e = errno;
    unlink(tmp);
    errno = e;
    return -1;
  }
  return 0;
}

int ctui_wm_qobuz_mkdirs(const char *dir, int mode) {
  char p[4200];
  if (snprintf(p, sizeof p, "%s", dir) >= (int)sizeof p) {
    errno = ENAMETOOLONG;
    return -1;
  }
  for (char *c = p + 1;; c++) {
    if (*c == '/' || !*c) {
      char was = *c;
      *c = '\0';
      if (mkdir(p, (mode_t)mode) != 0 && errno != EEXIST) {
        return -1;
      }
      if (!was) {
        break;
      }
      *c = was;
    }
  }
  return 0;
}

/* --- qobuz.json --- */

/* a key's shape: printable ASCII, no blanks, quotes or backslashes (it
 * goes into headers and URLs as it is) */
static int key_ok(const char *s, size_t cap) {
  size_t n = strlen(s);
  if (!n || n >= cap) {
    return 0;
  }
  for (const char *c = s; *c; c++) {
    if (*c <= ' ' || *c > '~' || *c == '"' || *c == '\\') {
      return 0;
    }
  }
  return 1;
}

static int take_key(const CTUI_JSON *j, const char *name, char *dst, size_t cap,
                    char *err, size_t err_cap) {
  const CTUI_JSON *v = ctui_json_get(j, name);
  if (!v || v->type != CTUI_JSON_STRING) {
    snprintf(err, err_cap, "\"%s\" missing (a string)", name);
    return -1;
  }
  if (!key_ok(v->string, cap)) {
    snprintf(err, err_cap, "\"%s\" isn't a key (printable, no blanks)", name);
    return -1;
  }
  snprintf(dst, cap, "%s", v->string);
  return 0;
}

/* app_secret: one key, or a list of them to try (api.h's cand) */
static int take_secrets(const CTUI_JSON *j, CTUI_WM_QOBUZ *q, char *err,
                        size_t err_cap) {
  const CTUI_JSON *v = ctui_json_get(j, "app_secret");
  q->ncand = q->signs = 0;
  if (!v || v->type != CTUI_JSON_ARRAY) {
    if (take_key(j, "app_secret", q->secret, sizeof q->secret, err, err_cap) !=
        0) {
      return -1;
    }
    snprintf(q->cand[0], sizeof q->cand[0], "%s", q->secret);
    q->ncand = 1;
    return 0;
  }
  int max = (int)(sizeof q->cand / sizeof *q->cand);
  if (v->count < 1 || v->count > max) {
    snprintf(err, err_cap, "\"app_secret\" lists 1 to %d keys", max);
    return -1;
  }
  for (int i = 0; i < v->count; i++) {
    const CTUI_JSON *k = &v->items[i];
    if (k->type != CTUI_JSON_STRING || !key_ok(k->string, sizeof q->cand[0])) {
      snprintf(err, err_cap,
               "\"app_secret\" #%d isn't a key (printable, no blanks)", i + 1);
      return -1;
    }
    snprintf(q->cand[i], sizeof q->cand[0], "%s", k->string);
  }
  q->ncand = v->count;
  snprintf(q->secret, sizeof q->secret, "%s", q->cand[0]);
  return 0;
}

/* "~/x" with $HOME */
static int expand(const char *s, char *out, size_t cap) {
  const char *home = getenv("HOME");
  int n = s[0] == '~' && (s[1] == '/' || !s[1]) && home
              ? snprintf(out, cap, "%s%s", home, s + 1)
              : snprintf(out, cap, "%s", s);
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

int ctui_wm_qobuz_conf_load(const char *path, CTUI_WM_QOBUZ *q,
                            CTUI_WM_QOBUZ_CONF *c, char *warn, size_t warn_cap,
                            char *err, size_t err_cap) {
  memset(c, 0, sizeof *c);
  if (warn && warn_cap) {
    warn[0] = '\0';
  }
  if (path) {
    snprintf(c->path, sizeof c->path, "%s", path);
  } else if (ctui_wm_qobuz_conf_path(c->path, sizeof c->path) != 0) {
    snprintf(err, err_cap, "no config dir (HOME unset)");
    return -1;
  }
  size_t len;
  char *text = ctui_wm_qobuz_read_file(c->path, &len);
  if (!text) {
    snprintf(err, err_cap, "%s: %s", c->path, strerror(errno));
    return -1;
  }
  struct stat st;
  if (warn && stat(c->path, &st) == 0 && (st.st_mode & 077)) {
    snprintf(warn, warn_cap, "%s can be read by others (chmod 600 it)",
             c->path);
  }
  char perr[256];
  CTUI_JSON *j = ctui_json_parse(text, perr, sizeof perr);
  explicit_bzero(text, len);
  free(text);
  if (!j || j->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: %s", c->path, j ? "not an object" : perr);
    ctui_json_free(j);
    return -1;
  }
  char why[256];
  int rc = -1;
  if (take_key(j, "app_id", q->app_id, sizeof q->app_id, why, sizeof why) ||
      take_secrets(j, q, why, sizeof why) ||
      take_key(j, "private_key", q->private_key, sizeof q->private_key, why,
               sizeof why)) {
    snprintf(err, err_cap, "%s: %s", c->path, why);
    goto done;
  }
  const char *api = ctui_json_str(ctui_json_get(j, "api"), NULL);
  const char *web = ctui_json_str(ctui_json_get(j, "web"), NULL);
  if (api) {
    size_t n = strlen(api);
    snprintf(q->api, sizeof q->api, "%s%s", api,
             n && api[n - 1] == '/' ? "" : "/");
  }
  if (web) {
    snprintf(q->web, sizeof q->web, "%s", web);
  }
  if (expand(ctui_json_str(ctui_json_get(j, "music_dir"), "~/Music/Qobuz"),
             c->music_dir, sizeof c->music_dir) != 0 ||
      c->music_dir[0] != '/') {
    snprintf(err, err_cap, "%s: \"music_dir\" isn't a full path", c->path);
    goto done;
  }
  snprintf(
      c->redirect, sizeof c->redirect, "%s",
      ctui_json_str(ctui_json_get(j, "redirect_url"), "http://localhost/"));
  c->format = ctui_json_int(ctui_json_get(j, "format"), 27);
  if (c->format != 5 && c->format != 6 && c->format != 7 && c->format != 27) {
    snprintf(err, err_cap, "%s: \"format\" is 27, 7, 6 or 5", c->path);
    goto done;
  }
  rc = 0;
done:
  ctui_json_free(j);
  return rc;
}

/* --- logging in --- */

/* a number or a numeric string */
static long long id_of(const CTUI_JSON *v) {
  if (v && v->type == CTUI_JSON_STRING) {
    char *end;
    long long n = strtoll(v->string, &end, 10);
    return *end ? 0 : n;
  }
  return ctui_json_llong(v, 0);
}

static int set_token(CTUI_WM_QOBUZ *q, const CTUI_JSON *v) {
  const char *t = ctui_json_str(v, NULL);
  if (!t || !key_ok(t, sizeof q->token)) {
    return -1;
  }
  snprintf(q->token, sizeof q->token, "%s", t);
  return 0;
}

int ctui_wm_qobuz_oauth_parse(const CTUI_JSON *j, CTUI_WM_QOBUZ *q,
                              long long *user_id, char *err, size_t err_cap) {
  const CTUI_JSON *t = ctui_json_get(j, "token");
  if (!t) {
    t = ctui_json_get(j, "user_auth_token");
  }
  const CTUI_JSON *id = ctui_json_get(j, "user_id");
  if (!id) {
    id = ctui_json_get(j, "userId");
  }
  *user_id = id_of(id);
  if (set_token(q, t) != 0 || *user_id <= 0) {
    snprintf(err, err_cap, "the sign-in's reply has no token and user");
    return -1;
  }
  return 0;
}

int ctui_wm_qobuz_user_parse(const CTUI_JSON *j, CTUI_WM_QOBUZ *q,
                             CTUI_WM_QOBUZ_USER *u, char *err, size_t err_cap) {
  memset(u, 0, sizeof *u);
  const CTUI_JSON *user = ctui_json_get(j, "user");
  u->user_id = id_of(ctui_json_get(user, "id"));
  if (!user || u->user_id <= 0) {
    snprintf(err, err_cap, "user/login's reply has no user");
    return -1;
  }
  const CTUI_JSON *t = ctui_json_get(j, "user_auth_token");
  if (t) {
    set_token(q, t);
  }
  const char *name = ctui_json_str(ctui_json_get(user, "display_name"), NULL);
  snprintf(u->name, sizeof u->name, "%s",
           name ? name : ctui_json_str(ctui_json_get(user, "login"), ""));
  const CTUI_JSON *cred = ctui_json_get(user, "credential");
  const CTUI_JSON *par = ctui_json_get(cred, "parameters");
  if (par && par->type == CTUI_JSON_OBJECT) {
    const char *label = ctui_json_str(ctui_json_get(par, "short_label"), NULL);
    snprintf(u->plan, sizeof u->plan, "%s",
             label ? label : ctui_json_str(ctui_json_get(cred, "label"), ""));
    u->lossless = ctui_json_bool(ctui_json_get(par, "lossless_streaming"), 0);
    u->hires = ctui_json_bool(ctui_json_get(par, "hires_streaming"), 0);
  }
  return 0;
}

int ctui_wm_qobuz_login(CTUI_WM_QOBUZ *q, const char *code,
                        CTUI_WM_QOBUZ_USER *u, char *err, size_t err_cap) {
  q->token[0] = '\0';
  CTUI_WM_QOBUZ_PARAM p[] = {{"code", code}, {"private_key", q->private_key}};
  CTUI_JSON *j =
      ctui_wm_qobuz_get(q, "oauth/callback", p, 2, 0, NULL, err, err_cap);
  long long id;
  int rc = j ? ctui_wm_qobuz_oauth_parse(j, q, &id, err, err_cap) : -1;
  ctui_json_free(j);
  if (rc != 0) {
    return -1;
  }
  CTUI_WM_QOBUZ_PARAM e[] = {{"extra", "partner"}};
  j = ctui_wm_qobuz_post(q, "user/login", e, 1, 0, NULL, err, err_cap);
  rc = j ? ctui_wm_qobuz_user_parse(j, q, u, err, err_cap) : -1;
  ctui_json_free(j);
  if (rc != 0) {
    explicit_bzero(q->token, sizeof q->token);
  }
  return rc;
}

/* --- the session --- */

static int session_path(const char *dir, char *out, size_t cap) {
  return snprintf(out, cap, "%s/session.json", dir) < (int)cap ? 0 : -1;
}

int ctui_wm_qobuz_session_save(const char *dir, const CTUI_WM_QOBUZ *q,
                               const CTUI_WM_QOBUZ_USER *u, char *err,
                               size_t err_cap) {
  char path[4200];
  if (session_path(dir, path, sizeof path) != 0 ||
      ctui_wm_qobuz_mkdirs(dir, 0700) != 0) {
    snprintf(err, err_cap, "%s: %s", dir, strerror(errno));
    return -1;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"user_id\": %lld, \"token\": ", u->user_id);
  ctui_json_quote(&b, q->token);
  ctui_buf_add(&b, ", \"name\": ", 10);
  ctui_json_quote(&b, u->name);
  ctui_buf_add(&b, ", \"plan\": ", 10);
  ctui_json_quote(&b, u->plan);
  ctui_buf_printf(&b, ", \"lossless\": %s, \"hires\": %s}\n",
                  u->lossless ? "true" : "false", u->hires ? "true" : "false");
  int rc = b.s ? ctui_wm_qobuz_write_file(path, b.s, b.len, 0600) : -1;
  if (rc != 0) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
  }
  if (b.s) {
    explicit_bzero(b.s, b.len);
  }
  free(b.s);
  return rc;
}

int ctui_wm_qobuz_session_load(const char *dir, CTUI_WM_QOBUZ *q,
                               CTUI_WM_QOBUZ_USER *u, char *err,
                               size_t err_cap) {
  memset(u, 0, sizeof *u);
  char path[4200];
  if (session_path(dir, path, sizeof path) != 0) {
    snprintf(err, err_cap, "%s: too long", dir);
    return -1;
  }
  size_t len;
  char *text = ctui_wm_qobuz_read_file(path, &len);
  if (!text) {
    snprintf(err, err_cap, "not logged in (ctui-qobuz login)");
    return errno == ENOENT ? 1 : -1;
  }
  char perr[128];
  CTUI_JSON *j = ctui_json_parse(text, perr, sizeof perr);
  explicit_bzero(text, len);
  free(text);
  u->user_id = id_of(ctui_json_get(j, "user_id"));
  int rc = -1;
  if (j && u->user_id > 0 && set_token(q, ctui_json_get(j, "token")) == 0) {
    snprintf(u->name, sizeof u->name, "%s",
             ctui_json_str(ctui_json_get(j, "name"), ""));
    snprintf(u->plan, sizeof u->plan, "%s",
             ctui_json_str(ctui_json_get(j, "plan"), ""));
    u->lossless = ctui_json_bool(ctui_json_get(j, "lossless"), 0);
    u->hires = ctui_json_bool(ctui_json_get(j, "hires"), 0);
    rc = 0;
  } else {
    snprintf(err, err_cap, "%s: not a session (ctui-qobuz login again)", path);
  }
  ctui_json_free(j);
  return rc;
}

int ctui_wm_qobuz_session_remove(const char *dir) {
  char path[4200];
  if (session_path(dir, path, sizeof path) != 0) {
    return -1;
  }
  return unlink(path) == 0 || errno == ENOENT ? 0 : -1;
}
