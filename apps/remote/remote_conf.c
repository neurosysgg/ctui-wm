/* ctui-remote's config: the "remote" object (remote_server.h) */
#define _DEFAULT_SOURCE
#include "remote_server.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const KEYS[] = {"listen",  "port", "root",    "certs",
                                   "devices", "cgi",  "head_ms", "idle_ms"};

/* "~/x" under $HOME; 0, or -1 when it doesn't fit */
static int expand(const char *in, char *out, size_t cap) {
  const char *home = getenv("HOME");
  int written = in[0] == '~' && in[1] == '/' && home
                    ? snprintf(out, cap, "%s%s", home, in + 1)
                    : snprintf(out, cap, "%s", in);
  return written < 0 || (size_t)written >= cap ? -1 : 0;
}

/* fpr as 64 lowercase hex digits into out (any case, ':' between bytes
 * or not): 0, or -1 when it isn't a SHA-256 */
static int fpr_norm(const char *in, char out[65]) {
  int count = 0;
  for (const char *cur = in; *cur; cur++) {
    if (*cur == ':') {
      continue;
    }

    if (!isxdigit((unsigned char)*cur) || count == 64) {
      return -1;
    }

    out[count++] = (char)tolower((unsigned char)*cur);
  }

  out[count] = '\0';
  return count == 64 ? 0 : -1;
}

static int bad(char *err, size_t err_cap, const char *what) {
  snprintf(err, err_cap, "remote: %s", what);
  return -1;
}

int ctui_wm_remote_conf(const CTUI_JSON *object, CTUI_WM_REMOTE_CONF *conf,
                        char *err, size_t err_cap) {
  memset(conf, 0, sizeof *conf);
  conf->port = 8443;
  conf->head_ms = 30000;
  conf->idle_ms = 120000;

  if (!object || object->type != CTUI_JSON_OBJECT) {
    return bad(err, err_cap, "not an object");
  }

  for (int i = 0; i < object->count; i++) {
    size_t slot = 0;
    while (slot < sizeof KEYS / sizeof *KEYS &&
           strcmp(KEYS[slot], object->keys[i])) {
      slot++;
    }

    if (slot == sizeof KEYS / sizeof *KEYS) {
      snprintf(err, err_cap, "remote: unknown key \"%s\"", object->keys[i]);
      return -1;
    }
  }

  /* where: an address or several; never a default (it faces the LAN) */
  const CTUI_JSON *list = ctui_json_get(object, "listen");
  CTUI_JSON one_l = {
      .type = CTUI_JSON_ARRAY, .items = (CTUI_JSON *)list, .count = 1};

  if (list && list->type == CTUI_JSON_STRING) {
    list = &one_l;
  }

  if (!list || list->type != CTUI_JSON_ARRAY || list->count == 0) {
    return bad(err, err_cap,
               "\"listen\": the address(es) to listen on (\"192.168.1.5\")");
  }

  if (list->count > CTUI_WM_REMOTE_LISTEN) {
    return bad(err, err_cap, "\"listen\": at most 4 addresses");
  }

  for (int i = 0; i < list->count; i++) {
    const char *value = ctui_json_str(&list->items[i], "");
    if (!*value || strlen(value) >= sizeof conf->listen[0]) {
      return bad(err, err_cap, "\"listen\": an address as a string");
    }

    snprintf(conf->listen[conf->n_listen++], sizeof conf->listen[0], "%s",
             value);
  }

  conf->port = ctui_json_int(ctui_json_get(object, "port"), conf->port);
  if (conf->port < 1 || conf->port > 65535) {
    return bad(err, err_cap, "\"port\": 1 to 65535");
  }

  const char *root = ctui_json_str(ctui_json_get(object, "root"), "");
  if (!*root) {
    return bad(err, err_cap, "\"root\": the web root (remote/public)");
  }

  char path[PATH_MAX];
  if (expand(root, path, sizeof path) != 0 || !realpath(path, conf->root)) {
    snprintf(err, err_cap, "remote: \"root\" %s: not found", root);
    return -1;
  }

  char dir[PATH_MAX];
  const char *certs = ctui_json_str(ctui_json_get(object, "certs"), NULL);

  if (certs) {
    if (expand(certs, dir, sizeof dir) != 0) {
      return bad(err, err_cap, "\"certs\": too long");
    }
  }

  else {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    int written = xdg && *xdg
                      ? snprintf(dir, sizeof dir, "%s/ctui-wm/remote", xdg)
                      : snprintf(dir, sizeof dir, "%s/.config/ctui-wm/remote",
                                 home ? home : "");

    if (written < 0 || (size_t)written >= sizeof dir) {
      return bad(err, err_cap, "the certificates' directory: too long");
    }
  }

  if (snprintf(conf->cert, sizeof conf->cert, "%s/server.crt", dir) >=
          (int)sizeof conf->cert ||
      snprintf(conf->key, sizeof conf->key, "%s/server.key", dir) >=
          (int)sizeof conf->key ||
      snprintf(conf->ca, sizeof conf->ca, "%s/ca.crt", dir) >=
          (int)sizeof conf->ca) {
    return bad(err, err_cap, "\"certs\": too long");
  }

  /* the devices let in: name -> fingerprint (tools/certs client prints
   * it); none is allowed (nobody gets in) but said by check */
  const CTUI_JSON *doc = ctui_json_get(object, "devices");
  if (doc && doc->type != CTUI_JSON_OBJECT) {
    return bad(err, err_cap, "\"devices\": {\"NAME\": \"FINGERPRINT\", ...}");
  }

  for (int i = 0; doc && i < doc->count; i++) {
    if (conf->n_devices == CTUI_WM_REMOTE_DEVICES) {
      return bad(err, err_cap, "\"devices\": at most 32");
    }

    CTUI_WM_REMOTE_DEVICE *device = &conf->devices[conf->n_devices];
    if (!*doc->keys[i] || strlen(doc->keys[i]) >= sizeof device->name ||
        fpr_norm(ctui_json_str(&doc->items[i], ""), device->fpr) != 0) {
      snprintf(err, err_cap,
               "remote: \"devices\" \"%s\": a SHA-256 fingerprint (64 hex "
               "digits)",
               doc->keys[i]);
      return -1;
    }

    snprintf(device->name, sizeof device->name, "%s", doc->keys[i]);
    conf->n_devices++;
  }

  /* the CGI: a program, or its argv */
  const CTUI_JSON *group = ctui_json_get(object, "cgi");
  CTUI_JSON one_g = {
      .type = CTUI_JSON_ARRAY, .items = (CTUI_JSON *)group, .count = 1};

  if (group && group->type == CTUI_JSON_STRING) {
    group = &one_g;
  }

  if (group && (group->type != CTUI_JSON_ARRAY || group->count == 0 ||
                group->count > CTUI_WM_REMOTE_ARGV)) {
    return bad(err, err_cap, "\"cgi\": a program, or its argv (16 at most)");
  }

  size_t used = 0;
  for (int i = 0; i < (group ? group->count : 1); i++) {
    const char *text =
        group ? ctui_json_str(&group->items[i], NULL) : "php-cgi";
    char one[PATH_MAX];

    if (!text || expand(text, one, sizeof one) != 0 ||
        used + strlen(one) + 1 > sizeof conf->cgi_store) {
      return bad(err, err_cap, "\"cgi\": strings, 1 KB in all");
    }

    conf->cgi[i] = memcpy(conf->cgi_store + used, one, strlen(one) + 1);
    used += strlen(one) + 1;
  }

  conf->head_ms =
      ctui_json_int(ctui_json_get(object, "head_ms"), conf->head_ms);
  conf->idle_ms =
      ctui_json_int(ctui_json_get(object, "idle_ms"), conf->idle_ms);

  if (conf->head_ms < 100 || conf->idle_ms < 100) {
    return bad(err, err_cap, "\"head_ms\" / \"idle_ms\": 100 at least");
  }

  return 0;
}

const CTUI_WM_REMOTE_DEVICE *
ctui_wm_remote_device(const CTUI_WM_REMOTE_CONF *conf, const char *fpr) {
  char want[65];
  if (!fpr || fpr_norm(fpr, want) != 0) {
    return NULL;
  }

  for (int i = 0; i < conf->n_devices; i++) {
    if (strcmp(conf->devices[i].fpr, want) == 0) {
      return &conf->devices[i];
    }
  }

  return NULL;
}
