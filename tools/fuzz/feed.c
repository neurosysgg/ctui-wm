/* src/web's feeds and what they stand on: a feed of any kind in any
 * charset (src/web/feed.c), the XML pull reader walked with every
 * element's content read raw and as text (src/markup/xml.c), text in a
 * named charset to UTF-8 (src/base/charset.c), a date, an HTML page's
 * feed links. First byte: 0 = a feed, 1 = XML, 2 = charset label and
 * text NUL-separated, 3 = a date, 4 = a page; ctui-feeds' (apps/feeds):
 * 5 = a base URL and a reference NUL-separated, joined (src/web/url.c),
 * 6 = an OPML document read, 7 = what's typed to add a feed, 8 = a
 * service's reply (the next byte picks the service and its list; 0xff:
 * what's typed, resolved) stepped through (apps/feeds/svc*.c). */
#include "fuzz.h"

#include "base/charset.h"
#include "feeds/refresh.h"
#include "feeds/store_internal.h"
#include "feeds/svc.h"
#include "markup/markup.h"
#include "web/feed.h"
#include "web/url.h"
#include "json/xml.h"

static void feed(const uint8_t *data, size_t size) {
  char *buf = malloc(size ? size : 1);
  memcpy(buf, data, size);
  char err[128];
  CTUI_WM_FEED *f = ctui_wm_feed_parse(buf, size, NULL, err, sizeof err);
  if (f) {
    FUZZ_CHECK(f->kind >= CTUI_WM_FEED_RSS && f->kind <= CTUI_WM_FEED_JSON,
               "kind %d", f->kind);
    for (int i = 0; i < f->nitems; i++) {
      FUZZ_CHECK(f->items[i].id, "an item without an id");
      FUZZ_CHECK(f->items[i].date >= 0, "a negative date");
    }
    /* the newest few only: as many as asked, the rest let go on the way */
    int max = 1 + (int)(size % 3);
    CTUI_WM_FEED *g =
        ctui_wm_feed_parse_max(buf, size, NULL, max, err, sizeof err);
    FUZZ_CHECK(g, "parsed whole, not with max %d", max);
    if (g) {
      int want = f->nitems < max ? f->nitems : max;
      FUZZ_CHECK(g->nitems == want, "%d kept of %d, max %d", g->nitems,
                 f->nitems, max);
      for (int i = 0; i < g->nitems; i++) {
        FUZZ_CHECK(g->items[i].id, "a kept item without an id");
      }
      ctui_wm_feed_free(g);
    }
    ctui_wm_feed_free(f);
  } else {
    FUZZ_CHECK(err[0], "a refused feed without why");
  }
  free(buf);
}

static void xml(const uint8_t *data, size_t size) {
  char *buf = malloc(size ? size : 1);
  memcpy(buf, data, size);
  CTUI_XML x;
  ctui_xml_init(&x, buf, size);
  x.entity = ctui_wm_markup_entity;
  size_t last = 0;
  int k = 0;
  for (int t; (t = ctui_xml_next(&x)) != CTUI_XML_END;) {
    FUZZ_CHECK(x.at > last || t == CTUI_XML_END, "no progress at %zu", x.at);
    FUZZ_CHECK(x.at <= size, "read past the end");
    last = x.at;
    if (t == CTUI_XML_OPEN) {
      const char *v;
      size_t len;
      ctui_xml_attr(&x, "href", &v, &len);
      /* by turns: its content raw, as text, or looked into */
      if (++k % 3 != 0) {
        CTUI_BUF b = {0};
        ctui_xml_content(&x, k % 3 == 1, &b);
        free(b.s);
        last = x.at;
      }
    }
  }
  free(buf);
}

static void charset(const uint8_t *data, size_t size) {
  size_t cut = 0;
  while (cut < size && data[cut]) {
    cut++;
  }
  char label[64];
  size_t l = cut < sizeof label - 1 ? cut : sizeof label - 1;
  memcpy(label, data, l);
  label[l] = '\0';
  const char *text = (const char *)data + (cut < size ? cut + 1 : size);
  size_t n = size - (size_t)(text - (const char *)data);
  char *buf = malloc(n ? n : 1);
  memcpy(buf, text, n);
  CTUI_BUF b = {0};
  ctui_wm_charset_utf8(label, buf, n, &b);
  FUZZ_CHECK(!b.s || fuzz_utf8_ok(b.s, b.len), "not UTF-8 out of %s", label);
  char cs[48];
  ctui_wm_charset_sniff(buf, n, cs, sizeof cs);
  free(b.s);
  free(buf);
}

static void join(const uint8_t *data, size_t size) {
  size_t cut = 0;
  while (cut < size && data[cut]) {
    cut++;
  }
  char *base = fuzz_str(data, cut);
  char *ref = fuzz_str(data + (cut < size ? cut + 1 : size),
                       cut < size ? size - cut - 1 : 0);
  char out[512], again[512];
  if (ctui_wm_url_join(base, ref, out, sizeof out) == 0) {
    FUZZ_CHECK(ctui_wm_url_has_scheme(out), "no scheme in %s", out);
    /* dot segments are gone: joining nothing to it keeps it */
    if (!strchr(out, '#') &&
        ctui_wm_url_join(out, "", again, sizeof again) == 0) {
      FUZZ_CHECK(!strcmp(out, again), "%s joined to nothing: %s", out, again);
    }
  }
  /* an origin (saved logins matched by it): one again of itself */
  char o[512], o2[512];
  if (ctui_wm_url_origin(base, o, sizeof o) == 0) {
    FUZZ_CHECK(strstr(o, "://") && ctui_wm_url_origin(o, o2, sizeof o2) == 0 &&
                   !strcmp(o, o2),
               "%s's origin %s isn't its own", base, o);
  }
  free(base);
  free(ref);
}

static void opml(const uint8_t *data, size_t size) {
  char *buf = malloc(size ? size : 1);
  memcpy(buf, data, size);
  SUBS l = {0};
  char err[128];
  int n = ctui_wm_feeds_opml_read(buf, size, &l, err, sizeof err);
  FUZZ_CHECK(n < 0 || n == l.n, "%d added, %d listed", n, l.n);
  for (int i = 0; i < l.n; i++) {
    FUZZ_CHECK(l.v[i].url[0], "an empty URL");
    for (int j = 0; j < i; j++) {
      FUZZ_CHECK(strcmp(l.v[i].url, l.v[j].url) != 0, "%s twice", l.v[i].url);
    }
  }
  ctui_wm_feeds_subs_free(&l);
  free(buf);
}

static void svc(const uint8_t *data, size_t size) {
  if (size < 1) {
    return;
  }
  int n;
  const CTUI_WM_FEEDS_SVC *const *svcs = ctui_wm_feeds_svcs(&n);
  const CTUI_WM_FEEDS_SVC *s = svcs[data[0] % n];
  CTUI_WM_FEEDS_SVC_JOB j;
  if (data[0] == 0xff) {
    char *t = fuzz_str(data + 1, size - 1);
    const CTUI_WM_FEEDS_SVC *m = ctui_wm_feeds_svc_match(t);
    if (m && ctui_wm_feeds_svc_begin(&j, m, NULL, t, NULL) == 0 &&
        ctui_wm_feeds_svc_step(&j, NULL) == CTUI_WM_FEEDS_SVC_DONE) {
      FUZZ_CHECK(!strncmp(j.feed, "https://", 8), "resolved to %s", j.feed);
    }
    ctui_wm_feeds_svc_job_free(&j);
    free(t);
    return;
  }
  const char *kind = s->kinds[(data[0] / n) % s->nkinds].name;
  if (ctui_wm_feeds_svc_begin(&j, s, kind, "someone", NULL) != 0 ||
      ctui_wm_feeds_svc_step(&j, NULL) != CTUI_WM_FEEDS_SVC_FETCH) {
    return;
  }
  char *body = malloc(size);
  memcpy(body, data + 1, size - 1);
  body[size - 1] = '\0';
  CTUI_WM_FETCHED r = {.status = 200, .body = body, .len = size - 1};
  int rc = ctui_wm_feeds_svc_step(&j, &r);
  FUZZ_CHECK(rc != CTUI_WM_FEEDS_SVC_FAIL || j.err[0], "failed without why");
  FUZZ_CHECK(rc != CTUI_WM_FEEDS_SVC_FETCH || !strncmp(j.url, "https://", 8),
             "next page %s", j.url);
  for (int i = 0; i < j.nfollows; i++) {
    FUZZ_CHECK(!strncmp(j.follows[i].url, "https://", 8), "a follow %s",
               j.follows[i].url);
  }
  ctui_wm_feeds_svc_job_free(&j);
  free(body);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size == 0) {
    return 0;
  }
  const uint8_t *d = data + 1;
  size_t n = size - 1;
  if (data[0] == 0) {
    feed(d, n);
  } else if (data[0] == 1) {
    xml(d, n);
  } else if (data[0] == 2) {
    charset(d, n);
  } else if (data[0] == 3) {
    char *s = fuzz_str(d, n);
    FUZZ_CHECK(ctui_wm_feed_date(s) >= 0, "a negative date");
    free(s);
  } else if (data[0] == 5) {
    join(d, n);
  } else if (data[0] == 6) {
    opml(d, n);
  } else if (data[0] == 8) {
    svc(d, n);
  } else if (data[0] == 7) {
    char *s = fuzz_str(d, n), out[256];
    if (ctui_wm_feeds_typed_url(s, out, sizeof out) == 0) {
      FUZZ_CHECK(out[0], "an empty URL from %s", s);
    }
    free(s);
  } else {
    char *urls[8];
    int got = ctui_wm_feed_links((const char *)d, n, urls, 8);
    for (int i = 0; i < got; i++) {
      free(urls[i]);
    }
  }
  return 0;
}
