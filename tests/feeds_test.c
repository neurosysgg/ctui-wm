/* ctui-feeds' logic (apps/feeds) and src/web/url.c: URLs joined (RFC
 * 3986's own examples), what's typed to add a feed, the state (the
 * subscriptions, a fetch merged in, flags, trimming, two processes saving
 * one feed, reloading), OPML both ways, the add steps (a feed, a page
 * naming one, neither) and a fetch's result merged (failed, 404, stale);
 * i3's pieces: the schedule (back-off, Retry-After) kept in the files,
 * another process's writes told apart from ours, the subscriptions
 * reloaded, items shed, the folder's notices; the feed sources: a
 * service's URLs resolved and its lists read (GitHub, on recorded
 * replies: tests/data/svc/), lists kept (added with some unticked, synced:
 * new ones subscribed, lost ones marked, dismissed ones left alone,
 * another process's changes noticed). */
#define _POSIX_C_SOURCE 200809L

#include "feeds/lists.h"
#include "feeds/media.h"
#include "feeds/notice.h"
#include "feeds/refresh.h"
#include "feeds/store.h"
#include "feeds/svc.h"
#include "web/url.h"

#include "ctui.h"
#include "ctui_test.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static char g_dir[128];
static char g_err[512];

static void test_join(void) {
  static const char *base = "http://a/b/c/d;p?q";
  static const char *cases[][2] = {
      /* RFC 3986 5.4.1 */
      {"g:h", "g:h"},
      {"g", "http://a/b/c/g"},
      {"./g", "http://a/b/c/g"},
      {"g/", "http://a/b/c/g/"},
      {"/g", "http://a/g"},
      {"//g", "http://g"},
      {"?y", "http://a/b/c/d;p?y"},
      {"g?y", "http://a/b/c/g?y"},
      {"#s", "http://a/b/c/d;p?q#s"},
      {"g#s", "http://a/b/c/g#s"},
      {"g?y#s", "http://a/b/c/g?y#s"},
      {";x", "http://a/b/c/;x"},
      {"g;x", "http://a/b/c/g;x"},
      {"", "http://a/b/c/d;p?q"},
      {".", "http://a/b/c/"},
      {"./", "http://a/b/c/"},
      {"..", "http://a/b/"},
      {"../", "http://a/b/"},
      {"../g", "http://a/b/g"},
      {"../..", "http://a/"},
      {"../../", "http://a/"},
      {"../../g", "http://a/g"},
      /* 5.4.2 */
      {"../../../g", "http://a/g"},
      {"../../../../g", "http://a/g"},
      {"/./g", "http://a/g"},
      {"/../g", "http://a/g"},
      {"g.", "http://a/b/c/g."},
      {".g", "http://a/b/c/.g"},
      {"g..", "http://a/b/c/g.."},
      {"..g", "http://a/b/c/..g"},
      {"./../g", "http://a/b/g"},
      {"./g/.", "http://a/b/c/g/"},
      {"g/./h", "http://a/b/c/g/h"},
      {"g/../h", "http://a/b/c/h"},
      {"g;x=1/./y", "http://a/b/c/g;x=1/y"},
      {"g;x=1/../y", "http://a/b/c/y"},
      {"g?y/./x", "http://a/b/c/g?y/./x"},
      {"g#s/../x", "http://a/b/c/g#s/../x"},
  };
  int bad = 0;
  char out[256];
  for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
    if (ctui_wm_url_join(base, cases[i][0], out, sizeof out) != 0 ||
        strcmp(out, cases[i][1]) != 0) {
      fprintf(stderr, "  join %s: %s, not %s\n", cases[i][0], out, cases[i][1]);
      bad++;
    }
  }
  CTUI_TEST_ASSERT(bad == 0, "RFC 3986's examples join as it says");
  CTUI_TEST_ASSERT(
      ctui_wm_url_join("https://x.org", "feed.xml", out, sizeof out) == 0 &&
          !strcmp(out, "https://x.org/feed.xml"),
      "a base without a path: from its root");
  CTUI_TEST_ASSERT(
      ctui_wm_url_join("https://x.org/a#top", "#s", out, sizeof out) == 0 &&
          !strcmp(out, "https://x.org/a#s"),
      "base's fragment dropped");
  CTUI_TEST_ASSERT(
      ctui_wm_url_join("gemini://g.org/a/b", "../c", out, sizeof out) == 0 &&
          !strcmp(out, "gemini://g.org/c"),
      "any scheme");
  CTUI_TEST_ASSERT(ctui_wm_url_join("not a url", "x", out, sizeof out) == -1,
                   "a relative ref without an absolute base: -1");
  CTUI_TEST_ASSERT(ctui_wm_url_join(base, "g", out, 8) == -1,
                   "too long for out: -1");
  CTUI_TEST_ASSERT(ctui_wm_url_has_scheme("https://x") &&
                       !ctui_wm_url_has_scheme("/x") &&
                       !ctui_wm_url_has_scheme("1http:"),
                   "has_scheme");
}

static void test_typed(void) {
  char out[256];
  static const char *cases[][2] = {
      {"https://x.org/feed", "https://x.org/feed"},
      {"  archlinux.org/feeds/news/ \n", "https://archlinux.org/feeds/news/"},
      {"@Gargron@mastodon.social", "https://mastodon.social/@Gargron.rss"},
      {"feed://x.org/rss", "https://x.org/rss"},
      {"feed:https://x.org/rss", "https://x.org/rss"},
      {"http://127.0.0.1:8080/f", "http://127.0.0.1:8080/f"},
  };
  int bad = 0;
  for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
    if (ctui_wm_feeds_typed_url(cases[i][0], out, sizeof out) != 0 ||
        strcmp(out, cases[i][1]) != 0) {
      fprintf(stderr, "  typed %s: %s\n", cases[i][0], out);
      bad++;
    }
  }
  CTUI_TEST_ASSERT(bad == 0, "typed: URLs, bare hosts, @user@host, feed:");
  CTUI_TEST_ASSERT(ctui_wm_feeds_typed_url("   ", out, sizeof out) == -1,
                   "typed: blank is nothing");
}

/* an RSS document of items "id:title:pubdate" */
static CTUI_WM_FEED *rss(const char *title, const char *const *items, int n) {
  char doc[8192];
  int at = snprintf(doc, sizeof doc,
                    "<rss version=\"2.0\"><channel><title>%s</title>"
                    "<link>https://site.example/</link>",
                    title);
  for (int i = 0; i < n; i++) {
    char id[64], t[128], d[64];
    sscanf(items[i], "%63[^|]|%127[^|]|%63[^\n]", id, t, d);
    at += snprintf(doc + at, sizeof doc - (size_t)at,
                   "<item><guid>%s</guid><title>%s</title><link>"
                   "https://site.example/%s</link><pubDate>%s</pubDate>"
                   "<description>&lt;p&gt;about %s&lt;/p&gt;</description>"
                   "</item>",
                   id, t, id, d, t);
  }
  snprintf(doc + at, sizeof doc - (size_t)at, "</channel></rss>");
  return ctui_wm_feed_parse(doc, strlen(doc), NULL, g_err, sizeof g_err);
}

static int item(const CTUI_WM_FEEDS_FEED *f, const char *id) {
  for (int k = 0; k < f->nitems; k++) {
    if (!strcmp(f->items[k].id, id)) {
      return k;
    }
  }
  return -1;
}

static void rm_state(const char *dir) {
  char p[512];
  snprintf(p, sizeof p, "%s/items", dir);
  DIR *d = opendir(p);
  struct dirent *e;
  while (d && (e = readdir(d))) {
    if (e->d_name[0] != '.') {
      char f[1024];
      snprintf(f, sizeof f, "%s/%s", p, e->d_name);
      unlink(f);
    }
  }
  if (d) {
    closedir(d);
  }
  rmdir(p);
  snprintf(p, sizeof p, "%s/feeds.json", dir);
  unlink(p);
  snprintf(p, sizeof p, "%s/lists.json", dir);
  unlink(p);
  snprintf(p, sizeof p, "%s/lock", dir);
  unlink(p);
  rmdir(dir);
}

static int count_files(const char *dir) {
  char p[512];
  snprintf(p, sizeof p, "%s/items", dir);
  DIR *d = opendir(p);
  int n = 0;
  struct dirent *e;
  while (d && (e = readdir(d))) {
    n += e->d_name[0] != '.';
  }
  if (d) {
    closedir(d);
  }
  return n;
}

static void test_store(void) {
  char dir[256];
  snprintf(dir, sizeof dir, "%s/state", g_dir);
  CTUI_WM_FEEDS s, t;
  CTUI_TEST_ASSERT(ctui_wm_feeds_load(&s, dir, g_err, sizeof g_err) == 0 &&
                       s.n == 0,
                   "store: a missing folder is made, empty");
  int a = ctui_wm_feeds_add(&s, "https://a.example/rss", NULL, NULL, g_err,
                            sizeof g_err);
  int b = ctui_wm_feeds_add(&s, "https://b.example/rss", "News", "B!", g_err,
                            sizeof g_err);
  CTUI_TEST_ASSERT(
      a == 0 && b == 1 && s.n == 2 && !strcmp(s.feeds[1].folder, "News") &&
          !strcmp(ctui_wm_feeds_label(&s.feeds[1]), "B!") &&
          !strcmp(ctui_wm_feeds_label(&s.feeds[0]), "https://a.example/rss"),
      "store: added, with a folder and a name");
  CTUI_TEST_ASSERT(ctui_wm_feeds_add(&s, "https://a.example/rss", NULL, NULL,
                                     g_err, sizeof g_err) == -1 &&
                       strstr(g_err, "already"),
                   "store: a second add of one URL is refused");

  /* a first fetch: every item new, unread, newest first */
  const char *first[] = {"1|One|Mon, 21 Sep 2026 10:00:00 GMT",
                         "2|Two|Tue, 22 Sep 2026 10:00:00 GMT",
                         "3|Three|Wed, 23 Sep 2026 10:00:00 GMT"};
  CTUI_WM_FEED *p = rss("Feed A", first, 3);
  long long now = 1790000000; /* 2026-09-21 */
  CTUI_WM_FEEDS_FEED *fa = &s.feeds[0];
  int fresh = ctui_wm_feeds_merge(fa, p, NULL, now);
  ctui_wm_feed_free(p);
  CTUI_TEST_ASSERT(
      fresh == 3 && fa->nitems == 3 && fa->unread == 3 &&
          !strcmp(fa->items[0].id, "3") && !strcmp(fa->title, "Feed A") &&
          !strcmp(fa->site, "https://site.example/") && fa->checked == now &&
          !fa->err[0] && strstr(fa->items[0].summary, "<p>about Three</p>"),
      "merge: new items unread, newest first, the feed's title");
  ctui_wm_feeds_flag(fa, item(fa, "2"), CTUI_WM_FEEDS_READ, 1);
  ctui_wm_feeds_flag(fa, item(fa, "1"), CTUI_WM_FEEDS_STAR, 1);
  CTUI_TEST_ASSERT(fa->unread == 2, "flag: read counted");
  CTUI_TEST_ASSERT(ctui_wm_feeds_save_items(&s, fa) == 0, "saved");

  /* the next fetch: 1 gone from the feed, 3 retitled, 4 new */
  const char *second[] = {"2|Two|Tue, 22 Sep 2026 10:00:00 GMT",
                          "3|Three again|Wed, 23 Sep 2026 10:00:00 GMT",
                          "4|Four|Thu, 24 Sep 2026 10:00:00 GMT"};
  p = rss("Feed A", second, 3);
  fresh = ctui_wm_feeds_merge(fa, p, NULL, now + 3600);
  ctui_wm_feed_free(p);
  int k3 = item(fa, "3"), k2 = item(fa, "2"), k1 = item(fa, "1");
  CTUI_TEST_ASSERT(
      fresh == 1 && fa->nitems == 4 && k1 >= 0 && !fa->items[k1].in_feed &&
          !strcmp(fa->items[k3].title, "Three again") &&
          (fa->items[k2].flags & CTUI_WM_FEEDS_READ) && fa->unread == 3,
      "merge again: one new, flags kept, text updated, the "
      "one gone kept");
  /* 100 days on: 1 (starred) stays, 2..4 are in the feed */
  const char *third[] = {"5|Five|Mon, 28 Dec 2026 10:00:00 GMT"};
  p = rss("Feed A", third, 1);
  ctui_wm_feeds_flag(fa, item(fa, "1"), CTUI_WM_FEEDS_STAR, 0);
  ctui_wm_feeds_flag(fa, item(fa, "3"), CTUI_WM_FEEDS_STAR, 1);
  fresh = ctui_wm_feeds_merge(fa, p, NULL, now + 100 * 86400LL);
  ctui_wm_feed_free(p);
  CTUI_TEST_ASSERT(fresh == 1 && fa->nitems == 2 && item(fa, "5") >= 0 &&
                       item(fa, "3") >= 0 && item(fa, "1") < 0 &&
                       item(fa, "4") < 0,
                   "trim: out of the feed and 90 days old: gone, starred "
                   "kept");
  fresh = ctui_wm_feeds_merge(fa, NULL, "timed out", now + 100 * 86400LL + 60);
  CTUI_TEST_ASSERT(fresh == 0 && fa->nitems == 2 &&
                       !strcmp(fa->err, "timed out") &&
                       fa->ok == now + 100 * 86400LL,
                   "a failed fetch: said, the items stay");
  ctui_wm_feeds_save_items(&s, fa);

  /* reloaded from the files */
  CTUI_TEST_ASSERT(ctui_wm_feeds_load(&t, dir, g_err, sizeof g_err) == 0 &&
                       t.n == 2 && t.feeds[0].nitems == 2 &&
                       !strcmp(t.feeds[0].err, "timed out") &&
                       !strcmp(t.feeds[0].title, "Feed A") &&
                       (t.feeds[0].items[item(&t.feeds[0], "3")].flags &
                        CTUI_WM_FEEDS_STAR) &&
                       !strcmp(t.feeds[1].name, "B!"),
                   "load: everything back");

  /* two processes on feed A: s marks 5 read, t fetches 6 */
  ctui_wm_feeds_flag(fa, item(fa, "5"), CTUI_WM_FEEDS_READ, 1);
  const char *fourth[] = {"6|Six|Tue, 29 Dec 2026 10:00:00 GMT",
                          "5|Five|Mon, 28 Dec 2026 10:00:00 GMT"};
  p = rss("Feed A", fourth, 2);
  CTUI_WM_FEEDS_FEED *ta = &t.feeds[0];
  ctui_wm_feeds_merge(ta, p, NULL, now + 101 * 86400LL);
  ctui_wm_feed_free(p);
  ctui_wm_feeds_save_items(&t, ta);
  ctui_wm_feeds_save_items(&s, fa);
  CTUI_TEST_ASSERT(item(fa, "6") >= 0 &&
                       (fa->items[item(fa, "5")].flags & CTUI_WM_FEEDS_READ) &&
                       !fa->err[0] && fa->checked == now + 101 * 86400LL,
                   "save: the other's new item and fetch taken, our flag "
                   "kept");
  CTUI_TEST_ASSERT(ctui_wm_feeds_reload_items(&t, ta) == 0 &&
                       (ta->items[item(ta, "5")].flags & CTUI_WM_FEEDS_READ) &&
                       ta->nitems == 3,
                   "reload: the other's flag");
  /* t's unsaved star survives a reload */
  ctui_wm_feeds_flag(ta, item(ta, "6"), CTUI_WM_FEEDS_STAR, 1);
  ctui_wm_feeds_flag(fa, item(fa, "6"), CTUI_WM_FEEDS_READ, 1);
  ctui_wm_feeds_save_items(&s, fa);
  ctui_wm_feeds_reload_items(&t, ta);
  int k6 = item(ta, "6");
  CTUI_TEST_ASSERT(k6 >= 0 && ta->items[k6].flags ==
                                  (CTUI_WM_FEEDS_STAR | CTUI_WM_FEEDS_READ),
                   "reload: our unsaved star over the file's read");

  /* renamed and moved in one process, seen by the other's next edit */
  CTUI_TEST_ASSERT(
      ctui_wm_feeds_set(&s, 0, "A", "Tech", g_err, sizeof g_err) == 0 &&
          !strcmp(s.feeds[0].name, "A") && !strcmp(s.feeds[0].folder, "Tech") &&
          s.feeds[0].nitems == 3,
      "set: name + folder, the items stay");
  ctui_wm_feeds_add(&t, "https://c.example/rss", NULL, NULL, g_err,
                    sizeof g_err);
  CTUI_TEST_ASSERT(t.n == 3 && !strcmp(t.feeds[0].folder, "Tech"),
                   "an edit rereads the file: the other's change there");
  CTUI_TEST_ASSERT(count_files(dir) == 1,
                   "only fetched feeds have an items file");
  CTUI_TEST_ASSERT(ctui_wm_feeds_remove(&t, 0, g_err, sizeof g_err) == 0 &&
                       t.n == 2 && count_files(dir) == 0 &&
                       ctui_wm_feeds_find(&t, "https://a.example/rss") < 0,
                   "remove: the feed and its items file");

  /* OPML */
  char *doc = NULL;
  CTUI_TEST_ASSERT(ctui_wm_feeds_opml_export(&t, &doc) == 0 && doc &&
                       strstr(doc, "<outline text=\"News\">") &&
                       strstr(doc, "xmlUrl=\"https://c.example/rss\""),
                   "OPML export");
  ctui_wm_feeds_free(&s);
  ctui_wm_feeds_free(&t);
  static const char opml[] =
      "<?xml version=\"1.0\"?><opml version=\"1.0\"><head/><body>"
      "<outline text=\"Top\" xmlUrl=\"https://top.example/f\"/>"
      "<outline title=\"Tech &amp; stuff\"><outline text=\"x\" "
      "xmlUrl=\"https://t1.example/f?a=1&amp;b=2\"/>"
      "<outline text=\"deeper\"><outline xmlUrl=\"https://t2.example/f\"/>"
      "</outline></outline>"
      "<outline text=\"after\" xmlUrl=\"https://after.example/f\"/>"
      "<outline text=\"dup\" xmlUrl=\"https://c.example/rss\"/>"
      "</body></opml>";
  CTUI_TEST_ASSERT(ctui_wm_feeds_load(&s, dir, g_err, sizeof g_err) == 0 &&
                       ctui_wm_feeds_opml_import(&s, opml, strlen(opml), g_err,
                                                 sizeof g_err) == 4 &&
                       s.n == 6,
                   "OPML import: four new, the known one skipped");
  int t1 = ctui_wm_feeds_find(&s, "https://t1.example/f?a=1&b=2"),
      t2 = ctui_wm_feeds_find(&s, "https://t2.example/f"),
      top = ctui_wm_feeds_find(&s, "https://top.example/f"),
      aft = ctui_wm_feeds_find(&s, "https://after.example/f");
  CTUI_TEST_ASSERT(t1 >= 0 && t2 >= 0 && top >= 0 && aft >= 0 &&
                       !strcmp(s.feeds[t1].folder, "Tech & stuff") &&
                       !strcmp(s.feeds[t2].folder, "Tech & stuff") &&
                       !s.feeds[top].folder[0] && !s.feeds[aft].folder[0],
                   "OPML import: folders from the outermost outline, "
                   "entities decoded");
  CTUI_TEST_ASSERT(
      ctui_wm_feeds_opml_import(&s, "<html/>", 7, g_err, sizeof g_err) == -1,
      "OPML import: not OPML is refused");
  /* round trip into a fresh folder */
  free(doc);
  ctui_wm_feeds_opml_export(&s, &doc);
  char dir2[256];
  snprintf(dir2, sizeof dir2, "%s/state2", g_dir);
  CTUI_TEST_ASSERT(ctui_wm_feeds_load(&t, dir2, g_err, sizeof g_err) == 0 &&
                       ctui_wm_feeds_opml_import(&t, doc, strlen(doc), g_err,
                                                 sizeof g_err) == s.n,
                   "OPML: what's exported imports whole");
  int same = t.n == s.n;
  for (int i = 0; same && i < s.n; i++) {
    int j = ctui_wm_feeds_find(&t, s.feeds[i].url);
    same = j >= 0 && !strcmp(t.feeds[j].folder, s.feeds[i].folder);
  }
  CTUI_TEST_ASSERT(same, "OPML: the round trip keeps URLs and folders");
  free(doc);
  ctui_wm_feeds_free(&t);
  ctui_wm_feeds_free(&s);
  rm_state(dir2);

  /* a feeds.json that doesn't parse is an error, and stays */
  char path[512];
  snprintf(path, sizeof path, "%s/feeds.json", dir);
  FILE *f = fopen(path, "w");
  if (f) {
    fputs("{\"feeds\": [ broken", f);
    fclose(f);
  }
  CTUI_TEST_ASSERT(ctui_wm_feeds_load(&s, dir, g_err, sizeof g_err) == -1 &&
                       strstr(g_err, "feeds.json"),
                   "a broken feeds.json is said, not replaced");
  rm_state(dir);
}

static void test_add_step(void) {
  static const char feed[] = "<rss><channel><title>T</title><item><guid>1"
                             "</guid><title>x</title></item></channel></rss>";
  static const char page[] =
      "<html><head><link rel=\"alternate\" type=\"application/rss+xml\" "
      "href=\"../feed.xml\"></head><body>hi</body></html>";
  static const char none[] = "<html><body>nothing</body></html>";
  CTUI_WM_FEED *fd;
  char next[256], why[256];
  CTUI_TEST_ASSERT(ctui_wm_feeds_add_step("https://x.org/a/", feed,
                                          strlen(feed), "application/rss+xml",
                                          &fd, next, sizeof next, why,
                                          sizeof why) == 1 &&
                       fd && fd->nitems == 1,
                   "add: a feed is a feed");
  ctui_wm_feed_free(fd);
  CTUI_TEST_ASSERT(ctui_wm_feeds_add_step("https://x.org/a/b", page,
                                          strlen(page), "text/html", &fd, next,
                                          sizeof next, why, sizeof why) == 2 &&
                       !fd && !strcmp(next, "https://x.org/feed.xml"),
                   "add: a page's feed link, joined to its URL");
  CTUI_TEST_ASSERT(ctui_wm_feeds_add_step("https://x.org/", none, strlen(none),
                                          "text/html", &fd, next, sizeof next,
                                          why, sizeof why) == 0 &&
                       strstr(why, "no feed"),
                   "add: neither is said");
}

static void test_took(void) {
  char dir[256];
  snprintf(dir, sizeof dir, "%s/took", g_dir);
  CTUI_WM_FEEDS s;
  ctui_wm_feeds_load(&s, dir, g_err, sizeof g_err);
  int i = ctui_wm_feeds_add(&s, "https://x.org/rss", NULL, NULL, g_err,
                            sizeof g_err);
  static char body[] = "<rss><channel><title>X</title><item><guid>1</guid>"
                       "<title>caf\xe9</title></item></channel></rss>";
  CTUI_WM_FETCHED r = {.status = 200, .body = body, .len = strlen(body)};
  snprintf(r.type, sizeof r.type, "application/rss+xml; charset=iso-8859-1");
  CTUI_WM_FEEDS_FEED *f = &s.feeds[i];
  CTUI_TEST_ASSERT(ctui_wm_feeds_took(&s, f, &r, 1000) == 1 &&
                       !strcmp(f->items[0].title, "caf\xc3\xa9"),
                   "took: merged, the Content-Type's charset read");
  r.status = 404;
  CTUI_TEST_ASSERT(ctui_wm_feeds_took(&s, f, &r, 2000) == -1 &&
                       !strcmp(f->err, "HTTP 404") && f->nitems == 1,
                   "took: a 404 said");
  r.status = 0;
  snprintf(r.err, sizeof r.err, "resolving x.org: no such host");
  CTUI_TEST_ASSERT(ctui_wm_feeds_took(&s, f, &r, 3000) == -1 &&
                       strstr(f->err, "no such host"),
                   "took: a failure said");
  r.status = 200;
  r.from = CTUI_WM_FETCH_STALE;
  CTUI_TEST_ASSERT(ctui_wm_feeds_took(&s, f, &r, 4000) == 0 &&
                       !strncmp(f->err, "offline: ", 9),
                   "took: a stale copy merges and says it's offline");
  CTUI_WM_FEEDS t;
  CTUI_TEST_ASSERT(ctui_wm_feeds_load(&t, dir, g_err, sizeof g_err) == 0 &&
                       t.n == 1 && !strncmp(t.feeds[0].err, "offline", 7) &&
                       t.feeds[0].nitems == 1,
                   "took: saved");
  ctui_wm_feeds_free(&t);
  ctui_wm_feeds_free(&s);
  rm_state(dir);
}

static void test_schedule(void) {
  CTUI_WM_FEEDS_FEED f = {0};
  const int E = CTUI_WM_FEEDS_EVERY;
  f.checked = 1000;
  CTUI_TEST_ASSERT(
      ctui_wm_feeds_due_in(&f, 1000) == E &&
          ctui_wm_feeds_due_in(&f, 1000 + E) == 0,
      "schedule: never scheduled: due an interval after the check");
  ctui_wm_feeds_schedule(&f, 200, 0, 0, 5000);
  CTUI_TEST_ASSERT(f.fails == 0 && f.next == 5000 + E,
                   "schedule: worked: the interval");
  long long want[] = {E, 2 * E, 4 * E, 7200, 7200};
  int ok = 1;
  for (int k = 0; k < 5; k++) {
    ctui_wm_feeds_schedule(&f, 0, 0, 1, 5000);
    ok &= f.fails == k + 1 && f.next == 5000 + want[k];
  }
  CTUI_TEST_ASSERT(ok, "schedule: the net failing backs off, up to 2 h");
  f.fails = 0;
  long long day[] = {E, 2 * E, 4 * E, 8 * E, 16 * E, 32 * E, 86400, 86400};
  ok = 1;
  for (int k = 0; k < 8; k++) {
    ctui_wm_feeds_schedule(&f, 404, 0, 1, 5000);
    ok &= f.next == 5000 + (day[k] < 86400 ? day[k] : 86400);
  }
  CTUI_TEST_ASSERT(ok && f.fails == 8,
                   "schedule: a dead feed backs off to a day");
  ctui_wm_feeds_schedule(&f, 200, 0, 0, 9000);
  CTUI_TEST_ASSERT(f.fails == 0 && f.next == 9000 + E,
                   "schedule: working again: the interval again");
  ctui_wm_feeds_schedule(&f, 429, 5 * 3600, 1, 9000);
  CTUI_TEST_ASSERT(f.fails == 1 && f.next == 9000 + 5 * 3600,
                   "schedule: a Retry-After waited out");
  ctui_wm_feeds_schedule(&f, 503, 400LL * 86400, 1, 9000);
  CTUI_TEST_ASSERT(f.next == 9000 + 7 * 86400,
                   "schedule: a Retry-After a week at most");
  CTUI_TEST_ASSERT(ctui_wm_feeds_due_in(&f, 9000) == 7 * 86400,
                   "schedule: due when scheduled");
}

typedef struct {
  char names[8][64];
  int in_items[8], n;
} SEEN;

static void seen(const char *name, int in_items, void *ud) {
  SEEN *s = ud;
  if (s->n < 8) {
    snprintf(s->names[s->n], sizeof s->names[0], "%s", name);
    s->in_items[s->n++] = in_items;
  }
}

static void test_watching(void) {
  char dir[256];
  snprintf(dir, sizeof dir, "%s/watch", g_dir);
  CTUI_WM_FEEDS s, t; /* two processes' views */
  ctui_wm_feeds_load(&s, dir, g_err, sizeof g_err);
  ctui_wm_feeds_add(&s, "https://x.org/rss", NULL, NULL, g_err, sizeof g_err);
  ctui_wm_feeds_load(&t, dir, g_err, sizeof g_err);
  CTUI_WM_FEEDS_NOTICE n;
  CTUI_TEST_ASSERT(ctui_wm_feeds_notice_open(&n, dir) == 0 && n.fd >= 0,
                   "notice: watching the folder");

  /* s fetches (a failure, scheduled), t hears of it */
  static char body[] = "<rss><channel><title>X</title><item><guid>1</guid>"
                       "<title>one</title></item><item><guid>2</guid>"
                       "<title>two</title></item></channel></rss>";
  CTUI_WM_FETCHED r = {.status = 200, .body = body, .len = strlen(body)};
  ctui_wm_feeds_took(&s, &s.feeds[0], &r, 1000);
  SEEN w = {0};
  ctui_wm_feeds_notice_read(&n, seen, &w);
  CTUI_TEST_ASSERT(w.n == 1 && w.in_items[0] && strstr(w.names[0], ".json"),
                   "notice: an items file renamed in (the lock's opening "
                   "isn't one)");
  CTUI_TEST_ASSERT(ctui_wm_feeds_changed(&s, w.names[0], 1) == -1,
                   "changed: our own write is none");
  CTUI_TEST_ASSERT(ctui_wm_feeds_changed(&t, w.names[0], 1) == 0,
                   "changed: another's names its feed");
  CTUI_TEST_ASSERT(ctui_wm_feeds_changed(&t, "0123456789abcdef.json", 1) == -1,
                   "changed: a file of no feed's is none");
  ctui_wm_feeds_reload_items(&t, &t.feeds[0]);
  CTUI_TEST_ASSERT(t.feeds[0].nitems == 2 && t.feeds[0].unread == 2 &&
                       t.feeds[0].next == 1000 + CTUI_WM_FEEDS_EVERY,
                   "reload: the items and the schedule");
  CTUI_TEST_ASSERT(ctui_wm_feeds_changed(&t, w.names[0], 1) == -1,
                   "changed: a file as last read is none");

  /* a failure's back-off travels with the file */
  r.status = 404;
  ctui_wm_feeds_took(&s, &s.feeds[0], &r, 2000);
  ctui_wm_feeds_took(&s, &s.feeds[0], &r, 3000);
  ctui_wm_feeds_reload_items(&t, &t.feeds[0]);
  CTUI_TEST_ASSERT(t.feeds[0].fails == 2 &&
                       t.feeds[0].next == 3000 + 2 * CTUI_WM_FEEDS_EVERY &&
                       !strcmp(t.feeds[0].err, "HTTP 404"),
                   "reload: failures in a row and the next try");

  /* t marks one read: s's count follows through a shed feed */
  ctui_wm_feeds_shed(&s.feeds[0]);
  CTUI_TEST_ASSERT(s.feeds[0].nitems == 0 && s.feeds[0].unread == 2,
                   "shed: the items gone, the count kept");
  ctui_wm_feeds_flag(&t.feeds[0], 0, CTUI_WM_FEEDS_READ, 1);
  ctui_wm_feeds_save_items(&t, &t.feeds[0]);
  memset(&w, 0, sizeof w);
  ctui_wm_feeds_notice_read(&n, seen, &w);
  int i = w.n ? ctui_wm_feeds_changed(&s, w.names[0], 1) : -1;
  if (i >= 0) {
    ctui_wm_feeds_reload_items(&s, &s.feeds[i]);
    ctui_wm_feeds_shed(&s.feeds[i]);
  }
  CTUI_TEST_ASSERT(i == 0 && s.feeds[0].unread == 1 && !s.feeds[0].nitems &&
                       s.feeds[0].fails == 2,
                   "shed: reloaded for a count, shed again");

  /* a merge after a shed: the items come back first, nothing's new */
  ctui_wm_feeds_reload_items(&s, &s.feeds[0]);
  r.status = 200;
  CTUI_TEST_ASSERT(ctui_wm_feeds_took(&s, &s.feeds[0], &r, 4000) == 0 &&
                       s.feeds[0].fails == 0 && s.feeds[0].unread == 1,
                   "took after a reload: nothing new, the read mark kept");

  /* t subscribes to another: s's feeds.json notice */
  memset(&w, 0, sizeof w);
  ctui_wm_feeds_notice_read(&n, seen, &w);
  ctui_wm_feeds_add(&t, "https://y.org/rss", "Y", NULL, g_err, sizeof g_err);
  memset(&w, 0, sizeof w);
  ctui_wm_feeds_notice_read(&n, seen, &w);
  CTUI_TEST_ASSERT(w.n == 1 && !w.in_items[0] &&
                       !strcmp(w.names[0], "feeds.json"),
                   "notice: feeds.json renamed in");
  CTUI_TEST_ASSERT(ctui_wm_feeds_changed(&t, "feeds.json", 0) == -1 &&
                       ctui_wm_feeds_changed(&s, "feeds.json", 0) ==
                           CTUI_WM_FEEDS_SUBS &&
                       ctui_wm_feeds_changed(&s, "lock", 0) == -1,
                   "changed: the subscriptions, another's only");
  CTUI_TEST_ASSERT(ctui_wm_feeds_reload_subs(&s, g_err, sizeof g_err) == 0 &&
                       s.n == 2 && !strcmp(s.feeds[1].folder, "Y") &&
                       s.feeds[0].unread == 1 &&
                       ctui_wm_feeds_changed(&s, "feeds.json", 0) == -1,
                   "reload_subs: the new one in, the old one kept");
  ctui_wm_feeds_notice_close(&n);
  ctui_wm_feeds_free(&s);
  ctui_wm_feeds_free(&t);
  rm_state(dir);
}

/* --- feed sources --- */

static char *read_data(const char *name, size_t *len) {
  char p[256];
  snprintf(p, sizeof p, "tests/data/svc/%s", name);
  FILE *f = fopen(p, "rb");
  if (!f) {
    return NULL;
  }
  static char buf[1 << 20];
  *len = fread(buf, 1, sizeof buf - 1, f);
  buf[*len] = '\0';
  fclose(f);
  return buf;
}

static void test_svc(void) {
  static const char *resolves[][3] = {
      {"github.com/torvalds", "https://github.com/torvalds.atom", "torvalds"},
      {"https://github.com/neovim/neovim",
       "https://github.com/neovim/neovim/releases.atom", "neovim/neovim"},
      {"https://www.github.com/a-b/c.d.git/",
       "https://github.com/a-b/c.d/releases.atom", "a-b/c.d"},
      {"github.com/o/r/tags", "https://github.com/o/r/tags.atom", "o/r tags"},
      {"github.com/o/r/commits/main?x=1",
       "https://github.com/o/r/commits/main.atom", "o/r commits"},
      {"github.com/o/r/issues/12", "https://github.com/o/r/releases.atom",
       "o/r"},
  };
  int bad = 0;
  for (size_t i = 0; i < sizeof resolves / sizeof *resolves; i++) {
    CTUI_WM_FEEDS_SVC_JOB j;
    const CTUI_WM_FEEDS_SVC *svc = ctui_wm_feeds_svc_match(resolves[i][0]);
    int rc =
        svc && ctui_wm_feeds_svc_begin(&j, svc, NULL, resolves[i][0], NULL) == 0
            ? ctui_wm_feeds_svc_step(&j, NULL)
            : -9;
    if (rc != CTUI_WM_FEEDS_SVC_DONE || strcmp(j.feed, resolves[i][1]) ||
        strcmp(j.title, resolves[i][2])) {
      fprintf(stderr, "  %s: %d %s (%s)\n", resolves[i][0], rc,
              rc == CTUI_WM_FEEDS_SVC_DONE ? j.feed : "", j.title);
      bad++;
    }
  }
  CTUI_TEST_ASSERT(!bad, "svc: GitHub URLs -> a user's, releases', tags', "
                         "commits' feed");
  CTUI_TEST_ASSERT(
      !ctui_wm_feeds_svc_match("github.com/settings/profile") &&
          !ctui_wm_feeds_svc_match("github.com/o/r/releases.atom") &&
          !ctui_wm_feeds_svc_match("https://gitlab.com/o/r") &&
          !ctui_wm_feeds_svc_match("github.com/") &&
          !ctui_wm_feeds_svc_match("github.com/a b"),
      "svc: GitHub's own pages, a feed already, other hosts: "
      "not the service's");

  const CTUI_WM_FEEDS_SVC *gh = ctui_wm_feeds_svc_find("github");
  CTUI_WM_FEEDS_SVC_JOB j;
  static const char *singles[][4] = {
      {"commits", "neovim/neovim",
       "https://github.com/neovim/neovim/"
       "commits.atom",
       "neovim/neovim commits"},
      {"releases", "https://github.com/o/r/pulls",
       "https://github.com/o/r/releases.atom", "o/r"},
      {"tags", " o/r/ ", "https://github.com/o/r/tags.atom", "o/r tags"},
      {"user", "@torvalds", "https://github.com/torvalds.atom", "torvalds"},
  };
  bad = 0;
  for (size_t i = 0; gh && i < sizeof singles / sizeof *singles; i++) {
    int rc =
        ctui_wm_feeds_svc_begin(&j, gh, singles[i][0], singles[i][1], NULL) == 0
            ? ctui_wm_feeds_svc_step(&j, NULL)
            : -9;
    if (rc != CTUI_WM_FEEDS_SVC_DONE || strcmp(j.feed, singles[i][2]) ||
        strcmp(j.title, singles[i][3])) {
      fprintf(stderr, "  %s %s: %d %s (%s)\n", singles[i][0], singles[i][1], rc,
              j.feed, j.title);
      bad++;
    }
  }
  CTUI_TEST_ASSERT(gh && !bad && gh->nsingles == 4,
                   "svc: singles: owner/repo or a URL -> commits', releases', "
                   "tags', a user's feed");
  CTUI_TEST_ASSERT(
      ctui_wm_feeds_svc_begin(&j, gh, "commits", "justone", NULL) == 0 &&
          ctui_wm_feeds_svc_step(&j, NULL) == CTUI_WM_FEEDS_SVC_FAIL &&
          j.err[0],
      "svc: a repository's single without owner/repo fails");
  CTUI_TEST_ASSERT(
      gh && ctui_wm_feeds_svc_begin(&j, gh, "stars", "x", NULL) != 0 &&
          strstr(j.err, "no list"),
      "svc: a kind the service hasn't");
  ctui_wm_feeds_svc_begin(&j, gh, "starred", " @octocat ", NULL);
  int rc = ctui_wm_feeds_svc_step(&j, NULL);
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_FETCH &&
                       !strcmp(j.url, "https://api.github.com/users/octocat/"
                                      "starred?per_page=100&page=1") &&
                       j.accept && !strcmp(j.account, "octocat"),
                   "svc: a list's first page asked for, the account as "
                   "GitHub names it");
  size_t len;
  char *body = read_data("github_starred.json", &len);
  CTUI_WM_FETCHED r = {.status = 200, .body = body, .len = len};
  rc = ctui_wm_feeds_svc_step(&j, &r);
  CTUI_TEST_ASSERT(
      body && rc == CTUI_WM_FEEDS_SVC_DONE && j.nfollows == 3 &&
          !strcmp(j.follows[1].url,
                  "https://github.com/octocat/Spoon-Knife/releases.atom") &&
          !strcmp(j.follows[1].title, "octocat/Spoon-Knife"),
      "svc: starred (recorded): each repository's releases, done at a "
      "short page");
  ctui_wm_feeds_svc_job_free(&j);

  ctui_wm_feeds_svc_begin(&j, gh, "following", "https://github.com/octocat",
                          NULL);
  ctui_wm_feeds_svc_step(&j, NULL);
  body = read_data("github_following.json", &len);
  r = (CTUI_WM_FETCHED){.status = 200, .body = body, .len = len};
  rc = ctui_wm_feeds_svc_step(&j, &r);
  CTUI_TEST_ASSERT(
      body && rc == CTUI_WM_FEEDS_SVC_DONE && j.nfollows == 3 &&
          !strcmp(j.follows[0].url, "https://github.com/tekkub.atom") &&
          !strcmp(j.follows[0].title, "tekkub"),
      "svc: following (recorded): each user's activity");
  ctui_wm_feeds_svc_job_free(&j);

  /* a full page asks for the next */
  CTUI_BUF b = {0};
  ctui_buf_add(&b, "[", 1);
  for (int i = 0; i < 100; i++) {
    ctui_buf_printf(&b, "%s{\"login\":\"u%d\"}", i ? "," : "", i);
  }
  ctui_buf_add(&b, "]", 1);
  ctui_wm_feeds_svc_begin(&j, gh, "following", "someone", NULL);
  ctui_wm_feeds_svc_step(&j, NULL);
  r = (CTUI_WM_FETCHED){.status = 200, .body = b.s, .len = b.len};
  rc = ctui_wm_feeds_svc_step(&j, &r);
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_FETCH && strstr(j.url, "page=2") &&
                       j.nfollows == 100,
                   "svc: a full page: the next one asked for");
  static char empty[] = "[]";
  r = (CTUI_WM_FETCHED){.status = 200, .body = empty, .len = 2};
  rc = ctui_wm_feeds_svc_step(&j, &r);
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_DONE && j.nfollows == 100,
                   "svc: an empty one ends it");
  ctui_wm_feeds_svc_job_free(&j);
  free(b.s);

  ctui_wm_feeds_svc_begin(&j, gh, "starred", "nobody-here", NULL);
  ctui_wm_feeds_svc_step(&j, NULL);
  r = (CTUI_WM_FETCHED){.status = 404};
  CTUI_TEST_ASSERT(ctui_wm_feeds_svc_step(&j, &r) == CTUI_WM_FEEDS_SVC_FAIL &&
                       strstr(j.err, "no user nobody-here"),
                   "svc: 404: no such user");
  ctui_wm_feeds_svc_begin(&j, gh, "starred", "x", NULL);
  ctui_wm_feeds_svc_step(&j, NULL);
  r = (CTUI_WM_FETCHED){.status = 403};
  CTUI_TEST_ASSERT(ctui_wm_feeds_svc_step(&j, &r) == CTUI_WM_FEEDS_SVC_FAIL &&
                       strstr(j.err, "limit"),
                   "svc: 403: GitHub's limit said");
  static char junk[] = "{\"message\":\"x\"}";
  ctui_wm_feeds_svc_begin(&j, gh, "starred", "x", NULL);
  ctui_wm_feeds_svc_step(&j, NULL);
  r = (CTUI_WM_FETCHED){.status = 200, .body = junk, .len = strlen(junk)};
  CTUI_TEST_ASSERT(
      ctui_wm_feeds_svc_step(&j, &r) == CTUI_WM_FEEDS_SVC_FAIL &&
          ctui_wm_feeds_svc_begin(&j, gh, "starred", "a/b c", NULL) == 0 &&
          ctui_wm_feeds_svc_step(&j, NULL) == CTUI_WM_FEEDS_SVC_FAIL,
      "svc: not an array, not a user name: failed");
}

/* job j (svc's, kind or single, in) stepped once from the start, then
 * with a recorded reply (data NULL: status alone) */
static int svc_reply(CTUI_WM_FEEDS_SVC_JOB *j, int status, const char *data) {
  size_t len = 0;
  char *body = data ? read_data(data, &len) : NULL;
  CTUI_WM_FETCHED r = {.status = status, .body = body, .len = len};
  return ctui_wm_feeds_svc_step(j, &r);
}

#define YT "https://www.youtube.com/feeds/videos.xml?"

static void test_svc_media(void) {
  CTUI_WM_FEEDS_MEMO memo = {0}; /* in memory only: no path */
  const CTUI_WM_FEEDS_SVC *yt = ctui_wm_feeds_svc_find("youtube"),
                          *sc = ctui_wm_feeds_svc_find("soundcloud");
  CTUI_TEST_ASSERT(yt && sc, "svc: YouTube and SoundCloud are services");
  if (!yt || !sc) {
    return;
  }
  /* YouTube: typed -> a feed straight, or its page to read */
  const char *known[][3] = {
      {"https://www.youtube.com/channel/UCXuqSBlHAE6Xw-yeJA0Tunw/videos", NULL,
       YT "channel_id=UCXuqSBlHAE6Xw-yeJA0Tunw"},
      {"UCXuqSBlHAE6Xw-yeJA0Tunw", NULL,
       YT "channel_id=UCXuqSBlHAE6Xw-yeJA0Tunw"},
      {"youtube.com/playlist?list=PL8mG-RkN2uTw7PhlnAr4pZZz2QubIbujH", NULL,
       YT "playlist_id=PL8mG-RkN2uTw7PhlnAr4pZZz2QubIbujH"},
      {"https://m.youtube.com/watch?v=abc&list=PL8mG-RkN2uTw7PhlnAr4pZZz2Qub"
       "IbujH&t=1",
       NULL, YT "playlist_id=PL8mG-RkN2uTw7PhlnAr4pZZz2QubIbujH"},
      {"PL8mG-RkN2uTw7PhlnAr4pZZz2QubIbujH", "playlist",
       YT "playlist_id=PL8mG-RkN2uTw7PhlnAr4pZZz2QubIbujH"},
  };
  int bad = 0;
  CTUI_WM_FEEDS_SVC_JOB j;
  for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
    const CTUI_WM_FEEDS_SVC *m =
        known[i][1] ? yt : ctui_wm_feeds_svc_match(known[i][0]);
    int rc = m == yt && ctui_wm_feeds_svc_begin(&j, yt, known[i][1],
                                                known[i][0], &memo) == 0
                 ? ctui_wm_feeds_svc_step(&j, NULL)
                 : -9;
    if (rc != CTUI_WM_FEEDS_SVC_DONE || strcmp(j.feed, known[i][2]) != 0 ||
        j.title[0]) {
      printf("  %s -> %d %s\n", known[i][0], rc, j.feed);
      bad++;
    }
  }
  CTUI_TEST_ASSERT(!bad, "svc: YouTube channel ids and playlists -> their "
                         "feeds, named by the feed");
  const char *pages[][3] = {
      {"https://www.youtube.com/@LinusTechTips/videos", NULL,
       "https://www.youtube.com/@LinusTechTips"},
      {"@mkbhd", NULL, "https://www.youtube.com/@mkbhd"},
      {"mkbhd", "channel", "https://www.youtube.com/@mkbhd"},
      {"youtube.com/c/Name", NULL, "https://www.youtube.com/c/Name"},
      {"youtube.com/user/Old_Name", NULL,
       "https://www.youtube.com/user/Old_Name"},
      {"@caf\xc3\xa9", NULL, "https://www.youtube.com/@caf%C3%A9"},
  };
  for (size_t i = 0; i < sizeof pages / sizeof *pages; i++) {
    const CTUI_WM_FEEDS_SVC *m =
        pages[i][1] ? yt : ctui_wm_feeds_svc_match(pages[i][0]);
    int rc = m == yt && ctui_wm_feeds_svc_begin(&j, yt, pages[i][1],
                                                pages[i][0], &memo) == 0
                 ? ctui_wm_feeds_svc_step(&j, NULL)
                 : -9;
    if (rc != CTUI_WM_FEEDS_SVC_FETCH || strcmp(j.url, pages[i][2]) != 0 ||
        !j.header || !strstr(j.header, "SOCS")) {
      printf("  %s -> %d %s\n", pages[i][0], rc, j.url);
      bad++;
    }
  }
  CTUI_TEST_ASSERT(!bad, "svc: YouTube handles and legacy names -> their "
                         "page (consent answered)");
  CTUI_TEST_ASSERT(!ctui_wm_feeds_svc_match("mkbhd") &&
                       !ctui_wm_feeds_svc_match("@user@mastodon.social") &&
                       !ctui_wm_feeds_svc_match("youtube.com/feeds/videos.xml"
                                                "?channel_id=UCXuqSBlHAE6Xw-y"
                                                "eJA0Tunw") &&
                       !ctui_wm_feeds_svc_match("youtube.com/watch?v=abc") &&
                       !ctui_wm_feeds_svc_match("UCshort"),
                   "svc: a bare name, a fediverse address, a feed already, a "
                   "video: not YouTube's");
  ctui_wm_feeds_svc_begin(&j, yt, NULL, "@LinusTechTips", &memo);
  ctui_wm_feeds_svc_step(&j, NULL);
  int rc = svc_reply(&j, 200, "youtube_channel.html");
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_DONE &&
                       !strcmp(j.feed, YT "channel_id=UCXuqSBlHAE6Xw-yeJA0T"
                                          "unw") &&
                       !strcmp(j.title, "Linus Tech Tips"),
                   "svc: a channel's page (recorded): its feed and name, "
                   "past a <body> in a script");
  ctui_wm_feeds_svc_begin(&j, yt, NULL, "@nobody", &memo);
  ctui_wm_feeds_svc_step(&j, NULL);
  CTUI_TEST_ASSERT(svc_reply(&j, 404, NULL) == CTUI_WM_FEEDS_SVC_FAIL &&
                       strstr(j.err, "no channel @nobody"),
                   "svc: 404: no such channel");

  /* Takeout's subscriptions.csv: a list read from its file */
  char cwd[1024];
  CTUI_TEST_ASSERT(getcwd(cwd, sizeof cwd) != NULL, "cwd");
  ctui_wm_feeds_svc_begin(&j, yt, "subscriptions",
                          "tests/data/svc/youtube_subscriptions.csv", &memo);
  rc = ctui_wm_feeds_svc_step(&j, NULL);
  char want[1200];
  snprintf(want, sizeof want,
           "file://%s/tests/data/svc/"
           "youtube_subscriptions.csv",
           cwd);
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_FETCH && !strcmp(j.url, want) &&
                       !strcmp(j.account, want + 7),
                   "svc: Takeout: the file asked for, its absolute path "
                   "the list's account");
  rc = svc_reply(&j, 200, "youtube_subscriptions.csv");
  CTUI_TEST_ASSERT(
      rc == CTUI_WM_FEEDS_SVC_DONE && j.nfollows == 3 &&
          !strcmp(j.follows[0].url, YT "channel_id=UCXuqSBlHAE6Xw-yeJA0Tunw") &&
          !strcmp(j.follows[0].title, "Linus Tech Tips") &&
          !strcmp(j.follows[1].title, "Marques \"MKBHD\", Brownlee") &&
          !strcmp(j.follows[2].title, "UCsBjURrPoezykLs9EqgamOA"),
      "svc: Takeout (a German export): BOM, localized header, quoted "
      "titles, a line without an id skipped, a nameless one named by id");
  ctui_wm_feeds_svc_job_free(&j);
  ctui_wm_feeds_svc_begin(&j, yt, "subscriptions", "/gone/subscriptions.csv",
                          &memo);
  ctui_wm_feeds_svc_step(&j, NULL);
  CTUI_TEST_ASSERT(svc_reply(&j, 404, NULL) == CTUI_WM_FEEDS_SVC_FAIL &&
                       strstr(j.err, "no file /gone/subscriptions.csv"),
                   "svc: Takeout: the file gone, said");
  ctui_wm_feeds_svc_begin(&j, yt, "subscriptions", "/x.csv", &memo);
  ctui_wm_feeds_svc_step(&j, NULL);
  CTUI_TEST_ASSERT(svc_reply(&j, 200, "github_following.json") ==
                           CTUI_WM_FEEDS_SVC_FAIL &&
                       strstr(j.err, "not a subscriptions.csv"),
                   "svc: Takeout: another file isn't a list");
  ctui_wm_feeds_svc_job_free(&j);

  /* SoundCloud: an artist's page -> their feed */
  CTUI_TEST_ASSERT(ctui_wm_feeds_svc_match("https://soundcloud.com/flume/"
                                           "tracks") == sc &&
                       ctui_wm_feeds_svc_match("m.soundcloud.com/flume") ==
                           sc &&
                       !ctui_wm_feeds_svc_match("soundcloud.com/discover") &&
                       !ctui_wm_feeds_svc_match("https://feeds.soundcloud.com/"
                                                "users/soundcloud:users:1/"
                                                "sounds.rss") &&
                       !ctui_wm_feeds_svc_match("flume"),
                   "svc: SoundCloud: artist URLs, not its own pages or "
                   "feeds");
  ctui_wm_feeds_svc_begin(&j, sc, "artist", "@flume", &memo);
  rc = ctui_wm_feeds_svc_step(&j, NULL);
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_FETCH &&
                       !strcmp(j.url, "https://soundcloud.com/flume"),
                   "svc: an artist's single: their page asked for");
  rc = svc_reply(&j, 200, "soundcloud_profile.html");
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_DONE &&
                       !strcmp(j.feed, "https://feeds.soundcloud.com/users/"
                                       "soundcloud:users:2976616/sounds.rss") &&
                       !strcmp(j.title, "Flume"),
                   "svc: the page (recorded): the user number's feed, the "
                   "artist's name");
  ctui_wm_feeds_svc_begin(&j, sc, NULL, "soundcloud.com/nobody", &memo);
  ctui_wm_feeds_svc_step(&j, NULL);
  CTUI_TEST_ASSERT(svc_reply(&j, 404, NULL) == CTUI_WM_FEEDS_SVC_FAIL &&
                       strstr(j.err, "no artist nobody"),
                   "svc: 404: no such artist");

  /* the following list: the client id scraped, then kept */
  ctui_wm_feeds_svc_memo_set(&memo, "soundcloud.client_id", NULL);
  ctui_wm_feeds_svc_begin(&j, sc, "following", "https://soundcloud.com/flume",
                          &memo);
  ctui_wm_feeds_svc_step(&j, NULL);
  rc = svc_reply(&j, 200, "soundcloud_profile.html");
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_FETCH &&
                       !strcmp(j.account, "flume") &&
                       !strncmp(j.url, "https://a-v2.sndcdn.com/assets/", 31) &&
                       strstr(j.url, ".js"),
                   "svc: following: no client id yet, the page's last script "
                   "asked for");
  char first[4096];
  snprintf(first, sizeof first, "%s", j.url);
  static char nothing[] = "var x=1;";
  CTUI_WM_FETCHED r = {.status = 200, .body = nothing, .len = 8};
  rc = ctui_wm_feeds_svc_step(&j, &r);
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_FETCH && strcmp(j.url, first) != 0 &&
                       strstr(j.url, "sndcdn.com/assets/"),
                   "svc: a script without it: the one before");
  rc = svc_reply(&j, 200, "soundcloud_asset.js");
  CTUI_TEST_ASSERT(
      rc == CTUI_WM_FEEDS_SVC_FETCH &&
          !strcmp(j.url, "https://api-v2.soundcloud.com/users/2976616/"
                         "followings?limit=200&client_id=so5r9Dsxv6jJRgHa5fG"
                         "Xfevkxr4VgNJf") &&
          !strcmp(ctui_wm_feeds_svc_memo(&memo, "soundcloud.client_id"),
                  "so5r9Dsxv6jJRgHa5fGXfevkxr4VgNJf"),
      "svc: found: kept, the followings asked for");
  rc = svc_reply(&j, 200, "soundcloud_followings.json");
  CTUI_TEST_ASSERT(
      rc == CTUI_WM_FEEDS_SVC_FETCH && j.nfollows == 3 &&
          !strcmp(j.follows[1].url, "https://feeds.soundcloud.com/users/"
                                    "soundcloud:users:43459118/sounds.rss") &&
          !strcmp(j.follows[1].title, "MOODY GOOD") &&
          strstr(j.url, "offset=") &&
          strstr(j.url, "&client_id=so5r9Dsxv6jJRgHa5fGXfevkxr4VgNJf"),
      "svc: followings (recorded): each one's feed; next_href asked for with "
      "the client id");
  static char last[] = "{\"collection\":[],\"next_href\":null}";
  r = (CTUI_WM_FETCHED){.status = 200, .body = last, .len = strlen(last)};
  CTUI_TEST_ASSERT(ctui_wm_feeds_svc_step(&j, &r) == CTUI_WM_FEEDS_SVC_DONE &&
                       j.nfollows == 3,
                   "svc: no next_href: done");
  ctui_wm_feeds_svc_job_free(&j);

  /* a kept id refused: scraped again, once */
  ctui_wm_feeds_svc_memo_set(&memo, "soundcloud.client_id",
                             "stalestalestalestale");
  ctui_wm_feeds_svc_begin(&j, sc, "following", "flume", &memo);
  ctui_wm_feeds_svc_step(&j, NULL);
  rc = svc_reply(&j, 200, "soundcloud_profile.html");
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_FETCH &&
                       strstr(j.url, "client_id=stalestalestalestale"),
                   "svc: a kept client id used without scraping");
  rc = svc_reply(&j, 401, NULL);
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_FETCH &&
                       !strcmp(j.url, "https://soundcloud.com/flume") &&
                       !ctui_wm_feeds_svc_memo(&memo, "soundcloud.client_id"),
                   "svc: 401: the id forgotten, the page again");
  svc_reply(&j, 200, "soundcloud_profile.html");
  rc = svc_reply(&j, 200, "soundcloud_asset.js");
  CTUI_TEST_ASSERT(rc == CTUI_WM_FEEDS_SVC_FETCH &&
                       strstr(j.url, "client_id=so5r9Dsx") &&
                       svc_reply(&j, 403, NULL) == CTUI_WM_FEEDS_SVC_FAIL &&
                       strstr(j.err, "unofficial"),
                   "svc: refused again: failed, saying the API is "
                   "unofficial");
  ctui_wm_feeds_svc_job_free(&j);
  ctui_wm_feeds_svc_memo_set(&memo, "soundcloud.client_id", NULL);
}

static CTUI_WM_FEEDS_FOLLOW fl(const char *url) {
  return (CTUI_WM_FEEDS_FOLLOW){(char *)url, (char *)url + 8};
}

static int member_state(const CTUI_WM_FEEDS *s, int li, const char *url) {
  const CTUI_WM_FEEDS_LIST *l = &s->lists[li];
  for (int k = 0; k < l->nm; k++) {
    if (!strcmp(l->m[k].url, url)) {
      return l->m[k].state;
    }
  }
  return -1;
}

static void test_lists(void) {
  char dir[256];
  snprintf(dir, sizeof dir, "%s/lists", g_dir);
  CTUI_WM_FEEDS s, t;
  ctui_wm_feeds_load(&s, dir, g_err, sizeof g_err);
  ctui_wm_feeds_add(&s, "https://c.org/rss", NULL, NULL, g_err, sizeof g_err);
  ctui_wm_feeds_load(&t, dir, g_err, sizeof g_err);
  CTUI_WM_FEEDS_NOTICE n;
  ctui_wm_feeds_notice_open(&n, dir);

  /* added: a and b ticked, c already subscribed, d unticked */
  CTUI_WM_FEEDS_FOLLOW f1[] = {fl("https://a.org/rss"), fl("https://b.org/rss"),
                               fl("https://c.org/rss"),
                               fl("https://d.org/rss")};
  unsigned char pick[] = {1, 1, 1, 0};
  int added = ctui_wm_feeds_list_add(&s, "github", "starred", "me", "Stars", f1,
                                     4, pick, 1000, g_err, sizeof g_err);
  int a = ctui_wm_feeds_find(&s, "https://a.org/rss");
  CTUI_TEST_ASSERT(added == 2 && s.nlists == 1 && s.n == 3 && a >= 0 &&
                       !strcmp(s.feeds[a].folder, "Stars") &&
                       !strcmp(s.feeds[a].name, "a.org/rss") &&
                       ctui_wm_feeds_find(&s, "https://d.org/rss") < 0 &&
                       member_state(&s, 0, "https://d.org/rss") ==
                           CTUI_WM_FEEDS_DISMISSED &&
                       s.lists[0].synced == 1000 &&
                       ctui_wm_feeds_list_due_in(&s.lists[0], 1000) ==
                           CTUI_WM_FEEDS_LIST_EVERY,
                   "lists: added: the ticked subscribed into its folder, "
                   "named, the unticked dismissed");
  CTUI_TEST_ASSERT(ctui_wm_feeds_list_add(&s, "github", "starred", "me", "X",
                                          f1, 4, NULL, 1000, g_err,
                                          sizeof g_err) < 0 &&
                       strstr(g_err, "already"),
                   "lists: the same list twice is refused");

  /* the other process hears of it */
  SEEN w = {0};
  ctui_wm_feeds_notice_read(&n, seen, &w);
  int told = 0;
  for (int k = 0; k < w.n; k++) {
    told += !w.in_items[k] && !strcmp(w.names[k], "lists.json");
  }
  CTUI_TEST_ASSERT(
      told &&
          ctui_wm_feeds_changed(&t, "lists.json", 0) == CTUI_WM_FEEDS_LISTS &&
          ctui_wm_feeds_changed(&t, "feeds.json", 0) == CTUI_WM_FEEDS_SUBS &&
          ctui_wm_feeds_changed(&s, "lists.json", 0) == -1,
      "changed: another's lists.json is noticed, our own isn't");
  ctui_wm_feeds_lists_reload(&t, g_err, sizeof g_err);
  ctui_wm_feeds_reload_subs(&t, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(t.nlists == 1 && t.lists[0].nm == 4 && t.n == 3,
                   "lists: reloaded by the other");

  /* a sync: b lost, e gained, d (dismissed) back in the list */
  CTUI_WM_FEEDS_FOLLOW f2[] = {fl("https://a.org/rss"), fl("https://c.org/rss"),
                               fl("https://d.org/rss"),
                               fl("https://e.org/rss")};
  CTUI_BUF names = {0};
  added = ctui_wm_feeds_list_synced(&s, 0, f2, 4, NULL, 2000, &names, g_err,
                                    sizeof g_err);
  int b = ctui_wm_feeds_find(&s, "https://b.org/rss");
  CTUI_TEST_ASSERT(added == 1 && names.s && !strcmp(names.s, "e.org/rss") &&
                       b >= 0 && s.feeds[b].gone == 1 &&
                       member_state(&s, 0, "https://b.org/rss") ==
                           CTUI_WM_FEEDS_GONE &&
                       ctui_wm_feeds_find(&s, "https://d.org/rss") < 0 &&
                       ctui_wm_feeds_find(&s, "https://e.org/rss") >= 0,
                   "lists: synced: the new one subscribed, the lost one marked "
                   "(still subscribed), the dismissed one left out");
  free(names.s);

  /* b back: unmarked; the user removes a: dismissed, not re-added */
  CTUI_WM_FEEDS_FOLLOW f3[] = {fl("https://a.org/rss"), fl("https://b.org/rss"),
                               fl("https://e.org/rss")};
  ctui_wm_feeds_list_synced(&s, 0, f3, 3, NULL, 3000, NULL, g_err,
                            sizeof g_err);
  b = ctui_wm_feeds_find(&s, "https://b.org/rss");
  CTUI_TEST_ASSERT(
      b >= 0 && !s.feeds[b].gone &&
          member_state(&s, 0, "https://b.org/rss") == CTUI_WM_FEEDS_FOLLOWED &&
          member_state(&s, 0, "https://c.org/rss") == CTUI_WM_FEEDS_GONE,
      "lists: one back in the list is unmarked");
  ctui_wm_feeds_remove(&s, ctui_wm_feeds_find(&s, "https://a.org/rss"), g_err,
                       sizeof g_err);
  CTUI_TEST_ASSERT(member_state(&s, 0, "https://a.org/rss") ==
                       CTUI_WM_FEEDS_DISMISSED,
                   "lists: a removed feed is dismissed from its list");
  added = ctui_wm_feeds_list_synced(&s, 0, f3, 3, NULL, 4000, NULL, g_err,
                                    sizeof g_err);
  CTUI_TEST_ASSERT(added == 0 &&
                       ctui_wm_feeds_find(&s, "https://a.org/rss") < 0,
                   "lists: ... and never subscribed again");

  /* a failed sync: noted, backed off, nothing marked */
  added = ctui_wm_feeds_list_synced(&s, 0, NULL, 0, "HTTP 500", 5000, NULL,
                                    g_err, sizeof g_err);
  CTUI_TEST_ASSERT(
      added < 0 && !strcmp(s.lists[0].err, "HTTP 500") &&
          s.lists[0].fails == 1 && s.lists[0].next == 5000 + 1800 &&
          s.lists[0].synced == 4000 &&
          member_state(&s, 0, "https://b.org/rss") == CTUI_WM_FEEDS_FOLLOWED,
      "lists: a failed sync: said, retried in 30 min, the "
      "members as they were");
  ctui_wm_feeds_list_synced(&s, 0, NULL, 0, "HTTP 500", 6800, NULL, g_err,
                            sizeof g_err);
  CTUI_TEST_ASSERT(s.lists[0].fails == 2 && s.lists[0].next == 6800 + 3600,
                   "lists: failures in a row back off");

  char label[256];
  ctui_wm_feeds_list_label(&s.lists[0], label, sizeof label);
  CTUI_TEST_ASSERT(!strcmp(label, "GitHub starred: me"), "lists: a label");
  CTUI_TEST_ASSERT(
      ctui_wm_feeds_list_remove(&s, 0, g_err, sizeof g_err) == 0 &&
          s.nlists == 0 && ctui_wm_feeds_find(&s, "https://b.org/rss") >= 0 &&
          !s.feeds[ctui_wm_feeds_find(&s, "https://b.org/rss")].gone,
      "lists: no longer kept: its feeds stay");
  ctui_wm_feeds_notice_close(&n);
  ctui_wm_feeds_free(&s);
  ctui_wm_feeds_free(&t);
  rm_state(dir);
}

/* --- downloaded episodes (media.h) --- */

static void write_file(const char *path, size_t n, long long when) {
  FILE *fp = fopen(path, "wb");
  for (size_t i = 0; fp && i < n; i++) {
    fputc('x', fp);
  }
  if (fp) {
    fclose(fp);
  }
  struct timespec t[2] = {{.tv_sec = when}, {.tv_sec = when}};
  utimensat(AT_FDCWD, path, t, 0);
}

static void test_episodes(void) {
  char dir[256], p[4200], q[4200], part[4300];
  snprintf(dir, sizeof dir, "%s/media", g_dir);
  mkdir(dir, 0700);
  CTUI_TEST_ASSERT(
      ctui_wm_feeds_media_path(dir,
                               "https://cdn.example/show/Ep%2012 final.mp3"
                               "?tracking=1#t",
                               "audio/mpeg", p, sizeof p) == 0 &&
          strstr(p, "-Ep_2012_final.mp3") && !strstr(p, "tracking") &&
          strlen(strrchr(p, '/') + 1) == 17 + strlen("Ep_2012_final.mp3"),
      "a download's name: the URL's hash, its last segment made safe, no "
      "query (%s)",
      p);
  CTUI_TEST_ASSERT(ctui_wm_feeds_media_path(dir, "https://x.example/play/123",
                                            "audio/mp4", q, sizeof q) == 0 &&
                       strstr(q, "-123.m4a") &&
                       ctui_wm_feeds_media_path(dir, "https://x.example", NULL,
                                                q, sizeof q) == 0 &&
                       strstr(q, "-episode"),
                   "no extension: the type's; no name: \"episode\"");
  char other[4200];
  ctui_wm_feeds_media_path(dir, "https://cdn.example/other/Ep%2012 final.mp3",
                           NULL, other, sizeof other);
  CTUI_TEST_ASSERT(strcmp(p, other) != 0,
                   "the same name elsewhere: another file (the hash)");

  snprintf(part, sizeof part, "%s.part", p);
  long long size = -1;
  CTUI_TEST_ASSERT(ctui_wm_feeds_media_state(p, &size) ==
                           CTUI_WM_FEEDS_MEDIA_NONE &&
                       size == 0,
                   "nothing there: none");
  write_file(part, 10, 1000);
  CTUI_TEST_ASSERT(ctui_wm_feeds_media_state(p, &size) ==
                           CTUI_WM_FEEDS_MEDIA_PART &&
                       size == 10,
                   "a .part: partial, its size");
  write_file(p, 20, 1000);
  CTUI_TEST_ASSERT(ctui_wm_feeds_media_state(p, &size) ==
                           CTUI_WM_FEEDS_MEDIA_DONE &&
                       size == 20,
                   "the file: done");
  CTUI_TEST_ASSERT(ctui_wm_feeds_media_remove(p) == 2 &&
                       ctui_wm_feeds_media_state(p, NULL) ==
                           CTUI_WM_FEEDS_MEDIA_NONE,
                   "removed: the file and its .part");

  /* trimmed oldest first, the kept one never */
  char a[4200], b[4200], c[4200], cpart[4300], keep[4200];
  ctui_wm_feeds_media_path(dir, "https://e.example/a.mp3", NULL, a, sizeof a);
  ctui_wm_feeds_media_path(dir, "https://e.example/b.mp3", NULL, b, sizeof b);
  ctui_wm_feeds_media_path(dir, "https://e.example/c.mp3", NULL, c, sizeof c);
  ctui_wm_feeds_media_path(dir, "https://e.example/k.mp3", NULL, keep,
                           sizeof keep);
  snprintf(cpart, sizeof cpart, "%s.part", c);
  write_file(keep, 100, 500);
  write_file(a, 100, 1000);
  write_file(b, 100, 3000);
  write_file(cpart, 100, 2000);
  char stray[300];
  snprintf(stray, sizeof stray, "%s/notes.txt", dir);
  write_file(stray, 1000, 1);
  ctui_wm_feeds_media_touch(a); /* played: now */
  int gone = ctui_wm_feeds_media_trim(dir, 250, keep);
  CTUI_TEST_ASSERT(
      gone == 2 &&
          ctui_wm_feeds_media_state(keep, NULL) == CTUI_WM_FEEDS_MEDIA_DONE &&
          ctui_wm_feeds_media_state(a, NULL) == CTUI_WM_FEEDS_MEDIA_DONE &&
          ctui_wm_feeds_media_state(b, NULL) == CTUI_WM_FEEDS_MEDIA_NONE &&
          ctui_wm_feeds_media_state(c, NULL) == CTUI_WM_FEEDS_MEDIA_NONE &&
          access(stray, F_OK) == 0,
      "trimmed to the cap: least recently used first (a played "
      "one counts as used), the kept one and others' files stay");
  CTUI_TEST_ASSERT(ctui_wm_feeds_media_ours("/x/y.MP3") &&
                       ctui_wm_feeds_media_ours("/x/y.opus") &&
                       !ctui_wm_feeds_media_ours("/x/y.m4a") &&
                       !ctui_wm_feeds_media_ours("/x.mp3/y"),
                   "ours to play: mp3/ogg/opus/flac/wav, not m4a");
  unlink(keep);
  unlink(a);
  unlink(stray);
  rmdir(dir);
}

int main(void) {
  ctui_log_init(E_ERR);
  snprintf(g_dir, sizeof g_dir, "/tmp/ctui-feeds-test-XXXXXX");
  if (!mkdtemp(g_dir)) {
    return 1;
  }
  test_join();
  test_typed();
  test_store();
  test_add_step();
  test_took();
  test_schedule();
  test_watching();
  test_svc();
  test_svc_media();
  test_lists();
  test_episodes();
  rmdir(g_dir);
  return ctui_test_summary();
}
