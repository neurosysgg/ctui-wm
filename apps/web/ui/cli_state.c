/* ctui-web's words for what it keeps: the filter lists (`filters`), the
 * sites' script decisions (`scripts`), where saved logins come from
 * (`passwords`) */
#define _DEFAULT_SOURCE

#include "cli.h"
#include "home.h"
#include "passwords.h"

#include "base/jsonedit.h"
#include "base/plugin.h"
#include "web/cookies.h"
#include "web/filter.h"
#include "webview/scripts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* how old a kept list is, in words */
static void age(long long s, char *out, size_t cap) {
  if (s < 3600) {
    snprintf(out, cap, "%lld min", s / 60);
  } else if (s < 2 * 86400) {
    snprintf(out, cap, "%lld h", s / 3600);
  } else {
    snprintf(out, cap, "%lld days", s / 86400);
  }
}

/* `ctui-web filters lists`: the subscribed ones, kept or not, due when */
static int filter_lists(const char *path, const char *dir) {
  CTUI_WM_FILTER_APP fa = {0};
  CTUI_WM_FILTER_LIST *l;
  int n = ctui_wm_filter_lists_read(dir, &l);
  if (n < 0 || ctui_wm_filter_open(&fa, path) != 0) {
    fprintf(stderr, "ctui-web: out of memory\n");
    return 1;
  }
  long long now = (long long)time(NULL);
  for (int i = 0; i < n; i++) {
    CTUI_WM_FILTER_COUNTS c = {0};
    ctui_wm_filter_app_list(&fa, i, &c);
    char a[32], e[32];
    age(now - l[i].fetched, a, sizeof a);
    age(l[i].expires, e, sizeof e);
    printf("%d. %s\n   %s\n", i + 1, l[i].title, l[i].url);
    if (l[i].fetched) {
      printf("   %d rules, %d element hiding, %d not understood; %lld KB, "
             "fetched %s ago, again after %s%s\n",
             c.rules, c.cosmetic, c.skipped, l[i].bytes >> 10, a, e,
             ctui_wm_filter_list_due(&l[i], now) ? " (due)" : "");
    } else {
      printf("   not fetched yet: ctui-web fetches it at its next start "
             "(or `ctui-web filters update`)\n");
    }
  }
  if (!n) {
    printf("no lists subscribed (`ctui-web filters subscribe URL`)\n");
  }
  ctui_wm_filter_lists_free(l, n);
  ctui_wm_filter_close(&fa);
  return 0;
}

/* `ctui-web filters update [--all]`: the lists due (all) fetched now */
static int filter_update(const char *dir, int all) {
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(ctui_wm_web_net(), 4, NULL);
  if (!fx) {
    fprintf(stderr, "ctui-web: can't start fetching\n");
    return 1;
  }
  CTUI_WM_FILTER_UPDATE *u =
      ctui_wm_filter_update_start(fx, dir, all, (long long)time(NULL));
  if (!u) {
    printf("no list is due (`--all` fetches them anyway)\n");
    ctui_wm_fetch_free(fx);
    return 0;
  }
  while (!ctui_wm_filter_update_done(u, NULL, NULL)) {
    struct pollfd p = {.fd = ctui_wm_fetch_fd(fx), .events = POLLIN};
    poll(&p, 1, 1000);
    CTUI_WM_FETCHED r;
    while (ctui_wm_fetch_take(fx, &r)) {
      if (!ctui_wm_filter_update_take(u, &r)) {
        ctui_wm_fetched_free(&r);
      }
    }
  }
  int failed;
  ctui_wm_filter_update_done(u, NULL, &failed);
  for (int i = 0; ctui_wm_filter_update_said(u, i); i++) {
    printf("%s\n", ctui_wm_filter_update_said(u, i));
  }
  ctui_wm_filter_update_free(u);
  ctui_wm_fetch_free(fx);
  return failed ? 1 : 0;
}

/* `ctui-web filters ...`: the filter lists said, tested, the built-in
 * one turned on / off, the subscribed ones */
int ctui_wm_web_cli_filters(int argc, char **argv) {
  CTUI_WM_FILTER_APP fa = {0};
  char path[4096], dir[4096];
  if (ctui_wm_cookies_path("filters", path, sizeof path) != 0) {
    fprintf(stderr, "ctui-web: no state folder (HOME unset)\n");
    return 1;
  }
  snprintf(dir, sizeof dir, "%.*s", (int)(strrchr(path, '/') - path), path);
  if (argc == 1 && !strcmp(argv[0], "lists")) {
    return filter_lists(path, dir);
  }
  if (argc >= 1 && argc <= 2 && !strcmp(argv[0], "update") &&
      (argc == 1 || !strcmp(argv[1], "--all"))) {
    return filter_update(dir, argc == 2);
  }
  if (argc == 2 &&
      (!strcmp(argv[0], "subscribe") || !strcmp(argv[0], "unsubscribe"))) {
    int on = argv[0][0] == 's';
    const char *url = argv[1];
    CTUI_WM_FILTER_LIST *l = NULL;
    int n = on ? 0 : ctui_wm_filter_lists_read(dir, &l);
    int k = atoi(url);
    if (!on && k >= 1 && k <= n) {
      url = l[k - 1].url; /* by its number in `filters lists` */
    }
    int rc = on && strncmp(url, "https://", 8) && strncmp(url, "http://", 7) &&
                     strncmp(url, "file:///", 8)
                 ? 2
                 : ctui_wm_filter_lists_set(dir, url, on);
    if (rc == 2) {
      fprintf(stderr, "ctui-web: %s: not an http(s) or file:/// address\n",
              url);
    } else if (rc < 0) {
      fprintf(stderr, "ctui-web: %s/lists: can't be written\n", dir);
    } else {
      printf(rc == 1 ? "%s: not subscribed\n"
             : on    ? "%s: subscribed (fetched at ctui-web's next start, or "
                       "`ctui-web filters update`)\n"
                     : "%s: unsubscribed\n",
             url);
    }
    ctui_wm_filter_lists_free(l, n);
    return rc < 0 || rc == 2 ? 1 : 0;
  }
  if (argc == 1 && !strcmp(argv[0], "builtin")) {
    fputs(CTUI_WM_FILTER_DEFAULT, stdout);
    return 0;
  }
  if (argc == 2 && !strcmp(argv[0], "default") &&
      (!strcmp(argv[1], "on") || !strcmp(argv[1], "off"))) {
    if (ctui_wm_filter_set_default(path, argv[1][1] == 'n') != 0) {
      fprintf(stderr, "ctui-web: %s: can't be written\n", path);
      return 1;
    }
    printf("the built-in list: %s\n", argv[1]);
    return 0;
  }
  int type = CTUI_WM_FILTER_SCRIPT;
  if (argc >= 2 && argc <= 4 && !strcmp(argv[0], "test") &&
      (argc < 4 || (type = ctui_wm_filter_type(argv[3])) != 0)) {
    if (ctui_wm_filter_open(&fa, path) != 0) {
      fprintf(stderr, "ctui-web: out of memory\n");
      return 1;
    }
    char why[256];
    int hit = ctui_wm_filter_match(ctui_wm_filter_app(&fa), argv[1],
                                   argc > 2 ? argv[2] : argv[1], type, why,
                                   sizeof why);
    printf("%s: %s%s\n", argv[1], hit ? "blocked by " : "not blocked",
           hit ? why : "");
    ctui_wm_filter_close(&fa);
    return hit ? 0 : 1;
  }
  if (argc != 0) {
    ctui_wm_web_usage(stderr);
    return 2;
  }
  if (ctui_wm_filter_open(&fa, path) != 0) {
    fprintf(stderr, "ctui-web: out of memory\n");
    return 1;
  }
  CTUI_WM_FILTER_COUNTS d, u;
  ctui_wm_filter_app_counts(&fa, &d, &u);
  printf("built-in list: %s", ctui_wm_filter_app_default(&fa) ? "on" : "off");
  if (ctui_wm_filter_app_default(&fa)) {
    printf(", %d rules (`ctui-web filters builtin`)", d.rules);
  }
  CTUI_WM_FILTER_LIST *l;
  int nl = ctui_wm_filter_lists_read(dir, &l);
  int kept = 0, rules = 0;
  for (int i = 0; i < nl; i++) {
    CTUI_WM_FILTER_COUNTS c = {0};
    ctui_wm_filter_app_list(&fa, i, &c);
    kept += l[i].fetched != 0;
    rules += c.rules;
  }
  ctui_wm_filter_lists_free(l, nl);
  printf("\nsubscribed: %d list%s, %d kept, %d rules (`ctui-web filters "
         "lists`)",
         nl, nl == 1 ? "" : "s", kept, rules);
  printf("\nyours: %s: %d rules", path, u.rules);
  if (u.cosmetic || u.skipped) {
    printf(" (%d element hiding ones left for later, %d not understood)",
           u.cosmetic, u.skipped);
  }
  printf("\nthey apply to all a page fetches (the page itself, its "
         "pictures, sheets, frames, scripts and their requests)\n");
  ctui_wm_filter_close(&fa);
  return 0;
}

/* `ctui-web scripts ...`: the sites' script decisions shown or changed */
int ctui_wm_web_cli_scripts(int argc, char **argv) {
  CTUI_WM_SCRIPT_SITES st = {0};
  char path[4096];
  if (ctui_wm_cookies_path("script-sites", path, sizeof path) != 0 ||
      ctui_wm_scripts_sites_open(&st, path) != 0) {
    fprintf(stderr, "ctui-web: no state folder (HOME unset)\n");
    return 1;
  }
  int rc = 0;
  char site[128];
  if (argc == 0) {
    printf("scripts: %s\n", ctui_wm_scripts_sites_off(&st)
                                ? "off (no page asked about, none run)"
                                : "asked once per site");
    char line[256];
    for (int i = 0; ctui_wm_scripts_sites_list(&st, i, line, sizeof line);
         i++) {
      printf("%s\n", line);
    }
  } else if (argc == 1 &&
             (!strcmp(argv[0], "ask") || !strcmp(argv[0], "off"))) {
    rc = ctui_wm_scripts_sites_set_off(&st, argv[0][0] == 'o');
  } else if (argc == 2 &&
             (!strcmp(argv[0], "allow") || !strcmp(argv[0], "never") ||
              !strcmp(argv[0], "forget")) &&
             (strstr(argv[1], "://")
                  ? ctui_wm_cookies_url_site(argv[1], site, sizeof site)
                  : ctui_wm_cookies_site(argv[1], site, sizeof site)) == 0) {
    rc = ctui_wm_scripts_sites_decide(
        &st, site,
        argv[0][0] == 'a'   ? CTUI_WM_SCRIPT_SITE_ALLOW
        : argv[0][0] == 'n' ? CTUI_WM_SCRIPT_SITE_NEVER
                            : CTUI_WM_SCRIPT_SITE_ASK);
    if (rc == 0) {
      printf("%s: %s\n", site,
             argv[0][0] == 'a'   ? "scripts run"
             : argv[0][0] == 'n' ? "scripts never run"
                                 : "asked again");
    }
  } else {
    ctui_wm_scripts_sites_close(&st);
    ctui_wm_web_usage(stderr);
    return 2;
  }
  if (rc != 0) {
    fprintf(stderr, "ctui-web: %s: can't be written\n", path);
  }
  ctui_wm_scripts_sites_close(&st);
  return rc != 0;
}

/* `passwords [FROM]`: where saved logins come from, said, or set (to a
 * store that opens) */
int ctui_wm_web_cli_passwords(const char *from) {
  char path[4096], err[512], set[4096], used[4096];
  if (ctui_wm_web_home_path("passwords.json", path, sizeof path) != 0) {
    fprintf(stderr, "ctui-web: no config folder (HOME unset)\n");
    return 1;
  }
  if (!from) {
    struct stat st;
    char *text = stat(path, &st) == 0
                     ? ctui_wm_jsonedit_load(path, err, sizeof err)
                     : NULL;
    int on = ctui_wm_web_pass_from(text, set, sizeof set);
    free(text);
    if (!on) {
      printf("no saved logins: `ctui-web passwords zen` reads Zen's\n");
      return 0;
    }
    from = set;
  }
  if (strcmp(from, "off") != 0) {
    const CTUI_WM_PLUGIN *moz =
        ctui_wm_plugin_load("moz", NULL, err, sizeof err);
    const CTUI_WM_PASS_OPS *ops = moz ? moz->pass : NULL;
    if (!ops) {
      fprintf(stderr, "ctui-web: can't read saved logins: %s\n",
              moz ? "the moz plugin has no pass slot" : err);
      return 1;
    }
    int rc = ctui_wm_web_pass_open(ops, from, getenv("HOME"), used, sizeof used,
                                   err, sizeof err);
    ops->close();
    if (rc != 0) {
      fprintf(stderr, "ctui-web: %s\n", err);
      return 1;
    }
  }
  if (from != set) {
    char dir[4096];
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = '\0';
    for (char *p = dir + 1; *p; p++) { /* its parents too */
      if (*p == '/') {
        *p = '\0';
        mkdir(dir, 0755);
        *p = '/';
      }
    }
    mkdir(dir, 0755);
    char *text = ctui_wm_web_pass_text(from);
    int rc = ctui_wm_jsonedit_save(path, text, err, sizeof err);
    free(text);
    if (rc != 0) {
      fprintf(stderr, "ctui-web: %s\n", err);
      return 1;
    }
  }
  if (!strcmp(from, "off")) {
    printf("no saved logins (%s)\n", path);
  } else {
    int named = strcmp(from, used) != 0;
    printf("saved logins from %s%s%s%s, read live: p on a login form fills "
           "one\n",
           used, named ? " (" : "", named ? from : "", named ? ")" : "");
  }
  return 0;
}
