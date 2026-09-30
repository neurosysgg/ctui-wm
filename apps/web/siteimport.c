/* strdup/strncasecmp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "siteimport.h"

#include "opensearch.h"

#include "base/jsonedit.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- .mozlz4 --- */

/* an LZ4 block (no frame) s[0..n) into out[0..cap): its length, or -1 */
static long lz4_block(const unsigned char *s, size_t n, unsigned char *out,
                      size_t cap) {
  size_t i = 0, o = 0;
  while (i < n) {
    unsigned tok = s[i++];
    size_t lit = tok >> 4;
    if (lit == 15) {
      unsigned char b;
      do {
        if (i >= n) {
          return -1;
        }
        b = s[i++];
        lit += b;
      } while (b == 255);
    }
    if (lit > n - i || lit > cap - o) {
      return -1;
    }
    memcpy(out + o, s + i, lit);
    i += lit;
    o += lit;
    if (i == n) {
      break; /* the last sequence has literals only */
    }
    if (n - i < 2) {
      return -1;
    }
    size_t off = s[i] | (size_t)s[i + 1] << 8;
    i += 2;
    size_t len = tok & 15;
    if (len == 15) {
      unsigned char b;
      do {
        if (i >= n) {
          return -1;
        }
        b = s[i++];
        len += b;
      } while (b == 255);
    }
    len += 4;
    if (off == 0 || off > o || len > cap - o) {
      return -1;
    }
    for (size_t k = 0; k < len; k++, o++) { /* may overlap: byte by byte */
      out[o] = out[o - off];
    }
  }
  return (long)o;
}

int ctui_wm_mozlz4(const char *s, size_t n, char **out, size_t *len) {
  if (n < 12 || memcmp(s, "mozLz40", 8) != 0) {
    return -1;
  }
  const unsigned char *u = (const unsigned char *)s;
  uint32_t size = u[8] | (uint32_t)u[9] << 8 | (uint32_t)u[10] << 16 |
                  (uint32_t)u[11] << 24;
  if (size > (64u << 20)) {
    return -1;
  }
  unsigned char *buf = malloc((size_t)size + 1);
  if (!buf) {
    return -1;
  }
  long got = lz4_block(u + 12, n - 12, buf, size);
  if (got != (long)size) {
    free(buf);
    return -1;
  }
  buf[size] = '\0';
  *out = (char *)buf;
  *len = size;
  return 0;
}

/* --- building entries --- */

void ctui_wm_siteimport_entry(CTUI_WM_BUF *b, const CTUI_WM_SITE *e) {
  ctui_wm_buf_add(b, "{\"name\": ", 9);
  ctui_wm_json_quote(b, e->name);
  ctui_wm_buf_add(b, ", \"url\": ", 9);
  ctui_wm_json_quote(b, e->url);
  const char *names[] = {"home", "charset", "suggest", "feed"};
  const char *vals[] = {e->home, e->charset, e->suggest, e->feed};
  for (int i = 0; i < 4; i++) {
    if (vals[i] && *vals[i]) {
      ctui_wm_buf_printf(b, ", \"%s\": ", names[i]);
      ctui_wm_json_quote(b, vals[i]);
    }
  }
  if (e->naliases) {
    ctui_wm_buf_add(b, ", \"aliases\": [", 14);
    for (int i = 0; i < e->naliases; i++) {
      if (i) {
        ctui_wm_buf_add(b, ", ", 2);
      }
      ctui_wm_json_quote(b, e->aliases[i]);
    }
    ctui_wm_buf_add(b, "]", 1);
  }
  ctui_wm_buf_add(b, "}", 1);
}

/* e merged into out as the user's; 1 if it was taken */
static int take(CTUI_WM_SITES *out, const CTUI_WM_SITE *e) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "{\"sites\": {", 11);
  ctui_wm_json_quote(&b, e->key);
  ctui_wm_buf_add(&b, ": ", 2);
  ctui_wm_siteimport_entry(&b, e);
  ctui_wm_buf_add(&b, "}}", 2);
  char err[256];
  int before = out->n;
  int ok = ctui_wm_sites_merge(out, b.s, 1, err, sizeof err) == 0 && !err[0];
  free(b.s);
  return ok && (out->n > before || ctui_wm_sites_find(out, e->key,
                                                      strlen(e->key)));
}

void ctui_wm_siteimport_key(const char *name, const char *url, char *out,
                            size_t cap) {
  size_t k = 0;
  for (const char *p = name ? name : ""; *p && *p != ' ' && k + 1 < cap; p++) {
    if (isalnum((unsigned char)*p)) {
      out[k++] = (char)tolower((unsigned char)*p);
    }
  }
  if (cap) {
    out[k] = '\0';
  }
  if (k) {
    return;
  }
  const char *h = strstr(url, "://");
  h = h ? h + 3 : url;
  if (!strncasecmp(h, "www.", 4)) {
    h += 4;
  }
  size_t n = strcspn(h, ".:/?#");
  snprintf(out, cap, "%.*s", (int)n, h);
  for (char *p = out; *p; p++) {
    *p = (char)tolower((unsigned char)*p);
  }
}

/* --- Firefox / Zen --- */

/* a key from an alias ("@gh" -> "gh") or a name's first word */
static void key_of(const char *alias, const char *name, char *out,
                   size_t cap) {
  const char *s = alias && *alias ? alias : name;
  while (*s == '@' || *s == '!') {
    s++;
  }
  size_t n = strcspn(s, " \t");
  snprintf(out, cap, "%.*s", (int)n, s);
  for (char *p = out; *p; p++) {
    *p = (char)tolower((unsigned char)*p);
  }
}

/* an engine's _urls entry as a template: base template plus its params */
static int ff_url(const CTUI_WM_JSON *u, char *out, size_t cap) {
  const char *method = ctui_wm_json_str(ctui_wm_json_get(u, "method"), "GET");
  const char *t = ctui_wm_json_str(ctui_wm_json_get(u, "template"), "");
  if (strcasecmp(method, "GET") || !*t) {
    return -1;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, t, strlen(t));
  int q = strchr(t, '?') != NULL;
  const CTUI_WM_JSON *ps = ctui_wm_json_get(u, "params");
  for (int i = 0; ps && ps->type == CTUI_WM_JSON_ARRAY && i < ps->count; i++) {
    const char *name =
        ctui_wm_json_str(ctui_wm_json_get(&ps->items[i], "name"), "");
    const char *value =
        ctui_wm_json_str(ctui_wm_json_get(&ps->items[i], "value"), "");
    if (*name) {
      ctui_wm_buf_printf(&b, "%s%s=%s", q++ ? "&" : "?", name, value);
    }
  }
  int rc = ctui_wm_opensearch_template(b.s, out, cap);
  free(b.s);
  return rc;
}

int ctui_wm_siteimport_firefox(const char *json, CTUI_WM_SITES *out,
                               int *skipped, char *err, size_t err_cap) {
  *skipped = 0;
  char perr[128];
  CTUI_WM_JSON *doc = ctui_wm_json_parse(json, perr, sizeof perr);
  const CTUI_WM_JSON *engines = ctui_wm_json_get(doc, "engines");
  if (!engines || engines->type != CTUI_WM_JSON_ARRAY) {
    snprintf(err, err_cap, "%s", doc ? "no \"engines\": not search.json" : perr);
    ctui_wm_json_free(doc);
    return -1;
  }
  int taken = 0;
  for (int i = 0; i < engines->count; i++) {
    const CTUI_WM_JSON *e = &engines->items[i];
    const CTUI_WM_JSON *urls = ctui_wm_json_get(e, "_urls");
    if (!urls || urls->type != CTUI_WM_JSON_ARRAY) {
      continue; /* built in: the browser has its URL, not the file */
    }
    char url[2048] = "", suggest[2048] = "";
    for (int k = 0; k < urls->count; k++) {
      const CTUI_WM_JSON *u = &urls->items[k];
      const char *type = ctui_wm_json_str(ctui_wm_json_get(u, "type"), "");
      char t[2048];
      if (ff_url(u, t, sizeof t) != 0) {
        continue;
      }
      if (!strncmp(type, "application/x-suggestions+json", 30)) {
        snprintf(suggest, sizeof suggest, "%s", t);
      } else if ((!*type || !strncmp(type, "text/html", 9)) && !url[0]) {
        snprintf(url, sizeof url, "%s", t);
      }
    }
    if (!url[0]) {
      ++*skipped;
      continue;
    }
    const char *name = ctui_wm_json_str(ctui_wm_json_get(e, "_name"), "");
    const CTUI_WM_JSON *al = ctui_wm_json_get(e, "_definedAliases");
    const char *alias =
        al && al->type == CTUI_WM_JSON_ARRAY && al->count
            ? ctui_wm_json_str(&al->items[0], "")
            : ctui_wm_json_str(
                  ctui_wm_json_get(ctui_wm_json_get(e, "_metaData"), "alias"),
                  "");
    char key[64];
    key_of(alias, name, key, sizeof key);
    char *aliases[16];
    int na = 0;
    char buf[16][64];
    for (int k = 1; al && al->type == CTUI_WM_JSON_ARRAY && k < al->count &&
                    na < 16;
         k++) {
      key_of(ctui_wm_json_str(&al->items[k], ""), "", buf[na], sizeof buf[na]);
      if (buf[na][0]) {
        aliases[na] = buf[na];
        na++;
      }
    }
    CTUI_WM_SITE s = {.key = key,
                      .name = (char *)(*name ? name : key),
                      .url = url,
                      .suggest = suggest[0] ? suggest : NULL,
                      .aliases = aliases,
                      .naliases = na};
    if (key[0] && take(out, &s)) {
      taken++;
    } else {
      ++*skipped;
    }
  }
  ctui_wm_json_free(doc);
  return taken;
}

/* --- DuckDuckGo's bangs --- */

int ctui_wm_siteimport_bangs(const char *json, const char *const *keys,
                             CTUI_WM_SITES *out, char *err, size_t err_cap) {
  char perr[128];
  CTUI_WM_JSON *doc = ctui_wm_json_parse(json, perr, sizeof perr);
  if (!doc || doc->type != CTUI_WM_JSON_ARRAY) {
    snprintf(err, err_cap, "%s", doc ? "not a list of bangs" : perr);
    ctui_wm_json_free(doc);
    return -1;
  }
  int found = 0;
  for (int i = 0; i < doc->count; i++) {
    const CTUI_WM_JSON *b = &doc->items[i];
    const char *t = ctui_wm_json_str(ctui_wm_json_get(b, "t"), "");
    int want = 0;
    for (int k = 0; keys[k] && !want; k++) {
      want = !strcasecmp(keys[k], t);
    }
    if (!want) {
      continue;
    }
    const char *u = ctui_wm_json_str(ctui_wm_json_get(b, "u"), "");
    const char *d = ctui_wm_json_str(ctui_wm_json_get(b, "d"), "");
    char url[2048], home[512], key[64];
    if (strncmp(u, "https://", 8) && strncmp(u, "http://", 7)) {
      continue;
    }
    if (ctui_wm_opensearch_template(u, url, sizeof url) != 0) {
      continue;
    }
    snprintf(home, sizeof home, "https://%s/", d);
    key_of(t, "", key, sizeof key);
    const char *s = ctui_wm_json_str(ctui_wm_json_get(b, "s"), "");
    CTUI_WM_SITE e = {.key = key,
                      .name = (char *)(*s ? s : key),
                      .url = url,
                      .home = *d ? home : NULL};
    found += take(out, &e);
  }
  ctui_wm_json_free(doc);
  return found;
}

/* --- the user's file --- */

static const char NEW_FILE[] =
    "// Your site searches (see the shipped list, `ctui-web sites`): an\n"
    "// entry here replaces the shipped one of its key, \"KEY\": null\n"
    "// removes it, \"default\" is the site `? query` searches.\n"
    "{\n"
    "  \"sites\": {\n"
    "  }\n"
    "}\n";

char *ctui_wm_siteimport_set(const char *text, const CTUI_WM_SITE *site,
                             char *err, size_t err_cap) {
  CTUI_WM_BUF b = {0};
  ctui_wm_siteimport_entry(&b, site);
  char perr[128];
  CTUI_WM_JSON *v = ctui_wm_json_parse(b.s, perr, sizeof perr);
  free(b.s);
  if (!v) {
    snprintf(err, err_cap, "%s", perr);
    return NULL;
  }
  const char *path[] = {"sites", site->key, NULL};
  char *out = ctui_wm_jsonedit_set(text ? text : NEW_FILE, path, v, err,
                                   err_cap);
  ctui_wm_json_free(v);
  return out;
}

char *ctui_wm_siteimport_remove(const char *text, const char *key, int shipped,
                                char *err, size_t err_cap) {
  const char *path[] = {"sites", key, NULL};
  if (shipped) {
    CTUI_WM_JSON null = {.type = CTUI_WM_JSON_NULL};
    return ctui_wm_jsonedit_set(text ? text : NEW_FILE, path, &null, err,
                                err_cap);
  }
  return ctui_wm_jsonedit_remove(text ? text : NEW_FILE, path, err, err_cap);
}
