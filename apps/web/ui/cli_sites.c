/* ctui-web's site searches' words (i6a: base/sites.h): `search`, `sites`
 * (list, add, remove, default, import, check), and `import zen|firefox`
 * (a browser's bookmarks and history) */
#define _DEFAULT_SOURCE

#include "cli.h"
#include "import.h"
#include "opensearch.h"
#include "siteimport.h"

#include "base/jsonedit.h"
#include "base/sites.h"
#include "web/feed.h"
#include "web/url.h"

#include "ctui.h"

#include <errno.h>
#include <glob.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* --- the user's file --- */

static char *user_text(void) {
  char err[256];
  const char *path = ctui_wm_sites_user_path();
  struct stat file_info;

  return stat(path, &file_info) == 0
             ? ctui_wm_jsonedit_load(path, err, sizeof err)
             : NULL;
}

/* text over the user's file (its folder made first): 0, or -1 (said) */
static int save(char *text, const char *err_in) {
  if (!text) {
    fprintf(stderr, "ctui-web: %s\n", err_in);
    return -1;
  }

  char dir[PATH_MAX];
  char err[256];

  snprintf(dir, sizeof dir, "%s", ctui_wm_sites_user_path());
  *strrchr(dir, '/') = '\0';

  for (char *cur = dir + 1; *cur; cur++) {
    /* its parents too ($XDG_CONFIG_HOME) */
    if (*cur == '/') {
      *cur = '\0';
      mkdir(dir, 0755);
      *cur = '/';
    }
  }

  if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
    fprintf(stderr, "ctui-web: can't make %s\n", dir);
    free(text);
    return -1;
  }

  int rc =
      ctui_wm_jsonedit_save(ctui_wm_sites_user_path(), text, err, sizeof err);
  free(text);

  if (rc != 0) {
    fprintf(stderr, "ctui-web: %s\n", err);
  }

  return rc;
}

static int save_site(const CTUI_WM_SITE *site) {
  char *old = user_text();
  char err[256];
  char *text = ctui_wm_siteimport_set(old, site, err, sizeof err);

  free(old);
  if (save(text, err) != 0) {
    return -1;
  }

  printf("%-8s %s\n         %s\n", site->key, site->name, site->url);
  return 0;
}

/* --- the words --- */

int ctui_wm_web_cli_search(int argc, char **argv) {
  if (argc < 1) {
    ctui_wm_web_usage(stderr);
    return 2;
  }

  CTUI_WM_SITES sites = {0};
  ctui_wm_sites_load(&sites);
  const CTUI_WM_SITE *site =
      !strcmp(argv[0], "?")
          ? ctui_wm_sites_default(&sites)
          : ctui_wm_sites_find(&sites, argv[0], strlen(argv[0]));
  CTUI_BUF buf = {0};

  for (int i = 1; i < argc; i++) {
    ctui_buf_printf(&buf, "%s%s", i > 1 ? " " : "", argv[i]);
  }

  char url[4096];
  int rc =
      site && ctui_wm_sites_url(site, buf.s ? buf.s : "", url, sizeof url) == 0;

  if (rc) {
    printf("%s\n", url);
  }

  else {
    fprintf(stderr, "ctui-web: no site \"%s\" (ctui-web sites)\n", argv[0]);
  }

  free(buf.s);
  ctui_wm_sites_free(&sites);
  return rc ? 0 : 1;
}

static int list(void) {
  CTUI_WM_SITES sites = {0};
  ctui_wm_sites_load(&sites);
  const CTUI_WM_SITE *def = ctui_wm_sites_default(&sites);

  for (int i = 0; i < sites.n; i++) {
    const CTUI_WM_SITE *site = &sites.sites[i];
    char keys[256];
    int written = snprintf(keys, sizeof keys, "%s", site->key);

    for (int alias_at = 0;
         alias_at < site->naliases && written < (int)sizeof keys; alias_at++) {
      written += snprintf(keys + written, sizeof keys - (size_t)written, " %s",
                          site->aliases[alias_at]);
    }

    printf("%-12s %s%s%s\n", keys, site->name, site->user ? "  (yours)" : "",
           site == def ? "  (? default)" : "");
  }

  if (!sites.n) {
    printf("no sites: neither a shipped list nor %s\n",
           ctui_wm_sites_user_path());
  }

  ctui_wm_sites_free(&sites);
  return 0;
}

/* a site by hand: `add URL-with-{q} KEY [NAME]` */
static int add_template(const char *tmpl, const char *key, const char *name) {
  char url[2048];
  char home[1024];

  if (ctui_wm_opensearch_template(tmpl, url, sizeof url) != 0) {
    fprintf(stderr, "ctui-web: %s: no {q} (or %%s) for the query in it\n",
            tmpl);
    return 1;
  }

  CTUI_WM_SITE site = {
      .key = (char *)key, .name = (char *)(name ? name : key), .url = url};
  if (ctui_wm_sites_url(&site, "", home, sizeof home) == 0) {
    site.home = home;
  }

  return save_site(&site) ? 1 : 0;
}

/* `add PAGE [KEY]`: the page (or a description itself), its <link
 * rel="search">, the description read */
static int add_page(const char *page, const char *key) {
  char url[4096];
  snprintf(url, sizeof url, "%s%s",
           ctui_wm_url_has_scheme(page) ? "" : "https://", page);
  CTUI_WM_FETCH *fetch = ctui_wm_web_fetcher();

  if (!fetch) {
    return 1;
  }

  int rc = 1;
  CTUI_WM_FETCHED fetched = {0};

  if (ctui_wm_web_get(fetch, url, NULL, &fetched) != 0 ||
      fetched.status != 200) {
    if (fetched.status) {
      fprintf(stderr, "ctui-web: %s answered %d\n", url, fetched.status);
    }

    else {
      fprintf(stderr, "ctui-web: %s: %s\n", url,
              fetched.err[0] ? fetched.err : "no answer");
    }

    if (fetched.body || fetched.status) {
      ctui_wm_fetched_free(&fetched);
    }

    ctui_wm_fetch_free(fetch);
    return 1;
  }

  char desc[4096];
  snprintf(desc, sizeof desc, "%s", url);

  if (!ctui_wm_opensearch_is(fetched.body, fetched.len)) {
    static const char *const types[] = {CTUI_WM_OPENSEARCH_TYPE, NULL};
    char *links[4];
    int count = ctui_wm_feed_head_links(fetched.body, fetched.len, "search",
                                        types, links, 4);

    ctui_wm_fetched_free(&fetched);
    if (!count) {
      fprintf(stderr,
              "ctui-web: %s names no search of its own (no <link "
              "rel=\"search\">): add it by hand, ctui-web sites add "
              "URL-with-{q} KEY\n",
              url);
      ctui_wm_fetch_free(fetch);
      return 1;
    }

    int ok = ctui_wm_url_join(url, links[0], desc, sizeof desc) == 0;
    for (int i = 0; i < count; i++) {
      free(links[i]);
    }

    if (!ok ||
        ctui_wm_web_get(fetch, desc,
                        CTUI_WM_OPENSEARCH_TYPE ", application/xml",
                        &fetched) != 0 ||
        fetched.status != 200) {
      fprintf(stderr, "ctui-web: its description %s: %s%d %s\n", desc,
              ok ? "status " : "", ok ? fetched.status : 0,
              ok ? fetched.err : "a bad link");
      if (ok && fetched.status) {
        ctui_wm_fetched_free(&fetched);
      }

      ctui_wm_fetch_free(fetch);
      return 1;
    }
  }

  CTUI_WM_OPENSEARCH opensearch;
  char err[256];
  char site_key[64];
  char home[1024];

  if (ctui_wm_opensearch_parse(fetched.body, fetched.len, &opensearch, err,
                               sizeof err) != 0) {
    fprintf(stderr, "ctui-web: %s: %s\n", desc, err);
  }

  else {
    snprintf(home, sizeof home, "%s",
             strcmp(desc, url)    ? url
             : opensearch.form[0] ? opensearch.form
                                  : "");
    ctui_wm_siteimport_key(opensearch.name, home[0] ? home : opensearch.url,
                           site_key, sizeof site_key);
    CTUI_WM_SITES known = {0};
    ctui_wm_sites_load(&known);
    const CTUI_WM_SITE *taken =
        key ? NULL : ctui_wm_sites_find(&known, site_key, strlen(site_key));

    if (taken) {
      fprintf(stderr,
              "ctui-web: found %s, but its key \"%s\" is %s's: give it "
              "one, ctui-web sites add %s KEY\n",
              opensearch.name, site_key, taken->name, page);
      ctui_wm_sites_free(&known);
      ctui_wm_fetched_free(&fetched);
      ctui_wm_fetch_free(fetch);

      return 1;
    }

    ctui_wm_sites_free(&known);
    CTUI_WM_SITE site = {
        .key = (char *)(key ? key : site_key),
        .name = opensearch.name,
        .url = opensearch.url,
        .home = home[0] ? home : NULL,
        .charset = opensearch.charset[0] ? opensearch.charset : NULL,
        .suggest = opensearch.suggest[0] ? opensearch.suggest : NULL,
        .feed = opensearch.feed[0] ? opensearch.feed : NULL};

    rc = save_site(&site) ? 1 : 0;
  }

  ctui_wm_fetched_free(&fetched);
  ctui_wm_fetch_free(fetch);
  return rc;
}

static int add(int argc, char **argv) {
  if (argc < 1) {
    ctui_wm_web_usage(stderr);
    return 2;
  }

  if (strstr(argv[0], "{q}") || strstr(argv[0], "%s") ||
      strstr(argv[0], "{searchTerms}")) {
    if (argc < 2) {
      fprintf(stderr, "ctui-web: a URL by hand needs its KEY\n");
      return 2;
    }

    return add_template(argv[0], argv[1], argc > 2 ? argv[2] : NULL);
  }

  return add_page(argv[0], argc > 1 ? argv[1] : NULL);
}

static int remove_one(const char *key) {
  CTUI_WM_SITES shipped = {0};
  char path[PATH_MAX + 64];
  char err[256];

  if (ctui_wm_sites_shipped_path(path, sizeof path)) {
    char *title = ctui_wm_jsonedit_load(path, err, sizeof err);
    if (title) {
      ctui_wm_sites_merge(&shipped, title, 0, err, sizeof err);
    }

    free(title);
  }

  int in_shipped = 0;
  for (int i = 0; i < shipped.n; i++) {
    in_shipped |= !strcasecmp(shipped.sites[i].key, key);
  }

  ctui_wm_sites_free(&shipped);
  char *old = user_text();
  char *text = ctui_wm_siteimport_remove(old, key, in_shipped, err, sizeof err);

  free(old);
  if (save(text, err) != 0) {
    return 1;
  }

  printf("%s: gone\n", key);
  return 0;
}

static int set_default(const char *key) {
  CTUI_WM_SITES sites = {0};
  ctui_wm_sites_load(&sites);
  int known = ctui_wm_sites_find(&sites, key, strlen(key)) != NULL;

  ctui_wm_sites_free(&sites);
  if (!known) {
    fprintf(stderr, "ctui-web: no site \"%s\" (ctui-web sites)\n", key);
    return 1;
  }

  char *old = user_text();
  char err[256];
  CTUI_JSON value = {.type = CTUI_JSON_STRING, .string = (char *)key};
  const char *path[] = {"default", NULL};
  char *text = ctui_wm_jsonedit_set(old ? old : "{\n  \"sites\": {\n  }\n}\n",
                                    path, &value, err, sizeof err);

  free(old);
  if (save(text, err) != 0) {
    return 1;
  }

  printf("? searches %s\n", key);
  return 0;
}

/* every site of from written into the user's file */
static int save_all(const CTUI_WM_SITES *from) {
  int bad = 0;
  for (int i = 0; i < from->n; i++) {
    bad |= save_site(&from->sites[i]) != 0;
  }

  return bad;
}

/* a whole file (binary too), NUL-terminated, its length in *len; NULL if
 * unreadable or past 64 MB */
static char *read_file(const char *path, size_t *len) {
  FILE *file = fopen(path, "rb");
  struct stat file_info;

  if (!file) {
    return NULL;
  }

  char *buf = NULL;
  if (fstat(fileno(file), &file_info) == 0 && file_info.st_size >= 0 &&
      file_info.st_size < (64 << 20)) {
    buf = malloc((size_t)file_info.st_size + 1);
  }

  if (buf && fread(buf, 1, (size_t)file_info.st_size, file) !=
                 (size_t)file_info.st_size) {
    free(buf);
    buf = NULL;
  }

  fclose(file);
  if (buf) {
    buf[file_info.st_size] = '\0';
    *len = (size_t)file_info.st_size;
  }

  return buf;
}

/* `import zen|firefox [PROFILE]`: every profile's search.json.mozlz4 */
static int import_browser(const char *browser, const char *profile) {
  const char *home = getenv("HOME");
  char pattern[PATH_MAX];

  if (profile) {
    snprintf(pattern, sizeof pattern, "%s/search.json.mozlz4", profile);
  }

  else if (!strcmp(browser, "zen")) {
    snprintf(pattern, sizeof pattern, "%s/.config/zen/*/search.json.mozlz4",
             home ? home : "");
  }

  else {
    snprintf(pattern, sizeof pattern,
             "%s/.mozilla/firefox/*/search.json.mozlz4", home ? home : "");
  }

  glob_t globbed;
  if (glob(pattern, 0, NULL, &globbed) != 0) {
    fprintf(stderr, "ctui-web: no %s\n", pattern);
    return 1;
  }

  CTUI_WM_SITES got = {0};
  int bad = 0;

  for (size_t i = 0; i < globbed.gl_pathc; i++) {
    size_t size;
    size_t len;
    char *raw = read_file(globbed.gl_pathv[i], &size);
    char *json = NULL;
    char err[256];
    int skipped = 0;
    int taken = -1;

    if (raw && ctui_wm_mozlz4(raw, size, &json, &len) == 0) {
      taken = ctui_wm_siteimport_firefox(json, &got, &skipped, err, sizeof err);
    }

    else {
      snprintf(err, sizeof err, "not a .mozlz4 file");
    }

    if (taken < 0) {
      fprintf(stderr, "ctui-web: %s: %s\n", globbed.gl_pathv[i], err);
      bad = 1;
    }

    else {
      printf("%s: %d search%s you added%s", globbed.gl_pathv[i], taken,
             taken == 1 ? "" : "es", skipped ? "" : "\n");
      if (skipped) {
        printf(", %d without a URL to open (a POST)\n", skipped);
      }
    }

    free(raw);
    free(json);
  }

  globfree(&globbed);
  if (!got.n) {
    printf("nothing to import: the browser's own engines have no URL in "
           "the file\n");
  }

  bad |= save_all(&got);
  ctui_wm_sites_free(&got);
  return bad;
}

static int import_bangs(const char *file, char **keys) {
  size_t len;
  char *json = read_file(file, &len);
  char err[256];

  if (!json) {
    fprintf(stderr, "ctui-web: can't read %s\n", file);
    return 1;
  }

  CTUI_WM_SITES got = {0};
  int found = ctui_wm_siteimport_bangs(json, (const char *const *)keys, &got,
                                       err, sizeof err);

  free(json);
  if (found < 0) {
    fprintf(stderr, "ctui-web: %s: %s\n", file, err);
    return 1;
  }

  for (int k = 0; keys[k]; k++) {
    char key[64];
    snprintf(key, sizeof key, "%s", keys[k][0] == '!' ? keys[k] + 1 : keys[k]);

    if (!ctui_wm_sites_find(&got, key, strlen(key))) {
      printf("%s: not in the list\n", keys[k]);
    }
  }

  int bad = save_all(&got);
  ctui_wm_sites_free(&got);
  return bad;
}

static int import(int argc, char **argv) {
  if (argc >= 1 && (!strcmp(argv[0], "zen") || !strcmp(argv[0], "firefox"))) {
    return import_browser(argv[0], argc > 1 ? argv[1] : NULL);
  }

  if (argc >= 3 && !strcmp(argv[0], "bangs")) {
    return import_bangs(argv[1], argv + 2);
  }

  ctui_wm_web_usage(stderr);
  return 2;
}

/* `import zen|firefox [PROFILE]`: the browser's bookmarks (a folder "From
 * Zen" of ours) and its history (visited links, the recent pages) through
 * the moz plugin (SQLite) */
int ctui_wm_web_cli_import_places(const char *browser, const char *profile) {
  char err[512];
  char dir[PATH_MAX];
  const CTUI_WM_PLUGIN *moz = ctui_wm_plugin_load("moz", NULL, err, sizeof err);
  const CTUI_WM_PLACES_OPS *ops = moz ? moz->places : NULL;

  if (!ops) {
    fprintf(stderr, "ctui-web: can't read a browser's profile: %s\n",
            moz ? "the moz plugin has no places" : err);
    return 1;
  }

  int zen = !strcmp(browser, "zen");
  if (profile) {
    snprintf(dir, sizeof dir, "%s", profile);
  }

  else {
    /* where each keeps its profiles (the older place second) */
    const char *home = getenv("HOME");
    const char *roots[2] = {zen ? ".config/zen" : ".mozilla/firefox",
                            zen ? ".zen" : ".config/mozilla/firefox"};
    int found = 0;

    for (int i = 0; i < 2 && !found; i++) {
      char root[PATH_MAX];
      snprintf(root, sizeof root, "%s/%s", home ? home : "", roots[i]);
      found = ops->profile(root, dir, sizeof dir, err, sizeof err) == 0;
    }

    if (!found) {
      fprintf(stderr, "ctui-web: no %s profile: %s\n", browser, err);
      return 1;
    }
  }

  const char *name = zen ? "Zen" : "Firefox";
  int bad = 0;
  CTUI_WM_PLACES_MARK *marks = NULL;
  int name_at = 0;

  if (ops->bookmarks(dir, &marks, &name_at, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-web: %s's bookmarks: %s\n", name, err);
    bad = 1;
  }

  else {
    char path[4096];
    CTUI_WM_BOOKMARKS imported = {0};
    int links = ctui_wm_bookmarks_path(path, sizeof path) == 0 &&
                        ctui_wm_bookmarks_load(&imported, path) == 0
                    ? ctui_wm_web_import_marks(&imported, name, marks, name_at)
                    : -1;

    if (links < 0) {
      fprintf(stderr, "ctui-web: couldn't write %s\n", path);
      bad = 1;
    }

    else {
      printf("%d bookmark%s into the folder \"From %s\" (%s)\n", links,
             links == 1 ? "" : "s", name, path);
    }

    ctui_wm_bookmarks_free(&imported);
    ops->marks_free(marks, name_at);
  }

  CTUI_WM_PLACES_VISIT *visit = NULL;
  int visit_count = 0;
  long long now = (long long)time(NULL);

  if (ops->history(dir, now - CTUI_WM_WEB_IMPORT_DAYS * 86400LL, 200000, &visit,
                   &visit_count, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-web: %s's history: %s\n", name, err);
    bad = 1;
  }

  else {
    char vpath[4096];
    char rpath[4096];
    CTUI_WM_VISITED visited = {0};
    CTUI_WM_WEB_RECENT recent;
    int ok = ctui_wm_visited_path(vpath, sizeof vpath) == 0 &&
             ctui_wm_web_recent_path(rpath, sizeof rpath) == 0 &&
             ctui_wm_visited_open(&visited, vpath) == 0;
    ctui_wm_web_recent_open(&recent, ok ? rpath : NULL);
    int fresh =
        ok ? ctui_wm_web_import_visits(&visited, &recent, visit, visit_count)
           : -1;

    if (fresh < 0) {
      fprintf(stderr, "ctui-web: couldn't write the history\n");
      bad = 1;
    }

    else {
      printf("%d page%s visited in the last %d days (%d new to ctui-web), the "
             "newest among the recent ones\n",
             visit_count, visit_count == 1 ? "" : "s", CTUI_WM_WEB_IMPORT_DAYS,
             fresh);
    }

    ctui_wm_visited_free(&visited);
    ctui_wm_web_recent_free(&recent);
    ops->visits_free(visit, visit_count);
  }

  ctui_wm_plugin_unload_all();
  return bad;
}

/* `check [KEY...]`: each site searched for "test", every answer said */
static int check(int argc, char **argv) {
  CTUI_WM_SITES sites = {0};
  ctui_wm_sites_load(&sites);
  CTUI_WM_FETCH *fetch = ctui_wm_web_fetcher();

  if (!fetch) {
    ctui_wm_sites_free(&sites);
    return 1;
  }

  unsigned *ids = calloc((size_t)(sites.n ? sites.n : 1), sizeof *ids);
  int left = 0;
  int bad = 0;

  for (int i = 0; i < sites.n; i++) {
    const CTUI_WM_SITE *site = &sites.sites[i];
    int want = argc == 0;

    for (int k = 0; k < argc && !want; k++) {
      want = ctui_wm_sites_find(&sites, argv[k], strlen(argv[k])) == site;
    }

    char url[4096];
    if (want && ctui_wm_sites_url(site, "test", url, sizeof url) == 0) {
      ids[i] = ctui_wm_web_ask(fetch, url, "text/html");
      left += ids[i] != 0;
    }
  }

  while (left > 0) {
    struct pollfd poll_fd = {.fd = ctui_wm_fetch_fd(fetch), .events = POLLIN};
    if (poll(&poll_fd, 1, CTUI_WM_WEB_TIMEOUT_MS + 5000) <= 0) {
      printf("%d didn't answer\n", left);
      bad = 1;
      break;
    }

    CTUI_WM_FETCHED fetched;
    while (ctui_wm_fetch_take(fetch, &fetched)) {
      for (int i = 0; i < sites.n; i++) {
        if (ids[i] != fetched.id) {
          continue;
        }

        int ok = fetched.status >= 200 && fetched.status < 300;
        char st[16];

        snprintf(st, sizeof st, "%d", fetched.status);
        bad |= !ok;
        printf("%-8s %-4s %s%s%s\n", sites.sites[i].key,
               ok               ? "ok"
               : fetched.status ? st
                                : "--",
               sites.sites[i].name, fetched.status ? "" : ": ",
               fetched.status ? "" : fetched.err);
        ids[i] = 0;
        left--;
      }

      ctui_wm_fetched_free(&fetched);
    }
  }

  free(ids);
  ctui_wm_fetch_free(fetch);
  ctui_wm_sites_free(&sites);

  return bad;
}

int ctui_wm_web_cli_sites(int argc, char **argv) {
  if (argc == 0) {
    return list();
  }

  const char *w = argv[0];
  if (!strcmp(w, "add")) {
    return add(argc - 1, argv + 1);
  }

  if (!strcmp(w, "remove") && argc == 2) {
    return remove_one(argv[1]);
  }

  if (!strcmp(w, "default") && argc == 2) {
    return set_default(argv[1]);
  }

  if (!strcmp(w, "import")) {
    return import(argc - 1, argv + 1);
  }

  if (!strcmp(w, "check")) {
    return check(argc - 1, argv + 1);
  }

  ctui_wm_web_usage(stderr);
  return 2;
}
