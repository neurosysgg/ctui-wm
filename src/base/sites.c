/* strdup/strncasecmp/readlink are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "base/sites.h"

#include "base/charset.h"
#include "base/jsonedit.h"
#include "json/json.h"

#include "ctui.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static void site_free(CTUI_WM_SITE *site) {
  free(site->key);
  for (int i = 0; i < site->naliases; i++) {
    free(site->aliases[i]);
  }

  free(site->aliases);
  free(site->name);
  free(site->url);
  free(site->home);
  free(site->charset);
  free(site->suggest);
  free(site->feed);

  if (site->results) {
    CTUI_WM_SITE_RESULTS *site_results = site->results;
    free(site_results->url);
    free(site_results->list);
    free(site_results->title);
    free(site_results->text);

    for (int i = 0; i < site_results->nlink; i++) {
      free(site_results->link[i]);
    }

    for (int i = 0; i < site_results->nextra; i++) {
      free(site_results->extra[i]);
    }

    free(site_results->link);
    free(site_results->extra);
    free(site_results);
  }

  free(site->wiki_api);
  free(site->wiki_page);
}

void ctui_wm_sites_free(CTUI_WM_SITES *sites) {
  for (int i = 0; i < sites->n; i++) {
    site_free(&sites->sites[i]);
  }

  free(sites->sites);
  free(sites->def);
  *sites = (CTUI_WM_SITES){0};
}

static char *lower_dup(const char *key) {
  char *copy = strdup(key);
  for (char *cur = copy; *cur; cur++) {
    *cur = (char)tolower((unsigned char)*cur);
  }

  return copy;
}

/* an optional string member, NULL when missing or empty */
static char *opt(const CTUI_JSON *value, const char *name) {
  const char *text = ctui_json_str(ctui_json_get(value, name), "");
  return *text ? strdup(text) : NULL;
}

/* a usable key: no blanks, not empty, nothing the launcher reads itself */
static int key_ok(const char *key) {
  if (!*key || *key == '!' || *key == '?') {
    return 0;
  }

  for (; *key; key++) {
    if ((unsigned char)*key <= ' ' || *key == 0x7f) {
      return 0;
    }
  }

  return 1;
}

/* a string, or an array of them, into a list (empty ones dropped) */
static char **str_list(const CTUI_JSON *value, int *total) {
  *total = 0;
  if (!value ||
      (value->type != CTUI_JSON_STRING && value->type != CTUI_JSON_ARRAY)) {
    return NULL;
  }

  int many = value->type == CTUI_JSON_ARRAY;
  int cap = many ? value->count : 1;
  char **list = cap ? calloc((size_t)cap, sizeof *list) : NULL;

  for (int i = 0; list && i < cap; i++) {
    const char *text = ctui_json_str(many ? &value->items[i] : value, "");
    if (*text) {
      list[(*total)++] = strdup(text);
    }
  }

  return list;
}

/* "results": {...}, NULL if missing or without a url */
static CTUI_WM_SITE_RESULTS *results_of(const CTUI_JSON *value) {
  const CTUI_JSON *object = ctui_json_get(value, "results");
  if (!object || object->type != CTUI_JSON_OBJECT ||
      !*ctui_json_str(ctui_json_get(object, "url"), "")) {
    return NULL;
  }

  CTUI_WM_SITE_RESULTS *results = calloc(1, sizeof *results);
  if (!results) {
    return NULL;
  }

  results->url = opt(object, "url");
  results->list = opt(object, "list");
  results->title = opt(object, "title");
  results->text = opt(object, "text");
  results->link = str_list(ctui_json_get(object, "link"), &results->nlink);
  results->extra = str_list(ctui_json_get(object, "extra"), &results->nextra);
  results->html = ctui_json_bool(ctui_json_get(object, "html"), 0);

  return results;
}

static int find_key(const CTUI_WM_SITES *sites, const char *key) {
  for (int i = 0; i < sites->n; i++) {
    if (!strcasecmp(sites->sites[i].key, key)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_sites_merge(CTUI_WM_SITES *site_list, const char *json, int user,
                        char *err, size_t err_cap) {
  err[0] = '\0';
  char perr[128];
  CTUI_JSON *doc = ctui_json_parse(json, perr, sizeof perr);

  if (!doc || doc->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "%s", doc ? "not a JSON object" : perr);
    ctui_json_free(doc);
    return -1;
  }

  const CTUI_JSON *sites = ctui_json_get(doc, "sites");
  if (sites && sites->type != CTUI_JSON_OBJECT) {
    snprintf(err, err_cap, "\"sites\" is not an object");
    ctui_json_free(doc);
    return -1;
  }

  const char *def = ctui_json_str(ctui_json_get(doc, "default"), "");
  if (*def) {
    free(site_list->def);
    site_list->def = lower_dup(def);
  }

  for (int i = 0; sites && i < sites->count; i++) {
    const char *key = sites->keys[i];
    const CTUI_JSON *value = &sites->items[i];
    int at = find_key(site_list, key);

    if (value->type == CTUI_JSON_NULL) {
      if (at >= 0) {
        site_free(&site_list->sites[at]);
        memmove(site_list->sites + at, site_list->sites + at + 1,
                (size_t)(site_list->n - at - 1) * sizeof *site_list->sites);
        site_list->n--;
      }

      continue;
    }

    const char *url = ctui_json_str(ctui_json_get(value, "url"), "");
    if (!key_ok(key) || value->type != CTUI_JSON_OBJECT || !*url) {
      snprintf(err, err_cap, "\"%s\" skipped: %s", key,
               !key_ok(key) ? "not a usable key" : "no \"url\"");
      continue;
    }

    CTUI_WM_SITE site = {.key = lower_dup(key), .user = user};
    site.name = opt(value, "name");

    if (!site.name) {
      site.name = strdup(key);
    }

    site.url = strdup(url);
    site.home = opt(value, "home");
    site.charset = opt(value, "charset");
    site.suggest = opt(value, "suggest");
    site.feed = opt(value, "feed");
    site.results = results_of(value);
    const CTUI_JSON *wiki = ctui_json_get(value, "wiki");
    char *api = opt(wiki, "api");
    char *page = opt(wiki, "page");

    if (api && page && strstr(page, "{t}")) {
      site.wiki_api = api;
      site.wiki_page = page;
    }

    else {
      free(api);
      free(page);
    }

    const CTUI_JSON *allowed = ctui_json_get(value, "aliases");
    if (allowed && allowed->type == CTUI_JSON_ARRAY && allowed->count) {
      site.aliases = calloc((size_t)allowed->count, sizeof *site.aliases);
      for (int k = 0; k < allowed->count; k++) {
        const char *text = ctui_json_str(&allowed->items[k], "");
        if (key_ok(text)) {
          site.aliases[site.naliases++] = lower_dup(text);
        }
      }
    }

    if (at >= 0) {
      site_free(&site_list->sites[at]);
      site_list->sites[at] = site;
      continue;
    }

    if (site_list->n == site_list->cap) {
      site_list->cap = site_list->cap ? site_list->cap * 2 : 64;
      site_list->sites = realloc(
          site_list->sites, (size_t)site_list->cap * sizeof *site_list->sites);
    }

    site_list->sites[site_list->n++] = site;
  }

  ctui_json_free(doc);
  return 0;
}

const char *ctui_wm_sites_user_path(void) {
  /* the environment's, the same each call: config.c's paths' way */
  static char path[4096];
  const char *xdg = getenv("XDG_CONFIG_HOME");

  if (xdg && *xdg) {
    snprintf(path, sizeof path, "%s/ctui-wm/sites.json", xdg);
  }

  else {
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

  char exe_path[PATH_MAX];
  ssize_t got = readlink("/proc/self/exe", exe_path, sizeof exe_path - 1);

  if (got <= 0) {
    return 0;
  }

  exe_path[got] = '\0';
  char *slash = strrchr(exe_path, '/');

  if (!slash) {
    return 0;
  }

  *slash = '\0';
  static const char *const rel[] = {"data/sites.json",
                                    "../share/ctui-wm/sites.json"};

  for (size_t i = 0; i < sizeof rel / sizeof *rel; i++) {
    snprintf(out, cap, "%s/%s", exe_path, rel[i]);
    if (access(out, R_OK) == 0) {
      return 1;
    }
  }

  return 0;
}

static void load_file(CTUI_WM_SITES *sites, const char *path, int user) {
  char err[256];
  struct stat file_info;
  char *text = stat(path, &file_info) == 0
                   ? ctui_wm_jsonedit_load(path, err, sizeof err)
                   : NULL;

  if (!text) {
    return;
  }

  int rc = ctui_wm_sites_merge(sites, text, user, err, sizeof err);
  if (rc != 0 || err[0]) {
    ctui_logf(E_WRN, "[CTUI_WM:SITES] - %s: %s%s\n", path, err,
              rc ? " (not read)" : "");
  }

  free(text);
}

void ctui_wm_sites_load(CTUI_WM_SITES *sites) {
  char shipped[PATH_MAX + 64];
  if (ctui_wm_sites_shipped_path(shipped, sizeof shipped)) {
    load_file(sites, shipped, 0);
  }

  load_file(sites, ctui_wm_sites_user_path(), 1);
}

/* the user's entries first: an alias of theirs wins over a shipped key */
const CTUI_WM_SITE *ctui_wm_sites_find(const CTUI_WM_SITES *sites,
                                       const char *key, size_t len) {
  for (int pass = 1; pass >= 0; pass--) {
    for (int i = 0; i < sites->n; i++) {
      const CTUI_WM_SITE *site = &sites->sites[i];
      if (site->user != pass) {
        continue;
      }

      if (strlen(site->key) == len && !strncasecmp(site->key, key, len)) {
        return site;
      }

      for (int k = 0; k < site->naliases; k++) {
        if (strlen(site->aliases[k]) == len &&
            !strncasecmp(site->aliases[k], key, len)) {
          return site;
        }
      }
    }
  }

  return NULL;
}

const CTUI_WM_SITE *ctui_wm_sites_default(const CTUI_WM_SITES *sites) {
  return sites->def ? ctui_wm_sites_find(sites, sites->def, strlen(sites->def))
                    : NULL;
}

int ctui_wm_sites_fill(const char *tmpl, const char *charset, const char *query,
                       char *out, size_t cap) {
  CTUI_BUF buf = {0};
  ctui_wm_charset_from_utf8(charset, query, strlen(query), &buf);
  size_t copied = 0;
  int fits = 1;

  for (const char *cur = tmpl; *cur && fits; cur++) {
    if (strncmp(cur, "{q}", 3) != 0) {
      fits = copied + 1 < cap;
      if (fits) {
        out[copied++] = *cur;
      }

      continue;
    }

    for (size_t i = 0; i < buf.len && fits; i++) {
      unsigned char ch = (unsigned char)buf.s[i];
      fits = copied + 3 < cap;

      if (!fits) {
      }

      else if (isalnum(ch) || strchr("-._~", ch)) {
        out[copied++] = (char)ch;
      }

      else {
        copied += (size_t)snprintf(out + copied, cap - copied, "%%%02X", ch);
      }
    }

    cur += 2;
  }

  free(buf.s);
  if (cap) {
    out[fits ? copied : 0] = '\0';
  }

  return fits ? 0 : -1;
}

int ctui_wm_sites_url(const CTUI_WM_SITE *site, const char *query, char *out,
                      size_t cap) {
  while (*query == ' ' || *query == '\t') {
    query++;
  }

  size_t len = strlen(query);
  while (len > 0 && (query[len - 1] == ' ' || query[len - 1] == '\t')) {
    len--;
  }

  if (len) {
    char *copy = strndup(query, len);
    int rc = ctui_wm_sites_fill(site->url, site->charset, copy, out, cap);

    free(copy);
    return rc;
  }

  if (site->home) {
    return snprintf(out, cap, "%s", site->home) < (int)cap ? 0 : -1;
  }

  /* scheme://host/ of the template */
  const char *host = strstr(site->url, "://");
  size_t size = host ? (size_t)(host + 3 - site->url) : 0;

  size += host ? strcspn(host + 3, "/?#") : 0;
  if (!host || size + 2 > cap) {
    return -1;
  }

  snprintf(out, cap, "%.*s/", (int)size, site->url);
  return 0;
}
