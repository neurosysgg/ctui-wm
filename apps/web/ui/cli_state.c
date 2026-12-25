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
static void age(long long seconds, char *out, size_t cap) {
  if (seconds < 3600) {
    snprintf(out, cap, "%lld min", seconds / 60);
  }

  else if (seconds < 2 * 86400) {
    snprintf(out, cap, "%lld h", seconds / 3600);
  }

  else {
    snprintf(out, cap, "%lld days", seconds / 86400);
  }
}

/* `ctui-web filters lists`: the subscribed ones, kept or not, due when */
static int filter_lists(const char *path, const char *dir) {
  CTUI_WM_FILTER_APP app = {0};
  CTUI_WM_FILTER_LIST *list;
  int count = ctui_wm_filter_lists_read(dir, &list);

  if (count < 0 || ctui_wm_filter_open(&app, path) != 0) {
    fprintf(stderr, "ctui-web: out of memory\n");
    return 1;
  }

  long long now = (long long)time(NULL);
  for (int i = 0; i < count; i++) {
    CTUI_WM_FILTER_COUNTS counts = {0};
    ctui_wm_filter_app_list(&app, i, &counts);
    char age_text[32];
    char end[32];

    age(now - list[i].fetched, age_text, sizeof age_text);
    age(list[i].expires, end, sizeof end);
    printf("%d. %s\n   %s\n", i + 1, list[i].title, list[i].url);

    if (list[i].fetched) {
      printf("   %d rules, %d element hiding, %d not understood; %lld KB, "
             "fetched %s ago, again after %s%s\n",
             counts.rules, counts.cosmetic, counts.skipped, list[i].bytes >> 10,
             age_text, end,
             ctui_wm_filter_list_due(&list[i], now) ? " (due)" : "");
    }

    else {
      printf("   not fetched yet: ctui-web fetches it at its next start "
             "(or `ctui-web filters update`)\n");
    }
  }

  if (!count) {
    printf("no lists subscribed (`ctui-web filters subscribe URL`)\n");
  }

  ctui_wm_filter_lists_free(list, count);
  ctui_wm_filter_close(&app);
  return 0;
}

/* `ctui-web filters update [--all]`: the lists due (all) fetched now */
static int filter_update(const char *dir, int all) {
  CTUI_WM_FETCH *fetch = ctui_wm_fetch_new(ctui_wm_web_net(), 4, NULL);
  if (!fetch) {
    fprintf(stderr, "ctui-web: can't start fetching\n");
    return 1;
  }

  CTUI_WM_FILTER_UPDATE *update =
      ctui_wm_filter_update_start(fetch, dir, all, (long long)time(NULL));
  if (!update) {
    printf("no list is due (`--all` fetches them anyway)\n");
    ctui_wm_fetch_free(fetch);
    return 0;
  }

  while (!ctui_wm_filter_update_done(update, NULL, NULL)) {
    struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
    poll(&poll_fd, 1, 1000);
    CTUI_WM_FETCHED fetched;

    while (ctui_wm_fetch_take(fetch, &fetched)) {
      if (!ctui_wm_filter_update_take(update, &fetched)) {
        ctui_wm_fetched_free(&fetched);
      }
    }
  }

  int failed;
  ctui_wm_filter_update_done(update, NULL, &failed);

  for (int i = 0; ctui_wm_filter_update_said(update, i); i++) {
    printf("%s\n", ctui_wm_filter_update_said(update, i));
  }

  ctui_wm_filter_update_free(update);
  ctui_wm_fetch_free(fetch);
  return failed ? 1 : 0;
}

/* `ctui-web filters ...`: the filter lists said, tested, the built-in
 * one turned on / off, the subscribed ones */
int ctui_wm_web_cli_filters(int argc, char **argv) {
  CTUI_WM_FILTER_APP app = {0};
  char path[4096];
  char dir[4096];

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
    CTUI_WM_FILTER_LIST *list = NULL;
    int count = on ? 0 : ctui_wm_filter_lists_read(dir, &list);
    int number = atoi(url);

    if (!on && number >= 1 && number <= count) {
      url = list[number - 1].url; /* by its number in `filters lists` */
    }

    int rc = on && strncmp(url, "https://", 8) && strncmp(url, "http://", 7) &&
                     strncmp(url, "file:///", 8)
                 ? 2
                 : ctui_wm_filter_lists_set(dir, url, on);
    if (rc == 2) {
      fprintf(stderr, "ctui-web: %s: not an http(s) or file:/// address\n",
              url);
    }

    else if (rc < 0) {
      fprintf(stderr, "ctui-web: %s/lists: can't be written\n", dir);
    }

    else {
      printf(rc == 1 ? "%s: not subscribed\n"
             : on    ? "%s: subscribed (fetched at ctui-web's next start, or "
                       "`ctui-web filters update`)\n"
                     : "%s: unsubscribed\n",
             url);
    }

    ctui_wm_filter_lists_free(list, count);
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
    if (ctui_wm_filter_open(&app, path) != 0) {
      fprintf(stderr, "ctui-web: out of memory\n");
      return 1;
    }

    char why[256];
    int hit = ctui_wm_filter_match(ctui_wm_filter_app(&app), argv[1],
                                   argc > 2 ? argv[2] : argv[1], type, why,
                                   sizeof why);

    printf("%s: %s%s\n", argv[1], hit ? "blocked by " : "not blocked",
           hit ? why : "");
    ctui_wm_filter_close(&app);
    return hit ? 0 : 1;
  }

  if (argc != 0) {
    ctui_wm_web_usage(stderr);
    return 2;
  }

  if (ctui_wm_filter_open(&app, path) != 0) {
    fprintf(stderr, "ctui-web: out of memory\n");
    return 1;
  }

  CTUI_WM_FILTER_COUNTS counts;
  CTUI_WM_FILTER_COUNTS filter_counts;
  ctui_wm_filter_app_counts(&app, &counts, &filter_counts);
  printf("built-in list: %s", ctui_wm_filter_app_default(&app) ? "on" : "off");

  if (ctui_wm_filter_app_default(&app)) {
    printf(", %d rules (`ctui-web filters builtin`)", counts.rules);
  }

  CTUI_WM_FILTER_LIST *filter_list;
  int nl = ctui_wm_filter_lists_read(dir, &filter_list);
  int kept = 0;
  int rules = 0;

  for (int i = 0; i < nl; i++) {
    CTUI_WM_FILTER_COUNTS rule_counts = {0};
    ctui_wm_filter_app_list(&app, i, &rule_counts);
    kept += filter_list[i].fetched != 0;
    rules += rule_counts.rules;
  }

  ctui_wm_filter_lists_free(filter_list, nl);
  printf("\nsubscribed: %d list%s, %d kept, %d rules (`ctui-web filters "
         "lists`)",
         nl, nl == 1 ? "" : "s", kept, rules);
  printf("\nyours: %s: %d rules", path, filter_counts.rules);

  if (filter_counts.cosmetic || filter_counts.skipped) {
    printf(" (%d element hiding ones left for later, %d not understood)",
           filter_counts.cosmetic, filter_counts.skipped);
  }

  printf("\nthey apply to all a page fetches (the page itself, its "
         "pictures, sheets, frames, scripts and their requests)\n");
  ctui_wm_filter_close(&app);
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
  }

  else if (argc == 1 && (!strcmp(argv[0], "ask") || !strcmp(argv[0], "off"))) {
    rc = ctui_wm_scripts_sites_set_off(&st, argv[0][0] == 'o');
  }

  else if (argc == 2 &&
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
  }

  else {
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
  char path[4096];
  char err[512];
  char set[4096];
  char used[4096];

  if (ctui_wm_web_home_path("passwords.json", path, sizeof path) != 0) {
    fprintf(stderr, "ctui-web: no config folder (HOME unset)\n");
    return 1;
  }

  if (!from) {
    struct stat file_info;
    char *text = stat(path, &file_info) == 0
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

    for (char *cur = dir + 1; *cur; cur++) {
      /* its parents too */
      if (*cur == '/') {
        *cur = '\0';
        mkdir(dir, 0755);
        *cur = '/';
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
  }

  else {
    int named = strcmp(from, used) != 0;
    printf("saved logins from %s%s%s%s, read live: p on a login form fills "
           "one\n",
           used, named ? " (" : "", named ? from : "", named ? ")" : "");
  }

  return 0;
}
