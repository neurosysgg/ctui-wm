/* src/web/filter*.c: uBlock Origin's network rules -- the options
 * (types, parties, domain= / to= / denyallow=, important, badfilter, the
 * ones held for later steps), regex rules said in POSIX's, the page
 * itself blocked by a host's own rule -- and the index: every match
 * checked against all the rules in turn (ctui_wm_filter_match_all), the
 * same rule named, on hand-made rules and a made-up list of thousands. */
#define _POSIX_C_SOURCE 200809L

#include "web/filter_internal.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  S = CTUI_WM_FILTER_SCRIPT,
  X = CTUI_WM_FILTER_XHR,
  I = CTUI_WM_FILTER_IMAGE,
  D = CTUI_WM_FILTER_DOCUMENT,
  P = CTUI_WM_FILTER_POPUP,
  M = CTUI_WM_FILTER_MEDIA,
};

static const char *PG = "https://www.example.test/";
static int g_differ; /* the index and all the rules disagreed */
static char g_why[256];

static CTUI_WM_FILTER *list(const char *text, CTUI_WM_FILTER_COUNTS *c) {
  CTUI_WM_FILTER *f = ctui_wm_filter_new();
  CTUI_WM_FILTER_COUNTS k;
  ctui_wm_filter_add(f, text, strlen(text), "t", c ? c : &k);
  return f;
}

/* url fetched as type for page blocked: by the index, the same as by
 * every rule in turn (g_differ counts where not), the rule in g_why */
static int blocks(const CTUI_WM_FILTER *f, const char *url, const char *page,
                  int type) {
  char other[256] = "";
  g_why[0] = '\0';
  int a = ctui_wm_filter_match(f, url, page, type, g_why, sizeof g_why);
  int b = ctui_wm_filter_match_all(f, url, page, type, other, sizeof other);
  if (a != b || strcmp(g_why, other)) {
    if (g_differ++ < 5) {
      printf("  differ: %s on %s (%d): %d %s / %d %s\n", url, page ? page : "-",
             type, a, g_why, b, other);
    }
  }
  return a;
}

static void test_types(void) {
  CTUI_WM_FILTER_COUNTS c;
  CTUI_WM_FILTER *f = list("||ads.example^\n"
                           "||cdn.example/ads/\n"
                           "/banner/*\n"
                           "||tracker.example^$script\n"
                           "/clip.mp4$media\n"
                           "/font.woff$font\n"
                           "||pop.example^$popup\n"
                           "||every.example^$all\n"
                           "/nopics/$~image\n"
                           "||page.example^$document\n"
                           "||ws.example^$websocket\n",
                           &c);
  CTUI_TEST_ASSERT(c.rules == 11 && c.skipped == 0, "every type known (%d %d)",
                   c.rules, c.skipped);
  CTUI_TEST_ASSERT(blocks(f, "https://ads.example/", PG, S) &&
                       blocks(f, "https://ads.example/", NULL, D) &&
                       blocks(f, "https://x.ads.example/", NULL, D) &&
                       !blocks(f, "https://cdn.example/ads/a", NULL, D) &&
                       blocks(f, "https://cdn.example/ads/a", PG, I) &&
                       !blocks(f, "https://x.test/banner/1", NULL, D) &&
                       !blocks(f, "https://tracker.example/", NULL, D),
                   "no types: all but the document -- a host's own rule "
                   "the document too");
  CTUI_TEST_ASSERT(!blocks(f, "https://ads.example/", PG, P) &&
                       blocks(f, "https://pop.example/", PG, P) &&
                       !blocks(f, "https://pop.example/", PG, S) &&
                       blocks(f, "https://every.example/", PG, P) &&
                       blocks(f, "https://every.example/", NULL, D) &&
                       blocks(f, "https://page.example/", NULL, D) &&
                       !blocks(f, "https://page.example/", PG, S),
                   "popup only when said; $all and $document");
  CTUI_TEST_ASSERT(
      blocks(f, "https://x.test/clip.mp4", PG, M) &&
          !blocks(f, "https://x.test/clip.mp4", PG, I) &&
          blocks(f, "https://x.test/font.woff", PG, CTUI_WM_FILTER_FONT) &&
          blocks(f, "wss://ws.example/s", PG, CTUI_WM_FILTER_WEBSOCKET) &&
          blocks(f, "https://x.test/nopics/a", PG, S) &&
          !blocks(f, "https://x.test/nopics/a", PG, I),
      "media, font, websocket, ~image");
  ctui_wm_filter_free(f);
}

static void test_parties(void) {
  CTUI_WM_FILTER *f = list("/p3$3p\n"
                           "/p1$1p\n"
                           "/s3$strict3p\n"
                           "/s1$strict1p\n"
                           "/mix$1p,strict3p\n"
                           "/g$domain=google.*|~mail.google.*\n"
                           "/to$to=cdn.example|~img.cdn.example\n"
                           "/deny$denyallow=good.example\n",
                           NULL);
  const char *same = "https://cdn.example.test/";
  CTUI_TEST_ASSERT(!blocks(f, "https://cdn.example.test/p3", PG, S) &&
                       blocks(f, "https://other.test/p3", PG, S) &&
                       blocks(f, "https://cdn.example.test/p1", PG, S) &&
                       blocks(f, "https://cdn.example.test/s3", PG, S) &&
                       !blocks(f, "https://www.example.test/s3", PG, S) &&
                       blocks(f, "https://www.example.test/s1", PG, S) &&
                       !blocks(f, "https://cdn.example.test/s1", PG, S) &&
                       blocks(f, "https://cdn.example.test/mix", PG, S) &&
                       !blocks(f, "https://www.example.test/mix", PG, S) &&
                       !blocks(f, "https://other.test/mix", same, S),
                   "3p / 1p by site, strict3p / strict1p by host, together");
  CTUI_TEST_ASSERT(
      blocks(f, "https://x.test/g", "https://www.google.co.uk/", S) &&
          blocks(f, "https://x.test/g", "https://google.de/", S) &&
          !blocks(f, "https://x.test/g", "https://mail.google.de/", S) &&
          !blocks(f, "https://x.test/g", "https://google.evil.test/", S) &&
          !blocks(f, "https://x.test/g", NULL, S),
      "domain=: an entity (google.*), excluded ones");
  CTUI_TEST_ASSERT(blocks(f, "https://a.cdn.example/to", PG, S) &&
                       !blocks(f, "https://img.cdn.example/to", PG, S) &&
                       !blocks(f, "https://other.test/to", PG, S) &&
                       blocks(f, "https://other.test/deny", PG, S) &&
                       !blocks(f, "https://a.good.example/deny", PG, S),
                   "to= and denyallow=: the address's host");
  ctui_wm_filter_free(f);
}

static void test_exceptions(void) {
  CTUI_WM_FILTER_COUNTS c;
  CTUI_WM_FILTER *f = list("||ads.example^\n"
                           "@@||ads.example/ok/\n"
                           "||force.example^$important\n"
                           "@@||force.example^\n"
                           "/gone.js$script\n"
                           "/gone.js$script,badfilter\n"
                           "/late.js$badfilter\n"
                           "/late.js\n"
                           "/kept.js$script,domain=a.test\n"
                           "/kept.js$script,badfilter\n",
                           &c);
  CTUI_TEST_ASSERT(c.rules == 7, "the badfilters themselves not rules (%d)",
                   c.rules);
  CTUI_TEST_ASSERT(blocks(f, "https://ads.example/x", PG, S) &&
                       !blocks(f, "https://ads.example/ok/x", PG, S) &&
                       blocks(f, "https://force.example/x", PG, S) &&
                       strstr(g_why, "$important"),
                   "@@ excepts; $important over it");
  CTUI_TEST_ASSERT(
      !blocks(f, "https://x.test/gone.js", PG, S) &&
          !blocks(f, "https://x.test/late.js", PG, S) &&
          blocks(f, "https://x.test/kept.js", "https://a.test/", S),
      "$badfilter: the same rule out, before or after it, "
      "another one kept");
  ctui_wm_filter_free(f);
}

static void test_later(void) {
  CTUI_WM_FILTER_COUNTS c;
  CTUI_WM_FILTER *f =
      list("||ga.example/ga.js$script,redirect=google-analytics_ga.js\n"
           "||rr.example/x.js$script,redirect-rule=noop.js\n"
           "$removeparam=utm_source\n"
           "||rp.example^$removeparam\n"
           "@@||site.example^$generichide\n"
           "@@||site.example^$elemhide\n"
           "||nohide.example^$generichide\n"
           "||e.example/x.gif$image,empty\n"
           "||r.example/a.js$script,reason=tracking\n"
           "||u.example/a.js$script,___\n"
           "||c.example^$csp=script-src 'none'\n"
           "/both$redirect=noop.js,removeparam=x\n",
           &c);
  CTUI_TEST_ASSERT(c.rules == 9 && c.skipped == 3, "held: %d, skipped: %d",
                   c.rules, c.skipped);
  CTUI_TEST_ASSERT(blocks(f, "https://ga.example/ga.js", PG, S) &&
                       !blocks(f, "https://rr.example/x.js", PG, S) &&
                       !blocks(f, "https://rp.example/?utm_source=a", PG, S) &&
                       blocks(f, "https://site.example/a", PG, S) == 0 &&
                       blocks(f, "https://e.example/x.gif", PG, I) &&
                       blocks(f, "https://r.example/a.js", PG, S) &&
                       blocks(f, "https://u.example/a.js", PG, S),
                   "$redirect= blocks meanwhile; redirect-rule, removeparam "
                   "and the hide switches don't");
  ctui_wm_filter_free(f);
}

static void test_regex(void) {
  CTUI_WM_FILTER_COUNTS c;
  CTUI_WM_FILTER *f =
      list("/^https?:\\/\\/[a-z]{8}\\.com\\/[0-9a-z]{1,4}\\.js$/$script,3p\n"
           "/\\/[\\w-]+\\/pixel\\d+\\.gif/\n"
           "/[^\\/]ad-(?:top|side)\\.png/$image\n"
           "/lazy.*?end$/\n"
           "/CaSe/$match-case\n"
           "/(?=look)ahead/\n"
           "/\\bword/\n"
           "/[\\]x-]q/\n",
           &c);
  CTUI_TEST_ASSERT(c.rules == 6 && c.skipped == 2,
                   "lookarounds and \\b skipped (%d %d)", c.rules, c.skipped);
  CTUI_TEST_ASSERT(blocks(f, "https://abcdefgh.com/x1.js", PG, S) &&
                       !blocks(f, "https://abcdefg.com/x1.js", PG, S) &&
                       !blocks(f, "https://abcdefgh.com/x1.js?v=1", PG, S) &&
                       !blocks(f, "https://abcdefgh.com/x1.js", PG, I),
                   "anchors, counts, options after a regex ending in $");
  CTUI_TEST_ASSERT(blocks(f, "https://x.test/a-b_c/pixel12.gif", PG, I) &&
                       !blocks(f, "https://x.test/a.b/pixel12.gif", PG, I) &&
                       blocks(f, "https://x.test/sad-top.png", PG, I) &&
                       !blocks(f, "https://x.test/ad-top.png", PG, I) &&
                       blocks(f, "https://x.test/LAZY/mid/END", PG, I) &&
                       blocks(f, "https://x.test/CaSe", PG, I) &&
                       !blocks(f, "https://x.test/case", PG, I) &&
                       blocks(f, "https://x.test/]q", PG, I) &&
                       blocks(f, "https://x.test/-q", PG, I),
                   "\\w \\d [^\\/] (?:) lazy; case; ] and - in a class");
  ctui_wm_filter_free(f);
  /* what a regex can't match without, looked for first: never more */
  f = list("/colou?r\\.js/\n"
           "/x(ab)?y\\.gif/\n"
           "/q{0,2}bcd/\n"
           "/(foo|bar)baz/\n"
           "/one|two/\n"
           "/ab+c\\.png/\n"
           "/[.]php\\?x=/\n"
           "/AbC\\d/$match-case\n"
           "/\\/ads\\/[0-9]+/\n"
           "/z(?:[)]|q)+?w/\n",
           NULL);
  CTUI_TEST_ASSERT(blocks(f, "https://x.test/color.js", PG, S) &&
                       blocks(f, "https://x.test/colour.js", PG, S) &&
                       blocks(f, "https://x.test/xy.gif", PG, S) &&
                       blocks(f, "https://x.test/bcd", PG, S) &&
                       blocks(f, "https://x.test/barbaz", PG, S) &&
                       blocks(f, "https://x.test/two", PG, S) &&
                       blocks(f, "https://x.test/abbbc.png", PG, S) &&
                       blocks(f, "https://x.test/a.php?x=1", PG, S) &&
                       blocks(f, "https://x.test/AbC1", PG, S) &&
                       !blocks(f, "https://x.test/abc1", PG, S) &&
                       blocks(f, "https://x.test/ads/12", PG, S) &&
                       blocks(f, "https://x.test/z)qw", PG, S) &&
                       !blocks(f, "https://x.test/colr.js", PG, S),
                   "a regex's literal: optional parts, groups, classes, an "
                   "alternation left out");
  ctui_wm_filter_free(f);
}

static void test_tokens(void) {
  /* rules with no token that holds whole, with a common one, anchored */
  CTUI_WM_FILTER *f = list("ads\n"
                           "*banner*\n"
                           "/js/track\n"
                           "|https://start.example/\n"
                           "||host.example:8080/\n"
                           "||pre.\n"
                           "end.js|\n"
                           "^x^\n"
                           "/%20ad%20/\n",
                           NULL);
  CTUI_TEST_ASSERT(blocks(f, "https://x.test/xadsy", PG, S) &&
                       blocks(f, "https://x.test/topbanners", PG, S) &&
                       blocks(f, "https://x.test/js/tracker.js", PG, S) &&
                       blocks(f, "https://start.example/a", PG, S) &&
                       blocks(f, "http://host.example:8080/a", PG, S) &&
                       !blocks(f, "http://host.example/a", PG, S) &&
                       blocks(f, "https://pre.example/", PG, S) &&
                       blocks(f, "https://a.pre.example/", PG, S) &&
                       blocks(f, "https://x.test/the-end.js", PG, S) &&
                       blocks(f, "https://x.test/a/x/b", PG, S) &&
                       blocks(f, "https://x.test/%20ad%20/", PG, S),
                   "found whatever the token");
  ctui_wm_filter_free(f);
  /* fuzz: a host holding a separator matched as far as it (the index
   * looked up only its whole); a line of only @@ (read past its end) */
  CTUI_WM_FILTER_COUNTS c;
  f = list("||ads.example^\n\x14\n@@\n@@$script\n", &c);
  CTUI_TEST_ASSERT(blocks(f, "x://a}.ads.example^b|c/d", PG, I) &&
                       !strncmp(g_why, "||ads.example^", 14) && c.rules == 3 &&
                       c.skipped == 1,
                   "a host with a separator in it; @@ alone");
  ctui_wm_filter_free(f);
}

/* a made-up list of thousands from a few words, against addresses from
 * the same words: the index finds what every rule in turn does */
static unsigned g_seed = 12345;
static unsigned rnd(unsigned n) {
  g_seed = g_seed * 1103515245u + 12345u;
  return (g_seed >> 16) % n;
}

/* a host from H: one of a few hundred */
static const char *const H[] = {"ads.example",      "cdn.example",
                                "x.test",           "a.b.example",
                                "www.example.test", "evil.example"};
static const char *made_host(char *buf, size_t cap) {
  snprintf(buf, cap, "n%u.%s", rnd(40), H[rnd(6)]);
  return buf;
}

static void test_index(void) {
  static const char *const W[] = {"ads", "track", "pixel",  "js", "cdn",
                                  "com", "img",   "beacon", "x1", "a%20b"};
  static const char *const OPT[] = {"",
                                    "$script",
                                    "$image,3p",
                                    "$xhr,1p",
                                    "$domain=www.example.test",
                                    "$~script",
                                    "$important",
                                    "$to=~cdn.example",
                                    "$match-case"};
  size_t cap = 1 << 20, o = 0;
  char *text = malloc(cap);
  for (int i = 0; i < 800; i++) {
    char rule[256], pat[160] = "", h[64];
    int kind = (int)rnd(6);
    if (kind == 0) {
      snprintf(pat, sizeof pat, "||%s^", made_host(h, sizeof h));
    } else if (kind == 1) {
      snprintf(pat, sizeof pat, "||%s/%s",
               rnd(4) ? made_host(h, sizeof h) : H[rnd(6)], W[rnd(10)]);
    } else if (kind == 2) {
      snprintf(pat, sizeof pat, "/%s/*%s%u", W[rnd(10)], W[rnd(10)], rnd(10));
    } else if (kind == 3) {
      snprintf(pat, sizeof pat, "%s%u%s", W[rnd(10)], rnd(10),
               rnd(2) ? "." : "^");
    } else if (kind == 4) {
      snprintf(pat, sizeof pat, "|https://%s/%s|", made_host(h, sizeof h),
               W[rnd(10)]);
    } else {
      snprintf(pat, sizeof pat, "/%s[0-9]\\.%s/", W[rnd(9)], W[rnd(9)]);
    }
    snprintf(rule, sizeof rule, "%s%s%s\n", rnd(5) ? "" : "@@", pat,
             OPT[rnd(9)]);
    size_t rn = strlen(rule);
    memcpy(text + o, rule, rn);
    o += rn;
  }
  CTUI_WM_FILTER *f = ctui_wm_filter_new();
  CTUI_WM_FILTER_COUNTS c;
  ctui_wm_filter_add(f, text, o, "made", &c);
  free(text);
  int hits = 0;
  g_differ = 0;
  for (int i = 0; i < 3000; i++) {
    char url[256], h[64];
    snprintf(url, sizeof url, "https://%s/%s/%s%u.%s?q=%s",
             rnd(5) ? made_host(h, sizeof h) : H[rnd(6)], W[rnd(10)],
             W[rnd(10)], rnd(10), W[rnd(10)], W[rnd(10)]);
    const char *page = rnd(3) ? PG : rnd(2) ? NULL : "https://cdn.example/";
    hits += blocks(f, url, page, 1 << rnd(7));
  }
  CTUI_TEST_ASSERT(g_differ == 0 && hits > 300 && hits < 2800,
                   "%d rules, 3000 addresses: %d blocked, %d differ", c.rules,
                   hits, g_differ);
  ctui_wm_filter_free(f);
}

int main(void) {
  ctui_log_init(E_ERR);
  test_types();
  test_parties();
  test_exceptions();
  test_later();
  test_regex();
  test_tokens();
  CTUI_TEST_ASSERT(g_differ == 0, "the index found what all the rules did (%d)",
                   g_differ);
  test_index();
  return ctui_test_summary();
}
