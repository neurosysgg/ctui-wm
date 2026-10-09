/* ctui-web's Sites window's rows (apps/web/siteprefs.c): the cookie jar's
 * sites, the scripts' decisions and the user's trusted sites as one row a
 * site, by name; narrowed by what's typed; the columns' words and dates. */
#define _GNU_SOURCE

#include "web/siteprefs.h"

#include "webview/scripts.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NOW 1800000000LL

/* the scripts' decisions, the app's */
static CTUI_WM_SCRIPT_SITES g_sites;

static void put(const char *path, const char *text) {
  FILE *fp = fopen(path, "w");
  if (fp) {
    fputs(text, fp);
    fclose(fp);
  }
}

static void test_rows(void) {
  char dir[] = "/tmp/ctui-siteprefs-XXXXXX";
  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a scratch folder");
    return;
  }
  char scripts[128], filters[128];
  snprintf(scripts, sizeof scripts, "%s/script-sites", dir);
  snprintf(filters, sizeof filters, "%s/filters", dir);
  put(scripts, "allow b.example\nnever c.example\n");
  put(filters, "@@||c.example^$document\n@@||d.example^$document\n");
  ctui_wm_scripts_sites_open(&g_sites, scripts);
  ctui_wm_scripts_sites_decide(&g_sites, "b.example",
                               CTUI_WM_SCRIPT_SITE_SESSION);
  CTUI_WM_COOKIES *jar = ctui_wm_cookies_new(NULL, NULL);
  ctui_wm_cookies_decide(jar, "b.example", CTUI_WM_COOKIES_KEEP);
  ctui_wm_cookies_set(jar, "https://b.example/", NULL, "a=1; Max-Age=60", NOW);
  ctui_wm_cookies_set(jar, "https://www.a.example/", NULL, "w=1", NOW);

  CTUI_WM_WEB_SITEPREFS s = {0};
  CTUI_TEST_ASSERT(
      ctui_wm_web_siteprefs_load(&s, jar, &g_sites, NULL, filters, NOW) == 0 &&
          s.nall == 4 && s.nshown == 4,
      "four sites from three stores, one row each");
  const CTUI_WM_WEB_SITEPREF *a = ctui_wm_web_siteprefs_row(&s, 0),
                             *b = ctui_wm_web_siteprefs_row(&s, 1),
                             *c = ctui_wm_web_siteprefs_row(&s, 2),
                             *d = ctui_wm_web_siteprefs_row(&s, 3);
  CTUI_TEST_ASSERT(a && !strcmp(a->site, "a.example") && a->wanted &&
                       a->cookies == CTUI_WM_COOKIES_ASK,
                   "a site wanting cookies, by name first");
  CTUI_TEST_ASSERT(b && !strcmp(b->site, "b.example") &&
                       b->cookies == CTUI_WM_COOKIES_KEEP && b->count == 1 &&
                       b->lasts == NOW + 60 &&
                       b->scripts == CTUI_WM_SCRIPT_SITE_SESSION &&
                       b->filters == CTUI_WM_WEB_FILTERS_ON,
                   "cookies and scripts on one row (this session's answer)");
  CTUI_TEST_ASSERT(c && c->scripts == CTUI_WM_SCRIPT_SITE_NEVER &&
                       c->filters == CTUI_WM_WEB_FILTERS_TRUSTED && d &&
                       !strcmp(d->site, "d.example") && !d->count,
                   "the scripts' never and the trust merged; trust alone");
  CTUI_TEST_ASSERT(!ctui_wm_web_siteprefs_row(&s, 4) &&
                       ctui_wm_web_siteprefs_find(&s, "c.example") == 2,
                   "past the rows: none; a site found");
  ctui_wm_web_siteprefs_filter(&s, "B.EX");
  CTUI_TEST_ASSERT(
      s.nshown == 1 &&
          !strcmp(ctui_wm_web_siteprefs_row(&s, 0)->site, "b.example") &&
          ctui_wm_web_siteprefs_find(&s, "c.example") == -1,
      "narrowed by what's typed, no case");
  ctui_wm_cookies_decide(jar, "e.example", CTUI_WM_COOKIES_NEVER);
  CTUI_TEST_ASSERT(
      ctui_wm_web_siteprefs_load(&s, jar, &g_sites, NULL, filters, NOW) == 0 &&
          s.nall == 5 && s.nshown == 1 && !strcmp(s.filter, "B.EX"),
      "read again: the new site in, the filter kept");
  ctui_wm_web_siteprefs_filter(&s, "");
  CTUI_TEST_ASSERT(s.nshown == 5, "the filter emptied: all of them");
  ctui_wm_web_siteprefs_free(&s);
  ctui_wm_cookies_free(jar);
  ctui_wm_scripts_sites_close(&g_sites);
  CTUI_TEST_ASSERT(
      ctui_wm_web_siteprefs_load(&s, NULL, &g_sites, NULL, NULL, NOW) == 0 &&
          s.nall == 0 && s.nshown == 0 && !ctui_wm_web_siteprefs_row(&s, 0),
      "nothing known: no rows");
  ctui_wm_web_siteprefs_free(&s);
  unlink(scripts);
  unlink(filters);
  rmdir(dir);
}

static void test_words(void) {
  char w[32];
  ctui_wm_web_siteprefs_when(0, NOW, w, sizeof w);
  CTUI_TEST_ASSERT(!strcmp(w, "session"), "no Expires: a session one");
  ctui_wm_web_siteprefs_when(NOW + 290, NOW, w, sizeof w);
  CTUI_TEST_ASSERT(!strcmp(w, "in 5 min"), "within the hour: minutes");
  setenv("TZ", "UTC", 1);
  tzset();
  ctui_wm_web_siteprefs_when(NOW + 86400, NOW, w, sizeof w);
  CTUI_TEST_ASSERT(!strcmp(w, "2027-01-16"), "later: the date");
  CTUI_TEST_ASSERT(
      !strcmp(ctui_wm_web_siteprefs_cookies_word(CTUI_WM_COOKIES_ALLOW),
              "session") &&
          !strcmp(ctui_wm_web_siteprefs_scripts_word(CTUI_WM_SCRIPT_SITE_ASK),
                  "ask") &&
          !strcmp(
              ctui_wm_web_siteprefs_filters_word(CTUI_WM_WEB_FILTERS_LISTED),
              "a list's"),
      "the columns' words");
}

int main(void) {
  ctui_log_init(E_ERR);
  test_rows();
  test_words();
  return ctui_test_summary();
}
