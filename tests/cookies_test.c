/* src/web/cookies.c: sites by the heuristic, cookie dates, the jar's
 * rules (asked first, never, first-party only, Domain / Path / Secure /
 * the name prefixes, expiry), the Cookie header's order, and what's kept
 * on disk (the decisions, cookies.txt for the kept sites alone). */
#define _POSIX_C_SOURCE 200809L

#include "web/cookies.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NOW 1800000000LL

static CTUI_WM_COOKIES *g_cookies;
static char g_header[4096];

static const char *site(const char *host) {
  static char text[256];
  if (ctui_wm_cookies_site(host, text, sizeof text) != 0) {
    return "(none)";
  }

  return text;
}

static const char *hdr(const char *url, const char *party) {
  ctui_wm_cookies_header(g_cookies, url, party, NOW, g_header, sizeof g_header);
  return g_header;
}

static int set(const char *url, const char *value) {
  return ctui_wm_cookies_set(g_cookies, url, NULL, value, NOW);
}

static void test_sites(void) {
  CTUI_TEST_ASSERT(!strcmp(site("www.github.com"), "github.com"),
                   "www.github.com's site: github.com");
  CTUI_TEST_ASSERT(!strcmp(site("GitHub.COM."), "github.com"),
                   "case and a trailing dot don't count");
  CTUI_TEST_ASSERT(!strcmp(site("news.bbc.co.uk"), "bbc.co.uk") &&
                       !strcmp(site("www.abc.net.au"), "abc.net.au"),
                   "under a country's second level: three labels");
  CTUI_TEST_ASSERT(!strcmp(site("co.uk"), "co.uk"),
                   "the second level alone is itself");
  CTUI_TEST_ASSERT(!strcmp(site("www.heise.de"), "heise.de"),
                   "a country's code alone: two labels");
  CTUI_TEST_ASSERT(!strcmp(site("a.b.alice.github.io"), "alice.github.io") &&
                       !strcmp(site("github.io"), "github.io"),
                   "a hosting suffix: each user's name a site");
  CTUI_TEST_ASSERT(!strcmp(site("192.168.1.10"), "192.168.1.10") &&
                       !strcmp(site("[::1]"), "[::1]") &&
                       !strcmp(site("localhost"), "localhost"),
                   "an address, a one-label host: their own sites");
  char text[64];

  CTUI_TEST_ASSERT(
      ctui_wm_cookies_url_site("https://me@Docs.GitHub.com:8443/x?y#z", text,
                               sizeof text) == 0 &&
          !strcmp(text, "github.com"),
      "a URL's site: userinfo, port, case dropped");
  CTUI_TEST_ASSERT(
      ctui_wm_cookies_url_site("gemini://x.org/", text, sizeof text) == -1,
      "only http(s) URLs have cookies");
}

static void test_dates(void) {
  CTUI_TEST_ASSERT(ctui_wm_cookies_date("Wed, 21 Oct 2015 07:28:00 GMT") ==
                       1445412480LL,
                   "RFC 1123");
  CTUI_TEST_ASSERT(ctui_wm_cookies_date("Sunday, 06-Nov-94 08:49:37 GMT") ==
                       784111777LL,
                   "RFC 850, a two-digit year");
  CTUI_TEST_ASSERT(ctui_wm_cookies_date("Sun Nov  6 08:49:37 1994") ==
                       784111777LL,
                   "asctime's");
  CTUI_TEST_ASSERT(ctui_wm_cookies_date("Thu, 01-Jan-2037 00:00:00 GMT") ==
                       2114380800LL,
                   "past 2038's 32 bits");
  CTUI_TEST_ASSERT(ctui_wm_cookies_date("tomorrow") == -1 &&
                       ctui_wm_cookies_date("32 Jan 2020 00:00:00") == -1 &&
                       ctui_wm_cookies_date("1 Jan 2020") == -1 &&
                       ctui_wm_cookies_date("") == -1,
                   "not dates: words, day 32, no time, nothing");
}

static void test_asked_first(void) {
  g_cookies = ctui_wm_cookies_new(NULL, NULL);
  CTUI_TEST_ASSERT(ctui_wm_cookies_policy(g_cookies, "github.com") ==
                       CTUI_WM_COOKIES_ASK,
                   "a site starts undecided");
  CTUI_TEST_ASSERT(set("https://github.com/login", "user_session=abc") == 0 &&
                       !hdr("https://github.com/", NULL)[0],
                   "undecided: its cookie dropped");
  CTUI_TEST_ASSERT(ctui_wm_cookies_wanted(g_cookies, "github.com"),
                   "... and the site noted as wanting them");
  ctui_wm_cookies_asked(g_cookies, "github.com");
  CTUI_TEST_ASSERT(!ctui_wm_cookies_wanted(g_cookies, "github.com"),
                   "asked: no longer noted");
  ctui_wm_cookies_decide(g_cookies, "github.com", CTUI_WM_COOKIES_ALLOW);
  CTUI_TEST_ASSERT(
      set("https://github.com/login", "user_session=abc") == 1 &&
          !strcmp(hdr("https://github.com/x", NULL), "user_session=abc"),
      "allowed: kept and sent back");
  ctui_wm_cookies_decide(g_cookies, "evil.example", CTUI_WM_COOKIES_NEVER);
  CTUI_TEST_ASSERT(set("https://evil.example/", "t=1") == 0 &&
                       !ctui_wm_cookies_wanted(g_cookies, "evil.example"),
                   "never: dropped and not asked about");
  ctui_wm_cookies_decide(g_cookies, "github.com", CTUI_WM_COOKIES_NEVER);
  CTUI_TEST_ASSERT(!hdr("https://github.com/x", NULL)[0],
                   "turned to never: its cookies gone");
  ctui_wm_cookies_free(g_cookies);
}

static void test_first_party(void) {
  g_cookies = ctui_wm_cookies_new(NULL, NULL);
  ctui_wm_cookies_decide(g_cookies, "github.com", CTUI_WM_COOKIES_ALLOW);
  ctui_wm_cookies_decide(g_cookies, "githubassets.com", CTUI_WM_COOKIES_ALLOW);
  set("https://github.com/", "s=1; Domain=github.com");
  set("https://github.githubassets.com/", "a=1");
  CTUI_TEST_ASSERT(
      !strcmp(hdr("https://avatars.github.com/u", "github.com"), "s=1"),
      "the page's site's picture carries its cookie");
  CTUI_TEST_ASSERT(
      !hdr("https://github.githubassets.com/x.css", "github.com")[0],
      "another site's sheet doesn't, though it holds one");
  CTUI_TEST_ASSERT(ctui_wm_cookies_take(
                       g_cookies, "https://tracker.example/p.gif", "github.com",
                       "Set-Cookie: id=1\r\n", 18, NOW) == 0 &&
                       !ctui_wm_cookies_wanted(g_cookies, "tracker.example"),
                   "another site's reply in a page: dropped, not even noted");
  ctui_wm_cookies_free(g_cookies);
}

static void test_attributes(void) {
  g_cookies = ctui_wm_cookies_new(NULL, NULL);
  ctui_wm_cookies_decide(g_cookies, "example.com", CTUI_WM_COOKIES_ALLOW);
  ctui_wm_cookies_decide(g_cookies, "bbc.co.uk", CTUI_WM_COOKIES_ALLOW);
  set("https://www.example.com/a/b/page", "host=1");
  set("https://www.example.com/", "dom=2; Domain=.Example.COM; Path=/");
  CTUI_TEST_ASSERT(!strcmp(hdr("https://shop.example.com/", NULL), "dom=2"),
                   "Domain= reaches the site's other hosts, host-only "
                   "ones don't");
  CTUI_TEST_ASSERT(
      !strcmp(hdr("https://www.example.com/a/b/c", NULL), "host=1; dom=2"),
      "the default path: the page's folder; longer paths first");
  CTUI_TEST_ASSERT(!strcmp(hdr("https://www.example.com/a/bc", NULL), "dom=2"),
                   "/a/b doesn't match /a/bc");
  CTUI_TEST_ASSERT(
      set("https://www.example.com/", "x=1; Domain=other.com") == 0 &&
          set("https://news.bbc.co.uk/", "x=1; Domain=co.uk") == 0 &&
          set("https://www.example.com/", "x=1; Domain=com") == 0,
      "Domain= another site's or a shared suffix: refused");
  CTUI_TEST_ASSERT(set("https://news.bbc.co.uk/", "y=1; domain=bbc.co.uk") == 1,
                   "... the site's own under co.uk: taken");
  set("https://www.example.com/", "sec=1; Secure; Path=/");
  CTUI_TEST_ASSERT(!strcmp(hdr("http://www.example.com/", NULL), "dom=2") &&
                       strstr(hdr("https://www.example.com/", NULL), "sec=1"),
                   "Secure: over https only");
  CTUI_TEST_ASSERT(set("http://www.example.com/", "sec=2; Path=/") == 0,
                   "an http page can't overwrite a Secure one");
  CTUI_TEST_ASSERT(set("http://www.example.com/", "s2=1; Secure") == 0,
                   "nor set one");
  CTUI_TEST_ASSERT(
      set("https://www.example.com/", "__Secure-a=1") == 0 &&
          set("https://www.example.com/", "__Secure-a=1; Secure") == 1,
      "__Secure-: needs Secure");
  CTUI_TEST_ASSERT(
      set("https://www.example.com/", "__Host-a=1; Secure; Path=/; "
                                      "Domain=example.com") == 0 &&
          set("https://www.example.com/x/", "__Host-a=1; Secure") == 0 &&
          set("https://www.example.com/", "__Host-a=1; Secure; Path=/") == 1,
      "__Host-: Secure, no Domain, Path=/");
  CTUI_TEST_ASSERT(set("https://www.example.com/", "a=b\rc") == 0 &&
                       set("https://www.example.com/", "a\tb=c") == 0 &&
                       set("https://www.example.com/",
                           "x=1; Path=/\n.example.com\tTRUE\t/\tFALSE\t0\t"
                           "evil\t1") == 0,
                   "a control character in a name, value or attribute: "
                   "refused (a Path's line break would have been a "
                   "cookies.txt line of its own; fuzz)");
  CTUI_TEST_ASSERT(set("https://www.example.com/", "novalue") == 0 &&
                       set("https://www.example.com/", "=v") == 0,
                   "no '=', no name: ignored");
  set("https://www.example.com/", "dom=3; Domain=example.com; Path=/");
  CTUI_TEST_ASSERT(!strcmp(hdr("https://shop.example.com/", NULL), "dom=3"),
                   "a namesake replaced");
  set("https://www.example.com/",
      "dom=; Domain=example.com; Path=/; Max-Age=0");
  CTUI_TEST_ASSERT(!hdr("https://shop.example.com/", NULL)[0],
                   "Max-Age=0 removes it");
  set("https://www.example.com/", "e=1; Path=/; Expires=Thu, 01 Jan 1970 "
                                  "00:00:00 GMT");
  set("https://www.example.com/", "m=1; Path=/; Max-Age=60; Expires=Thu, 01 "
                                  "Jan 1970 00:00:00 GMT");
  CTUI_TEST_ASSERT(!strstr(hdr("https://www.example.com/", NULL), "e=1") &&
                       strstr(g_header, "m=1"),
                   "an Expires in the past isn't kept; Max-Age wins over it");
  ctui_wm_cookies_header(g_cookies, "https://www.example.com/", NULL, NOW + 61,
                         g_header, sizeof g_header);
  CTUI_TEST_ASSERT(!strstr(g_header, "m=1"), "... and runs out");
  ctui_wm_cookies_free(g_cookies);
}

static void test_take(void) {
  g_cookies = ctui_wm_cookies_new(NULL, NULL);
  ctui_wm_cookies_decide(g_cookies, "lobste.rs", CTUI_WM_COOKIES_ALLOW);
  const char h[] = "Content-Type: text/html\r\n"
                   "set-cookie: a=1; path=/; HttpOnly; SameSite=Lax\r\n"
                   "Set-Cookie:   b = two words ; Path=/\r\n"
                   "X-Set-Cookie: c=3\r\n";

  CTUI_TEST_ASSERT(ctui_wm_cookies_take(g_cookies, "https://lobste.rs/login",
                                        NULL, h, sizeof h - 1, NOW) == 2,
                   "two Set-Cookie lines taken, another header not");
  CTUI_TEST_ASSERT(!strcmp(hdr("https://lobste.rs/", NULL), "a=1; b=two words"),
                   "... sent in the order they came, trimmed");
  char small[8];

  CTUI_TEST_ASSERT(ctui_wm_cookies_header(g_cookies, "https://lobste.rs/", NULL,
                                          NOW, small, sizeof small) == 3 &&
                       !strcmp(small, "a=1"),
                   "what doesn't fit is left out whole");
  ctui_wm_cookies_decide(g_cookies, "many.example", CTUI_WM_COOKIES_ALLOW);
  char value[32];

  for (int i = 0; i < 70; i++) {
    snprintf(value, sizeof value, "k%d=1", i);
    set("https://many.example/", value);
  }

  CTUI_TEST_ASSERT(ctui_wm_cookies_count(g_cookies, "many.example", NOW) ==
                           60 &&
                       !strstr(hdr("https://many.example/", NULL), "k0=") &&
                       strstr(g_header, "k69="),
                   "60 a site: the oldest go");
  ctui_wm_cookies_forget(g_cookies, "many.example");
  CTUI_TEST_ASSERT(ctui_wm_cookies_count(g_cookies, "many.example", NOW) == 0 &&
                       ctui_wm_cookies_policy(g_cookies, "many.example") ==
                           CTUI_WM_COOKIES_ALLOW,
                   "forgotten: signed out, still allowed");
  ctui_wm_cookies_free(g_cookies);
}

static void test_disk(void) {
  char dir[] = "/tmp/ctui-cookies-XXXXXX";
  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return;
  }

  char sites[128];
  char jar[128];

  snprintf(sites, sizeof sites, "%s/s/cookie-sites", dir);
  snprintf(jar, sizeof jar, "%s/s/cookies.txt", dir);
  g_cookies = ctui_wm_cookies_new(sites, jar);
  ctui_wm_cookies_decide(g_cookies, "kept.example", CTUI_WM_COOKIES_KEEP);
  ctui_wm_cookies_decide(g_cookies, "brief.example", CTUI_WM_COOKIES_ALLOW);
  set("https://kept.example/", "sess=1; Path=/");
  set("https://www.kept.example/", "long=2; Domain=kept.example; Path=/; "
                                   "Max-Age=3600; Secure");
  set("https://brief.example/", "b=1; Path=/");
  CTUI_TEST_ASSERT(ctui_wm_cookies_save(g_cookies) == 0, "saved");
  struct stat file_info;
  CTUI_TEST_ASSERT(stat(jar, &file_info) == 0 &&
                       (file_info.st_mode & 0777) == 0600,
                   "cookies.txt is the user's alone");
  ctui_wm_cookies_free(g_cookies);
  FILE *file = fopen(jar, "r");
  char all[2048] = "";
  size_t got = file ? fread(all, 1, sizeof all - 1, file) : 0;

  all[got] = '\0';
  if (file) {
    fclose(file);
  }

  CTUI_TEST_ASSERT(strstr(all, "kept.example\tFALSE\t/\tFALSE\t0\tsess\t1\n") &&
                       strstr(all, ".kept.example\tTRUE\t/\tTRUE\t") &&
                       !strstr(all, "brief"),
                   "the kept site's in Netscape's format, the allowed one's "
                   "not");
  g_cookies = ctui_wm_cookies_new(sites, jar);
  CTUI_TEST_ASSERT(ctui_wm_cookies_policy(g_cookies, "kept.example") ==
                           CTUI_WM_COOKIES_KEEP &&
                       ctui_wm_cookies_policy(g_cookies, "brief.example") ==
                           CTUI_WM_COOKIES_ALLOW,
                   "the decisions read back");
  CTUI_TEST_ASSERT(
      !strcmp(hdr("https://kept.example/", NULL), "sess=1; long=2"),
      "the kept cookies read back, session ones too");
  CTUI_TEST_ASSERT(!hdr("https://brief.example/", NULL)[0],
                   "the allowed site's gone with the last run");
  ctui_wm_cookies_decide(g_cookies, "kept.example", CTUI_WM_COOKIES_ALLOW);
  ctui_wm_cookies_free(g_cookies);
  file = fopen(jar, "r");
  got = file ? fread(all, 1, sizeof all - 1, file) : 0;
  all[got] = '\0';

  if (file) {
    fclose(file);
  }

  CTUI_TEST_ASSERT(!strstr(all, "kept.example"),
                   "no longer kept: off the disk");
  /* the user's own edit: a site turned to never by hand */
  file = fopen(sites, "w");

  if (file) {
    fputs("# mine\nnever  Kept.Example\nkeep www.other.example\nbogus x\n",
          file);
    fclose(file);
  }

  g_cookies = ctui_wm_cookies_new(sites, jar);
  CTUI_TEST_ASSERT(ctui_wm_cookies_policy(g_cookies, "kept.example") ==
                           CTUI_WM_COOKIES_NEVER &&
                       ctui_wm_cookies_policy(g_cookies, "other.example") ==
                           CTUI_WM_COOKIES_KEEP,
                   "an edited file: case, spaces, a host for its site");
  ctui_wm_cookies_free(g_cookies);
  unlink(jar);
  unlink(sites);
  snprintf(sites, sizeof sites, "%s/s", dir);
  rmdir(sites);
  rmdir(dir);
}

static void test_listing(void) {
  g_cookies = ctui_wm_cookies_new(NULL, NULL);
  ctui_wm_cookies_decide(g_cookies, "b.example", CTUI_WM_COOKIES_KEEP);
  ctui_wm_cookies_decide(g_cookies, "never.example", CTUI_WM_COOKIES_NEVER);
  ctui_wm_cookies_decide(g_cookies, "a.example", CTUI_WM_COOKIES_ALLOW);
  set("https://b.example/", "z=1; Path=/");
  set("https://www.b.example/", "y=2; Domain=b.example; Path=/x; "
                                "Max-Age=60; Secure; HttpOnly");
  set("https://www.b.example/", "y=3; Path=/");
  set("https://wants.example/", "w=1");
  CTUI_WM_COOKIES_SITE *cookies_site = NULL;
  int total = ctui_wm_cookies_sites(g_cookies, NOW, &cookies_site);

  CTUI_TEST_ASSERT(total == 4 && !strcmp(cookies_site[0].site, "a.example") &&
                       cookies_site[0].count == 0 &&
                       !strcmp(cookies_site[1].site, "b.example") &&
                       cookies_site[1].count == 3 &&
                       cookies_site[1].policy == CTUI_WM_COOKIES_KEEP &&
                       cookies_site[1].lasts == NOW + 60 &&
                       !strcmp(cookies_site[2].site, "never.example") &&
                       !strcmp(cookies_site[3].site, "wants.example") &&
                       cookies_site[3].wanted &&
                       cookies_site[3].policy == CTUI_WM_COOKIES_ASK,
                   "the sites by name: decided, holding cookies, wanting them");
  free(cookies_site);
  CTUI_WM_COOKIE *cookie = NULL;

  total = ctui_wm_cookies_list(g_cookies, "b.example", NOW, &cookie);
  CTUI_TEST_ASSERT(total == 3 && !strcmp(cookie[0].name, "y") &&
                       !strcmp(cookie[0].domain, "b.example") &&
                       !strcmp(cookie[0].path, "/x") && cookie[0].secure &&
                       cookie[0].http_only && !cookie[0].host_only &&
                       cookie[0].expires == NOW + 60 &&
                       !strcmp(cookie[1].domain, "www.b.example") &&
                       cookie[1].host_only && !cookie[1].expires &&
                       !strcmp(cookie[2].name, "z") &&
                       !strcmp(cookie[2].value, "1"),
                   "a site's cookies by name, domain, path, copied whole");
  CTUI_TEST_ASSERT(
      ctui_wm_cookies_remove(g_cookies, cookie[0].name, cookie[0].domain,
                             cookie[0].path) == 1 &&
          ctui_wm_cookies_remove(g_cookies, "y", "b.example", "/x") == 0 &&
          ctui_wm_cookies_count(g_cookies, "b.example", NOW) == 2,
      "one removed by name, domain and path; once");
  ctui_wm_cookies_list_free(cookie, total);
  CTUI_TEST_ASSERT(ctui_wm_cookies_list(g_cookies, "a.example", NOW, &cookie) ==
                           0 &&
                       !cookie,
                   "a site with none: an empty list");
  total = ctui_wm_cookies_list(g_cookies, "b.example", NOW + 61, &cookie);
  CTUI_TEST_ASSERT(total == 2, "an expired one isn't listed");
  ctui_wm_cookies_list_free(cookie, total);
  ctui_wm_cookies_free(g_cookies);
  g_cookies = ctui_wm_cookies_new(NULL, NULL);
  CTUI_TEST_ASSERT(ctui_wm_cookies_sites(g_cookies, NOW, &cookies_site) == 0 &&
                       !cookies_site,
                   "an empty jar: no sites");
  ctui_wm_cookies_free(g_cookies);
}

int main(void) {
  ctui_log_init(E_ERR);
  test_listing();
  test_sites();
  test_dates();
  test_asked_first();
  test_first_party();
  test_attributes();
  test_take();
  test_disk();

  return ctui_test_summary();
}
