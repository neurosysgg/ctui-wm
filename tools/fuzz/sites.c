/* The site searches (i6a): the registry's files (src/base/sites.c) and
 * every URL filled from them, what ctui-web reads to add sites
 * (apps/web): OpenSearch descriptions, templates in their spellings,
 * .mozlz4, a browser's search.json, DuckDuckGo's bangs; and the lines the
 * launcher takes as searches (src/launcher/launcher.c). First byte: 0 = a
 * description, 1 = a template, 2 = a .mozlz4 (then read as search.json),
 * 3 = a sites.json then a query NUL-separated, 4 = a bang list, 5 = a
 * launcher line against a small registry, 6 = an API's answer made a
 * page (i6b, apps/web/results.c; the next byte picks the page: a JSON
 * API's results, a wiki's search, its article, a feed's results), 7 = a
 * template and a URL NUL-separated, matched. */
#include "fuzz.h"

#include <strings.h>

#include "base/sites.h"
#include "launcher/launcher.h"
#include "web/opensearch.h"
#include "web/results.h"
#include "web/siteimport.h"

static int has_blank(const char *text) {
  for (; *text; text++) {
    if ((unsigned char)*text <= ' ' || *text == 0x7f) {
      return 1;
    }
  }

  return 0;
}

/* a URL filled from tmpl: whatever the query had, a blank or a control
 * byte only where the template itself had one */
static void check_url(const char *url, const char *tmpl) {
  FUZZ_CHECK(has_blank(tmpl) || !has_blank(url), "%s from %s", url, tmpl);
}

static void check_template(const char *text) {
  FUZZ_CHECK(strstr(text, "{q}"), "a template without {q}: %s", text);
  char url[4096];

  if (ctui_wm_sites_fill(text, NULL, "a b\xc3\xa9", url, sizeof url) == 0) {
    FUZZ_CHECK(!strstr(url, "{q}"), "{q} left in %s", url);
  }
}

static void description(const uint8_t *data, size_t size) {
  char *buf = fuzz_str(data, size);
  CTUI_WM_OPENSEARCH opensearch;
  char err[256];

  if (ctui_wm_opensearch_parse(buf, size, &opensearch, err, sizeof err) == 0) {
    FUZZ_CHECK(ctui_wm_opensearch_is(buf, size), "parsed, yet not one");
    check_template(opensearch.url);
    FUZZ_CHECK(opensearch.name[0], "no name");
  }

  else {
    FUZZ_CHECK(err[0], "refused without why");
  }

  free(buf);
}

static void sites(const uint8_t *data, size_t size) {
  char *part[2];
  fuzz_split(data, size, part, 2);
  CTUI_WM_SITES sites = {0};
  char err[256];

  if (ctui_wm_sites_merge(&sites, part[0], size % 2, err, sizeof err) == 0) {
    for (int i = 0; i < sites.n; i++) {
      const CTUI_WM_SITE *site = &sites.sites[i];
      FUZZ_CHECK(site->key[0] && site->url[0] && site->name,
                 "an entry without key/url/name");
      FUZZ_CHECK(ctui_wm_sites_find(&sites, site->key, strlen(site->key)),
                 "%s not found by its key", site->key);
      char url[512];

      if (ctui_wm_sites_url(site, part[1], url, sizeof url) == 0) {
        check_url(url, site->home && !strcmp(url, site->home) ? site->home
                                                              : site->url);
      }

      ctui_wm_sites_fill(site->url, site->charset, part[1], url, sizeof url);
    }
  }

  ctui_wm_sites_free(&sites);
  fuzz_free(part, 2);
}

static void launcher_line(const uint8_t *data, size_t size) {
  CTUI_WM_LAUNCHER launcher;
  ctui_wm_launcher_init(&launcher);

  char err[128];
  ctui_wm_sites_merge(
      &launcher.sites,
      "{\"default\":\"d\",\"sites\":{\"d\":{\"url\":\"https://d/?q={q}\"},"
      "\"gh\":{\"url\":\"https://g/{q}\",\"home\":\"https://g/\","
      "\"aliases\":[\"g\"]},\"x\":{\"url\":\"https://x/{q}\",\"charset\":"
      "\"shift_jis\"}}}",
      0, err, sizeof err);
  char *line = fuzz_str(data, size);
  char url[4096];
  char canon[2200];
  char again[2200];
  const CTUI_WM_SITE *site = NULL;
  int has_site = ctui_wm_launcher_search(&launcher, line, &site, url,
                                         sizeof url, canon, sizeof canon);

  if (has_site) {
    check_url(url, site->url);
    /* what the history keeps searches the same again */
    char url2[4096];

    FUZZ_CHECK(ctui_wm_launcher_search(&launcher, canon, NULL, url2,
                                       sizeof url2, again, sizeof again) == 2 &&
                   !strcmp(url, url2),
               "%s kept as %s searches otherwise", line, canon);
  }

  ctui_wm_launcher_complete(&launcher, line);
  char arg[4096];

  ctui_wm_launcher_accept(&launcher, line, launcher.presel, arg, sizeof arg);
  free(line);
  ctui_wm_launcher_free(&launcher);
}

static const char RESULT_SITES[] =
    "{\"sites\": {\"j\": {\"url\": \"https://j/?q={q}\", \"results\": "
    "{\"url\": \"https://api.j/?q={q}\", \"list\": \"a.0.items\", "
    "\"title\": \"t\", \"link\": [\"u\", \"https://j/{id}/{t}\"], "
    "\"text\": \"d\", \"html\": true, \"extra\": [\"x\", \"★ {n}\"]}},"
    "\"w\": {\"url\": \"https://w/s?q={q}\", \"wiki\": {\"api\": "
    "\"https://w/api.php\", \"page\": \"https://w/wiki/{t}\"}},"
    "\"f\": {\"url\": \"https://f/{q}\", \"feed\": \"https://f/r?q={q}\"}}}";

static void results(const uint8_t *data, size_t size) {
  static CTUI_WM_SITES sites;
  char err[256];

  if (!sites.n) {
    ctui_wm_sites_merge(&sites, RESULT_SITES, 0, err, sizeof err);
  }

  if (size == 0) {
    return;
  }

  static const char *const urls[] = {"https://j/?q=a", "https://w/s?q=a",
                                     "https://w/wiki/A", "https://f/a"};
  const char *url = urls[data[0] % 4];
  char *body = fuzz_str(data + 1, size - 1);
  char api[1024];
  FUZZ_CHECK(ctui_wm_results_resolve(&sites, url, api, sizeof api) == 1,
             "%s not ours", url);
  CTUI_BUF out = {0};
  int rc = ctui_wm_results_convert(&sites, url, body, size - 1, "text/xml",
                                   &out, err, sizeof err);

  FUZZ_CHECK(rc == 0    ? out.s && strstr(out.s, "</article>")
             : rc == -1 ? err[0] != 0
                        : 1,
             "rc %d without its page or why", rc);
  if (rc == 0 && data[0] % 4 != 2) {
    /* every link of ours http(s) (a wiki article's HTML is the wiki's) */
    for (const char *h = strstr(out.s, "<a href=\""); h;
         h = strstr(h + 9, "<a href=\"")) {
      FUZZ_CHECK(!strncasecmp(h + 9, "https://", 8) ||
                     !strncasecmp(h + 9, "http://", 7),
                 "a non-http link made it: %.60s", h);
    }
  }

  free(out.s);
  free(body);
}

static void match(const uint8_t *data, size_t size) {
  char *part[2];
  fuzz_split(data, size, part, 2);
  char val[256];

  if (ctui_wm_results_match(part[0], "{q}", size % 2 ? "windows-1251" : NULL,
                            part[1], val, sizeof val)) {
    FUZZ_CHECK(strlen(val) < sizeof val, "past out");
  }

  fuzz_free(part, 2);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size == 0) {
    return 0;
  }

  const uint8_t *dst_px = data + 1;
  size_t text_len = size - 1;
  char err[256];

  if (data[0] == 0) {
    description(dst_px, text_len);
  }

  else if (data[0] == 1) {
    char *text = fuzz_str(dst_px, text_len);
    char out[2048];

    if (ctui_wm_opensearch_template(text, out, sizeof out) == 0) {
      check_template(out);
    }

    free(text);
  }

  else if (data[0] == 2) {
    char *json = NULL;
    size_t len = 0;

    if (ctui_wm_mozlz4((const char *)dst_px, text_len, &json, &len) == 0) {
      FUZZ_CHECK(json[len] == '\0', "not terminated");
      CTUI_WM_SITES sites = {0};
      int skipped;
      ctui_wm_siteimport_firefox(json, &sites, &skipped, err, sizeof err);
      ctui_wm_sites_free(&sites);
      free(json);
    }
  }

  else if (data[0] == 3) {
    sites(dst_px, text_len);
  }

  else if (data[0] == 4) {
    char *json = fuzz_str(dst_px, text_len);
    const char *keys[] = {"gh", "aw", "w", NULL};
    CTUI_WM_SITES sites = {0};

    if (ctui_wm_siteimport_bangs(json, keys, &sites, err, sizeof err) > 0) {
      for (int i = 0; i < sites.n; i++) {
        check_template(sites.sites[i].url);
      }
    }

    ctui_wm_sites_free(&sites);
    free(json);
  }

  else if (data[0] == 5) {
    launcher_line(dst_px, text_len);
  }

  else if (data[0] == 6) {
    results(dst_px, text_len);
  }

  else {
    match(dst_px, text_len);
  }

  return 0;
}
