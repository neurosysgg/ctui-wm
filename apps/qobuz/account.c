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
  const char *x = getenv(env);
  const char *home = getenv("HOME");
  int written = x && x[0] == '/' ? snprintf(out, cap, "%s/%s", x, rest)
                : home && home[0]
                    ? snprintf(out, cap, "%s/%s/%s", home, dflt, rest)
                    : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

int ctui_wm_qobuz_conf_path(char *out, size_t cap) {
  const char *end = getenv("CTUI_WM_QOBUZ");
  if (end && end[0]) {
    return snprintf(out, cap, "%s", end) < (int)cap ? 0 : -1;
  }

  return home_path(out, cap, "XDG_CONFIG_HOME", ".config",
                   "ctui-wm/qobuz.json");
}

int ctui_wm_qobuz_dir(char *out, size_t cap) {
  return home_path(out, cap, "XDG_STATE_HOME", ".local/state", "ctui-qobuz");
}

/* --- files --- */

char *ctui_wm_qobuz_read_file(const char *path, size_t *len) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }

  CTUI_BUF out_buf = {0};
  char buf[8192];
  int bad = 0;

  for (;;) {
    size_t got = fread(buf, 1, sizeof buf, file);
    ctui_buf_add(&out_buf, buf, got);

    if (got < sizeof buf) {
      bad = ferror(file);
      break;
    }
  }

  fclose(file);
  if (bad) {
    free(out_buf.s);
    errno = EIO;
    return NULL;
  }

  if (!out_buf.s) {
    out_buf.s = calloc(1, 1);
  }

  if (len) {
    *len = out_buf.len;
  }

  return out_buf.s;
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
      int saved_errno = errno;
      close(fd);
      unlink(tmp);
      errno = saved_errno;

      return -1;
    }

    done += (size_t)w;
  }

  if (fsync(fd) != 0 || close(fd) != 0 || rename(tmp, path) != 0) {
    int code = errno;
    unlink(tmp);
    errno = code;

    return -1;
  }

  return 0;
}

int ctui_wm_qobuz_mkdirs(const char *dir, int mode) {
  char path[4200];
  if (snprintf(path, sizeof path, "%s", dir) >= (int)sizeof path) {
    errno = ENAMETOOLONG;
    return -1;
  }

  for (char *c = path + 1;; c++) {
    if (*c == '/' || !*c) {
      char was = *c;
      *c = '\0';

      if (mkdir(path, (mode_t)mode) != 0 && errno != EEXIST) {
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
static int key_ok(const char *text, size_t cap) {
  size_t len = strlen(text);
  if (!len || len >= cap) {
    return 0;
  }

  for (const char *c = text; *c; c++) {
    if (*c <= ' ' || *c > '~' || *c == '"' || *c == '\\') {
      return 0;
    }
  }

  return 1;
}

static int take_key(const CTUI_JSON *json, const char *name, char *dst,
                    size_t cap, char *err, size_t err_cap) {
  const CTUI_JSON *value = ctui_json_get(json, name);
  if (!value || value->type != CTUI_JSON_STRING) {
    snprintf(err, err_cap, "\"%s\" missing (a string)", name);
    return -1;
  }

  if (!key_ok(value->string, cap)) {
    snprintf(err, err_cap, "\"%s\" isn't a key (printable, no blanks)", name);
    return -1;
  }

  snprintf(dst, cap, "%s", value->string);
  return 0;
}

/* app_secret: one key, or a list of them to try (api.h's cand) */
static int take_secrets(const CTUI_JSON *json, CTUI_WM_QOBUZ *qobuz, char *err,
                        size_t err_cap) {
  const CTUI_JSON *value = ctui_json_get(json, "app_secret");
  qobuz->ncand = qobuz->signs = 0;

  if (!value || value->type != CTUI_JSON_ARRAY) {
    if (take_key(json, "app_secret", qobuz->secret, sizeof qobuz->secret, err,
                 err_cap) != 0) {
      return -1;
    }

    snprintf(qobuz->cand[0], sizeof qobuz->cand[0], "%s", qobuz->secret);
    qobuz->ncand = 1;
    return 0;
  }

  int max = (int)(sizeof qobuz->cand / sizeof *qobuz->cand);
  if (value->count < 1 || value->count > max) {
    snprintf(err, err_cap, "\"app_secret\" lists 1 to %d keys", max);
    return -1;
  }

  for (int i = 0; i < value->count; i++) {
    const CTUI_JSON *item = &value->items[i];
    if (item->type != CTUI_JSON_STRING ||
        !key_ok(item->string, sizeof qobuz->cand[0])) {
      snprintf(err, err_cap,
               "\"app_secret\" #%d isn't a key (printable, no blanks)", i + 1);
      return -1;
    }

    snprintf(qobuz->cand[i], sizeof qobuz->cand[0], "%s", item->string);
  }

  qobuz->ncand = value->count;
  snprintf(qobuz->secret, sizeof qobuz->secret, "%s", qobuz->cand[0]);
  return 0;
}

/* "~/x" with $HOME */
static int expand(const char *text, char *out, size_t cap) {
  const char *home = getenv("HOME");
  int written = text[0] == '~' && (text[1] == '/' || !text[1]) && home
                    ? snprintf(out, cap, "%s%s", home, text + 1)
                    : snprintf(out, cap, "%s", text);
  return written > 0 && (size_t)written < cap ? 0 : -1;
}

int ctui_wm_qobuz_conf_load(const char *path, CTUI_WM_QOBUZ *qobuz,
                            CTUI_WM_QOBUZ_CONF *conf, char *warn,
                            size_t warn_cap, char *err, size_t err_cap) {
  memset(conf, 0, sizeof *conf);
  if (warn && warn_cap) {
    warn[0] = '\0';
  }

  if (path) {
    snprintf(conf->path, sizeof conf->path, "%s", path);
  }

  else if (ctui_wm_qobuz_conf_path(conf->path, sizeof conf->path) != 0) {
    snprintf(err, err_cap, "no config dir (HOME unset)");
    return -1;
  }

  size_t len;
  char *text = ctui_wm_qobuz_read_file(conf->path, &len);

  if (!text) {
    snprintf(err, err_cap, "%s: %s", conf->path, strerror(errno));
    return -1;
  }

  struct stat file_info;
  if (warn && stat(conf->path, &file_info) == 0 && (file_info.st_mode & 077)) {
    snprintf(warn, warn_cap, "%s can be read by others (chmod 600 it)",
             conf->path);
  }

  char perr[256];
  CTUI_JSON *json = ctui_json_parse(text, perr, sizeof perr);

  explicit_bzero(text, len);
  free(text);

  if (!json || json->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s: %s", conf->path, json ? "not an object" : perr);
    ctui_json_free(json);
    return -1;
  }

  char why[256];
  int rc = -1;

  if (take_key(json, "app_id", qobuz->app_id, sizeof qobuz->app_id, why,
               sizeof why) ||
      take_secrets(json, qobuz, why, sizeof why) ||
      take_key(json, "private_key", qobuz->private_key,
               sizeof qobuz->private_key, why, sizeof why)) {
    snprintf(err, err_cap, "%s: %s", conf->path, why);
    goto done;
  }

  const char *value = ctui_json_str(ctui_json_get(json, "api"), NULL);
  const char *web = ctui_json_str(ctui_json_get(json, "web"), NULL);

  if (value) {
    size_t text_len = strlen(value);
    snprintf(qobuz->api, sizeof qobuz->api, "%s%s", value,
             text_len && value[text_len - 1] == '/' ? "" : "/");
  }

  if (web) {
    snprintf(qobuz->web, sizeof qobuz->web, "%s", web);
  }

  if (expand(ctui_json_str(ctui_json_get(json, "music_dir"), "~/Music/Qobuz"),
             conf->music_dir, sizeof conf->music_dir) != 0 ||
      conf->music_dir[0] != '/') {
    snprintf(err, err_cap, "%s: \"music_dir\" isn't a full path", conf->path);
    goto done;
  }

  snprintf(
      conf->redirect, sizeof conf->redirect, "%s",
      ctui_json_str(ctui_json_get(json, "redirect_url"), "http://localhost/"));
  conf->format = ctui_json_int(ctui_json_get(json, "format"), 27);

  if (conf->format != 5 && conf->format != 6 && conf->format != 7 &&
      conf->format != 27) {
    snprintf(err, err_cap, "%s: \"format\" is 27, 7, 6 or 5", conf->path);
    goto done;
  }

  rc = 0;
done:
  ctui_json_free(json);
  return rc;
}

/* --- logging in --- */

/* a number or a numeric string */
static long long id_of(const CTUI_JSON *value) {
  if (value && value->type == CTUI_JSON_STRING) {
    char *end;
    long long number = strtoll(value->string, &end, 10);
    return *end ? 0 : number;
  }

  return ctui_json_llong(value, 0);
}

static int set_token(CTUI_WM_QOBUZ *qobuz, const CTUI_JSON *value) {
  const char *text = ctui_json_str(value, NULL);
  if (!text || !key_ok(text, sizeof qobuz->token)) {
    return -1;
  }

  snprintf(qobuz->token, sizeof qobuz->token, "%s", text);
  return 0;
}

int ctui_wm_qobuz_oauth_parse(const CTUI_JSON *json, CTUI_WM_QOBUZ *qobuz,
                              long long *user_id, char *err, size_t err_cap) {
  const CTUI_JSON *item = ctui_json_get(json, "token");
  if (!item) {
    item = ctui_json_get(json, "user_auth_token");
  }

  const CTUI_JSON *id = ctui_json_get(json, "user_id");
  if (!id) {
    id = ctui_json_get(json, "userId");
  }

  *user_id = id_of(id);
  if (set_token(qobuz, item) != 0 || *user_id <= 0) {
    snprintf(err, err_cap, "the sign-in's reply has no token and user");
    return -1;
  }

  return 0;
}

int ctui_wm_qobuz_user_parse(const CTUI_JSON *json, CTUI_WM_QOBUZ *qobuz,
                             CTUI_WM_QOBUZ_USER *qobuz_user, char *err,
                             size_t err_cap) {
  memset(qobuz_user, 0, sizeof *qobuz_user);
  const CTUI_JSON *user = ctui_json_get(json, "user");

  qobuz_user->user_id = id_of(ctui_json_get(user, "id"));
  if (!user || qobuz_user->user_id <= 0) {
    snprintf(err, err_cap, "user/login's reply has no user");
    return -1;
  }

  const CTUI_JSON *item = ctui_json_get(json, "user_auth_token");
  if (item) {
    set_token(qobuz, item);
  }

  const char *name = ctui_json_str(ctui_json_get(user, "display_name"), NULL);
  snprintf(qobuz_user->name, sizeof qobuz_user->name, "%s",
           name ? name : ctui_json_str(ctui_json_get(user, "login"), ""));
  const CTUI_JSON *cred = ctui_json_get(user, "credential");
  const CTUI_JSON *par = ctui_json_get(cred, "parameters");

  if (par && par->type == CTUI_JSON_OBJECT) {
    const char *label = ctui_json_str(ctui_json_get(par, "short_label"), NULL);
    snprintf(qobuz_user->plan, sizeof qobuz_user->plan, "%s",
             label ? label : ctui_json_str(ctui_json_get(cred, "label"), ""));
    qobuz_user->lossless =
        ctui_json_bool(ctui_json_get(par, "lossless_streaming"), 0);
    qobuz_user->hires =
        ctui_json_bool(ctui_json_get(par, "hires_streaming"), 0);
  }

  return 0;
}

int ctui_wm_qobuz_login(CTUI_WM_QOBUZ *qobuz, const char *code,
                        CTUI_WM_QOBUZ_USER *user, char *err, size_t err_cap) {
  qobuz->token[0] = '\0';
  CTUI_WM_QOBUZ_PARAM params[] = {{"code", code},
                                  {"private_key", qobuz->private_key}};
  CTUI_JSON *json = ctui_wm_qobuz_get(qobuz, "oauth/callback", params, 2, 0,
                                      NULL, err, err_cap);
  long long id;
  int rc =
      json ? ctui_wm_qobuz_oauth_parse(json, qobuz, &id, err, err_cap) : -1;

  ctui_json_free(json);
  if (rc != 0) {
    return -1;
  }

  CTUI_WM_QOBUZ_PARAM extra[] = {{"extra", "partner"}};
  json =
      ctui_wm_qobuz_post(qobuz, "user/login", extra, 1, 0, NULL, err, err_cap);
  rc = json ? ctui_wm_qobuz_user_parse(json, qobuz, user, err, err_cap) : -1;
  ctui_json_free(json);

  if (rc != 0) {
    explicit_bzero(qobuz->token, sizeof qobuz->token);
  }

  return rc;
}

/* --- the session --- */

static int session_path(const char *dir, char *out, size_t cap) {
  return snprintf(out, cap, "%s/session.json", dir) < (int)cap ? 0 : -1;
}

int ctui_wm_qobuz_session_save(const char *dir, const CTUI_WM_QOBUZ *qobuz,
                               const CTUI_WM_QOBUZ_USER *user, char *err,
                               size_t err_cap) {
  char path[4200];
  if (session_path(dir, path, sizeof path) != 0 ||
      ctui_wm_qobuz_mkdirs(dir, 0700) != 0) {
    snprintf(err, err_cap, "%s: %s", dir, strerror(errno));
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"user_id\": %lld, \"token\": ", user->user_id);
  ctui_json_quote(&buf, qobuz->token);
  ctui_buf_add(&buf, ", \"name\": ", 10);
  ctui_json_quote(&buf, user->name);
  ctui_buf_add(&buf, ", \"plan\": ", 10);
  ctui_json_quote(&buf, user->plan);
  ctui_buf_printf(&buf, ", \"lossless\": %s, \"hires\": %s}\n",
                  user->lossless ? "true" : "false",
                  user->hires ? "true" : "false");
  int rc = buf.s ? ctui_wm_qobuz_write_file(path, buf.s, buf.len, 0600) : -1;

  if (rc != 0) {
    snprintf(err, err_cap, "%s: %s", path, strerror(errno));
  }

  if (buf.s) {
    explicit_bzero(buf.s, buf.len);
  }

  free(buf.s);
  return rc;
}

int ctui_wm_qobuz_session_load(const char *dir, CTUI_WM_QOBUZ *qobuz,
                               CTUI_WM_QOBUZ_USER *user, char *err,
                               size_t err_cap) {
  memset(user, 0, sizeof *user);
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
  CTUI_JSON *json = ctui_json_parse(text, perr, sizeof perr);

  explicit_bzero(text, len);
  free(text);
  user->user_id = id_of(ctui_json_get(json, "user_id"));
  int rc = -1;

  if (json && user->user_id > 0 &&
      set_token(qobuz, ctui_json_get(json, "token")) == 0) {
    snprintf(user->name, sizeof user->name, "%s",
             ctui_json_str(ctui_json_get(json, "name"), ""));
    snprintf(user->plan, sizeof user->plan, "%s",
             ctui_json_str(ctui_json_get(json, "plan"), ""));
    user->lossless = ctui_json_bool(ctui_json_get(json, "lossless"), 0);
    user->hires = ctui_json_bool(ctui_json_get(json, "hires"), 0);
    rc = 0;
  }

  else {
    snprintf(err, err_cap, "%s: not a session (ctui-qobuz login again)", path);
  }

  ctui_json_free(json);
  return rc;
}

int ctui_wm_qobuz_session_remove(const char *dir) {
  char path[4200];
  if (session_path(dir, path, sizeof path) != 0) {
    return -1;
  }

  return unlink(path) == 0 || errno == ENOENT ? 0 : -1;
}
