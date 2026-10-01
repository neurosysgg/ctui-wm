/* strdup/strncasecmp/readlink are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "base/sites.h"

#include "base/charset.h"
#include "base/json.h"
#include "base/jsonedit.h"

#include "ctui.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static void site_free(CTUI_WM_SITE *e) {
  free(e->key);
  for (int i = 0; i < e->naliases; i++) {
    free(e->aliases[i]);
  }
  free(e->aliases);
  free(e->name);
  free(e->url);
  free(e->home);
  free(e->charset);
  free(e->suggest);
  free(e->feed);
  if (e->results) {
    CTUI_WM_SITE_RESULTS *r = e->results;
    free(r->url);
    free(r->list);
    free(r->title);
    free(r->text);
    for (int i = 0; i < r->nlink; i++) {
      free(r->link[i]);
    }
    for (int i = 0; i < r->nextra; i++) {
      free(r->extra[i]);
    }
    free(r->link);
    free(r->extra);
    free(r);
  }
  free(e->wiki_api);
  free(e->wiki_page);
}

void ctui_wm_sites_free(CTUI_WM_SITES *s) {
  for (int i = 0; i < s->n; i++) {
    site_free(&s->sites[i]);
  }
  free(s->sites);
  free(s->def);
  *s = (CTUI_WM_SITES){0};
}

static char *lower_dup(const char *k) {
  char *d = strdup(k);
  for (char *p = d; *p; p++) {
    *p = (char)tolower((unsigned char)*p);
  }
  return d;
}

/* an optional string member, NULL when missing or empty */
static char *opt(const CTUI_WM_JSON *v, const char *name) {
  const char *s = ctui_wm_json_str(ctui_wm_json_get(v, name), "");
  return *s ? strdup(s) : NULL;
}

/* a usable key: no blanks, not empty, nothing the launcher reads itself */
static int key_ok(const char *k) {
  if (!*k || *k == '!' || *k == '?') {
    return 0;
  }
  for (; *k; k++) {
    if ((unsigned char)*k <= ' ' || *k == 0x7f) {
      return 0;
    }
  }
  return 1;
}

/* a string, or an array of them, into a list (empty ones dropped) */
static char **str_list(const CTUI_WM_JSON *v, int *n) {
  *n = 0;
  if (!v || (v->type != CTUI_WM_JSON_STRING && v->type != CTUI_WM_JSON_ARRAY)) {
    return NULL;
  }
  int many = v->type == CTUI_WM_JSON_ARRAY;
  int cap = many ? v->count : 1;
  char **l = cap ? calloc((size_t)cap, sizeof *l) : NULL;
  for (int i = 0; l && i < cap; i++) {
    const char *s = ctui_wm_json_str(many ? &v->items[i] : v, "");
    if (*s) {
      l[(*n)++] = strdup(s);
    }
  }
  return l;
}

/* "results": {...}, NULL if missing or without a url */
static CTUI_WM_SITE_RESULTS *results_of(const CTUI_WM_JSON *v) {
  const CTUI_WM_JSON *o = ctui_wm_json_get(v, "results");
  if (!o || o->type != CTUI_WM_JSON_OBJECT ||
      !*ctui_wm_json_str(ctui_wm_json_get(o, "url"), "")) {
    return NULL;
  }
  CTUI_WM_SITE_RESULTS *r = calloc(1, sizeof *r);
  if (!r) {
    return NULL;
  }
  r->url = opt(o, "url");
  r->list = opt(o, "list");
  r->title = opt(o, "title");
  r->text = opt(o, "text");
  r->link = str_list(ctui_wm_json_get(o, "link"), &r->nlink);
  r->extra = str_list(ctui_wm_json_get(o, "extra"), &r->nextra);
  r->html = ctui_wm_json_bool(ctui_wm_json_get(o, "html"), 0);
  return r;
}

static int find_key(const CTUI_WM_SITES *s, const char *key) {
  for (int i = 0; i < s->n; i++) {
    if (!strcasecmp(s->sites[i].key, key)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_sites_merge(CTUI_WM_SITES *s, const char *json, int user, char *err,
                        size_t err_cap) {
  err[0] = '\0';
  char perr[128];
  CTUI_WM_JSON *doc = ctui_wm_json_parse(json, perr, sizeof perr);
  if (!doc || doc->type != CTUI_WM_JSON_OBJECT) {
    snprintf(err, err_cap, "%s", doc ? "not a JSON object" : perr);
    ctui_wm_json_free(doc);
    return -1;
  }
  const CTUI_WM_JSON *sites = ctui_wm_json_get(doc, "sites");
  if (sites && sites->type != CTUI_WM_JSON_OBJECT) {
    snprintf(err, err_cap, "\"sites\" is not an object");
    ctui_wm_json_free(doc);
    return -1;
  }
  const char *def = ctui_wm_json_str(ctui_wm_json_get(doc, "default"), "");
  if (*def) {
    free(s->def);
    s->def = lower_dup(def);
  }
  for (int i = 0; sites && i < sites->count; i++) {
    const char *key = sites->keys[i];
    const CTUI_WM_JSON *v = &sites->items[i];
    int at = find_key(s, key);
    if (v->type == CTUI_WM_JSON_NULL) {
      if (at >= 0) {
        site_free(&s->sites[at]);
        memmove(s->sites + at, s->sites + at + 1,
                (size_t)(s->n - at - 1) * sizeof *s->sites);
        s->n--;
      }
      continue;
    }
    const char *url = ctui_wm_json_str(ctui_wm_json_get(v, "url"), "");
    if (!key_ok(key) || v->type != CTUI_WM_JSON_OBJECT || !*url) {
      snprintf(err, err_cap, "\"%s\" skipped: %s", key,
               !key_ok(key) ? "not a usable key" : "no \"url\"");
      continue;
    }
    CTUI_WM_SITE e = {.key = lower_dup(key), .user = user};
    e.name = opt(v, "name");
    if (!e.name) {
      e.name = strdup(key);
    }
    e.url = strdup(url);
    e.home = opt(v, "home");
    e.charset = opt(v, "charset");
    e.suggest = opt(v, "suggest");
    e.feed = opt(v, "feed");
    e.results = results_of(v);
    const CTUI_WM_JSON *wk = ctui_wm_json_get(v, "wiki");
    char *api = opt(wk, "api"), *page = opt(wk, "page");
    if (api && page && strstr(page, "{t}")) {
      e.wiki_api = api;
      e.wiki_page = page;
    } else {
      free(api);
      free(page);
    }
    const CTUI_WM_JSON *al = ctui_wm_json_get(v, "aliases");
    if (al && al->type == CTUI_WM_JSON_ARRAY && al->count) {
      e.aliases = calloc((size_t)al->count, sizeof *e.aliases);
      for (int k = 0; k < al->count; k++) {
        const char *a = ctui_wm_json_str(&al->items[k], "");
        if (key_ok(a)) {
          e.aliases[e.naliases++] = lower_dup(a);
        }
      }
    }
    if (at >= 0) {
      site_free(&s->sites[at]);
      s->sites[at] = e;
      continue;
    }
    if (s->n == s->cap) {
      s->cap = s->cap ? s->cap * 2 : 64;
      s->sites = realloc(s->sites, (size_t)s->cap * sizeof *s->sites);
    }
    s->sites[s->n++] = e;
  }
  ctui_wm_json_free(doc);
  return 0;
}

const char *ctui_wm_sites_user_path(void) {
  static char path[4096];
  const char *xdg = getenv("XDG_CONFIG_HOME");
  if (xdg && *xdg) {
    snprintf(path, sizeof path, "%s/ctui-wm/sites.json", xdg);
  } else {
    const char *home = getenv("HOME");
    snprintf(path, sizeof path, "%s/.config/ctui-wm/sites.json",
             home ? home : ".");
  }
  return path;
}

int ctui_wm_sites_shipped_path(char *out, size_t cap) {
  const char *env = getenv("CTUI_WM_SITES_SHIPPED");
  if (env && *env) {
    snprintf(out, cap, "%s", env);
    return access(out, R_OK) == 0;
  }
  char exe[PATH_MAX];
  ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
  if (n <= 0) {
    return 0;
  }
  exe[n] = '\0';
  char *slash = strrchr(exe, '/');
  if (!slash) {
    return 0;
  }
  *slash = '\0';
  static const char *const rel[] = {"data/sites.json",
                                    "../share/ctui-wm/sites.json"};
  for (size_t i = 0; i < sizeof rel / sizeof *rel; i++) {
    snprintf(out, cap, "%s/%s", exe, rel[i]);
    if (access(out, R_OK) == 0) {
      return 1;
    }
  }
  return 0;
}

static void load_file(CTUI_WM_SITES *s, const char *path, int user) {
  char err[256];
  struct stat st;
  char *text = stat(path, &st) == 0
                   ? ctui_wm_jsonedit_load(path, err, sizeof err)
                   : NULL;
  if (!text) {
    return;
  }
  int rc = ctui_wm_sites_merge(s, text, user, err, sizeof err);
  if (rc != 0 || err[0]) {
    ctui_logf(E_WRN, "[CTUI_WM:SITES] - %s: %s%s\n", path, err,
              rc ? " (not read)" : "");
  }
  free(text);
}

void ctui_wm_sites_load(CTUI_WM_SITES *s) {
  char shipped[PATH_MAX + 64];
  if (ctui_wm_sites_shipped_path(shipped, sizeof shipped)) {
    load_file(s, shipped, 0);
  }
  load_file(s, ctui_wm_sites_user_path(), 1);
}

/* the user's entries first: an alias of theirs wins over a shipped key */
const CTUI_WM_SITE *ctui_wm_sites_find(const CTUI_WM_SITES *s, const char *key,
                                       size_t len) {
  for (int pass = 1; pass >= 0; pass--) {
    for (int i = 0; i < s->n; i++) {
      const CTUI_WM_SITE *e = &s->sites[i];
      if (e->user != pass) {
        continue;
      }
      if (strlen(e->key) == len && !strncasecmp(e->key, key, len)) {
        return e;
      }
      for (int k = 0; k < e->naliases; k++) {
        if (strlen(e->aliases[k]) == len &&
            !strncasecmp(e->aliases[k], key, len)) {
          return e;
        }
      }
    }
  }
  return NULL;
}

const CTUI_WM_SITE *ctui_wm_sites_default(const CTUI_WM_SITES *s) {
  return s->def ? ctui_wm_sites_find(s, s->def, strlen(s->def)) : NULL;
}

int ctui_wm_sites_fill(const char *tmpl, const char *charset, const char *query,
                       char *out, size_t cap) {
  CTUI_WM_BUF q = {0};
  ctui_wm_charset_from_utf8(charset, query, strlen(query), &q);
  size_t k = 0;
  int fits = 1;
  for (const char *p = tmpl; *p && fits; p++) {
    if (strncmp(p, "{q}", 3) != 0) {
      fits = k + 1 < cap;
      if (fits) {
        out[k++] = *p;
      }
      continue;
    }
    for (size_t i = 0; i < q.len && fits; i++) {
      unsigned char c = (unsigned char)q.s[i];
      fits = k + 3 < cap;
      if (!fits) {
      } else if (isalnum(c) || strchr("-._~", c)) {
        out[k++] = (char)c;
      } else {
        k += (size_t)snprintf(out + k, cap - k, "%%%02X", c);
      }
    }
    p += 2;
  }
  free(q.s);
  if (cap) {
    out[fits ? k : 0] = '\0';
  }
  return fits ? 0 : -1;
}

int ctui_wm_sites_url(const CTUI_WM_SITE *site, const char *query, char *out,
                      size_t cap) {
  while (*query == ' ' || *query == '\t') {
    query++;
  }
  size_t qn = strlen(query);
  while (qn > 0 && (query[qn - 1] == ' ' || query[qn - 1] == '\t')) {
    qn--;
  }
  if (qn) {
    char *q = strndup(query, qn);
    int rc = ctui_wm_sites_fill(site->url, site->charset, q, out, cap);
    free(q);
    return rc;
  }
  if (site->home) {
    return snprintf(out, cap, "%s", site->home) < (int)cap ? 0 : -1;
  }
  /* scheme://host/ of the template */
  const char *host = strstr(site->url, "://");
  size_t n = host ? (size_t)(host + 3 - site->url) : 0;
  n += host ? strcspn(host + 3, "/?#") : 0;
  if (!host || n + 2 > cap) {
    return -1;
  }
  snprintf(out, cap, "%.*s/", (int)n, site->url);
  return 0;
}
