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

static const char *PG = "https://www.example.test/";
static int g_differ; /* the index and all the rules disagreed */
static char g_why[256];
/* the app's filters (ctui_wm_filter_open()) */
static CTUI_WM_FILTER_APP g_fa;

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

/* uBlock Origin's !#if: nothing here is an environment named */
static void test_ifs(void) {
  CTUI_WM_FILTER *f = list("!#if env_mobile\n||mob.test^\n!#else\n"
                           "||desk.test^\n!#endif\n"
                           "!#if !ext_ubol && (env_x || !cap_y)\n"
                           "||nested.test^\n!#if env_firefox\n||ff.test^\n"
                           "!#else\n||notff.test^\n!#endif\n!#endif\n"
                           "!#if env_safari\n!#if !env_x\n||deep.test^\n"
                           "!#else\n||deep2.test^\n!#endif\n!#endif\n"
                           "||after.test^\n",
                           NULL);
  CTUI_TEST_ASSERT(!blocks(f, "https://mob.test/", PG, S) &&
                       blocks(f, "https://desk.test/", PG, S) &&
                       blocks(f, "https://nested.test/", PG, S) &&
                       !blocks(f, "https://ff.test/", PG, S) &&
                       blocks(f, "https://notff.test/", PG, S) &&
                       !blocks(f, "https://deep.test/", PG, S) &&
                       !blocks(f, "https://deep2.test/", PG, S) &&
                       blocks(f, "https://after.test/", PG, S),
                   "!#if / !#else / !#endif, nested, !, &&, ||, ()");
  ctui_wm_filter_free(f);
}

static int no_net(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                  char *err, size_t cap) {
  (void)req;
  memset(rep, 0, sizeof *rep);
  snprintf(err, cap, "no net in the tests");
  return -1;
}

static void put_file(const char *dir, const char *name, const char *text) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  FILE *fp = fopen(path, "w");
  if (fp) {
    fputs(text, fp);
    fclose(fp);
  }
}

/* subscribed lists: fetched (file:/// here), their includes put in (the
 * false !#if's and another folder's left out, a missing one said), kept,
 * due by their Expires, read by filter_open() */
static void test_lists(void) {
  char dir[64] = "/tmp/filterlists-XXXXXX", site[128], state[128];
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
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(&NONET, 1, NULL);
  long long now = 1800000000LL;
  CTUI_WM_FILTER_UPDATE *u = ctui_wm_filter_update_start(fx, state, 0, now);
  for (int i = 0; u && i < 500 && !ctui_wm_filter_update_done(u, NULL, NULL);
       i++) {
    struct pollfd p = {.fd = ctui_wm_fetch_fd(fx), .events = POLLIN};
    poll(&p, 1, 20);
    CTUI_WM_FETCHED r;
    while (ctui_wm_fetch_take(fx, &r)) {
      if (!ctui_wm_filter_update_take(u, &r)) {
        ctui_wm_fetched_free(&r);
      }
    }
  }
  int kept = 0, failed = 0;
  ctui_wm_filter_update_done(u, &kept, &failed);
  CTUI_TEST_ASSERT(
      u && kept == 2 && failed == 2 &&
          strstr(ctui_wm_filter_update_said(u, 0), "Made Up") &&
          strstr(ctui_wm_filter_update_said(u, 3), "not a filter list"),
      "two kept; one missing, a web page not taken (%d %d)", kept, failed);
  ctui_wm_filter_update_free(u);
  CTUI_WM_FILTER_LIST *l;
  int n = ctui_wm_filter_lists_read(state, &l);
  CTUI_TEST_ASSERT(
      n == 4 && !strcmp(l[0].title, "Made Up") &&
          !strcmp(l[1].title, "hosts.txt") && l[0].expires == 2 * 86400 &&
          l[1].expires == 4 * 86400 && l[0].fetched && !l[2].fetched &&
          !ctui_wm_filter_list_due(&l[0], l[0].fetched + 3600) &&
          ctui_wm_filter_list_due(&l[0], l[0].fetched + 2 * 86400) &&
          ctui_wm_filter_list_due(&l[2], now),
      "their titles, Expires (or 4 days), when they're due");
  ctui_wm_filter_lists_free(l, n);
  char path[256];
  snprintf(path, sizeof path, "%s/filters", state);
  CTUI_WM_FILTER_COUNTS c;
  const CTUI_WM_FILTER *f =
      ctui_wm_filter_open(&g_fa, path) == 0 ? ctui_wm_filter_app(&g_fa) : NULL;
  char why[160] = "";
  CTUI_TEST_ASSERT(
      f &&
          ctui_wm_filter_match(f, "https://sub.test/", PG, S, why,
                               sizeof why) &&
          !strcmp(why, "||sub.test^ (Made Up)") &&
          ctui_wm_filter_match(f, "https://main.test/", PG, S, NULL, 0) &&
          ctui_wm_filter_match(f, "https://last.test/", PG, S, NULL, 0) &&
          ctui_wm_filter_match(f, "https://h.test/", PG, S, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://mob.test/", PG, S, NULL, 0) &&
          !ctui_wm_filter_match(f, "https://evil.test/", PG, S, NULL, 0) &&
          ctui_wm_filter_app_list(&g_fa, 0, &c) == 0 && c.rules == 3 &&
          ctui_wm_filter_app_list(&g_fa, 2, &c) == 0 && c.rules == 0 &&
          ctui_wm_filter_app_list(&g_fa, 4, &c) != 0,
      "read with the app's filters: the includes in, named by the list");
  ctui_wm_filter_close(&g_fa);
  /* subscribing and not */
  char url[256];
  snprintf(url, sizeof url, "file://%s/hosts.txt", site);
  CTUI_TEST_ASSERT(ctui_wm_filter_lists_set(state, url, 1) == 0 &&
                       ctui_wm_filter_lists_set(state, url, 0) == 0 &&
                       ctui_wm_filter_lists_set(state, url, 0) == 1 &&
                       ctui_wm_filter_lists_read(state, &l) == 3,
                   "unsubscribed; again: nothing to do");
  ctui_wm_filter_lists_free(l, 3);
  snprintf(path, sizeof path, "%s/lists", state);
  unlink(path);
  n = ctui_wm_filter_lists_read(state, &l);
  CTUI_TEST_ASSERT(n == 5 && !strcmp(l[4].title, "Peter Lowe's Ad and "
                                                 "tracking server list"),
                   "no lists file: uBlock Origin's five");
  ctui_wm_filter_lists_free(l, n);
  ctui_wm_fetch_free(fx);
  char cmd[256];
  snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
  if (system(cmd) != 0) {
    return;
  }
}

/* the sheet a page gets for names (its classes and ids) */
static int hidden(const CTUI_WM_FILTER *f, const char *page,
                  const char *const *names, int n, const char *sel) {
  CTUI_BUF css = {0};
  ctui_wm_filter_hide(f, page, names, n, &css);
  char rule[256];
  snprintf(rule, sizeof rule, "%s{display:none!important}\n", sel);
  int has = css.s && strstr(css.s, rule) != NULL;
  free(css.s);
  return has;
}

/* element hiding: a site's own, the generic ones by their leading class
 * or id, the exceptions, the switches, what's left out */
static void test_hide(void) {
  CTUI_WM_FILTER_COUNTS c;
  CTUI_WM_FILTER *f = list("##.ad-banner\n"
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
                           &c);
  CTUI_TEST_ASSERT(c.cosmetic == 12 && c.skipped == 7 && c.rules == 2,
                   "taken: 12; procedural, scriptlets, #?#, selectors that "
                   "could break out (a brace, an open quote or bracket, a "
                   "last backslash) out (%d %d %d)",
                   c.cosmetic, c.skipped, c.rules);
  static const char *const NAMES[] = {".ad-banner", ".sponsored",   "#top-ad",
                                      ".harmless",  ".not-on-nope", ".x",
                                      ".a"};
  const char *ex = "https://www.example.test/a";
  CTUI_TEST_ASSERT(hidden(f, ex, NAMES, 7, ".site-only") &&
                       hidden(f, ex, NAMES, 7, ".sponsored > div") &&
                       hidden(f, ex, NAMES, 7, "#top-ad") &&
                       hidden(f, ex, NAMES, 7, "div[id^=\"gpt-\"]") &&
                       hidden(f, ex, NAMES, 7, ".not-on-nope") &&
                       hidden(f, ex, NAMES, 7, ".a, .b") &&
                       !hidden(f, ex, NAMES, 7, ".ad-banner") &&
                       !hidden(f, ex, NAMES, 7, ".harmless"),
                   "a site's own, the generic ones it has, less the "
                   "exceptions");
  CTUI_TEST_ASSERT(
      !hidden(f, ex, NULL, 0, ".sponsored > div") &&
          hidden(f, ex, NULL, 0, "div[id^=\"gpt-\"]") &&
          hidden(f, ex, NULL, 0, ".a, .b") &&
          hidden(f, "https://other.test/", NAMES, 7, ".ad-banner") &&
          !hidden(f, "https://nope.test/", NAMES, 7, ".not-on-nope") &&
          !hidden(f, "https://other.test/", NAMES, 7, ".site-only"),
      "a leading class only where the page has it; the rest "
      "on every page; ~domains");
  CTUI_TEST_ASSERT(
      hidden(f, "https://www.google.co.uk/", NULL, 0, ".g-ad") &&
          !hidden(f, "https://google.evil.test/", NULL, 0, ".g-ad") &&
          !hidden(f, "https://quiet.test/", NAMES, 7, "#top-ad") &&
          !hidden(f, "https://quiet.test/", NULL, 0, "div[id^=\"gpt-\"]") &&
          !hidden(f, "https://shush.test/", NULL, 0, ".s") &&
          hidden(f, "https://shush.test/", NAMES, 7, "#top-ad"),
      "entities; $generichide, $specifichide");
  ctui_wm_filter_free(f);
}

/* url as clean() leaves it ("-" untouched), how many went */
static int cleaned(const CTUI_WM_FILTER *f, const char *url, const char *page,
                   char *out, size_t cap, char *said, size_t saidcap) {
  snprintf(out, cap, "-");
  return ctui_wm_filter_clean(f, url, page, D, out, cap, said, saidcap);
}

/* $removeparam: by name, by regex, by site; exceptions; the fragment and
 * the rest kept */
static void test_clean(void) {
  CTUI_WM_FILTER *f = list("$removeparam=utm_source\n"
                           "$removeparam=/^utm_[a-z]+=/\n"
                           "||site.test^$removeparam=ref\n"
                           "$removeparam=/^x=1$/i\n"
                           "@@||all.test^$removeparam\n"
                           "@@||keep.test^$removeparam=ref\n"
                           "||keep.test^$removeparam=ref\n"
                           "$removeparam=/^(/\n",
                           NULL);
  char out[512], said[128];
  CTUI_TEST_ASSERT(
      cleaned(f, "https://a.test/p?utm_source=x&id=3&utm_medium=y#top", NULL,
              out, sizeof out, said, sizeof said) == 2 &&
          !strcmp(out, "https://a.test/p?id=3#top") &&
          !strcmp(said, "utm_source, utm_medium"),
      "by name and by regex, the rest and the fragment kept (%s; %s)", out,
      said);
  CTUI_TEST_ASSERT(cleaned(f, "https://site.test/?ref=a&b=1", NULL, out,
                           sizeof out, NULL, 0) == 1 &&
                       !strcmp(out, "https://site.test/?b=1") &&
                       cleaned(f, "https://other.test/?ref=a", NULL, out,
                               sizeof out, NULL, 0) == 0 &&
                       !strcmp(out, "-") &&
                       cleaned(f, "https://a.test/?X=1&x=10", NULL, out,
                               sizeof out, NULL, 0) == 1 &&
                       !strcmp(out, "https://a.test/?x=10") &&
                       cleaned(f, "https://a.test/p?utm_source=1#f", NULL, out,
                               sizeof out, NULL, 0) == 1 &&
                       !strcmp(out, "https://a.test/p#f"),
                   "a site's own; /regex/i on name=value; none left: no ?");
  CTUI_TEST_ASSERT(
      cleaned(f, "https://all.test/?utm_source=1&x=1", NULL, out, sizeof out,
              NULL, 0) == 0 &&
          cleaned(f, "https://keep.test/?ref=1&utm_source=2", NULL, out,
                  sizeof out, NULL, 0) == 1 &&
          !strcmp(out, "https://keep.test/?ref=1") &&
          cleaned(f, "https://a.test/p", NULL, out, sizeof out, NULL, 0) == 0,
      "exceptions: all of them, or one name; no query: nothing");
  ctui_wm_filter_free(f);
  /* $redirect= and $redirect-rule= */
  f = list("||ga.test/analytics.js$script,redirect=google-analytics_"
           "analytics.js\n"
           "||t.test^\n"
           "*$script,redirect-rule=noop.js,domain=www.example.test\n"
           "||api.test/ev$xhr,redirect=noop.json:5\n"
           "||rr.test/x.js$script,redirect-rule=noop.js\n",
           NULL);
  char why[160] = "";
  const char *body, *type;
  size_t len;
  const char *r1 = ctui_wm_filter_redirect(f, "https://ga.test/analytics.js",
                                           PG, S, why, sizeof why);
  CTUI_TEST_ASSERT(r1 && !strcmp(r1, "google-analytics_analytics.js") &&
                       strstr(why, "||ga.test/analytics.js") &&
                       ctui_wm_filter_resource(r1, &body, &len, &type) == 0 &&
                       strstr(body, "hitCallback") &&
                       !strcmp(type, "text/javascript"),
                   "redirect=: its stand-in, a script");
  const char *r2 =
      ctui_wm_filter_redirect(f, "https://t.test/x.js", PG, S, NULL, 0);
  const char *r3 = ctui_wm_filter_redirect(f, "https://t.test/x.js",
                                           "https://other.test/", S, NULL, 0);
  const char *r4 =
      ctui_wm_filter_redirect(f, "https://rr.test/x.js", PG, S, NULL, 0);
  const char *r5 =
      ctui_wm_filter_redirect(f, "https://api.test/ev", PG, X, NULL, 0);
  CTUI_TEST_ASSERT(
      r2 && !strcmp(r2, "noop.js") && !r3 && !r4 && r5 &&
          ctui_wm_filter_resource(r5, &body, &len, &type) == 0 &&
          !strcmp(body, "{}") &&
          ctui_wm_filter_resource("1x1.gif", &body, &len, &type) == 0 &&
          len == 43 && !strncmp(body, "GIF89a", 6) &&
          ctui_wm_filter_resource("nope.js", &body, &len, &type) != 0,
      "redirect-rule: only where another rule blocks; a "
      "priority ignored; the pixel; one not had");
  ctui_wm_filter_free(f);
}

/* a site trusted (@@||site^$document): the lists do nothing on it */
static void test_trust(void) {
  CTUI_WM_FILTER *f = list("@@||trust.test^$document\n"
                           "||ads.test^\n"
                           "##.ad\n"
                           "$removeparam=x\n"
                           "||ga.test/a.js$script,redirect=noop.js\n"
                           "@@||ads.test/ok\n",
                           NULL);
  const char *tp = "https://www.trust.test/a";
  char out[256];
  static const char *const NAMES[] = {".ad"};
  CTUI_TEST_ASSERT(
      ctui_wm_filter_trusted(f, tp) && !ctui_wm_filter_trusted(f, PG) &&
          !ctui_wm_filter_trusted(f, "https://ads.test/ok") &&
          !blocks(f, "https://ads.test/x", tp, S) &&
          blocks(f, "https://ads.test/x", PG, S) &&
          !hidden(f, tp, NAMES, 1, ".ad") && hidden(f, PG, NAMES, 1, ".ad") &&
          cleaned(f, "https://www.trust.test/a?x=1", tp, out, sizeof out, NULL,
                  0) == 0 &&
          !ctui_wm_filter_redirect(f, "https://ga.test/a.js", tp, S, NULL, 0),
      "a trusted site: nothing blocked, hidden, cleaned or "
      "stood in for on its pages (an exception without "
      "$document isn't trust)");
  ctui_wm_filter_free(f);
  char dir[64] = "/tmp/filtertrust-XXXXXX", path[128];
  if (!mkdtemp(dir)) {
    return;
  }
  snprintf(path, sizeof path, "%s/filters", dir);
  put_file(dir, "filters", "||ads.test^\n");
  int ok = ctui_wm_filter_trust(path, "trust.test", 1) == 0 &&
           ctui_wm_filter_trust(path, "trust.test", 1) == 0 &&
           ctui_wm_filter_open(&g_fa, path) == 0 &&
           ctui_wm_filter_trusted(ctui_wm_filter_app(&g_fa), tp) &&
           ctui_wm_filter_match(ctui_wm_filter_app(&g_fa), "https://ads.test/",
                                PG, S, NULL, 0);
  ok = ok && ctui_wm_filter_trust(path, "trust.test", 0) == 0 &&
       ctui_wm_filter_open(&g_fa, path) == 0 &&
       !ctui_wm_filter_trusted(ctui_wm_filter_app(&g_fa), tp) &&
       ctui_wm_filter_match(ctui_wm_filter_app(&g_fa), "https://ads.test/", PG,
                            S, NULL, 0);
  CTUI_TEST_ASSERT(ok, "trusted in the user's file (once), and not again, "
                       "their rules kept");
  put_file(dir, "filters",
           "! mine\n@@||a.test^$document\r\n||ads.test^\n"
           "@@||b.test^$document,image\n@@||c.test^$document\n");
  char got[64] = "", one[32];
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
  ctui_wm_filter_close(&g_fa);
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
