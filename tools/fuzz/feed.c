/* src/web's feeds and what they stand on: a feed of any kind in any
 * charset (src/web/feed.c), the XML pull reader walked with every
 * element's content read raw and as text (src/markup/xml.c), text in a
 * named charset to UTF-8 (src/base/charset.c), a date, an HTML page's
 * feed links. First byte: 0 = a feed, 1 = XML, 2 = charset label and
 * text NUL-separated, 3 = a date, 4 = a page. */
#include "fuzz.h"

#include "base/charset.h"
#include "markup/xml.h"
#include "web/feed.h"

/* s[0..n) is well-formed UTF-8 */
static int utf8_ok(const char *s, size_t n) {
  const unsigned char *u = (const unsigned char *)s;
  for (size_t i = 0; i < n;) {
    unsigned char c = u[i];
    size_t len = c < 0x80                 ? 1
                 : c >= 0xc2 && c <= 0xdf ? 2
                 : c >= 0xe0 && c <= 0xef ? 3
                 : c >= 0xf0 && c <= 0xf4 ? 4
                                          : 0;
    if (!len || i + len > n) {
      return 0;
    }
    for (size_t k = 1; k < len; k++) {
      if ((u[i + k] & 0xc0) != 0x80) {
        return 0;
      }
    }
    i += len;
  }
  return 1;
}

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
    ctui_wm_feed_free(f);
  } else {
    FUZZ_CHECK(err[0], "a refused feed without why");
  }
  free(buf);
}

static void xml(const uint8_t *data, size_t size) {
  char *buf = malloc(size ? size : 1);
  memcpy(buf, data, size);
  CTUI_WM_XML x;
  ctui_wm_xml_init(&x, buf, size);
  size_t last = 0;
  int k = 0;
  for (int t; (t = ctui_wm_xml_next(&x)) != CTUI_WM_XML_END;) {
    FUZZ_CHECK(x.at > last || t == CTUI_WM_XML_END, "no progress at %zu", x.at);
    FUZZ_CHECK(x.at <= size, "read past the end");
    last = x.at;
    if (t == CTUI_WM_XML_OPEN) {
      const char *v;
      size_t len;
      ctui_wm_xml_attr(&x, "href", &v, &len);
      /* by turns: its content raw, as text, or looked into */
      if (++k % 3 != 0) {
        CTUI_WM_BUF b = {0};
        ctui_wm_xml_content(&x, k % 3 == 1, &b);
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
  CTUI_WM_BUF b = {0};
  ctui_wm_charset_utf8(label, buf, n, &b);
  FUZZ_CHECK(!b.s || utf8_ok(b.s, b.len), "not UTF-8 out of %s", label);
  char cs[48];
  ctui_wm_charset_sniff(buf, n, cs, sizeof cs);
  free(b.s);
  free(buf);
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
  } else {
    char *urls[8];
    int got = ctui_wm_feed_links((const char *)d, n, urls, 8);
    for (int i = 0; i < got; i++) {
      free(urls[i]);
    }
  }
  return 0;
}
