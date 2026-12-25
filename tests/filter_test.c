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

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum {
  S = CTUI_WM_FILTER_SCRIPT,
  X = CTUI_WM_FILTER_XHR,
  I = CTUI_WM_FILTER_IMAGE,
  D = CTUI_WM_FILTER_DOCUMENT,
  P = CTUI_WM_FILTER_POPUP,
  M = CTUI_WM_FILTER_MEDIA,
};

static const char *PAGE = "https://www.example.test/";
static int g_differ; /* the index and all the rules disagreed */
static char g_why[256];
/* the app's filters (ctui_wm_filter_open()) */
static CTUI_WM_FILTER_APP g_filters;

static CTUI_WM_FILTER *list(const char *text, CTUI_WM_FILTER_COUNTS *counts) {
  CTUI_WM_FILTER *filter = ctui_wm_filter_new();
  CTUI_WM_FILTER_COUNTS filter_counts;
  ctui_wm_filter_add(filter, text, strlen(text), "t",
                     counts ? counts : &filter_counts);

  return filter;
}

/* url fetched as type for page blocked: by the index, the same as by
 * every rule in turn (g_differ counts where not), the rule in g_why */
static int blocks(const CTUI_WM_FILTER *filter, const char *url,
                  const char *page, int type) {
  char other[256] = "";
  g_why[0] = '\0';
  int a = ctui_wm_filter_match(filter, url, page, type, g_why, sizeof g_why);
  int b =
      ctui_wm_filter_match_all(filter, url, page, type, other, sizeof other);

  if (a != b || strcmp(g_why, other)) {
    if (g_differ++ < 5) {
      printf("  differ: %s on %s (%d): %d %s / %d %s\n", url, page ? page : "-",
             type, a, g_why, b, other);
    }
  }

  return a;
}

static void test_types(void) {
  CTUI_WM_FILTER_COUNTS counts;
  CTUI_WM_FILTER *filter = list("||ads.example^\n"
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
                                &counts);

  CTUI_TEST_ASSERT(counts.rules == 11 && counts.skipped == 0,
                   "every type known (%d %d)", counts.rules, counts.skipped);
  CTUI_TEST_ASSERT(blocks(filter, "https://ads.example/", PAGE, S) &&
                       blocks(filter, "https://ads.example/", NULL, D) &&
                       blocks(filter, "https://x.ads.example/", NULL, D) &&
                       !blocks(filter, "https://cdn.example/ads/a", NULL, D) &&
                       blocks(filter, "https://cdn.example/ads/a", PAGE, I) &&
                       !blocks(filter, "https://x.test/banner/1", NULL, D) &&
                       !blocks(filter, "https://tracker.example/", NULL, D),
                   "no types: all but the document -- a host's own rule "
                   "the document too");
  CTUI_TEST_ASSERT(!blocks(filter, "https://ads.example/", PAGE, P) &&
                       blocks(filter, "https://pop.example/", PAGE, P) &&
                       !blocks(filter, "https://pop.example/", PAGE, S) &&
                       blocks(filter, "https://every.example/", PAGE, P) &&
                       blocks(filter, "https://every.example/", NULL, D) &&
                       blocks(filter, "https://page.example/", NULL, D) &&
                       !blocks(filter, "https://page.example/", PAGE, S),
                   "popup only when said; $all and $document");
  CTUI_TEST_ASSERT(blocks(filter, "https://x.test/clip.mp4", PAGE, M) &&
                       !blocks(filter, "https://x.test/clip.mp4", PAGE, I) &&
                       blocks(filter, "https://x.test/font.woff", PAGE,
                              CTUI_WM_FILTER_FONT) &&
                       blocks(filter, "wss://ws.example/s", PAGE,
                              CTUI_WM_FILTER_WEBSOCKET) &&
                       blocks(filter, "https://x.test/nopics/a", PAGE, S) &&
                       !blocks(filter, "https://x.test/nopics/a", PAGE, I),
                   "media, font, websocket, ~image");
  ctui_wm_filter_free(filter);
}

static void test_parties(void) {
  CTUI_WM_FILTER *filter = list("/p3$3p\n"
                                "/p1$1p\n"
                                "/s3$strict3p\n"
                                "/s1$strict1p\n"
                                "/mix$1p,strict3p\n"
                                "/g$domain=google.*|~mail.google.*\n"
                                "/to$to=cdn.example|~img.cdn.example\n"
                                "/deny$denyallow=good.example\n",
                                NULL);
  const char *same = "https://cdn.example.test/";

  CTUI_TEST_ASSERT(
      !blocks(filter, "https://cdn.example.test/p3", PAGE, S) &&
          blocks(filter, "https://other.test/p3", PAGE, S) &&
          blocks(filter, "https://cdn.example.test/p1", PAGE, S) &&
          blocks(filter, "https://cdn.example.test/s3", PAGE, S) &&
          !blocks(filter, "https://www.example.test/s3", PAGE, S) &&
          blocks(filter, "https://www.example.test/s1", PAGE, S) &&
          !blocks(filter, "https://cdn.example.test/s1", PAGE, S) &&
          blocks(filter, "https://cdn.example.test/mix", PAGE, S) &&
          !blocks(filter, "https://www.example.test/mix", PAGE, S) &&
          !blocks(filter, "https://other.test/mix", same, S),
      "3p / 1p by site, strict3p / strict1p by host, together");
  CTUI_TEST_ASSERT(
      blocks(filter, "https://x.test/g", "https://www.google.co.uk/", S) &&
          blocks(filter, "https://x.test/g", "https://google.de/", S) &&
          !blocks(filter, "https://x.test/g", "https://mail.google.de/", S) &&
          !blocks(filter, "https://x.test/g", "https://google.evil.test/", S) &&
          !blocks(filter, "https://x.test/g", NULL, S),
      "domain=: an entity (google.*), excluded ones");
  CTUI_TEST_ASSERT(blocks(filter, "https://a.cdn.example/to", PAGE, S) &&
                       !blocks(filter, "https://img.cdn.example/to", PAGE, S) &&
                       !blocks(filter, "https://other.test/to", PAGE, S) &&
                       blocks(filter, "https://other.test/deny", PAGE, S) &&
                       !blocks(filter, "https://a.good.example/deny", PAGE, S),
                   "to= and denyallow=: the address's host");
  ctui_wm_filter_free(filter);
}

static void test_exceptions(void) {
  CTUI_WM_FILTER_COUNTS counts;
  CTUI_WM_FILTER *filter = list("||ads.example^\n"
                                "@@||ads.example/ok/\n"
                                "||force.example^$important\n"
                                "@@||force.example^\n"
                                "/gone.js$script\n"
                                "/gone.js$script,badfilter\n"
                                "/late.js$badfilter\n"
                                "/late.js\n"
                                "/kept.js$script,domain=a.test\n"
                                "/kept.js$script,badfilter\n",
                                &counts);

  CTUI_TEST_ASSERT(counts.rules == 7,
                   "the badfilters themselves not rules (%d)", counts.rules);
  CTUI_TEST_ASSERT(blocks(filter, "https://ads.example/x", PAGE, S) &&
                       !blocks(filter, "https://ads.example/ok/x", PAGE, S) &&
                       blocks(filter, "https://force.example/x", PAGE, S) &&
                       strstr(g_why, "$important"),
                   "@@ excepts; $important over it");
  CTUI_TEST_ASSERT(
      !blocks(filter, "https://x.test/gone.js", PAGE, S) &&
          !blocks(filter, "https://x.test/late.js", PAGE, S) &&
          blocks(filter, "https://x.test/kept.js", "https://a.test/", S),
      "$badfilter: the same rule out, before or after it, "
      "another one kept");
  ctui_wm_filter_free(filter);
}

static void test_later(void) {
  CTUI_WM_FILTER_COUNTS counts;
  CTUI_WM_FILTER *filter =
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
           &counts);

  CTUI_TEST_ASSERT(counts.rules == 9 && counts.skipped == 3,
                   "held: %d, skipped: %d", counts.rules, counts.skipped);
  CTUI_TEST_ASSERT(
      blocks(filter, "https://ga.example/ga.js", PAGE, S) &&
          !blocks(filter, "https://rr.example/x.js", PAGE, S) &&
          !blocks(filter, "https://rp.example/?utm_source=a", PAGE, S) &&
          blocks(filter, "https://site.example/a", PAGE, S) == 0 &&
          blocks(filter, "https://e.example/x.gif", PAGE, I) &&
          blocks(filter, "https://r.example/a.js", PAGE, S) &&
          blocks(filter, "https://u.example/a.js", PAGE, S),
      "$redirect= blocks meanwhile; redirect-rule, removeparam "
      "and the hide switches don't");
  ctui_wm_filter_free(filter);
}

static void test_regex(void) {
  CTUI_WM_FILTER_COUNTS counts;
  CTUI_WM_FILTER *filter =
      list("/^https?:\\/\\/[a-z]{8}\\.com\\/[0-9a-z]{1,4}\\.js$/$script,3p\n"
           "/\\/[\\w-]+\\/pixel\\d+\\.gif/\n"
           "/[^\\/]ad-(?:top|side)\\.png/$image\n"
           "/lazy.*?end$/\n"
           "/CaSe/$match-case\n"
           "/(?=look)ahead/\n"
           "/\\bword/\n"
           "/[\\]x-]q/\n",
           &counts);

  CTUI_TEST_ASSERT(counts.rules == 6 && counts.skipped == 2,
                   "lookarounds and \\b skipped (%d %d)", counts.rules,
                   counts.skipped);
  CTUI_TEST_ASSERT(
      blocks(filter, "https://abcdefgh.com/x1.js", PAGE, S) &&
          !blocks(filter, "https://abcdefg.com/x1.js", PAGE, S) &&
          !blocks(filter, "https://abcdefgh.com/x1.js?v=1", PAGE, S) &&
          !blocks(filter, "https://abcdefgh.com/x1.js", PAGE, I),
      "anchors, counts, options after a regex ending in $");
  CTUI_TEST_ASSERT(
      blocks(filter, "https://x.test/a-b_c/pixel12.gif", PAGE, I) &&
          !blocks(filter, "https://x.test/a.b/pixel12.gif", PAGE, I) &&
          blocks(filter, "https://x.test/sad-top.png", PAGE, I) &&
          !blocks(filter, "https://x.test/ad-top.png", PAGE, I) &&
          blocks(filter, "https://x.test/LAZY/mid/END", PAGE, I) &&
          blocks(filter, "https://x.test/CaSe", PAGE, I) &&
          !blocks(filter, "https://x.test/case", PAGE, I) &&
          blocks(filter, "https://x.test/]q", PAGE, I) &&
          blocks(filter, "https://x.test/-q", PAGE, I),
      "\\w \\d [^\\/] (?:) lazy; case; ] and - in a class");
  ctui_wm_filter_free(filter);
  /* what a regex can't match without, looked for first: never more */
  filter = list("/colou?r\\.js/\n"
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
  CTUI_TEST_ASSERT(blocks(filter, "https://x.test/color.js", PAGE, S) &&
                       blocks(filter, "https://x.test/colour.js", PAGE, S) &&
                       blocks(filter, "https://x.test/xy.gif", PAGE, S) &&
                       blocks(filter, "https://x.test/bcd", PAGE, S) &&
                       blocks(filter, "https://x.test/barbaz", PAGE, S) &&
                       blocks(filter, "https://x.test/two", PAGE, S) &&
                       blocks(filter, "https://x.test/abbbc.png", PAGE, S) &&
                       blocks(filter, "https://x.test/a.php?x=1", PAGE, S) &&
                       blocks(filter, "https://x.test/AbC1", PAGE, S) &&
                       !blocks(filter, "https://x.test/abc1", PAGE, S) &&
                       blocks(filter, "https://x.test/ads/12", PAGE, S) &&
                       blocks(filter, "https://x.test/z)qw", PAGE, S) &&
                       !blocks(filter, "https://x.test/colr.js", PAGE, S),
                   "a regex's literal: optional parts, groups, classes, an "
                   "alternation left out");
  ctui_wm_filter_free(filter);
}

static void test_tokens(void) {
  /* rules with no token that holds whole, with a common one, anchored */
  CTUI_WM_FILTER *filter = list("ads\n"
                                "*banner*\n"
                                "/js/track\n"
                                "|https://start.example/\n"
                                "||host.example:8080/\n"
                                "||pre.\n"
                                "end.js|\n"
                                "^x^\n"
                                "/%20ad%20/\n",
                                NULL);
  CTUI_TEST_ASSERT(
      blocks(filter, "https://x.test/xadsy", PAGE, S) &&
          blocks(filter, "https://x.test/topbanners", PAGE, S) &&
          blocks(filter, "https://x.test/js/tracker.js", PAGE, S) &&
          blocks(filter, "https://start.example/a", PAGE, S) &&
          blocks(filter, "http://host.example:8080/a", PAGE, S) &&
          !blocks(filter, "http://host.example/a", PAGE, S) &&
          blocks(filter, "https://pre.example/", PAGE, S) &&
          blocks(filter, "https://a.pre.example/", PAGE, S) &&
          blocks(filter, "https://x.test/the-end.js", PAGE, S) &&
          blocks(filter, "https://x.test/a/x/b", PAGE, S) &&
          blocks(filter, "https://x.test/%20ad%20/", PAGE, S),
      "found whatever the token");
  ctui_wm_filter_free(filter);
  /* fuzz: a host holding a separator matched as far as it (the index
   * looked up only its whole); a line of only @@ (read past its end) */
  CTUI_WM_FILTER_COUNTS counts;
  filter = list("||ads.example^\n\x14\n@@\n@@$script\n", &counts);
  CTUI_TEST_ASSERT(blocks(filter, "x://a}.ads.example^b|c/d", PAGE, I) &&
                       !strncmp(g_why, "||ads.example^", 14) &&
                       counts.rules == 3 && counts.skipped == 1,
                   "a host with a separator in it; @@ alone");
  ctui_wm_filter_free(filter);
}

/* a made-up list of thousands from a few words, against addresses from
 * the same words: the index finds what every rule in turn does */
static unsigned g_seed = 12345;
static unsigned rnd(unsigned count) {
  g_seed = g_seed * 1103515245u + 12345u;
  return (g_seed >> 16) % count;
}

/* a host from HOSTS: one of a few hundred */
static const char *const HOSTS[] = {"ads.example",      "cdn.example",
                                    "x.test",           "a.b.example",
                                    "www.example.test", "evil.example"};
static const char *made_host(char *buf, size_t cap) {
  snprintf(buf, cap, "n%u.%s", rnd(40), HOSTS[rnd(6)]);
  return buf;
}

static void test_index(void) {
  static const char *const WORDS[] = {"ads", "track", "pixel",  "js", "cdn",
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
  size_t cap = 1 << 20;
  size_t off = 0;
  char *text = malloc(cap);

  for (int i = 0; i < 800; i++) {
    char rule[256];
    char pat[160] = "";
    char h[64];
    int kind = (int)rnd(6);

    if (kind == 0) {
      snprintf(pat, sizeof pat, "||%s^", made_host(h, sizeof h));
    }

    else if (kind == 1) {
      snprintf(pat, sizeof pat, "||%s/%s",
               rnd(4) ? made_host(h, sizeof h) : HOSTS[rnd(6)], WORDS[rnd(10)]);
    }

    else if (kind == 2) {
      snprintf(pat, sizeof pat, "/%s/*%s%u", WORDS[rnd(10)], WORDS[rnd(10)],
               rnd(10));
    }

    else if (kind == 3) {
      snprintf(pat, sizeof pat, "%s%u%s", WORDS[rnd(10)], rnd(10),
               rnd(2) ? "." : "^");
    }

    else if (kind == 4) {
      snprintf(pat, sizeof pat, "|https://%s/%s|", made_host(h, sizeof h),
               WORDS[rnd(10)]);
    }

    else {
      snprintf(pat, sizeof pat, "/%s[0-9]\\.%s/", WORDS[rnd(9)], WORDS[rnd(9)]);
    }

    snprintf(rule, sizeof rule, "%s%s%s\n", rnd(5) ? "" : "@@", pat,
             OPT[rnd(9)]);
    size_t len = strlen(rule);

    memcpy(text + off, rule, len);
    off += len;
  }

  CTUI_WM_FILTER *filter = ctui_wm_filter_new();
  CTUI_WM_FILTER_COUNTS counts;
  ctui_wm_filter_add(filter, text, off, "made", &counts);
  free(text);
  int hits = 0;

  g_differ = 0;
  for (int i = 0; i < 3000; i++) {
    char url[256];
    char h[64];
    snprintf(url, sizeof url, "https://%s/%s/%s%u.%s?q=%s",
             rnd(5) ? made_host(h, sizeof h) : HOSTS[rnd(6)], WORDS[rnd(10)],
             WORDS[rnd(10)], rnd(10), WORDS[rnd(10)], WORDS[rnd(10)]);
    const char *page = rnd(3) ? PAGE : rnd(2) ? NULL : "https://cdn.example/";

    hits += blocks(filter, url, page, 1 << rnd(7));
  }

  CTUI_TEST_ASSERT(g_differ == 0 && hits > 300 && hits < 2800,
                   "%d rules, 3000 addresses: %d blocked, %d differ",
                   counts.rules, hits, g_differ);
  ctui_wm_filter_free(filter);
}

/* uBlock Origin's !#if: nothing here is an environment named */
static void test_ifs(void) {
  CTUI_WM_FILTER *filter = list("!#if env_mobile\n||mob.test^\n!#else\n"
                                "||desk.test^\n!#endif\n"
                                "!#if !ext_ubol && (env_x || !cap_y)\n"
                                "||nested.test^\n!#if env_firefox\n||ff.test^\n"
                                "!#else\n||notff.test^\n!#endif\n!#endif\n"
                                "!#if env_safari\n!#if !env_x\n||deep.test^\n"
                                "!#else\n||deep2.test^\n!#endif\n!#endif\n"
                                "||after.test^\n",
                                NULL);
  CTUI_TEST_ASSERT(!blocks(filter, "https://mob.test/", PAGE, S) &&
                       blocks(filter, "https://desk.test/", PAGE, S) &&
                       blocks(filter, "https://nested.test/", PAGE, S) &&
                       !blocks(filter, "https://ff.test/", PAGE, S) &&
                       blocks(filter, "https://notff.test/", PAGE, S) &&
                       !blocks(filter, "https://deep.test/", PAGE, S) &&
                       !blocks(filter, "https://deep2.test/", PAGE, S) &&
                       blocks(filter, "https://after.test/", PAGE, S),
                   "!#if / !#else / !#endif, nested, !, &&, ||, ()");
  ctui_wm_filter_free(filter);
}

static int no_net(const CSERVE_HTTP_REQ *req, CSERVE_HTTP_REPLY *reply,
                  char *err, size_t cap) {
  (void)req;
  memset(reply, 0, sizeof *reply);
  snprintf(err, cap, "no net in the tests");

  return -1;
}

static void put_file(const char *dir, const char *name, const char *text) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

/* subscribed lists: fetched (file:/// here), their includes put in (the
 * false !#if's and another folder's left out, a missing one said), kept,
 * due by their Expires, read by filter_open() */
static void test_lists(void) {
  char dir[64] = "/tmp/filterlists-XXXXXX";
  char site[128];
  char state[128];

  if (!mkdtemp(dir)) {
    return;
  }

  snprintf(site, sizeof site, "%s/site", dir);
  snprintf(state, sizeof state, "%s/state", dir);
  mkdir(site, 0700);
  mkdir(state, 0700);
  put_file(site, "main.txt",
           "[Adblock Plus 2.0]\n! Title: Made Up\n! Expires: 2 days\n"
           "||main.test^\n!#include sub.txt\n!#if env_mobile\n"
           "!#include mobile.txt\n!#endif\n!#include ../evil.txt\n"
           "!#include gone.txt\n||last.test^\n");
  put_file(site, "sub.txt", "||sub.test^\n");
  put_file(site, "mobile.txt", "||mob.test^\n");
  put_file(dir, "evil.txt", "||evil.test^\n");
  put_file(site, "hosts.txt", "# a hosts file\n0.0.0.0 h.test\n");
  put_file(site, "page.txt", "<html><p>not a list</p>\n");
  char lists[1024];

  snprintf(lists, sizeof lists,
           "! mine\nfile://%s/main.txt\nfile://%s/hosts.txt\n"
           "file://%s/none.txt\nfile://%s/page.txt\n",
           site, site, site, site);
  put_file(state, "lists", lists);
  static const CTUI_WM_NET_OPS NONET = {.http = no_net};
  CTUI_WM_FETCH *fetch = ctui_wm_fetch_new(&NONET, 1, NULL);
  long long now = 1800000000LL;
  CTUI_WM_FILTER_UPDATE *update =
      ctui_wm_filter_update_start(fetch, state, 0, now);

  for (int i = 0;
       update && i < 500 && !ctui_wm_filter_update_done(update, NULL, NULL);
       i++) {
    struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
    poll(&poll_fd, 1, 20);
    CTUI_WM_FETCHED fetched;

    while (ctui_wm_fetch_take(fetch, &fetched)) {
      if (!ctui_wm_filter_update_take(update, &fetched)) {
        ctui_wm_fetched_free(&fetched);
      }
    }
  }

  int kept = 0;
  int failed = 0;

  ctui_wm_filter_update_done(update, &kept, &failed);
  CTUI_TEST_ASSERT(
      update && kept == 2 && failed == 2 &&
          strstr(ctui_wm_filter_update_said(update, 0), "Made Up") &&
          strstr(ctui_wm_filter_update_said(update, 3), "not a filter list"),
      "two kept; one missing, a web page not taken (%d %d)", kept, failed);
  ctui_wm_filter_update_free(update);
  CTUI_WM_FILTER_LIST *filter_list;
  int count = ctui_wm_filter_lists_read(state, &filter_list);

  CTUI_TEST_ASSERT(
      count == 4 && !strcmp(filter_list[0].title, "Made Up") &&
          !strcmp(filter_list[1].title, "hosts.txt") &&
          filter_list[0].expires == 2 * 86400 &&
          filter_list[1].expires == 4 * 86400 && filter_list[0].fetched &&
          !filter_list[2].fetched &&
          !ctui_wm_filter_list_due(&filter_list[0],
                                   filter_list[0].fetched + 3600) &&
          ctui_wm_filter_list_due(&filter_list[0],
                                  filter_list[0].fetched + 2 * 86400) &&
          ctui_wm_filter_list_due(&filter_list[2], now),
      "their titles, Expires (or 4 days), when they're due");
  ctui_wm_filter_lists_free(filter_list, count);
  char path[256];
  snprintf(path, sizeof path, "%s/filters", state);
  CTUI_WM_FILTER_COUNTS counts;
  const CTUI_WM_FILTER *filter = ctui_wm_filter_open(&g_filters, path) == 0
                                     ? ctui_wm_filter_app(&g_filters)
                                     : NULL;
  char why[160] = "";

  CTUI_TEST_ASSERT(
      filter &&
          ctui_wm_filter_match(filter, "https://sub.test/", PAGE, S, why,
                               sizeof why) &&
          !strcmp(why, "||sub.test^ (Made Up)") &&
          ctui_wm_filter_match(filter, "https://main.test/", PAGE, S, NULL,
                               0) &&
          ctui_wm_filter_match(filter, "https://last.test/", PAGE, S, NULL,
                               0) &&
          ctui_wm_filter_match(filter, "https://h.test/", PAGE, S, NULL, 0) &&
          !ctui_wm_filter_match(filter, "https://mob.test/", PAGE, S, NULL,
                                0) &&
          !ctui_wm_filter_match(filter, "https://evil.test/", PAGE, S, NULL,
                                0) &&
          ctui_wm_filter_app_list(&g_filters, 0, &counts) == 0 &&
          counts.rules == 3 &&
          ctui_wm_filter_app_list(&g_filters, 2, &counts) == 0 &&
          counts.rules == 0 &&
          ctui_wm_filter_app_list(&g_filters, 4, &counts) != 0,
      "read with the app's filters: the includes in, named by the list");
  ctui_wm_filter_close(&g_filters);
  /* subscribing and not */
  char url[256];

  snprintf(url, sizeof url, "file://%s/hosts.txt", site);
  CTUI_TEST_ASSERT(ctui_wm_filter_lists_set(state, url, 1) == 0 &&
                       ctui_wm_filter_lists_set(state, url, 0) == 0 &&
                       ctui_wm_filter_lists_set(state, url, 0) == 1 &&
                       ctui_wm_filter_lists_read(state, &filter_list) == 3,
                   "unsubscribed; again: nothing to do");
  ctui_wm_filter_lists_free(filter_list, 3);
  snprintf(path, sizeof path, "%s/lists", state);
  unlink(path);
  count = ctui_wm_filter_lists_read(state, &filter_list);
  CTUI_TEST_ASSERT(count == 5 &&
                       !strcmp(filter_list[4].title, "Peter Lowe's Ad and "
                                                     "tracking server list"),
                   "no lists file: uBlock Origin's five");
  ctui_wm_filter_lists_free(filter_list, count);
  ctui_wm_fetch_free(fetch);
  char cmd[256];

  snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
  if (system(cmd) != 0) {
    return;
  }
}

/* the sheet a page gets for names (its classes and ids) */
static int hidden(const CTUI_WM_FILTER *filter, const char *page,
                  const char *const *names, int count, const char *sel) {
  CTUI_BUF css = {0};
  ctui_wm_filter_hide(filter, page, names, count, &css);
  char rule[256];
  snprintf(rule, sizeof rule, "%s{display:none!important}\n", sel);
  int has = css.s && strstr(css.s, rule) != NULL;

  free(css.s);
  return has;
}

/* element hiding: a site's own, the generic ones by their leading class
 * or id, the exceptions, the switches, what's left out */
static void test_hide(void) {
  CTUI_WM_FILTER_COUNTS counts;
  CTUI_WM_FILTER *filter = list("##.ad-banner\n"
                                "##.sponsored > div\n"
                                "###top-ad\n"
                                "##div[id^=\"gpt-\"]\n"
                                "www.example.test##.site-only\n"
                                "~nope.test##.not-on-nope\n"
                                "www.example.test#@#.ad-banner\n"
                                "#@#.harmless\n"
                                "##.harmless\n"
                                "##.x:has-text(foo)\n"
                                "##+js(set, a, 1)\n"
                                "www.example.test#?#.proc\n"
                                "##.bad{color:red}\n"
                                "##a[href=\"x\n"
                                "##.p:not(.q\n"
                                "##.e\\\n"
                                "##.a, .b\n"
                                "google.*##.g-ad\n"
                                "shush.test##.s\n"
                                "@@||quiet.test^$generichide\n"
                                "@@||shush.test^$specifichide\n",
                                &counts);
  CTUI_TEST_ASSERT(counts.cosmetic == 12 && counts.skipped == 7 &&
                       counts.rules == 2,
                   "taken: 12; procedural, scriptlets, #?#, selectors that "
                   "could break out (a brace, an open quote or bracket, a "
                   "last backslash) out (%d %d %d)",
                   counts.cosmetic, counts.skipped, counts.rules);
  static const char *const NAMES[] = {".ad-banner", ".sponsored",   "#top-ad",
                                      ".harmless",  ".not-on-nope", ".x",
                                      ".a"};
  const char *ex = "https://www.example.test/a";

  CTUI_TEST_ASSERT(hidden(filter, ex, NAMES, 7, ".site-only") &&
                       hidden(filter, ex, NAMES, 7, ".sponsored > div") &&
                       hidden(filter, ex, NAMES, 7, "#top-ad") &&
                       hidden(filter, ex, NAMES, 7, "div[id^=\"gpt-\"]") &&
                       hidden(filter, ex, NAMES, 7, ".not-on-nope") &&
                       hidden(filter, ex, NAMES, 7, ".a, .b") &&
                       !hidden(filter, ex, NAMES, 7, ".ad-banner") &&
                       !hidden(filter, ex, NAMES, 7, ".harmless"),
                   "a site's own, the generic ones it has, less the "
                   "exceptions");
  CTUI_TEST_ASSERT(
      !hidden(filter, ex, NULL, 0, ".sponsored > div") &&
          hidden(filter, ex, NULL, 0, "div[id^=\"gpt-\"]") &&
          hidden(filter, ex, NULL, 0, ".a, .b") &&
          hidden(filter, "https://other.test/", NAMES, 7, ".ad-banner") &&
          !hidden(filter, "https://nope.test/", NAMES, 7, ".not-on-nope") &&
          !hidden(filter, "https://other.test/", NAMES, 7, ".site-only"),
      "a leading class only where the page has it; the rest "
      "on every page; ~domains");
  CTUI_TEST_ASSERT(
      hidden(filter, "https://www.google.co.uk/", NULL, 0, ".g-ad") &&
          !hidden(filter, "https://google.evil.test/", NULL, 0, ".g-ad") &&
          !hidden(filter, "https://quiet.test/", NAMES, 7, "#top-ad") &&
          !hidden(filter, "https://quiet.test/", NULL, 0,
                  "div[id^=\"gpt-\"]") &&
          !hidden(filter, "https://shush.test/", NULL, 0, ".s") &&
          hidden(filter, "https://shush.test/", NAMES, 7, "#top-ad"),
      "entities; $generichide, $specifichide");
  ctui_wm_filter_free(filter);
}

/* url as clean() leaves it ("-" untouched), how many went */
static int cleaned(const CTUI_WM_FILTER *filter, const char *url,
                   const char *page, char *out, size_t cap, char *said,
                   size_t saidcap) {
  snprintf(out, cap, "-");
  return ctui_wm_filter_clean(filter, url, page, D, out, cap, said, saidcap);
}

/* $removeparam: by name, by regex, by site; exceptions; the fragment and
 * the rest kept */
static void test_clean(void) {
  CTUI_WM_FILTER *filter = list("$removeparam=utm_source\n"
                                "$removeparam=/^utm_[a-z]+=/\n"
                                "||site.test^$removeparam=ref\n"
                                "$removeparam=/^x=1$/i\n"
                                "@@||all.test^$removeparam\n"
                                "@@||keep.test^$removeparam=ref\n"
                                "||keep.test^$removeparam=ref\n"
                                "$removeparam=/^(/\n",
                                NULL);
  char out[512];
  char said[128];

  CTUI_TEST_ASSERT(
      cleaned(filter, "https://a.test/p?utm_source=x&id=3&utm_medium=y#top",
              NULL, out, sizeof out, said, sizeof said) == 2 &&
          !strcmp(out, "https://a.test/p?id=3#top") &&
          !strcmp(said, "utm_source, utm_medium"),
      "by name and by regex, the rest and the fragment kept (%s; %s)", out,
      said);
  CTUI_TEST_ASSERT(cleaned(filter, "https://site.test/?ref=a&b=1", NULL, out,
                           sizeof out, NULL, 0) == 1 &&
                       !strcmp(out, "https://site.test/?b=1") &&
                       cleaned(filter, "https://other.test/?ref=a", NULL, out,
                               sizeof out, NULL, 0) == 0 &&
                       !strcmp(out, "-") &&
                       cleaned(filter, "https://a.test/?X=1&x=10", NULL, out,
                               sizeof out, NULL, 0) == 1 &&
                       !strcmp(out, "https://a.test/?x=10") &&
                       cleaned(filter, "https://a.test/p?utm_source=1#f", NULL,
                               out, sizeof out, NULL, 0) == 1 &&
                       !strcmp(out, "https://a.test/p#f"),
                   "a site's own; /regex/i on name=value; none left: no ?");
  CTUI_TEST_ASSERT(cleaned(filter, "https://all.test/?utm_source=1&x=1", NULL,
                           out, sizeof out, NULL, 0) == 0 &&
                       cleaned(filter, "https://keep.test/?ref=1&utm_source=2",
                               NULL, out, sizeof out, NULL, 0) == 1 &&
                       !strcmp(out, "https://keep.test/?ref=1") &&
                       cleaned(filter, "https://a.test/p", NULL, out,
                               sizeof out, NULL, 0) == 0,
                   "exceptions: all of them, or one name; no query: nothing");
  ctui_wm_filter_free(filter);
  /* $redirect= and $redirect-rule= */
  filter = list("||ga.test/analytics.js$script,redirect=google-analytics_"
                "analytics.js\n"
                "||t.test^\n"
                "*$script,redirect-rule=noop.js,domain=www.example.test\n"
                "||api.test/ev$xhr,redirect=noop.json:5\n"
                "||rr.test/x.js$script,redirect-rule=noop.js\n",
                NULL);
  char why[160] = "";
  const char *body;
  const char *type;
  size_t len;
  const char *to1 = ctui_wm_filter_redirect(
      filter, "https://ga.test/analytics.js", PAGE, S, why, sizeof why);
  CTUI_TEST_ASSERT(to1 && !strcmp(to1, "google-analytics_analytics.js") &&
                       strstr(why, "||ga.test/analytics.js") &&
                       ctui_wm_filter_resource(to1, &body, &len, &type) == 0 &&
                       strstr(body, "hitCallback") &&
                       !strcmp(type, "text/javascript"),
                   "redirect=: its stand-in, a script");
  const char *to2 =
      ctui_wm_filter_redirect(filter, "https://t.test/x.js", PAGE, S, NULL, 0);
  const char *to3 = ctui_wm_filter_redirect(filter, "https://t.test/x.js",
                                            "https://other.test/", S, NULL, 0);
  const char *to4 =
      ctui_wm_filter_redirect(filter, "https://rr.test/x.js", PAGE, S, NULL, 0);
  const char *to5 =
      ctui_wm_filter_redirect(filter, "https://api.test/ev", PAGE, X, NULL, 0);

  CTUI_TEST_ASSERT(
      to2 && !strcmp(to2, "noop.js") && !to3 && !to4 && to5 &&
          ctui_wm_filter_resource(to5, &body, &len, &type) == 0 &&
          !strcmp(body, "{}") &&
          ctui_wm_filter_resource("1x1.gif", &body, &len, &type) == 0 &&
          len == 43 && !strncmp(body, "GIF89a", 6) &&
          ctui_wm_filter_resource("nope.js", &body, &len, &type) != 0,
      "redirect-rule: only where another rule blocks; a "
      "priority ignored; the pixel; one not had");
  ctui_wm_filter_free(filter);
}

/* a site trusted (@@||site^$document): the lists do nothing on it */
static void test_trust(void) {
  CTUI_WM_FILTER *filter = list("@@||trust.test^$document\n"
                                "||ads.test^\n"
                                "##.ad\n"
                                "$removeparam=x\n"
                                "||ga.test/a.js$script,redirect=noop.js\n"
                                "@@||ads.test/ok\n",
                                NULL);
  const char *trusted_page = "https://www.trust.test/a";
  char out[256];
  static const char *const NAMES[] = {".ad"};

  CTUI_TEST_ASSERT(ctui_wm_filter_trusted(filter, trusted_page) &&
                       !ctui_wm_filter_trusted(filter, PAGE) &&
                       !ctui_wm_filter_trusted(filter, "https://ads.test/ok") &&
                       !blocks(filter, "https://ads.test/x", trusted_page, S) &&
                       blocks(filter, "https://ads.test/x", PAGE, S) &&
                       !hidden(filter, trusted_page, NAMES, 1, ".ad") &&
                       hidden(filter, PAGE, NAMES, 1, ".ad") &&
                       cleaned(filter, "https://www.trust.test/a?x=1",
                               trusted_page, out, sizeof out, NULL, 0) == 0 &&
                       !ctui_wm_filter_redirect(filter, "https://ga.test/a.js",
                                                trusted_page, S, NULL, 0),
                   "a trusted site: nothing blocked, hidden, cleaned or "
                   "stood in for on its pages (an exception without "
                   "$document isn't trust)");
  ctui_wm_filter_free(filter);
  char dir[64] = "/tmp/filtertrust-XXXXXX";
  char path[128];

  if (!mkdtemp(dir)) {
    return;
  }

  snprintf(path, sizeof path, "%s/filters", dir);
  put_file(dir, "filters", "||ads.test^\n");
  int ok =
      ctui_wm_filter_trust(path, "trust.test", 1) == 0 &&
      ctui_wm_filter_trust(path, "trust.test", 1) == 0 &&
      ctui_wm_filter_open(&g_filters, path) == 0 &&
      ctui_wm_filter_trusted(ctui_wm_filter_app(&g_filters), trusted_page) &&
      ctui_wm_filter_match(ctui_wm_filter_app(&g_filters), "https://ads.test/",
                           PAGE, S, NULL, 0);

  ok = ok && ctui_wm_filter_trust(path, "trust.test", 0) == 0 &&
       ctui_wm_filter_open(&g_filters, path) == 0 &&
       !ctui_wm_filter_trusted(ctui_wm_filter_app(&g_filters), trusted_page) &&
       ctui_wm_filter_match(ctui_wm_filter_app(&g_filters), "https://ads.test/",
                            PAGE, S, NULL, 0);
  CTUI_TEST_ASSERT(ok, "trusted in the user's file (once), and not again, "
                       "their rules kept");
  put_file(dir, "filters",
           "! mine\n@@||a.test^$document\r\n||ads.test^\n"
           "@@||b.test^$document,image\n@@||c.test^$document\n");
  char got[64] = "";
  char one[32];

  for (int i = 0; ctui_wm_filter_trust_list(path, i, one, sizeof one); i++) {
    strcat(got, one);
    strcat(got, ";");
  }

  char tiny[4];
  CTUI_TEST_ASSERT(
      !strcmp(got, "a.test;c.test;") &&
          ctui_wm_filter_trust_list(path, 0, tiny, sizeof tiny) == 0 &&
          !ctui_wm_filter_trust_list("/nonexistent/f", 0, one, sizeof one),
      "the trusted sites listed (a CRLF line too; another "
      "$document rule not); one too long left out; no file, none");
  ctui_wm_filter_close(&g_filters);
  unlink(path);
  rmdir(dir);
}

int main(void) {
  ctui_log_init(E_ERR);
  test_clean();
  test_hide();
  test_ifs();
  test_lists();
  test_trust();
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
