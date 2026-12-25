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
  CTUI_WM_FEED *first_feed =
      ctui_wm_feed_parse(buf, size, NULL, err, sizeof err);

  if (first_feed) {
    FUZZ_CHECK(first_feed->kind >= CTUI_WM_FEED_RSS &&
                   first_feed->kind <= CTUI_WM_FEED_JSON,
               "kind %d", first_feed->kind);
    for (int i = 0; i < first_feed->nitems; i++) {
      FUZZ_CHECK(first_feed->items[i].id, "an item without an id");
      FUZZ_CHECK(first_feed->items[i].date >= 0, "a negative date");
    }

    /* the newest few only: as many as asked, the rest let go on the way */
    int max = 1 + (int)(size % 3);
    CTUI_WM_FEED *second_feed =
        ctui_wm_feed_parse_max(buf, size, NULL, max, err, sizeof err);

    FUZZ_CHECK(second_feed, "parsed whole, not with max %d", max);
    if (second_feed) {
      int want = first_feed->nitems < max ? first_feed->nitems : max;
      FUZZ_CHECK(second_feed->nitems == want, "%d kept of %d, max %d",
                 second_feed->nitems, first_feed->nitems, max);

      for (int i = 0; i < second_feed->nitems; i++) {
        FUZZ_CHECK(second_feed->items[i].id, "a kept item without an id");
      }

      ctui_wm_feed_free(second_feed);
    }

    ctui_wm_feed_free(first_feed);
  }

  else {
    FUZZ_CHECK(err[0], "a refused feed without why");
  }

  free(buf);
}

static void xml(const uint8_t *data, size_t size) {
  char *buf = malloc(size ? size : 1);
  memcpy(buf, data, size);
  CTUI_XML x;
  ctui_xml_init(&x, buf, size);
  x.entity = cmarkup_entity;
  size_t last = 0;
  int token_count = 0;

  for (int token; (token = ctui_xml_next(&x)) != CTUI_XML_END;) {
    FUZZ_CHECK(x.at > last || token == CTUI_XML_END, "no progress at %zu",
               x.at);
    FUZZ_CHECK(x.at <= size, "read past the end");
    last = x.at;

    if (token == CTUI_XML_OPEN) {
      const char *value;
      size_t len;
      ctui_xml_attr(&x, "href", &value, &len);

      /* by turns: its content raw, as text, or looked into */
      if (++token_count % 3 != 0) {
        CTUI_BUF out_buf = {0};
        ctui_xml_content(&x, token_count % 3 == 1, &out_buf);
        free(out_buf.s);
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
  size_t label_len = cut < sizeof label - 1 ? cut : sizeof label - 1;

  memcpy(label, data, label_len);
  label[label_len] = '\0';
  const char *text = (const char *)data + (cut < size ? cut + 1 : size);
  size_t text_len = size - (size_t)(text - (const char *)data);
  char *buf = malloc(text_len ? text_len : 1);
  memcpy(buf, text, text_len);
  CTUI_BUF out_buf = {0};

  ctui_wm_charset_utf8(label, buf, text_len, &out_buf);
  FUZZ_CHECK(!out_buf.s || fuzz_utf8_ok(out_buf.s, out_buf.len),
             "not UTF-8 out of %s", label);
  char charset_name[48];

  ctui_wm_charset_sniff(buf, text_len, charset_name, sizeof charset_name);
  free(out_buf.s);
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
  char out[512];
  char again[512];

  if (ctui_wm_url_join(base, ref, out, sizeof out) == 0) {
    FUZZ_CHECK(ctui_wm_url_has_scheme(out), "no scheme in %s", out);
    /* dot segments are gone: joining nothing to it keeps it */
    if (!strchr(out, '#') &&
        ctui_wm_url_join(out, "", again, sizeof again) == 0) {
      FUZZ_CHECK(!strcmp(out, again), "%s joined to nothing: %s", out, again);
    }
  }

  /* an origin (saved logins matched by it): one again of itself */
  char origin[512];
  char origin2[512];

  if (ctui_wm_url_origin(base, origin, sizeof origin) == 0) {
    FUZZ_CHECK(strstr(origin, "://") &&
                   ctui_wm_url_origin(origin, origin2, sizeof origin2) == 0 &&
                   !strcmp(origin, origin2),
               "%s's origin %s isn't its own", base, origin);
  }

  free(base);
  free(ref);
}

static void opml(const uint8_t *data, size_t size) {
  char *buf = malloc(size ? size : 1);
  memcpy(buf, data, size);
  SUBS subs = {0};
  char err[128];
  int count = ctui_wm_feeds_opml_read(buf, size, &subs, err, sizeof err);

  FUZZ_CHECK(count < 0 || count == subs.n, "%d added, %d listed", count,
             subs.n);
  for (int i = 0; i < subs.n; i++) {
    FUZZ_CHECK(subs.v[i].url[0], "an empty URL");
    for (int j = 0; j < i; j++) {
      FUZZ_CHECK(strcmp(subs.v[i].url, subs.v[j].url) != 0, "%s twice",
                 subs.v[i].url);
    }
  }

  ctui_wm_feeds_subs_free(&subs);
  free(buf);
}

static void svc(const uint8_t *data, size_t size) {
  if (size < 1) {
    return;
  }

  int count;
  const CTUI_WM_FEEDS_SVC *const *svcs = ctui_wm_feeds_svcs(&count);
  const CTUI_WM_FEEDS_SVC *feeds_svc = svcs[data[0] % count];
  CTUI_WM_FEEDS_SVC_JOB job;

  if (data[0] == 0xff) {
    char *text = fuzz_str(data + 1, size - 1);
    const CTUI_WM_FEEDS_SVC *matched_svc = ctui_wm_feeds_svc_match(text);

    if (matched_svc &&
        ctui_wm_feeds_svc_begin(&job, matched_svc, NULL, text, NULL) == 0 &&
        ctui_wm_feeds_svc_step(&job, NULL) == CTUI_WM_FEEDS_SVC_DONE) {
      FUZZ_CHECK(!strncmp(job.feed, "https://", 8), "resolved to %s", job.feed);
    }

    ctui_wm_feeds_svc_job_free(&job);
    free(text);
    return;
  }

  const char *kind =
      feeds_svc->kinds[(data[0] / count) % feeds_svc->nkinds].name;
  if (ctui_wm_feeds_svc_begin(&job, feeds_svc, kind, "someone", NULL) != 0 ||
      ctui_wm_feeds_svc_step(&job, NULL) != CTUI_WM_FEEDS_SVC_FETCH) {
    return;
  }

  char *body = malloc(size);
  memcpy(body, data + 1, size - 1);
  body[size - 1] = '\0';
  CTUI_WM_FETCHED fetched = {.status = 200, .body = body, .len = size - 1};
  int rc = ctui_wm_feeds_svc_step(&job, &fetched);

  FUZZ_CHECK(rc != CTUI_WM_FEEDS_SVC_FAIL || job.err[0], "failed without why");
  FUZZ_CHECK(rc != CTUI_WM_FEEDS_SVC_FETCH || !strncmp(job.url, "https://", 8),
             "next page %s", job.url);

  for (int i = 0; i < job.nfollows; i++) {
    FUZZ_CHECK(!strncmp(job.follows[i].url, "https://", 8), "a follow %s",
               job.follows[i].url);
  }

  ctui_wm_feeds_svc_job_free(&job);
  free(body);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size == 0) {
    return 0;
  }

  const uint8_t *dst_px = data + 1;
  size_t len = size - 1;

  if (data[0] == 0) {
    feed(dst_px, len);
  }

  else if (data[0] == 1) {
    xml(dst_px, len);
  }

  else if (data[0] == 2) {
    charset(dst_px, len);
  }

  else if (data[0] == 3) {
    char *text = fuzz_str(dst_px, len);
    FUZZ_CHECK(ctui_wm_feed_date(text) >= 0, "a negative date");
    free(text);
  }

  else if (data[0] == 5) {
    join(dst_px, len);
  }

  else if (data[0] == 6) {
    opml(dst_px, len);
  }

  else if (data[0] == 8) {
    svc(dst_px, len);
  }

  else if (data[0] == 7) {
    char *text = fuzz_str(dst_px, len);
    char out[256];

    if (ctui_wm_feeds_typed_url(text, out, sizeof out) == 0) {
      FUZZ_CHECK(out[0], "an empty URL from %s", text);
    }

    free(text);
  }

  else {
    char *urls[8];
    int got = ctui_wm_feed_links((const char *)dst_px, len, urls, 8);

    for (int i = 0; i < got; i++) {
      free(urls[i]);
    }
  }

  return 0;
}
