/* The site searches (i6a): the registry's files (src/base/sites.c) and
 * every URL filled from them, what ctui-web reads to add sites
 * (apps/web): OpenSearch descriptions, templates in their spellings,
 * .mozlz4, a browser's search.json, DuckDuckGo's bangs; and the lines the
 * launcher takes as searches (src/launcher/launcher.c). First byte: 0 = a
 * description, 1 = a template, 2 = a .mozlz4 (then read as search.json),
 * 3 = a sites.json then a query NUL-separated, 4 = a bang list, 5 = a
 * launcher line against a small registry. */
#include "fuzz.h"

#include "base/sites.h"
#include "launcher/launcher.h"
#include "web/opensearch.h"
#include "web/siteimport.h"

static int has_blank(const char *s) {
  for (; *s; s++) {
    if ((unsigned char)*s <= ' ' || *s == 0x7f) {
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

static void check_template(const char *t) {
  FUZZ_CHECK(strstr(t, "{q}"), "a template without {q}: %s", t);
  char url[4096];
  if (ctui_wm_sites_fill(t, NULL, "a b\xc3\xa9", url, sizeof url) == 0) {
    FUZZ_CHECK(!strstr(url, "{q}"), "{q} left in %s", url);
  }
}

static void description(const uint8_t *data, size_t size) {
  char *buf = fuzz_str(data, size);
  CTUI_WM_OPENSEARCH o;
  char err[256];
  if (ctui_wm_opensearch_parse(buf, size, &o, err, sizeof err) == 0) {
    FUZZ_CHECK(ctui_wm_opensearch_is(buf, size), "parsed, yet not one");
    check_template(o.url);
    FUZZ_CHECK(o.name[0], "no name");
  } else {
    FUZZ_CHECK(err[0], "refused without why");
  }
  free(buf);
}

static void sites(const uint8_t *data, size_t size) {
  char *part[2];
  fuzz_split(data, size, part, 2);
  CTUI_WM_SITES s = {0};
  char err[256];
  if (ctui_wm_sites_merge(&s, part[0], size % 2, err, sizeof err) == 0) {
    for (int i = 0; i < s.n; i++) {
      const CTUI_WM_SITE *e = &s.sites[i];
      FUZZ_CHECK(e->key[0] && e->url[0] && e->name,
                 "an entry without key/url/name");
      FUZZ_CHECK(ctui_wm_sites_find(&s, e->key, strlen(e->key)),
                 "%s not found by its key", e->key);
      char url[512];
      if (ctui_wm_sites_url(e, part[1], url, sizeof url) == 0) {
        check_url(url, e->home && !strcmp(url, e->home) ? e->home : e->url);
      }
      ctui_wm_sites_fill(e->url, e->charset, part[1], url, sizeof url);
    }
  }
  ctui_wm_sites_free(&s);
  fuzz_free(part, 2);
}

static void launcher_line(const uint8_t *data, size_t size) {
  CTUI_WM_LAUNCHER l;
  ctui_wm_launcher_init(&l);
  char err[128];
  ctui_wm_sites_merge(
      &l.sites,
      "{\"default\":\"d\",\"sites\":{\"d\":{\"url\":\"https://d/?q={q}\"},"
      "\"gh\":{\"url\":\"https://g/{q}\",\"home\":\"https://g/\","
      "\"aliases\":[\"g\"]},\"x\":{\"url\":\"https://x/{q}\",\"charset\":"
      "\"shift_jis\"}}}",
      0, err, sizeof err);
  char *line = fuzz_str(data, size);
  char url[4096], canon[2200], again[2200];
  const CTUI_WM_SITE *e = NULL;
  int s = ctui_wm_launcher_search(&l, line, &e, url, sizeof url, canon,
                                  sizeof canon);
  if (s) {
    check_url(url, e->url);
    /* what the history keeps searches the same again */
    char url2[4096];
    FUZZ_CHECK(ctui_wm_launcher_search(&l, canon, NULL, url2, sizeof url2,
                                       again, sizeof again) == 2 &&
                   !strcmp(url, url2),
               "%s kept as %s searches otherwise", line, canon);
  }
  ctui_wm_launcher_complete(&l, line);
  char arg[4096];
  ctui_wm_launcher_accept(&l, line, l.presel, arg, sizeof arg);
  free(line);
  ctui_wm_launcher_free(&l);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size == 0) {
    return 0;
  }
  const uint8_t *d = data + 1;
  size_t n = size - 1;
  char err[256];
  if (data[0] == 0) {
    description(d, n);
  } else if (data[0] == 1) {
    char *t = fuzz_str(d, n), out[2048];
    if (ctui_wm_opensearch_template(t, out, sizeof out) == 0) {
      check_template(out);
    }
    free(t);
  } else if (data[0] == 2) {
    char *json = NULL;
    size_t len = 0;
    if (ctui_wm_mozlz4((const char *)d, n, &json, &len) == 0) {
      FUZZ_CHECK(json[len] == '\0', "not terminated");
      CTUI_WM_SITES s = {0};
      int skipped;
      ctui_wm_siteimport_firefox(json, &s, &skipped, err, sizeof err);
      ctui_wm_sites_free(&s);
      free(json);
    }
  } else if (data[0] == 3) {
    sites(d, n);
  } else if (data[0] == 4) {
    char *json = fuzz_str(d, n);
    const char *keys[] = {"gh", "aw", "w", NULL};
    CTUI_WM_SITES s = {0};
    if (ctui_wm_siteimport_bangs(json, keys, &s, err, sizeof err) > 0) {
      for (int i = 0; i < s.n; i++) {
        check_template(s.sites[i].url);
      }
    }
    ctui_wm_sites_free(&s);
    free(json);
  } else {
    launcher_line(d, n);
  }
  return 0;
}
