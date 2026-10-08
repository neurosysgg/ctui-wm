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
  int n = in[0] == '~' && in[1] == '/' && home
              ? snprintf(out, cap, "%s%s", home, in + 1)
              : snprintf(out, cap, "%s", in);
  return n < 0 || (size_t)n >= cap ? -1 : 0;
}

/* fpr as 64 lowercase hex digits into out (any case, ':' between bytes
 * or not): 0, or -1 when it isn't a SHA-256 */
static int fpr_norm(const char *in, char out[65]) {
  int n = 0;
  for (const char *p = in; *p; p++) {
    if (*p == ':') {
      continue;
    }
    if (!isxdigit((unsigned char)*p) || n == 64) {
      return -1;
    }
    out[n++] = (char)tolower((unsigned char)*p);
  }
  out[n] = '\0';
  return n == 64 ? 0 : -1;
}

static int bad(char *err, size_t err_cap, const char *what) {
  snprintf(err, err_cap, "remote: %s", what);
  return -1;
}

int ctui_wm_remote_conf(const CTUI_JSON *o, CTUI_WM_REMOTE_CONF *c, char *err,
                        size_t err_cap) {
  memset(c, 0, sizeof *c);
  c->port = 8443;
  c->head_ms = 30000;
  c->idle_ms = 120000;
  if (!o || o->type != CTUI_JSON_OBJECT) {
    return bad(err, err_cap, "not an object");
  }
  for (int i = 0; i < o->count; i++) {
    size_t k = 0;
    while (k < sizeof KEYS / sizeof *KEYS && strcmp(KEYS[k], o->keys[i])) {
      k++;
    }
    if (k == sizeof KEYS / sizeof *KEYS) {
      snprintf(err, err_cap, "remote: unknown key \"%s\"", o->keys[i]);
      return -1;
    }
  }

  /* where: an address or several; never a default (it faces the LAN) */
  const CTUI_JSON *l = ctui_json_get(o, "listen");
  CTUI_JSON one_l = {
      .type = CTUI_JSON_ARRAY, .items = (CTUI_JSON *)l, .count = 1};
  if (l && l->type == CTUI_JSON_STRING) {
    l = &one_l;
  }
  if (!l || l->type != CTUI_JSON_ARRAY || l->count == 0) {
    return bad(err, err_cap,
               "\"listen\": the address(es) to listen on (\"192.168.1.5\")");
  }
  if (l->count > CTUI_WM_REMOTE_LISTEN) {
    return bad(err, err_cap, "\"listen\": at most 4 addresses");
  }
  for (int i = 0; i < l->count; i++) {
    const char *a = ctui_json_str(&l->items[i], "");
    if (!*a || strlen(a) >= sizeof c->listen[0]) {
      return bad(err, err_cap, "\"listen\": an address as a string");
    }
    snprintf(c->listen[c->n_listen++], sizeof c->listen[0], "%s", a);
  }
  c->port = ctui_json_int(ctui_json_get(o, "port"), c->port);
  if (c->port < 1 || c->port > 65535) {
    return bad(err, err_cap, "\"port\": 1 to 65535");
  }

  const char *root = ctui_json_str(ctui_json_get(o, "root"), "");
  if (!*root) {
    return bad(err, err_cap, "\"root\": the web root (remote/public)");
  }
  char path[PATH_MAX];
  if (expand(root, path, sizeof path) != 0 || !realpath(path, c->root)) {
    snprintf(err, err_cap, "remote: \"root\" %s: not found", root);
    return -1;
  }

  char dir[PATH_MAX];
  const char *certs = ctui_json_str(ctui_json_get(o, "certs"), NULL);
  if (certs) {
    if (expand(certs, dir, sizeof dir) != 0) {
      return bad(err, err_cap, "\"certs\": too long");
    }
  } else {
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    int n = xdg && *xdg ? snprintf(dir, sizeof dir, "%s/ctui-wm/remote", xdg)
                        : snprintf(dir, sizeof dir, "%s/.config/ctui-wm/remote",
                                   home ? home : "");
    if (n < 0 || (size_t)n >= sizeof dir) {
      return bad(err, err_cap, "the certificates' directory: too long");
    }
  }
  if (snprintf(c->cert, sizeof c->cert, "%s/server.crt", dir) >=
          (int)sizeof c->cert ||
      snprintf(c->key, sizeof c->key, "%s/server.key", dir) >=
          (int)sizeof c->key ||
      snprintf(c->ca, sizeof c->ca, "%s/ca.crt", dir) >= (int)sizeof c->ca) {
    return bad(err, err_cap, "\"certs\": too long");
  }

  /* the devices let in: name -> fingerprint (tools/certs client prints
   * it); none is allowed (nobody gets in) but said by check */
  const CTUI_JSON *d = ctui_json_get(o, "devices");
  if (d && d->type != CTUI_JSON_OBJECT) {
    return bad(err, err_cap, "\"devices\": {\"NAME\": \"FINGERPRINT\", ...}");
  }
  for (int i = 0; d && i < d->count; i++) {
    if (c->n_devices == CTUI_WM_REMOTE_DEVICES) {
      return bad(err, err_cap, "\"devices\": at most 32");
    }
    CTUI_WM_REMOTE_DEVICE *dv = &c->devices[c->n_devices];
    if (!*d->keys[i] || strlen(d->keys[i]) >= sizeof dv->name ||
        fpr_norm(ctui_json_str(&d->items[i], ""), dv->fpr) != 0) {
      snprintf(err, err_cap,
               "remote: \"devices\" \"%s\": a SHA-256 fingerprint (64 hex "
               "digits)",
               d->keys[i]);
      return -1;
    }
    snprintf(dv->name, sizeof dv->name, "%s", d->keys[i]);
    c->n_devices++;
  }

  /* the CGI: a program, or its argv */
  const CTUI_JSON *g = ctui_json_get(o, "cgi");
  CTUI_JSON one_g = {
      .type = CTUI_JSON_ARRAY, .items = (CTUI_JSON *)g, .count = 1};
  if (g && g->type == CTUI_JSON_STRING) {
    g = &one_g;
  }
  if (g && (g->type != CTUI_JSON_ARRAY || g->count == 0 ||
            g->count > CTUI_WM_REMOTE_ARGV)) {
    return bad(err, err_cap, "\"cgi\": a program, or its argv (16 at most)");
  }
  size_t used = 0;
  for (int i = 0; i < (g ? g->count : 1); i++) {
    const char *a = g ? ctui_json_str(&g->items[i], NULL) : "php-cgi";
    char one[PATH_MAX];
    if (!a || expand(a, one, sizeof one) != 0 ||
        used + strlen(one) + 1 > sizeof c->cgi_store) {
      return bad(err, err_cap, "\"cgi\": strings, 1 KB in all");
    }
    c->cgi[i] = memcpy(c->cgi_store + used, one, strlen(one) + 1);
    used += strlen(one) + 1;
  }

  c->head_ms = ctui_json_int(ctui_json_get(o, "head_ms"), c->head_ms);
  c->idle_ms = ctui_json_int(ctui_json_get(o, "idle_ms"), c->idle_ms);
  if (c->head_ms < 100 || c->idle_ms < 100) {
    return bad(err, err_cap, "\"head_ms\" / \"idle_ms\": 100 at least");
  }
  return 0;
}

const CTUI_WM_REMOTE_DEVICE *ctui_wm_remote_device(const CTUI_WM_REMOTE_CONF *c,
                                                   const char *fpr) {
  char want[65];
  if (!fpr || fpr_norm(fpr, want) != 0) {
    return NULL;
  }
  for (int i = 0; i < c->n_devices; i++) {
    if (strcmp(c->devices[i].fpr, want) == 0) {
      return &c->devices[i];
    }
  }
  return NULL;
}
