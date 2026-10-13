/* src/web/ and what it stands on: the XML pull reader (markup/xml.c),
 * charsets to UTF-8 (base/charset.c), feed dates, the feed model from
 * real feeds cut to three items (tests/data/feeds/, fetched 2026-09-29:
 * RSS, RDF in ISO-8859-1, Atom, JSON Feed; YouTube, GitHub, a podcast,
 * Mastodon, HN, Lobsters) and odd ones made up here, feed discovery; the
 * cache (entries, freshness, trimming) and the fetcher against a server
 * forked on 127.0.0.1 (a child per connection): ETag revalidation,
 * max-age, no-store, Retry-After, a POST, cancelling, eight requests on
 * four workers, the stale copy when the net fails, freeing mid-request. */
#define _POSIX_C_SOURCE 200809L

#include "base/charset.h"
#include "conn.h"
#include "http.h"
#include "markup/xml.h"
#include "net.h"
#include "web/cache.h"
#include "web/feed.h"
#include "web/fetch.h"
#include "web/filter.h"

#include "ctui.h"
#include "ctui_test.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char g_err[256];

static char *slurp(const char *path, size_t *n) {
  *n = 0;
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  struct stat st;
  char *b =
      fd >= 0 && fstat(fd, &st) == 0 ? malloc((size_t)st.st_size + 1) : NULL;
  ssize_t r;
  while (b && *n < (size_t)st.st_size &&
         (r = read(fd, b + *n, (size_t)st.st_size - *n)) > 0) {
    *n += (size_t)r;
  }
  if (b) {
    b[*n] = '\0';
  }
  if (fd >= 0) {
    close(fd);
  }
  return b;
}

static CTUI_WM_FEED *feed_file(const char *name) {
  char path[256];
  snprintf(path, sizeof path, "tests/data/feeds/%s", name);
  size_t n;
  char *b = slurp(path, &n);
  CTUI_WM_FEED *f =
      b ? ctui_wm_feed_parse(b, n, NULL, g_err, sizeof g_err) : NULL;
  free(b);
  return f;
}

static CTUI_WM_FEED *feed_str(const char *s, const char *charset) {
  return ctui_wm_feed_parse(s, strlen(s), charset, g_err, sizeof g_err);
}

static int eq(const char *a, const char *b) { return a && b && !strcmp(a, b); }

static int has(const char *s, const char *part) { return s && strstr(s, part); }

/* --- the XML reader --- */

static void test_xml(void) {
  const char *doc = "<?xml version=\"1.0\" encoding='ISO-8859-1'?>\n"
                    "<!DOCTYPE x [<!ENTITY a \"b\">]><!-- c > d -->"
                    "<rss a=\"1 > 2\" b='x' c=plain><t>A &amp; B &#233;</t>"
                    "<e/><![CDATA[<raw> & ]]>1 < 2</rss>";
  CTUI_WM_XML x;
  ctui_wm_xml_init(&x, doc, strlen(doc));
  int t = ctui_wm_xml_next(&x);
  while (t == CTUI_WM_XML_TEXT) {
    t = ctui_wm_xml_next(&x);
  }
  const char *v;
  size_t len;
  CTUI_TEST_ASSERT(t == CTUI_WM_XML_OPEN && ctui_wm_xml_is(&x, "RSS") &&
                       !strcmp(x.encoding, "ISO-8859-1"),
                   "declaration, doctype subset and comment skipped; its "
                   "encoding kept");
  CTUI_TEST_ASSERT(ctui_wm_xml_attr(&x, "a", &v, &len) && len == 5 &&
                       !strncmp(v, "1 > 2", 5) &&
                       ctui_wm_xml_attr(&x, "b", &v, &len) && len == 1 &&
                       ctui_wm_xml_attr(&x, "c", &v, &len) && len == 5 &&
                       !ctui_wm_xml_attr(&x, "d", &v, &len),
                   "attributes: quoted (a '>' inside), single, bare");
  ctui_wm_xml_next(&x);
  CTUI_BUF b = {0};
  ctui_wm_xml_content(&x, 0, &b);
  CTUI_TEST_ASSERT(b.s && !strcmp(b.s, "A & B \xc3\xa9"),
                   "an element's text, entities decoded");
  free(b.s);
  t = ctui_wm_xml_next(&x);
  CTUI_TEST_ASSERT(t == CTUI_WM_XML_OPEN && x.self && ctui_wm_xml_is(&x, "e"),
                   "a self-closing element");
  t = ctui_wm_xml_next(&x);
  CTUI_TEST_ASSERT(t == CTUI_WM_XML_CDATA && x.text_len == 8 &&
                       !strncmp(x.text, "<raw> & ", 8),
                   "CDATA raw");
  t = ctui_wm_xml_next(&x);
  CTUI_TEST_ASSERT(t == CTUI_WM_XML_TEXT && x.text_len == 2,
                   "text up to a '<'");
  t = ctui_wm_xml_next(&x);
  CTUI_TEST_ASSERT(t == CTUI_WM_XML_TEXT && !strncmp(x.text, "< 2", 3),
                   "a '<' that starts no tag is text");
  t = ctui_wm_xml_next(&x);
  CTUI_TEST_ASSERT(t == CTUI_WM_XML_CLOSE && ctui_wm_xml_is(&x, "rss") &&
                       ctui_wm_xml_next(&x) == CTUI_WM_XML_END,
                   "the close, then the end");

  const char *nest = "<c type=\"xhtml\"><div><c>in</c><br>x</div></c>after";
  ctui_wm_xml_init(&x, nest, strlen(nest));
  ctui_wm_xml_next(&x);
  b = (CTUI_BUF){0};
  ctui_wm_xml_content(&x, 1, &b);
  CTUI_TEST_ASSERT(b.s && !strcmp(b.s, "<div><c>in</c><br>x</div>") &&
                       ctui_wm_xml_next(&x) == CTUI_WM_XML_TEXT &&
                       !strncmp(x.text, "after", 5),
                   "raw content up to its own close, the same name nested "
                   "and a stray <br> inside");
  free(b.s);
}

/* --- charsets --- */

static char *utf8(const char *charset, const char *s, size_t n, int *rc) {
  CTUI_BUF b = {0};
  *rc = ctui_wm_charset_utf8(charset, s, n, &b);
  ctui_buf_add(&b, "", 0);
  return b.s;
}

static void test_charset(void) {
  int rc;
  char *s = utf8("ISO-8859-1", "caf\xe9 \x93q\x94", 8, &rc);
  CTUI_TEST_ASSERT(rc == 0 &&
                       !strcmp(s, "caf\xc3\xa9 \xe2\x80\x9cq\xe2\x80\x9d"),
                   "latin-1 read as windows-1252 (its curly quotes too)");
  free(s);
  s = utf8(NULL, "\xef\xbb\xbfok \xff \xc3\xa9 \xed\xa0\x80.", 15, &rc);
  CTUI_TEST_ASSERT(rc == 0 &&
                       !strcmp(s, "ok \xef\xbf\xbd \xc3\xa9 "
                                  "\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd."),
                   "UTF-8: the BOM dropped, bad bytes (a surrogate too) "
                   "U+FFFD each");
  free(s);
  s = utf8("\"koi8-r\"", "\xf0\xd2\xc9", 3, &rc);
  CTUI_TEST_ASSERT(rc == 0 && !strcmp(s, "\xd0\x9f\xd1\x80\xd0\xb8"),
                   "another charset through iconv, quoted label");
  free(s);
  /* the mail fuzzer's find: UCS-4 past U+10FFFF, which glibc's iconv
   * writes out as a 4-byte "UTF-8" (f7 bf bf bf) */
  s = utf8("UCS-4BE",
           "\x00\x00\x00"
           "a\x00\x1f\xff\xff\x00\x00\x00"
           "b",
           12, &rc);
  int good = s && !memchr(s, 0xF7, strlen(s)) && s[0] == 'a' &&
             s[strlen(s) - 1] == 'b';
  CTUI_TEST_ASSERT(good,
                   "iconv's output checked: nothing past U+10FFFF (\"%s\")",
                   s ? s : "(null)");
  free(s);
  s = utf8("no-such-charset", "a\xff", 2, &rc);
  CTUI_TEST_ASSERT(rc == -1 && !strcmp(s, "a\xef\xbf\xbd"),
                   "an unknown charset: -1, read as UTF-8");
  free(s);

  char cs[32];
  CTUI_TEST_ASSERT(
      ctui_wm_charset_of_type("text/html; Charset=\"UTF-8\"", cs, sizeof cs) &&
          !strcmp(cs, "UTF-8") &&
          !ctui_wm_charset_of_type("text/html", cs, sizeof cs),
      "a Content-Type's charset");
  const char *meta = "<html><head><meta http-equiv=\"Content-Type\" "
                     "content=\"text/html; charset=windows-1251\">";
  CTUI_TEST_ASSERT(ctui_wm_charset_sniff(meta, strlen(meta), cs, sizeof cs) &&
                       !strcmp(cs, "windows-1251"),
                   "sniffed: meta http-equiv");
  CTUI_TEST_ASSERT(
      ctui_wm_charset_sniff("<meta charset=utf-8>", 20, cs, sizeof cs) &&
          !strcmp(cs, "utf-8") &&
          ctui_wm_charset_sniff("<?xml version=\"1.0\" "
                                "encoding=\"ISO-8859-1\"?><x>",
                                43, cs, sizeof cs) &&
          !strcmp(cs, "ISO-8859-1") &&
          ctui_wm_charset_sniff("\xff\xfex", 3, cs, sizeof cs) &&
          !strcmp(cs, "utf-16le") &&
          !ctui_wm_charset_sniff("<p>plain</p>", 12, cs, sizeof cs),
      "sniffed: meta charset, the XML declaration, a BOM; "
      "nothing");
}

/* --- dates --- */

static void test_dates(void) {
  CTUI_TEST_ASSERT(
      ctui_wm_feed_date("Tue, 22 Sep 2026 09:09:27 GMT") == 1790068167 &&
          ctui_wm_feed_date("Tue, 22 Sep 2026 11:09:27 +0200") == 1790068167 &&
          ctui_wm_feed_date("22 Sep 2026 05:09:27 EDT") == 1790068167 &&
          ctui_wm_feed_date("Tue, 22 Sep 26 09:09 GMT") == 1790068140 &&
          ctui_wm_feed_date("Tuesday, 22 September 2026") == 1790035200,
      "RFC 822: zones by offset and name, two-digit years, no seconds, "
      "a date alone");
  CTUI_TEST_ASSERT(
      ctui_wm_feed_date("2026-09-22T09:09:27Z") == 1790068167 &&
          ctui_wm_feed_date("2026-09-22T11:09:27.123+02:00") == 1790068167 &&
          ctui_wm_feed_date(" 2026-09-22 09:09:27z") == 1790068167 &&
          ctui_wm_feed_date("2026-09-22") == 1790035200,
      "RFC 3339: Z, offsets, fractions, a space for T, a date alone");
  CTUI_TEST_ASSERT(ctui_wm_feed_date("yesterday") == 0 &&
                       ctui_wm_feed_date("2026-13-01") == 0 &&
                       ctui_wm_feed_date("32 Foo 2026") == 0 &&
                       ctui_wm_feed_date("") == 0 &&
                       ctui_wm_feed_date(NULL) == 0,
                   "not a date: 0");
}

/* --- feeds --- */

static void test_real_feeds(void) {
  CTUI_WM_FEED *f = feed_file("arch.rss");
  CTUI_TEST_ASSERT(f && f->kind == CTUI_WM_FEED_RSS && f->nitems == 3 &&
                       eq(f->title, "Arch Linux: Recent news updates") &&
                       eq(f->link, "https://archlinux.org/news/"),
                   "RSS: the channel (not atom:link rel=self)");
  CTUI_TEST_ASSERT(f && f->items[0].date == 1790068167 &&
                       eq(f->items[0].author, "David Runge") &&
                       has(f->items[0].id, "tag:archlinux.org,2026-09-22") &&
                       has(f->items[0].summary, "<code>42-1</code>") &&
                       has(f->items[0].title, "Mkinitcpio >=42"),
                   "RSS: an item's date, dc:creator, guid, HTML description");
  ctui_wm_feed_free(f);

  f = feed_file("slashdot.rdf");
  CTUI_TEST_ASSERT(f && f->kind == CTUI_WM_FEED_RDF && f->nitems == 3 &&
                       eq(f->title, "Slashdot") &&
                       has(f->items[1].id, "china-broadens") &&
                       f->items[0].date && eq(f->items[0].author, "BeauHD"),
                   "RDF (ISO-8859-1): items beside the channel, rdf:about "
                   "as id, dc:date");
  ctui_wm_feed_free(f);

  f = feed_file("youtube.atom");
  CTUI_TEST_ASSERT(
      f && f->kind == CTUI_WM_FEED_ATOM && f->nitems == 3 &&
          eq(f->title, "Fireship") &&
          eq(f->items[0].id, "yt:video:OuNKBjuV7A4") &&
          eq(f->items[0].link, "https://www.youtube.com/watch?v=OuNKBjuV7A4") &&
          eq(f->items[0].author, "Fireship") &&
          has(f->items[0].thumb, "ytimg.com/vi/OuNKBjuV7A4") &&
          has(f->items[0].summary, "CodeRabbit") && f->items[0].nenc == 0,
      "YouTube: link, author's name, media:group's thumbnail "
      "and description (its flash content no enclosure)");
  ctui_wm_feed_free(f);

  f = feed_file("github.atom");
  CTUI_TEST_ASSERT(f && f->nitems == 3 &&
                       eq(f->items[1].title, "version 0.49.1") &&
                       has(f->items[1].content, "<p>Release version 0.49.1") &&
                       f->items[1].date,
                   "GitHub releases: Atom's type=html content");
  ctui_wm_feed_free(f);

  f = feed_file("podcast.rss");
  CTUI_TEST_ASSERT(f && f->nitems == 3 && f->items[0].nenc == 1 &&
                       eq(f->items[0].enc[0].type, "audio/mpeg") &&
                       f->items[0].enc[0].length == 26191577 &&
                       has(f->items[0].enc[0].url, "default.mp3") &&
                       has(f->items[0].thumb, "simplecastcdn") &&
                       has(f->items[0].content, "<p>"),
                   "a podcast: the enclosure, itunes:image, content:encoded");
  ctui_wm_feed_free(f);

  f = feed_file("mastodon.rss");
  CTUI_TEST_ASSERT(f && f->nitems == 3 && !f->items[0].title &&
                       f->items[0].summary &&
                       eq(f->items[0].id, f->items[0].link),
                   "Mastodon: posts without titles");
  ctui_wm_feed_free(f);

  f = feed_file("jsonfeed.json");
  CTUI_TEST_ASSERT(f && f->kind == CTUI_WM_FEED_JSON && f->nitems == 2 &&
                       eq(f->title, "JSON Feed") &&
                       eq(f->items[0].title, "JSON Feed version 1.1") &&
                       has(f->items[0].content, "<p>") && f->items[0].date,
                   "JSON Feed");
  ctui_wm_feed_free(f);

  const char *more[] = {"hn.rss", "lobsters.rss"};
  for (size_t i = 0; i < sizeof more / sizeof *more; i++) {
    f = feed_file(more[i]);
    CTUI_TEST_ASSERT(f && f->nitems == 3 && f->items[2].link &&
                         f->items[2].title && f->items[2].date,
                     "%s: three items with link, title and date", more[i]);
    ctui_wm_feed_free(f);
  }
}

static void test_made_up_feeds(void) {
  CTUI_WM_FEED *f = feed_str(
      "<?xml version=\"1.0\" encoding=\"windows-1252\"?><rss><channel>"
      "<title>Caf\xe9</title><image><title>logo</title><link>x</link></image>"
      "<item><title><![CDATA[A <b>bold</b> \x93move\x94]]></title>"
      "<link>http://a/1</link></item><item><description>d</description>"
      "</item></channel></rss>",
      "utf-8");
  CTUI_TEST_ASSERT(
      f && eq(f->title, "Caf\xc3\xa9") && !f->link && f->nitems == 2 &&
          eq(f->items[0].title, "A bold \xe2\x80\x9cmove\xe2\x80\x9d") &&
          eq(f->items[0].id, "http://a/1") && eq(f->items[1].id, "") &&
          !f->items[1].date,
      "the document's declaration over the header's charset; "
      "the channel image's title/link not the feed's; a CDATA "
      "title's tags dropped; ids from links");
  ctui_wm_feed_free(f);

  f = feed_str("<feed xmlns=\"http://www.w3.org/2005/Atom\"><title "
               "type=\"html\">A &amp;lt;i&amp;gt;x</title><entry>"
               "<title type=\"text\">1 &lt; 2</title>"
               "<link rel=\"enclosure\" href=\"http://a/e.mp3\" "
               "type=\"audio/mpeg\" length=\"7\"/>"
               "<link href=\"http://a/p\"/><updated>2026-09-22T09:09:27Z"
               "</updated><author><name>N</name><email>e</email></author>"
               "<content type=\"text\">a\nb &amp; c</content>"
               "<summary type=\"xhtml\"><div>s<br/></div></summary>"
               "<source><title>not it</title></source></entry></feed>",
               NULL);
  CTUI_WM_FEED_ITEM *it = f && f->nitems ? &f->items[0] : NULL;
  CTUI_TEST_ASSERT(f && eq(f->title, "A <i>x") && it &&
                       eq(it->title, "1 < 2") && eq(it->link, "http://a/p") &&
                       it->nenc == 1 && it->enc[0].length == 7 &&
                       it->date == 1790068167 && eq(it->author, "N") &&
                       eq(it->content, "a<br>b &amp; c") &&
                       eq(it->summary, "<div>s<br/></div>"),
                   "Atom: text constructs (text escaped, html, xhtml raw), "
                   "an enclosure link, updated for a date, author's name, "
                   "source skipped");
  ctui_wm_feed_free(f);

  f = feed_str("{\"version\": \"https://jsonfeed.org/version/1.1\", "
               "\"items\": [{\"id\": 42, \"content_text\": \"<x>\", "
               "\"authors\": [{\"name\": \"A\"}], \"attachments\": [{\"url\": "
               "\"http://a/m.ogg\", \"mime_type\": \"audio/ogg\", "
               "\"size_in_bytes\": 9}]}]}",
               NULL);
  it = f && f->nitems ? &f->items[0] : NULL;
  CTUI_TEST_ASSERT(it && eq(it->id, "42") && eq(it->content, "&lt;x&gt;") &&
                       eq(it->author, "A") && it->nenc == 1 &&
                       it->enc[0].length == 9,
                   "JSON Feed: a number id, content_text escaped, authors, "
                   "attachments");
  ctui_wm_feed_free(f);

  const char *bad[] = {"", "<html><body>no</body></html>", "{\"a\": 1}",
                       "plain text", "<x"};
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    g_err[0] = '\0';
    f = feed_str(bad[i], NULL);
    CTUI_TEST_ASSERT(!f && !strcmp(g_err, "not a feed"),
                     "not a feed: refused, with why (%zu)", i);
    ctui_wm_feed_free(f);
  }
  f = feed_str("<rss><channel><item><title>cut", NULL);
  CTUI_TEST_ASSERT(f && f->nitems == 1 && eq(f->items[0].id, "cut"),
                   "a feed cut off: what came is read");
  ctui_wm_feed_free(f);
}

static void test_discovery(void) {
  const char *page =
      "<html><head><link rel=\"stylesheet\" href=\"s.css\">"
      "<LINK REL=\"Alternate\" TYPE=\"application/rss+xml\" title=\"RSS\" "
      "href=\"https://www.youtube.com/feeds/videos.xml?channel_id=U&amp;x\">"
      "<link rel=\"alternate\" type=\"text/html\" href=\"/other\">"
      "<link rel=\"alternate home\" type=\"application/atom+xml\" "
      "href=\"/atom.xml\"></head><body><link rel=\"alternate\" "
      "type=\"application/rss+xml\" href=\"/in-body\"></body></html>";
  char *urls[4];
  int n = ctui_wm_feed_links(page, strlen(page), urls, 4);
  CTUI_TEST_ASSERT(n == 2 &&
                       eq(urls[0], "https://www.youtube.com/feeds/"
                                   "videos.xml?channel_id=U&x") &&
                       eq(urls[1], "/atom.xml"),
                   "discovery: alternate feed links in the head, entities "
                   "decoded, relative ones as written");
  for (int i = 0; i < n; i++) {
    free(urls[i]);
  }
  n = ctui_wm_feed_links(page, strlen(page), urls, 1);
  CTUI_TEST_ASSERT(n == 1, "at most max");
  free(urls[0]);
}

/* --- the cache --- */

static char g_dir[64];

static void rm_dir(const char *dir) {
  DIR *d = opendir(dir);
  int fd = d ? dirfd(d) : -1;
  for (struct dirent *de; fd >= 0 && (de = readdir(d));) {
    if (strcmp(de->d_name, ".") && strcmp(de->d_name, "..")) {
      unlinkat(fd, de->d_name, 0);
    }
  }
  if (d) {
    closedir(d);
  }
  rmdir(dir);
}

static void test_cache(void) {
  char dir[128];
  snprintf(dir, sizeof dir, "%s/cache/web", g_dir);
  CTUI_WM_CACHED c = {
      .body = "hello", .len = 5, .fetched = 1000, .max_age = 60};
  snprintf(c.etag, sizeof c.etag, "\"v1\"");
  snprintf(c.type, sizeof c.type, "text/plain");
  CTUI_WM_CACHED got;
  CTUI_TEST_ASSERT(ctui_wm_cache_put(dir, "https://a/x", &c) == 0 &&
                       ctui_wm_cache_get(dir, "https://a/x", &got) == 1 &&
                       got.len == 5 && eq(got.body, "hello") &&
                       eq(got.etag, "\"v1\"") && !got.modified[0] &&
                       eq(got.type, "text/plain") && got.fetched == 1000 &&
                       got.max_age == 60,
                   "put (folders made), then got back whole");
  CTUI_TEST_ASSERT(
      ctui_wm_cache_fresh(&got, 1059) && !ctui_wm_cache_fresh(&got, 1060) &&
          !ctui_wm_cache_fresh(&(CTUI_WM_CACHED){.max_age = -1}, 0),
      "fresh for max-age seconds; never without one");
  ctui_wm_cache_cached_free(&got);
  CTUI_TEST_ASSERT(ctui_wm_cache_get(dir, "https://a/y", &got) == 0 &&
                       !got.body,
                   "another URL: a miss");
  snprintf(c.etag, sizeof c.etag, "a\nb");
  CTUI_TEST_ASSERT(ctui_wm_cache_put(dir, "https://a/z", &c) != 0,
                   "a line break in a field refused");

  /* a corrupt entry: the file for https://a/x cut short */
  DIR *d = opendir(dir);
  char name[64] = "";
  for (struct dirent *de; d && (de = readdir(d));) {
    if (strlen(de->d_name) == 16) {
      snprintf(name, sizeof name, "%s", de->d_name);
    }
  }
  if (d) {
    closedir(d);
  }
  char path[256];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  FILE *f = fopen(path, "w");
  if (f) {
    fputs("ctui-wm-cache 1\nhttps://a/x\n", f);
    fclose(f);
  }
  CTUI_TEST_ASSERT(ctui_wm_cache_get(dir, "https://a/x", &got) == 0,
                   "a cut entry: a miss");
  f = fopen(path, "w");
  if (f) {
    fputs("ctui-wm-cache 1\nhttps://a/x\n\"e\"\n\ntext/html\n5\n-1\n\nold", f);
    fclose(f);
  }
  CTUI_TEST_ASSERT(ctui_wm_cache_get(dir, "https://a/x", &got) == 1 &&
                       eq(got.body, "old") && eq(got.type, "text/html") &&
                       !got.where,
                   "an entry from before (version 1) still read");
  ctui_wm_cache_cached_free(&got);
  c.where = "https://b/moved";
  c.etag[0] = '\0';
  CTUI_TEST_ASSERT(ctui_wm_cache_put(dir, "https://a/w", &c) == 0 &&
                       ctui_wm_cache_get(dir, "https://a/w", &got) == 1 &&
                       eq(got.where, "https://b/moved") &&
                       eq(got.body, "hello"),
                   "where a redirect led kept with the entry");
  ctui_wm_cache_cached_free(&got);
  c.where = NULL;

  /* three entries used at different times; the oldest go first */
  char body[1000];
  memset(body, 'x', sizeof body);
  c = (CTUI_WM_CACHED){.body = body, .len = sizeof body};
  const char *urls[] = {"https://t/1", "https://t/2", "https://t/3"};
  rm_dir(dir);
  for (int i = 0; i < 3; i++) {
    ctui_wm_cache_put(dir, urls[i], &c);
    /* the one just put (the others are back in 1970 already) used at
     * 1000 + i */
    d = opendir(dir);
    int fd = d ? dirfd(d) : -1;
    for (struct dirent *de; fd >= 0 && (de = readdir(d));) {
      struct timespec ts[2] = {{0, UTIME_OMIT}, {1000 + i, 0}};
      struct stat st;
      if (strlen(de->d_name) == 16 && fstatat(fd, de->d_name, &st, 0) == 0 &&
          st.st_mtime > 100000) {
        utimensat(fd, de->d_name, ts, 0);
      }
    }
    if (d) {
      closedir(d);
    }
  }
  CTUI_TEST_ASSERT(ctui_wm_cache_trim(dir, 2500) == 1 &&
                       ctui_wm_cache_get(dir, urls[0], &got) == 0 &&
                       ctui_wm_cache_get(dir, urls[2], &got) == 1,
                   "trimmed to a size: the least recently used went");
  ctui_wm_cache_cached_free(&got);
  rm_dir(dir);
}

/* --- fetching, against a server on 127.0.0.1 --- */

static void reply(int c, const char *req) {
  char r[512];
  if (!strncmp(req, "GET /etag ", 10)) {
    snprintf(r, sizeof r, "%s",
             strstr(req, "If-None-Match: \"v1\"\r\n")
                 ? "HTTP/1.1 304 Not Modified\r\nETag: \"v1\"\r\n\r\n"
                 : "HTTP/1.1 200 OK\r\nETag: \"v1\"\r\nContent-Type: "
                   "text/plain\r\nContent-Length: 3\r\n\r\none");
  } else if (!strncmp(req, "GET /fresh ", 11)) {
    snprintf(r, sizeof r,
             "HTTP/1.1 200 OK\r\nCache-Control: public, max-age=3600\r\n"
             "Content-Length: 6\r\n\r\n%06d",
             (int)getpid() % 1000000);
  } else if (!strncmp(req, "GET /nostore ", 13)) {
    snprintf(r, sizeof r,
             "HTTP/1.1 200 OK\r\nCache-Control: no-store, "
             "max-age=60\r\nContent-Length: 2\r\n\r\nns");
  } else if (!strncmp(req, "GET /busy ", 10)) {
    snprintf(r, sizeof r,
             "HTTP/1.1 429 Too Many\r\nRetry-After: 7\r\n"
             "Content-Length: 0\r\n\r\n");
  } else if (!strncmp(req, "GET /hop ", 9)) {
    snprintf(r, sizeof r,
             "HTTP/1.1 302 Found\r\nLocation: /track?id=1\r\n"
             "Content-Length: 0\r\n\r\n");
  } else if (!strncmp(req, "GET /go ", 8)) {
    snprintf(r, sizeof r,
             "HTTP/1.1 302 Found\r\nLocation: /land?utm_source=x&k=1\r\n"
             "Content-Length: 0\r\n\r\n");
  } else if (!strncmp(req, "GET /track", 10)) {
    snprintf(r, sizeof r,
             "HTTP/1.1 200 OK\r\nContent-Length: 7\r\n\r\ntracked");
  } else if (!strncmp(req, "GET /land", 9)) {
    /* the address it was asked as, then what the request said it was */
    const char *ua = strstr(req, "\r\nUser-Agent: ");
    const char *al = strstr(req, "\r\nAccept-Language: ");
    snprintf(r, sizeof r, "HTTP/1.1 200 OK\r\n\r\n%.*s|%.*s|%.*s",
             (int)strcspn(req + 4, " "), req + 4,
             ua ? (int)strcspn(ua + 14, "\r") : 0, ua ? ua + 14 : "",
             al ? (int)strcspn(al + 19, "\r") : 0, al ? al + 19 : "");
  } else if (!strncmp(req, "POST /echo ", 11)) {
    const char *b = strstr(req, "\r\n\r\n");
    snprintf(r, sizeof r, "HTTP/1.1 200 OK\r\n\r\n%s", b ? b + 4 : "");
  } else {
    /* /slow */
    sleep(1);
    snprintf(r, sizeof r, "HTTP/1.1 200 OK\r\n\r\nslow");
  }
  send(c, r, strlen(r), MSG_NOSIGNAL);
}

static void serve(int ls) {
  signal(SIGCHLD, SIG_IGN);
  for (;;) {
    int c = accept(ls, NULL, NULL);
    if (c < 0) {
      _exit(0);
    }
    /* a child per connection: the workers' requests at once */
    if (fork() == 0) {
      char req[4096];
      size_t n = 0;
      ssize_t r;
      while (n < sizeof req - 1 &&
             (r = recv(c, req + n, sizeof req - 1 - n, 0)) > 0) {
        n += (size_t)r;
        req[n] = '\0';
        char *h = strstr(req, "\r\n\r\n");
        if (h && (strncmp(req, "POST", 4) || strlen(h) > 4)) {
          break;
        }
      }
      reply(c, req);
      close(c);
      _exit(0);
    }
    close(c);
  }
}

/* the next result, waited for through the fd (up to ms): 1, or 0 */
static int wait_take(CTUI_WM_FETCH *f, CTUI_WM_FETCHED *r, int ms) {
  struct pollfd p = {.fd = ctui_wm_fetch_fd(f), .events = POLLIN};
  for (long end = ctui_wm_net_now() + ms; ctui_wm_net_now() < end;) {
    if (ctui_wm_fetch_take(f, r)) {
      return 1;
    }
    poll(&p, 1, (int)(end - ctui_wm_net_now()));
  }
  return 0;
}

/* url fetched (through the cache or not) and waited for */
static int fetch1(CTUI_WM_FETCH *f, const char *url, int cache,
                  CTUI_WM_FETCHED *r) {
  CTUI_WM_HTTP_REQ req = {.url = url, .timeout_ms = 3000};
  memset(r, 0, sizeof *r);
  unsigned id = ctui_wm_fetch_get(f, &req, cache, (void *)url);
  return id && wait_take(f, r, 4000) && r->id == id && r->ctx == url;
}

static const CTUI_WM_NET_OPS NET = {.http = ctui_wm_net_http,
                                    .header = ctui_wm_http_reply_header};

/* a page's requests (fetch_judged()): said as a browser, each redirect
 * judged by the lists it was asked under */
static void test_judged(int port) {
  CTUI_WM_FETCH *f = ctui_wm_fetch_new(&NET, 2, NULL);
  CTUI_WM_FILTER *lists = ctui_wm_filter_new();
  static const char RULES[] = "/track^\n$removeparam=utm_source\n";
  ctui_wm_filter_add(lists, RULES, sizeof RULES - 1, "test", NULL);
  char url[128], want[128], page[64];
  snprintf(page, sizeof page, "http://127.0.0.1:%d/", port);
  CTUI_WM_FETCH_JUDGE j = {
      .filter = lists, .page = page, .type = CTUI_WM_FILTER_IMAGE};
  CTUI_WM_HTTP_REQ req = {.url = url, .timeout_ms = 3000};
  CTUI_WM_FETCHED r = {0};

  snprintf(url, sizeof url, "http://127.0.0.1:%d/hop", port);
  snprintf(want, sizeof want, "http://127.0.0.1:%d/track?id=1", port);
  unsigned id = ctui_wm_fetch_judged(f, &req, 0, NULL, &j, NULL);
  CTUI_TEST_ASSERT(
      id && wait_take(f, &r, 4000) && r.id == id && r.status == 0 && !r.body &&
          r.blocked && !strcmp(r.blocked, want) &&
          strstr(r.blocked_why, "/track^") && strstr(r.err, "blocked"),
      "a redirect to a blocked address: not followed, the hop "
      "and its rule said");
  ctui_wm_fetched_free(&r);

  /* the app reads its lists anew meanwhile: the request keeps its own */
  snprintf(url, sizeof url, "http://127.0.0.1:%d/go", port);
  j.type = CTUI_WM_FILTER_DOCUMENT;
  j.page = NULL;
  id = ctui_wm_fetch_judged(f, &req, 0, "", &j, NULL);
  ctui_wm_filter_free(lists);
  CTUI_TEST_ASSERT(
      id && wait_take(f, &r, 4000) && r.id == id && r.status == 200 &&
          !r.blocked && r.body &&
          !strncmp(r.body, "/land?k=1|Mozilla/5.0 (X11; Linux", 33) &&
          strstr(r.body, "|en-US,en;q=0.5"),
      "a redirect's tracking parameters taken off before it's "
      "asked; a browser's agent and language, the lists held "
      "past the app's");
  ctui_wm_fetched_free(&r);

  CTUI_WM_HTTP_REQ own = {.url = url, .timeout_ms = 3000};
  id = ctui_wm_fetch_get(f, &own, 0, NULL);
  CTUI_TEST_ASSERT(id && wait_take(f, &r, 4000) && r.status == 200 && r.body &&
                       strstr(r.body, "utm_source=x") &&
                       strstr(r.body, "|ctui-wm|") &&
                       !strcmp(r.body + strlen(r.body) - 1, "|"),
                   "fetch_get(): ours -- no judge, our agent, no language");
  ctui_wm_fetched_free(&r);
  ctui_wm_fetch_free(f);
}

static void test_fetch(void) {
  int ls = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a = {.sin_family = AF_INET,
                          .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  socklen_t alen = sizeof a;
  CTUI_TEST_ASSERT(ls >= 0 && bind(ls, (struct sockaddr *)&a, sizeof a) == 0 &&
                       listen(ls, 16) == 0 &&
                       getsockname(ls, (struct sockaddr *)&a, &alen) == 0,
                   "a local server");
  if (ls < 0) {
    return;
  }
  pid_t pid = fork();
  if (pid == 0) {
    serve(ls);
  }
  close(ls);
  int port = ntohs(a.sin_port);
  char dir[128], u[8][96];
  snprintf(dir, sizeof dir, "%s/fetch", g_dir);
  const char *paths[] = {"etag", "fresh", "nostore", "busy", "slow", "echo"};
  for (int i = 0; i < 6; i++) {
    snprintf(u[i], sizeof u[i], "http://127.0.0.1:%d/%s", port, paths[i]);
  }
  CTUI_WM_FETCH *f = ctui_wm_fetch_new(&NET, 4, dir);
  CTUI_WM_FETCHED r, r2;
  CTUI_TEST_ASSERT(f && fetch1(f, u[0], 1, &r) && r.status == 200 &&
                       eq(r.body, "one") && eq(r.type, "text/plain") &&
                       r.from == CTUI_WM_FETCH_NET,
                   "fetched from the net, the result back through the fd");
  ctui_wm_fetched_free(&r);
  CTUI_TEST_ASSERT(fetch1(f, u[0], 1, &r) && r.status == 200 &&
                       eq(r.body, "one") && r.from == CTUI_WM_FETCH_CACHED,
                   "again: revalidated by its ETag, the 304's body the "
                   "cache's");
  ctui_wm_fetched_free(&r);

  CTUI_TEST_ASSERT(fetch1(f, u[1], 1, &r) && fetch1(f, u[1], 1, &r2) &&
                       r.from == CTUI_WM_FETCH_NET &&
                       r2.from == CTUI_WM_FETCH_CACHED && eq(r.body, r2.body),
                   "max-age: fresh, answered without asking");
  ctui_wm_fetched_free(&r);
  ctui_wm_fetched_free(&r2);
  CTUI_TEST_ASSERT(fetch1(f, u[1], 0, &r) && r.from == CTUI_WM_FETCH_NET,
                   "the cache only where the request asks for it");
  ctui_wm_fetched_free(&r);
  CTUI_TEST_ASSERT(fetch1(f, u[2], 1, &r) && fetch1(f, u[2], 1, &r2) &&
                       r2.from == CTUI_WM_FETCH_NET,
                   "no-store: never kept");
  ctui_wm_fetched_free(&r);
  ctui_wm_fetched_free(&r2);
  /* on "localhost": the 429 leaves that host alone, 127.0.0.1 goes on */
  char busy[96], other[96];
  snprintf(busy, sizeof busy, "http://localhost:%d/busy", port);
  snprintf(other, sizeof other, "http://localhost:%d/nostore", port);
  CTUI_TEST_ASSERT(fetch1(f, busy, 1, &r) && r.status == 429 &&
                       r.retry_after == 7,
                   "a 429's Retry-After");
  ctui_wm_fetched_free(&r);
  long t429 = ctui_wm_net_now();
  CTUI_TEST_ASSERT(fetch1(f, other, 0, &r) && r.status == 429 &&
                       r.retry_after >= 6 && r.retry_after <= 7 && r.err[0] &&
                       ctui_wm_net_now() - t429 < 500,
                   "its host left alone meanwhile: 429 at once, the wait "
                   "left (%lld s)",
                   r.retry_after);
  ctui_wm_fetched_free(&r);
  CTUI_TEST_ASSERT(fetch1(f, u[2], 0, &r) && r.status == 200,
                   "another host isn't");
  ctui_wm_fetched_free(&r);

  CTUI_WM_HTTP_REQ post = {.method = "POST",
                           .url = u[5],
                           .content_type = "text/plain",
                           .body = "k=v",
                           .body_len = 3,
                           .timeout_ms = 3000};
  unsigned pid_post = ctui_wm_fetch_get(f, &post, 0, NULL);
  CTUI_TEST_ASSERT(pid_post && wait_take(f, &r, 4000) && eq(r.body, "k=v"),
                   "a POST, its body copied at the call");
  ctui_wm_fetched_free(&r);

  /* cancelled: queued behind nothing, it's running when cancelled */
  CTUI_WM_HTTP_REQ slow = {.url = u[4], .timeout_ms = 3000};
  unsigned sid = ctui_wm_fetch_get(f, &slow, 0, NULL);
  ctui_wm_fetch_cancel(f, sid);
  CTUI_TEST_ASSERT(ctui_wm_fetch_pending(f) == 0 && fetch1(f, u[2], 0, &r) &&
                       eq(r.body, "ns") && !wait_take(f, &r2, 1500),
                   "a cancelled request's result never comes");
  ctui_wm_fetched_free(&r);

  /* eight at once on four workers: all back, each with its own ctx */
  CTUI_WM_HTTP_REQ many = {.url = u[4], .timeout_ms = 3000};
  int seen = 0;
  long t0 = ctui_wm_net_now();
  for (long i = 0; i < 8; i++) {
    ctui_wm_fetch_get(f, &many, 0, (void *)(i + 1));
  }
  for (int i = 0; i < 8 && wait_take(f, &r, 4000); i++) {
    seen |= r.status == 200 && eq(r.body, "slow") ? 1 << ((long)r.ctx - 1) : 0;
    ctui_wm_fetched_free(&r);
  }
  long took = ctui_wm_net_now() - t0;
  CTUI_TEST_ASSERT(seen == 0xff && took < 3500 && ctui_wm_fetch_pending(f) == 0,
                   "eight slow ones on four workers: two rounds (%ld ms)",
                   took);

  /* paced: a 400 ms gap on 127.0.0.1, none on localhost (the 429's wait
   * isn't over: a fresh cache copy still answers there) */
  ctui_wm_fetch_pace(f, "127.0.0.1:" /* no such host */, 5000);
  char host[64];
  snprintf(host, sizeof host, "127.0.0.1:%d", port);
  ctui_wm_fetch_pace(f, host, 400);
  t0 = ctui_wm_net_now();
  for (int i = 0; i < 3; i++) {
    CTUI_WM_HTTP_REQ q = {.url = u[2], .timeout_ms = 3000};
    ctui_wm_fetch_get(f, &q, 0, NULL);
  }
  CTUI_WM_HTTP_REQ fr = {.url = u[1], .timeout_ms = 3000};
  unsigned fid = ctui_wm_fetch_get(f, &fr, 1, NULL);
  long fresh_at = -1;
  int ok = 0;
  for (int i = 0; i < 4 && wait_take(f, &r, 3000); i++) {
    if (r.id == fid) {
      fresh_at = ctui_wm_net_now() - t0;
    } else {
      ok += r.status == 200;
    }
    ctui_wm_fetched_free(&r);
  }
  took = ctui_wm_net_now() - t0;
  CTUI_TEST_ASSERT(ok == 3 && took >= 790 && took < 2000,
                   "three to a host with a 400 ms gap: 800 ms (%ld ms)", took);
  CTUI_TEST_ASSERT(fresh_at >= 0 && fresh_at < 300,
                   "a fresh cache copy doesn't wait for the host (%ld ms)",
                   fresh_at);
  char h[64];
  CTUI_TEST_ASSERT(ctui_wm_fetch_host("https://u:p@Example.ORG:8443/x?y", h,
                                      sizeof h) == 0 &&
                       eq(h, "example.org:8443") &&
                       ctui_wm_fetch_host("https://a.b#f", h, sizeof h) == 0 &&
                       eq(h, "a.b") &&
                       ctui_wm_fetch_host("mailto:x@y", h, sizeof h) != 0,
                   "a URL's host: lower case, the port kept, userinfo gone");
  ctui_wm_fetch_pace(f, host, 0);

  test_judged(port);
  /* the server gone: the cached one still answers, marked stale */
  kill(pid, SIGKILL);
  waitpid(pid, NULL, 0);
  CTUI_TEST_ASSERT(fetch1(f, u[0], 1, &r) && r.from == CTUI_WM_FETCH_STALE &&
                       eq(r.body, "one") && r.err[0],
                   "the net failing: the cache's copy, stale, with why");
  ctui_wm_fetched_free(&r);
  CTUI_TEST_ASSERT(fetch1(f, u[2], 1, &r) && r.status == 0 && !r.body &&
                       r.err[0],
                   "nothing cached: status 0, with why");
  ctui_wm_fetch_free(f);

  /* a file:// URL: the file read, never cached */
  f = ctui_wm_fetch_new(&NET, 1, dir);
  char path[256], url[300];
  snprintf(path, sizeof path, "%s/local.csv", g_dir);
  FILE *lf = fopen(path, "w");
  if (lf) {
    fputs("a,b\n", lf);
    fclose(lf);
  }
  snprintf(url, sizeof url, "file://%s", path);
  CTUI_TEST_ASSERT(fetch1(f, url, 1, &r) && r.status == 200 &&
                       eq(r.body, "a,b\n") && r.len == 4 &&
                       r.from == CTUI_WM_FETCH_NET,
                   "file://: the file read");
  ctui_wm_fetched_free(&r);
  remove(path);
  CTUI_TEST_ASSERT(fetch1(f, url, 1, &r) && r.status == 404 && !r.body &&
                       r.err[0],
                   "file://: gone: 404 (nothing cached of it)");
  ctui_wm_fetched_free(&r);
  ctui_wm_fetch_free(f);

  /* freed with a request running: it runs out on its own */
  f = ctui_wm_fetch_new(&NET, 1, NULL);
  ctui_wm_fetch_get(f, &slow, 0, NULL);
  ctui_wm_fetch_free(f);
  CTUI_TEST_ASSERT(1, "freed with a request running: no wait, no crash");
  rm_dir(dir);
}

/* --- the newest items only --- */

static void test_keep_newest(void) {
  /* dates out of order, two equal, one without */
  const char *rss =
      "<rss><channel><title>T</title>"
      "<item><guid>a</guid><pubDate>Tue, 22 Sep 2026 09:00:00 GMT</pubDate>"
      "</item>"
      "<item><guid>b</guid></item>"
      "<item><guid>c</guid><pubDate>Thu, 24 Sep 2026 09:00:00 GMT</pubDate>"
      "</item>"
      "<item><guid>d</guid><pubDate>Mon, 21 Sep 2026 09:00:00 GMT</pubDate>"
      "</item>"
      "<item><guid>e</guid><pubDate>Tue, 22 Sep 2026 09:00:00 GMT</pubDate>"
      "</item>"
      "</channel></rss>";
  CTUI_WM_FEED *f =
      ctui_wm_feed_parse_max(rss, strlen(rss), NULL, 3, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(f && f->nitems == 3 && eq(f->items[0].id, "a") &&
                       eq(f->items[1].id, "c") && eq(f->items[2].id, "e"),
                   "RSS, max 3: the newest three kept in the feed's order "
                   "(undated and oldest gone)");
  ctui_wm_feed_free(f);
  f = ctui_wm_feed_parse_max(rss, strlen(rss), NULL, 0, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(f && f->nitems == 5, "max 0: all of them");
  ctui_wm_feed_free(f);
  const char *json =
      "{\"version\":\"https://jsonfeed.org/version/1.1\",\"items\":["
      "{\"id\":\"1\",\"date_published\":\"2026-09-20T00:00:00Z\"},"
      "{\"id\":\"2\",\"date_published\":\"2026-09-25T00:00:00Z\"},"
      "{\"id\":\"3\",\"date_published\":\"2026-09-23T00:00:00Z\"}]}";
  f = ctui_wm_feed_parse_max(json, strlen(json), NULL, 2, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(f && f->nitems == 2 && eq(f->items[0].id, "2") &&
                       eq(f->items[1].id, "3"),
                   "JSON Feed, max 2: the two newest");
  ctui_wm_feed_free(f);
}

/* --- downloads --- */

#define DL_SIZE 100000

static unsigned char dl_byte(long i) { return (unsigned char)(i * 7 % 251); }

static void dl_send(int c, long from, long to, int trickle) {
  unsigned char b[1000];
  for (long i = from; i < to;) {
    long n = to - i < (long)sizeof b ? to - i : (long)sizeof b;
    for (long k = 0; k < n; k++) {
      b[k] = dl_byte(i + k);
    }
    if (send(c, b, (size_t)n, MSG_NOSIGNAL) != n) {
      return;
    }
    i += n;
    if (trickle) {
      nanosleep(&(struct timespec){0, 20000000}, NULL);
    }
  }
}

/* /media (Range honoured), /cut (40000 of it, then closed; its Range
 * honoured), /norange (always all of it), /trickle (slowly), else 404 */
static void dl_reply(int c, const char *req) {
  const char *rg = strstr(req, "Range: bytes=");
  long from = rg ? strtol(rg + 13, NULL, 10) : 0;
  int media = !strncmp(req, "GET /media ", 11),
      cut = !strncmp(req, "GET /cut ", 9),
      norange = !strncmp(req, "GET /norange ", 13),
      trickle = !strncmp(req, "GET /trickle ", 13);
  char h[256];
  if (!media && !cut && !norange && !trickle) {
    snprintf(h, sizeof h,
             "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
    send(c, h, strlen(h), MSG_NOSIGNAL);
    return;
  }
  if (norange) {
    from = 0;
  }
  if (from >= DL_SIZE) {
    snprintf(h, sizeof h,
             "HTTP/1.1 416 Range Not Satisfiable\r\n"
             "Content-Length: 0\r\n\r\n");
    send(c, h, strlen(h), MSG_NOSIGNAL);
    return;
  }
  if (from > 0) {
    snprintf(h, sizeof h,
             "HTTP/1.1 206 Partial\r\nContent-Type: audio/mpeg\r\n"
             "Content-Range: bytes %ld-%d/%d\r\nContent-Length: %ld\r\n\r\n",
             from, DL_SIZE - 1, DL_SIZE, DL_SIZE - from);
  } else {
    snprintf(h, sizeof h,
             "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\n"
             "Content-Length: %d\r\n\r\n",
             DL_SIZE);
  }
  send(c, h, strlen(h), MSG_NOSIGNAL);
  dl_send(c, from, cut && !from ? 40000 : DL_SIZE, trickle);
}

static void dl_serve(int ls) {
  signal(SIGCHLD, SIG_IGN);
  for (;;) {
    int c = accept(ls, NULL, NULL);
    if (c < 0) {
      _exit(0);
    }
    if (fork() == 0) {
      char req[4096];
      size_t n = 0;
      ssize_t r;
      while (n < sizeof req - 1 &&
             (r = recv(c, req + n, sizeof req - 1 - n, 0)) > 0) {
        n += (size_t)r;
        req[n] = '\0';
        if (strstr(req, "\r\n\r\n")) {
          break;
        }
      }
      dl_reply(c, req);
      close(c);
      _exit(0);
    }
    close(c);
  }
}

/* path holds the whole of /media's body */
static int dl_whole(const char *path) {
  FILE *fp = fopen(path, "rb");
  if (!fp) {
    return 0;
  }
  long i = 0;
  int ok = 1;
  for (int ch; (ch = fgetc(fp)) != EOF; i++) {
    ok &= (unsigned char)ch == dl_byte(i);
  }
  fclose(fp);
  return ok && i == DL_SIZE;
}

static long long file_size(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 ? (long long)st.st_size : -1;
}

static const CTUI_WM_NET_OPS NET_DL = {.http = ctui_wm_net_http,
                                       .header = ctui_wm_http_reply_header,
                                       .http_stream = ctui_wm_net_http_stream};

/* url downloaded into path and waited for */
static int down1(CTUI_WM_FETCH *f, const char *url, const char *path,
                 CTUI_WM_FETCHED *r) {
  CTUI_WM_HTTP_REQ req = {.url = url, .timeout_ms = 3000};
  memset(r, 0, sizeof *r);
  unsigned id = ctui_wm_fetch_download(f, &req, path, (void *)path);
  return id && wait_take(f, r, 6000) && r->id == id && r->ctx == path;
}

static void test_download(void) {
  int ls = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a = {.sin_family = AF_INET,
                          .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  socklen_t alen = sizeof a;
  CTUI_TEST_ASSERT(ls >= 0 && bind(ls, (struct sockaddr *)&a, sizeof a) == 0 &&
                       listen(ls, 16) == 0 &&
                       getsockname(ls, (struct sockaddr *)&a, &alen) == 0,
                   "a local server for downloads");
  if (ls < 0) {
    return;
  }
  pid_t pid = fork();
  if (pid == 0) {
    dl_serve(ls);
  }
  close(ls);
  int port = ntohs(a.sin_port);
  char u[5][96], path[256], part[264];
  const char *names[] = {"media", "cut", "norange", "trickle", "missing"};
  for (int i = 0; i < 5; i++) {
    snprintf(u[i], sizeof u[i], "http://127.0.0.1:%d/%s", port, names[i]);
  }
  snprintf(path, sizeof path, "%s/ep.mp3", g_dir);
  snprintf(part, sizeof part, "%s.part", path);
  CTUI_WM_FETCH *f = ctui_wm_fetch_new(&NET_DL, 2, NULL);
  CTUI_WM_FETCHED r;

  CTUI_TEST_ASSERT(f && down1(f, u[0], path, &r) && r.status == 200 &&
                       !r.body && r.len == DL_SIZE && dl_whole(path) &&
                       file_size(part) < 0 && eq(r.type, "audio/mpeg"),
                   "downloaded into the file, whole, no .part left");
  remove(path);

  CTUI_TEST_ASSERT(down1(f, u[1], path, &r) && r.status == 0 && r.err[0] &&
                       file_size(path) < 0 && file_size(part) == 40000,
                   "cut short: an error, the .part kept (%s)", r.err);
  CTUI_TEST_ASSERT(down1(f, u[1], path, &r) && r.status == 200 &&
                       dl_whole(path) && file_size(part) < 0,
                   "again: resumed with a Range from the .part, whole");
  remove(path);

  /* a .part the server won't resume: started over */
  FILE *fp = fopen(part, "wb");
  if (fp) {
    fputs("junk", fp);
    fclose(fp);
  }
  CTUI_TEST_ASSERT(down1(f, u[2], path, &r) && r.status == 200 &&
                       dl_whole(path),
                   "no Range support: the .part started over");
  remove(path);

  CTUI_TEST_ASSERT(down1(f, u[4], path, &r) && r.status == 404 &&
                       file_size(path) < 0 && file_size(part) < 0,
                   "a 404: its status, nothing written");

  /* progress while it runs, then cancelled: the .part stays */
  CTUI_WM_HTTP_REQ tr = {.url = u[3], .timeout_ms = 3000};
  unsigned id = ctui_wm_fetch_download(f, &tr, path, NULL);
  long long got = 0, total = 0;
  for (int i = 0;
       i < 100 && (ctui_wm_fetch_progress(f, id, &got, &total), got < 20000);
       i++) {
    nanosleep(&(struct timespec){0, 20000000}, NULL);
  }
  CTUI_TEST_ASSERT(got >= 20000 && got < DL_SIZE && total == DL_SIZE,
                   "its progress while it runs (%lld of %lld)", got, total);
  ctui_wm_fetch_cancel(f, id);
  for (int i = 0; i < 100 && ctui_wm_fetch_progress(f, id, &got, &total); i++) {
    nanosleep(&(struct timespec){0, 20000000}, NULL);
  }
  long long kept = file_size(part);
  CTUI_TEST_ASSERT(!ctui_wm_fetch_progress(f, id, &got, &total) &&
                       kept >= 20000 && kept < DL_SIZE && file_size(path) < 0 &&
                       !wait_take(f, &r, 300),
                   "cancelled: stops, no result, the .part kept (%lld)", kept);
  CTUI_TEST_ASSERT(down1(f, u[0], path, &r) && r.status == 200 &&
                       dl_whole(path),
                   "resumed from a cancelled one's .part");
  remove(path);

  /* a GET's progress too (a page view's progress bar) */
  CTUI_WM_HTTP_REQ gr = {.url = u[3], .timeout_ms = 3000, .max = 1u << 20};
  id = ctui_wm_fetch_get(f, &gr, 0, NULL);
  got = total = 0;
  for (int i = 0;
       i < 100 && (ctui_wm_fetch_progress(f, id, &got, &total), got < 20000);
       i++) {
    nanosleep(&(struct timespec){0, 20000000}, NULL);
  }
  CTUI_TEST_ASSERT(got >= 20000 && got < DL_SIZE && total == DL_SIZE,
                   "a GET's progress while it comes (%lld of %lld)", got,
                   total);
  CTUI_TEST_ASSERT(wait_take(f, &r, 6000) && r.id == id && r.status == 200 &&
                       r.len == DL_SIZE &&
                       !ctui_wm_fetch_progress(f, id, &got, &total),
                   "... then all of it, and no progress once it's taken");
  ctui_wm_fetched_free(&r);
  CTUI_TEST_ASSERT(
      !ctui_wm_fetch_download(
          f, &(CTUI_WM_HTTP_REQ){.url = "file:///etc/hosts"}, path, NULL),
      "file:// isn't downloaded");
  ctui_wm_fetch_free(f);
  kill(pid, SIGKILL);
  waitpid(pid, NULL, 0);
}

/* --- work jobs --- */

/* a net whose requests wait until g_held opens (a worker kept busy) */
static int g_held[2];
static int held_http(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                     char *err, size_t err_cap) {
  (void)req;
  (void)rep;
  char c;
  struct pollfd p = {.fd = g_held[0], .events = POLLIN};
  poll(&p, 1, 3000);
  (void)!read(g_held[0], &c, 1);
  snprintf(err, err_cap, "held");
  return -1;
}
static const CTUI_WM_NET_OPS HELD = {.http = held_http};

static atomic_int g_dropped;
static void work_double(void *arg) { *(long *)arg *= 2; }
static void work_slow(void *arg) {
  (void)arg;
  struct timespec ts = {0, 200 * 1000000};
  nanosleep(&ts, NULL);
}
static void work_drop(void *arg) {
  atomic_fetch_add(&g_dropped, 1);
  free(arg);
}

static long *num(long v) {
  long *n = malloc(sizeof *n);
  *n = v;
  return n;
}

/* a job run on the work thread, its result taken like a request's, in
 * order; not held up by a busy net worker; one not taken dropped */
static void test_work(void) {
  CTUI_TEST_ASSERT(pipe(g_held) == 0, "a pipe");
  CTUI_WM_FETCH *f = ctui_wm_fetch_new(&HELD, 1, NULL);
  CTUI_WM_HTTP_REQ req = {.url = "http://held.test/", .timeout_ms = 3000};
  unsigned net = ctui_wm_fetch_get(f, &req, 0, NULL);
  unsigned id[3];
  for (long i = 0; i < 3; i++) {
    id[i] = ctui_wm_fetch_work(f, work_double, work_drop, num(i + 1),
                               (void *)(i + 10));
  }
  long got[3] = {0};
  int order = 1, n = 0;
  CTUI_WM_FETCHED r;
  for (; n < 3 && wait_take(f, &r, 2000); n++) {
    order &= r.id == id[n] && r.ctx == (void *)(long)(n + 10) &&
             r.status == 200 && r.work;
    got[n] = r.work ? *(long *)r.work : 0;
    ctui_wm_fetched_free(&r); /* not taken: dropped */
  }
  CTUI_TEST_ASSERT(net && n == 3 && order && got[0] == 2 && got[1] == 4 &&
                       got[2] == 6 && atomic_load(&g_dropped) == 3,
                   "three jobs run (2 4 6), back in order with their ctx "
                   "while the net worker is held; each one's arg dropped "
                   "by fetched_free (%d)",
                   atomic_load(&g_dropped));
  (void)!write(g_held[1], "x", 1);
  CTUI_TEST_ASSERT(wait_take(f, &r, 3000) && r.id == net && !r.work,
                   "the request after, without a job's arg");
  ctui_wm_fetched_free(&r);

  /* taken: the arg the taker's */
  long *mine = num(5);
  unsigned k = ctui_wm_fetch_work(f, work_double, work_drop, mine, NULL);
  CTUI_TEST_ASSERT(k && wait_take(f, &r, 2000) && r.work == mine && *mine == 10,
                   "a result's arg taken");
  r.work = NULL;
  ctui_wm_fetched_free(&r);
  CTUI_TEST_ASSERT(atomic_load(&g_dropped) == 3, "taken: not dropped");
  free(mine);

  /* one running, one queued, both cancelled: neither comes, both dropped */
  atomic_store(&g_dropped, 0);
  unsigned a = ctui_wm_fetch_work(f, work_slow, work_drop, num(0), NULL);
  unsigned b = ctui_wm_fetch_work(f, work_slow, work_drop, num(0), NULL);
  struct timespec ts = {0, 50 * 1000000};
  nanosleep(&ts, NULL);
  long long g = -1, t = -1;
  int queued = ctui_wm_fetch_progress(f, b, &g, &t);
  ctui_wm_fetch_cancel(f, a);
  ctui_wm_fetch_cancel(f, b);
  CTUI_TEST_ASSERT(queued && g == 0 && ctui_wm_fetch_pending(f) == 0 &&
                       !wait_take(f, &r, 500) && atomic_load(&g_dropped) == 2,
                   "cancelled while running and while queued: no result, "
                   "both dropped (%d)",
                   atomic_load(&g_dropped));

  /* freed with one running and one queued: both dropped, the running one
   * once it's done */
  atomic_store(&g_dropped, 0);
  ctui_wm_fetch_work(f, work_slow, work_drop, num(0), NULL);
  ctui_wm_fetch_work(f, work_slow, work_drop, num(0), NULL);
  nanosleep(&ts, NULL);
  ctui_wm_fetch_free(f);
  for (int i = 0; i < 100 && atomic_load(&g_dropped) < 2; i++) {
    nanosleep(&ts, NULL);
  }
  CTUI_TEST_ASSERT(atomic_load(&g_dropped) == 2,
                   "the fetcher freed: both dropped (%d)",
                   atomic_load(&g_dropped));
  close(g_held[0]);
  close(g_held[1]);
}

int main(void) {
  ctui_log_init(E_ERR);
  snprintf(g_dir, sizeof g_dir, "/tmp/ctui-web-test-XXXXXX");
  if (!mkdtemp(g_dir)) {
    return 1;
  }
  test_xml();
  test_charset();
  test_dates();
  test_real_feeds();
  test_made_up_feeds();
  test_discovery();
  test_cache();
  test_fetch();
  test_keep_newest();
  test_download();
  test_work();
  char cache[128];
  snprintf(cache, sizeof cache, "%s/cache", g_dir);
  rmdir(cache);
  rmdir(g_dir);
  return ctui_test_summary();
}
