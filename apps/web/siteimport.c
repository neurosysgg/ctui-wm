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

/* an LZ4 block (no frame) bytes[0..text_len) into out[0..cap): its length, or
 * -1 */
static long lz4_block(const unsigned char *bytes, size_t text_len,
                      unsigned char *out, size_t cap) {
  size_t i = 0;
  size_t offset = 0;

  while (i < text_len) {
    unsigned tok = bytes[i++];
    size_t lit = tok >> 4;

    if (lit == 15) {
      unsigned char byte;
      do {
        if (i >= text_len) {
          return -1;
        }

        byte = bytes[i++];
        lit += byte;
      } while (byte == 255);
    }

    if (lit > text_len - i || lit > cap - offset) {
      return -1;
    }

    memcpy(out + offset, bytes + i, lit);
    i += lit;
    offset += lit;

    if (i == text_len) {
      break; /* the last sequence has literals only */
    }

    if (text_len - i < 2) {
      return -1;
    }

    size_t off = bytes[i] | (size_t)bytes[i + 1] << 8;
    i += 2;
    size_t len = tok & 15;

    if (len == 15) {
      unsigned char byte;
      do {
        if (i >= text_len) {
          return -1;
        }

        byte = bytes[i++];
        len += byte;
      } while (byte == 255);
    }

    len += 4;
    if (off == 0 || off > offset || len > cap - offset) {
      return -1;
    }

    for (size_t k = 0; k < len; k++, offset++) {
      /* may overlap: byte by byte */
      out[offset] = out[offset - off];
    }
  }

  return (long)offset;
}

int ctui_wm_mozlz4(const char *text, size_t text_len, char **out, size_t *len) {
  if (text_len < 12 || memcmp(text, "mozLz40", 8) != 0) {
    return -1;
  }

  const unsigned char *bytes = (const unsigned char *)text;
  uint32_t size = bytes[8] | (uint32_t)bytes[9] << 8 |
                  (uint32_t)bytes[10] << 16 | (uint32_t)bytes[11] << 24;

  if (size > (64u << 20)) {
    return -1;
  }

  unsigned char *buf = malloc((size_t)size + 1);
  if (!buf) {
    return -1;
  }

  long got = lz4_block(bytes + 12, text_len - 12, buf, size);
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

void ctui_wm_siteimport_entry(CTUI_BUF *buf, const CTUI_WM_SITE *site) {
  ctui_buf_add(buf, "{\"name\": ", 9);
  ctui_json_quote(buf, site->name);
  ctui_buf_add(buf, ", \"url\": ", 9);
  ctui_json_quote(buf, site->url);
  const char *names[] = {"home", "charset", "suggest", "feed"};
  const char *vals[] = {site->home, site->charset, site->suggest, site->feed};

  for (int i = 0; i < 4; i++) {
    if (vals[i] && *vals[i]) {
      ctui_buf_printf(buf, ", \"%s\": ", names[i]);
      ctui_json_quote(buf, vals[i]);
    }
  }

  if (site->naliases) {
    ctui_buf_add(buf, ", \"aliases\": [", 14);
    for (int i = 0; i < site->naliases; i++) {
      if (i) {
        ctui_buf_add(buf, ", ", 2);
      }

      ctui_json_quote(buf, site->aliases[i]);
    }

    ctui_buf_add(buf, "]", 1);
  }

  ctui_buf_add(buf, "}", 1);
}

/* `site` merged into out as the user's; 1 if it was taken */
static int take(CTUI_WM_SITES *out, const CTUI_WM_SITE *site) {
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{\"sites\": {", 11);
  ctui_json_quote(&buf, site->key);
  ctui_buf_add(&buf, ": ", 2);
  ctui_wm_siteimport_entry(&buf, site);
  ctui_buf_add(&buf, "}}", 2);
  char err[256];
  int before = out->n;
  int ok = ctui_wm_sites_merge(out, buf.s, 1, err, sizeof err) == 0 && !err[0];

  free(buf.s);
  return ok && (out->n > before ||
                ctui_wm_sites_find(out, site->key, strlen(site->key)));
}

void ctui_wm_siteimport_key(const char *name, const char *url, char *out,
                            size_t cap) {
  size_t slot = 0;
  for (const char *cur = name ? name : "";
       *cur && *cur != ' ' && slot + 1 < cap; cur++) {
    if (isalnum((unsigned char)*cur)) {
      out[slot++] = (char)tolower((unsigned char)*cur);
    }
  }

  if (cap) {
    out[slot] = '\0';
  }

  if (slot) {
    return;
  }

  const char *h = strstr(url, "://");
  h = h ? h + 3 : url;

  if (!strncasecmp(h, "www.", 4)) {
    h += 4;
  }

  size_t len = strcspn(h, ".:/?#");
  snprintf(out, cap, "%.*s", (int)len, h);

  for (char *at = out; *at; at++) {
    *at = (char)tolower((unsigned char)*at);
  }
}

/* --- Firefox / Zen --- */

/* a key from an alias ("@gh" -> "gh") or a name's first word */
static void key_of(const char *alias, const char *name, char *out, size_t cap) {
  const char *text = alias && *alias ? alias : name;
  while (*text == '@' || *text == '!') {
    text++;
  }

  size_t len = strcspn(text, " \t");
  snprintf(out, cap, "%.*s", (int)len, text);

  for (char *cur = out; *cur; cur++) {
    *cur = (char)tolower((unsigned char)*cur);
  }
}

/* an engine's _urls entry as a template: base template plus its params */
static int ff_url(const CTUI_JSON *url_json, char *out, size_t cap) {
  const char *method = ctui_json_str(ctui_json_get(url_json, "method"), "GET");
  const char *text = ctui_json_str(ctui_json_get(url_json, "template"), "");

  if (strcasecmp(method, "GET") || !*text) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, text, strlen(text));
  int has_query = strchr(text, '?') != NULL;
  const CTUI_JSON *places = ctui_json_get(url_json, "params");

  for (int i = 0;
       places && places->type == CTUI_JSON_ARRAY && i < places->count; i++) {
    const char *name =
        ctui_json_str(ctui_json_get(&places->items[i], "name"), "");
    const char *value =
        ctui_json_str(ctui_json_get(&places->items[i], "value"), "");

    if (*name) {
      ctui_buf_printf(&buf, "%s%s=%s", has_query++ ? "&" : "?", name, value);
    }
  }

  int rc = ctui_wm_opensearch_template(buf.s, out, cap);
  free(buf.s);
  return rc;
}

int ctui_wm_siteimport_firefox(const char *json, CTUI_WM_SITES *out,
                               int *skipped, char *err, size_t err_cap) {
  *skipped = 0;
  char perr[128];
  CTUI_JSON *doc = ctui_json_parse(json, perr, sizeof perr);
  const CTUI_JSON *engines = ctui_json_get(doc, "engines");

  if (!engines || engines->type != CTUI_JSON_ARRAY) {
    snprintf(err, err_cap, "%s",
             doc ? "no \"engines\": not search.json" : perr);
    ctui_json_free(doc);
    return -1;
  }

  int taken = 0;
  for (int i = 0; i < engines->count; i++) {
    const CTUI_JSON *item = &engines->items[i];
    const CTUI_JSON *urls = ctui_json_get(item, "_urls");

    if (!urls || urls->type != CTUI_JSON_ARRAY) {
      continue; /* built in: the browser has its URL, not the file */
    }

    char url[2048] = "";
    char suggest[2048] = "";

    for (int k = 0; k < urls->count; k++) {
      const CTUI_JSON *url_json = &urls->items[k];
      const char *type = ctui_json_str(ctui_json_get(url_json, "type"), "");
      char text[2048];

      if (ff_url(url_json, text, sizeof text) != 0) {
        continue;
      }

      if (!strncmp(type, "application/x-suggestions+json", 30)) {
        snprintf(suggest, sizeof suggest, "%s", text);
      }

      else if ((!*type || !strncmp(type, "text/html", 9)) && !url[0]) {
        snprintf(url, sizeof url, "%s", text);
      }
    }

    if (!url[0]) {
      ++*skipped;
      continue;
    }

    const char *name = ctui_json_str(ctui_json_get(item, "_name"), "");
    const CTUI_JSON *allowed = ctui_json_get(item, "_definedAliases");
    const char *alias =
        allowed && allowed->type == CTUI_JSON_ARRAY && allowed->count
            ? ctui_json_str(&allowed->items[0], "")
            : ctui_json_str(
                  ctui_json_get(ctui_json_get(item, "_metaData"), "alias"), "");
    char key[64];
    key_of(alias, name, key, sizeof key);
    char *aliases[16];
    int arg_count = 0;
    char buf[16][64];

    for (int k = 1; allowed && allowed->type == CTUI_JSON_ARRAY &&
                    k < allowed->count && arg_count < 16;
         k++) {
      key_of(ctui_json_str(&allowed->items[k], ""), "", buf[arg_count],
             sizeof buf[arg_count]);
      if (buf[arg_count][0]) {
        aliases[arg_count] = buf[arg_count];
        arg_count++;
      }
    }

    CTUI_WM_SITE site = {.key = key,
                         .name = (char *)(*name ? name : key),
                         .url = url,
                         .suggest = suggest[0] ? suggest : NULL,
                         .aliases = aliases,
                         .naliases = arg_count};
    if (key[0] && take(out, &site)) {
      taken++;
    }

    else {
      ++*skipped;
    }
  }

  ctui_json_free(doc);
  return taken;
}

/* --- DuckDuckGo's bangs --- */

int ctui_wm_siteimport_bangs(const char *json, const char *const *keys,
                             CTUI_WM_SITES *out, char *err, size_t err_cap) {
  char perr[128];
  CTUI_JSON *doc = ctui_json_parse(json, perr, sizeof perr);

  if (!doc || doc->type != CTUI_JSON_ARRAY) {
    snprintf(err, err_cap, "%s", doc ? "not a list of bangs" : perr);
    ctui_json_free(doc);
    return -1;
  }

  int found = 0;
  for (int i = 0; i < doc->count; i++) {
    const CTUI_JSON *item = &doc->items[i];
    const char *str = ctui_json_str(ctui_json_get(item, "t"), "");
    int want = 0;

    for (int k = 0; keys[k] && !want; k++) {
      want = !strcasecmp(keys[k], str);
    }

    if (!want) {
      continue;
    }

    const char *value = ctui_json_str(ctui_json_get(item, "u"), "");
    const char *domain = ctui_json_str(ctui_json_get(item, "d"), "");
    char url[2048];
    char home[512];
    char key[64];

    if (strncmp(value, "https://", 8) && strncmp(value, "http://", 7)) {
      continue;
    }

    if (ctui_wm_opensearch_template(value, url, sizeof url) != 0) {
      continue;
    }

    snprintf(home, sizeof home, "https://%s/", domain);
    key_of(str, "", key, sizeof key);
    const char *text = ctui_json_str(ctui_json_get(item, "s"), "");
    CTUI_WM_SITE site = {.key = key,
                         .name = (char *)(*text ? text : key),
                         .url = url,
                         .home = *domain ? home : NULL};

    found += take(out, &site);
  }

  ctui_json_free(doc);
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
  CTUI_BUF buf = {0};
  ctui_wm_siteimport_entry(&buf, site);
  char perr[128];
  CTUI_JSON *value = ctui_json_parse(buf.s, perr, sizeof perr);

  free(buf.s);
  if (!value) {
    snprintf(err, err_cap, "%s", perr);
    return NULL;
  }

  const char *path[] = {"sites", site->key, NULL};
  char *out =
      ctui_wm_jsonedit_set(text ? text : NEW_FILE, path, value, err, err_cap);

  ctui_json_free(value);
  return out;
}

char *ctui_wm_siteimport_remove(const char *text, const char *key, int shipped,
                                char *err, size_t err_cap) {
  const char *path[] = {"sites", key, NULL};
  if (shipped) {
    CTUI_JSON null = {.type = CTUI_JSON_NULL};
    return ctui_wm_jsonedit_set(text ? text : NEW_FILE, path, &null, err,
                                err_cap);
  }

  return ctui_wm_jsonedit_remove(text ? text : NEW_FILE, path, err, err_cap);
}
