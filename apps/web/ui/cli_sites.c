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
  struct stat st;
  return stat(path, &st) == 0 ? ctui_wm_jsonedit_load(path, err, sizeof err)
                              : NULL;
}

/* text over the user's file (its folder made first): 0, or -1 (said) */
static int save(char *text, const char *err_in) {
  if (!text) {
    fprintf(stderr, "ctui-web: %s\n", err_in);
    return -1;
  }
  char dir[PATH_MAX], err[256];
  snprintf(dir, sizeof dir, "%s", ctui_wm_sites_user_path());
  *strrchr(dir, '/') = '\0';
  for (char *p = dir + 1; *p; p++) { /* its parents too ($XDG_CONFIG_HOME) */
    if (*p == '/') {
      *p = '\0';
      mkdir(dir, 0755);
      *p = '/';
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

static int save_site(const CTUI_WM_SITE *e) {
  char *old = user_text(), err[256];
  char *text = ctui_wm_siteimport_set(old, e, err, sizeof err);
  free(old);
  if (save(text, err) != 0) {
    return -1;
  }
  printf("%-8s %s\n         %s\n", e->key, e->name, e->url);
  return 0;
}

/* --- the words --- */

int ctui_wm_web_cli_search(int argc, char **argv) {
  if (argc < 1) {
    ctui_wm_web_usage(stderr);
    return 2;
  }
  CTUI_WM_SITES s = {0};
  ctui_wm_sites_load(&s);
  const CTUI_WM_SITE *e =
      !strcmp(argv[0], "?") ? ctui_wm_sites_default(&s)
                            : ctui_wm_sites_find(&s, argv[0], strlen(argv[0]));
  CTUI_BUF q = {0};
  for (int i = 1; i < argc; i++) {
    ctui_buf_printf(&q, "%s%s", i > 1 ? " " : "", argv[i]);
  }
  char url[4096];
  int rc = e && ctui_wm_sites_url(e, q.s ? q.s : "", url, sizeof url) == 0;
  if (rc) {
    printf("%s\n", url);
  } else {
    fprintf(stderr, "ctui-web: no site \"%s\" (ctui-web sites)\n", argv[0]);
  }
  free(q.s);
  ctui_wm_sites_free(&s);
  return rc ? 0 : 1;
}

static int list(void) {
  CTUI_WM_SITES s = {0};
  ctui_wm_sites_load(&s);
  const CTUI_WM_SITE *def = ctui_wm_sites_default(&s);
  for (int i = 0; i < s.n; i++) {
    const CTUI_WM_SITE *e = &s.sites[i];
    char keys[256];
    int k = snprintf(keys, sizeof keys, "%s", e->key);
    for (int a = 0; a < e->naliases && k < (int)sizeof keys; a++) {
      k += snprintf(keys + k, sizeof keys - (size_t)k, " %s", e->aliases[a]);
    }
    printf("%-12s %s%s%s\n", keys, e->name, e->user ? "  (yours)" : "",
           e == def ? "  (? default)" : "");
  }
  if (!s.n) {
    printf("no sites: neither a shipped list nor %s\n",
           ctui_wm_sites_user_path());
  }
  ctui_wm_sites_free(&s);
  return 0;
}

/* a site by hand: `add URL-with-{q} KEY [NAME]` */
static int add_template(const char *tmpl, const char *key, const char *name) {
  char url[2048], home[1024];
  if (ctui_wm_opensearch_template(tmpl, url, sizeof url) != 0) {
    fprintf(stderr, "ctui-web: %s: no {q} (or %%s) for the query in it\n",
            tmpl);
    return 1;
  }
  CTUI_WM_SITE e = {
      .key = (char *)key, .name = (char *)(name ? name : key), .url = url};
  if (ctui_wm_sites_url(&e, "", home, sizeof home) == 0) {
    e.home = home;
  }
  return save_site(&e) ? 1 : 0;
}

/* `add PAGE [KEY]`: the page (or a description itself), its <link
 * rel="search">, the description read */
static int add_page(const char *page, const char *key) {
  char url[4096];
  snprintf(url, sizeof url, "%s%s",
           ctui_wm_url_has_scheme(page) ? "" : "https://", page);
  CTUI_WM_FETCH *fx = ctui_wm_web_fetcher();
  if (!fx) {
    return 1;
  }
  int rc = 1;
  CTUI_WM_FETCHED r = {0};
  if (ctui_wm_web_get(fx, url, NULL, &r) != 0 || r.status != 200) {
    if (r.status) {
      fprintf(stderr, "ctui-web: %s answered %d\n", url, r.status);
    } else {
      fprintf(stderr, "ctui-web: %s: %s\n", url,
              r.err[0] ? r.err : "no answer");
    }
    if (r.body || r.status) {
      ctui_wm_fetched_free(&r);
    }
    ctui_wm_fetch_free(fx);
    return 1;
  }
  char desc[4096];
  snprintf(desc, sizeof desc, "%s", url);
  if (!ctui_wm_opensearch_is(r.body, r.len)) {
    static const char *const types[] = {CTUI_WM_OPENSEARCH_TYPE, NULL};
    char *links[4];
    int n = ctui_wm_feed_head_links(r.body, r.len, "search", types, links, 4);
    ctui_wm_fetched_free(&r);
    if (!n) {
      fprintf(stderr,
              "ctui-web: %s names no search of its own (no <link "
              "rel=\"search\">): add it by hand, ctui-web sites add "
              "URL-with-{q} KEY\n",
              url);
      ctui_wm_fetch_free(fx);
      return 1;
    }
    int ok = ctui_wm_url_join(url, links[0], desc, sizeof desc) == 0;
    for (int i = 0; i < n; i++) {
      free(links[i]);
    }
    if (!ok ||
        ctui_wm_web_get(fx, desc, CTUI_WM_OPENSEARCH_TYPE ", application/xml",
                        &r) != 0 ||
        r.status != 200) {
      fprintf(stderr, "ctui-web: its description %s: %s%d %s\n", desc,
              ok ? "status " : "", ok ? r.status : 0,
              ok ? r.err : "a bad link");
      if (ok && r.status) {
        ctui_wm_fetched_free(&r);
      }
      ctui_wm_fetch_free(fx);
      return 1;
    }
  }
  CTUI_WM_OPENSEARCH o;
  char err[256], k[64], home[1024];
  if (ctui_wm_opensearch_parse(r.body, r.len, &o, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-web: %s: %s\n", desc, err);
  } else {
    snprintf(home, sizeof home, "%s",
             strcmp(desc, url) ? url
             : o.form[0]       ? o.form
                               : "");
    ctui_wm_siteimport_key(o.name, home[0] ? home : o.url, k, sizeof k);
    CTUI_WM_SITES known = {0};
    ctui_wm_sites_load(&known);
    const CTUI_WM_SITE *taken =
        key ? NULL : ctui_wm_sites_find(&known, k, strlen(k));
    if (taken) {
      fprintf(stderr,
              "ctui-web: found %s, but its key \"%s\" is %s's: give it "
              "one, ctui-web sites add %s KEY\n",
              o.name, k, taken->name, page);
      ctui_wm_sites_free(&known);
      ctui_wm_fetched_free(&r);
      ctui_wm_fetch_free(fx);
      return 1;
    }
    ctui_wm_sites_free(&known);
    CTUI_WM_SITE e = {.key = (char *)(key ? key : k),
                      .name = o.name,
                      .url = o.url,
                      .home = home[0] ? home : NULL,
                      .charset = o.charset[0] ? o.charset : NULL,
                      .suggest = o.suggest[0] ? o.suggest : NULL,
                      .feed = o.feed[0] ? o.feed : NULL};
    rc = save_site(&e) ? 1 : 0;
  }
  ctui_wm_fetched_free(&r);
  ctui_wm_fetch_free(fx);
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
  char path[PATH_MAX + 64], err[256];
  if (ctui_wm_sites_shipped_path(path, sizeof path)) {
    char *t = ctui_wm_jsonedit_load(path, err, sizeof err);
    if (t) {
      ctui_wm_sites_merge(&shipped, t, 0, err, sizeof err);
    }
    free(t);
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
  CTUI_WM_SITES s = {0};
  ctui_wm_sites_load(&s);
  int known = ctui_wm_sites_find(&s, key, strlen(key)) != NULL;
  ctui_wm_sites_free(&s);
  if (!known) {
    fprintf(stderr, "ctui-web: no site \"%s\" (ctui-web sites)\n", key);
    return 1;
  }
  char *old = user_text(), err[256];
  CTUI_JSON v = {.type = CTUI_JSON_STRING, .string = (char *)key};
  const char *path[] = {"default", NULL};
  char *text = ctui_wm_jsonedit_set(old ? old : "{\n  \"sites\": {\n  }\n}\n",
                                    path, &v, err, sizeof err);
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
  FILE *f = fopen(path, "rb");
  struct stat st;
  if (!f) {
    return NULL;
  }
  char *buf = NULL;
  if (fstat(fileno(f), &st) == 0 && st.st_size >= 0 &&
      st.st_size < (64 << 20)) {
    buf = malloc((size_t)st.st_size + 1);
  }
  if (buf && fread(buf, 1, (size_t)st.st_size, f) != (size_t)st.st_size) {
    free(buf);
    buf = NULL;
  }
  fclose(f);
  if (buf) {
    buf[st.st_size] = '\0';
    *len = (size_t)st.st_size;
  }
  return buf;
}

/* `import zen|firefox [PROFILE]`: every profile's search.json.mozlz4 */
static int import_browser(const char *browser, const char *profile) {
  const char *home = getenv("HOME");
  char pattern[PATH_MAX];
  if (profile) {
    snprintf(pattern, sizeof pattern, "%s/search.json.mozlz4", profile);
  } else if (!strcmp(browser, "zen")) {
    snprintf(pattern, sizeof pattern, "%s/.config/zen/*/search.json.mozlz4",
             home ? home : "");
  } else {
    snprintf(pattern, sizeof pattern,
             "%s/.mozilla/firefox/*/search.json.mozlz4", home ? home : "");
  }
  glob_t g;
  if (glob(pattern, 0, NULL, &g) != 0) {
    fprintf(stderr, "ctui-web: no %s\n", pattern);
    return 1;
  }
  CTUI_WM_SITES got = {0};
  int bad = 0;
  for (size_t i = 0; i < g.gl_pathc; i++) {
    size_t n, len;
    char *raw = read_file(g.gl_pathv[i], &n), *json = NULL, err[256];
    int skipped = 0, taken = -1;
    if (raw && ctui_wm_mozlz4(raw, n, &json, &len) == 0) {
      taken = ctui_wm_siteimport_firefox(json, &got, &skipped, err, sizeof err);
    } else {
      snprintf(err, sizeof err, "not a .mozlz4 file");
    }
    if (taken < 0) {
      fprintf(stderr, "ctui-web: %s: %s\n", g.gl_pathv[i], err);
      bad = 1;
    } else {
      printf("%s: %d search%s you added%s", g.gl_pathv[i], taken,
             taken == 1 ? "" : "es", skipped ? "" : "\n");
      if (skipped) {
        printf(", %d without a URL to open (a POST)\n", skipped);
      }
    }
    free(raw);
    free(json);
  }
  globfree(&g);
  if (!got.n) {
    printf("nothing to import: the browser's own engines have no URL in "
           "the file\n");
  }
  bad |= save_all(&got);
  ctui_wm_sites_free(&got);
  return bad;
}

static int import_bangs(const char *file, char **keys) {
  size_t n;
  char *json = read_file(file, &n), err[256];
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
  char err[512], dir[PATH_MAX];
  const CTUI_WM_PLUGIN *moz = ctui_wm_plugin_load("moz", NULL, err, sizeof err);
  const CTUI_WM_PLACES_OPS *pl = moz ? moz->places : NULL;
  if (!pl) {
    fprintf(stderr, "ctui-web: can't read a browser's profile: %s\n",
            moz ? "the moz plugin has no places" : err);
    return 1;
  }
  int zen = !strcmp(browser, "zen");
  if (profile) {
    snprintf(dir, sizeof dir, "%s", profile);
  } else {
    /* where each keeps its profiles (the older place second) */
    const char *home = getenv("HOME");
    const char *roots[2] = {zen ? ".config/zen" : ".mozilla/firefox",
                            zen ? ".zen" : ".config/mozilla/firefox"};
    int found = 0;
    for (int i = 0; i < 2 && !found; i++) {
      char root[PATH_MAX];
      snprintf(root, sizeof root, "%s/%s", home ? home : "", roots[i]);
      found = pl->profile(root, dir, sizeof dir, err, sizeof err) == 0;
    }
    if (!found) {
      fprintf(stderr, "ctui-web: no %s profile: %s\n", browser, err);
      return 1;
    }
  }
  const char *name = zen ? "Zen" : "Firefox";
  int bad = 0;
  CTUI_WM_PLACES_MARK *marks = NULL;
  int nm = 0;
  if (pl->bookmarks(dir, &marks, &nm, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-web: %s's bookmarks: %s\n", name, err);
    bad = 1;
  } else {
    char path[4096];
    CTUI_WM_BOOKMARKS bm = {0};
    int links = ctui_wm_bookmarks_path(path, sizeof path) == 0 &&
                        ctui_wm_bookmarks_load(&bm, path) == 0
                    ? ctui_wm_web_import_marks(&bm, name, marks, nm)
                    : -1;
    if (links < 0) {
      fprintf(stderr, "ctui-web: couldn't write %s\n", path);
      bad = 1;
    } else {
      printf("%d bookmark%s into the folder \"From %s\" (%s)\n", links,
             links == 1 ? "" : "s", name, path);
    }
    ctui_wm_bookmarks_free(&bm);
    pl->marks_free(marks, nm);
  }
  CTUI_WM_PLACES_VISIT *vs = NULL;
  int nv = 0;
  long long now = (long long)time(NULL);
  if (pl->history(dir, now - CTUI_WM_WEB_IMPORT_DAYS * 86400LL, 200000, &vs,
                  &nv, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-web: %s's history: %s\n", name, err);
    bad = 1;
  } else {
    char vpath[4096], rpath[4096];
    CTUI_WM_VISITED v = {0};
    CTUI_WM_WEB_RECENT r;
    int ok = ctui_wm_visited_path(vpath, sizeof vpath) == 0 &&
             ctui_wm_web_recent_path(rpath, sizeof rpath) == 0 &&
             ctui_wm_visited_open(&v, vpath) == 0;
    ctui_wm_web_recent_open(&r, ok ? rpath : NULL);
    int fresh = ok ? ctui_wm_web_import_visits(&v, &r, vs, nv) : -1;
    if (fresh < 0) {
      fprintf(stderr, "ctui-web: couldn't write the history\n");
      bad = 1;
    } else {
      printf("%d page%s visited in the last %d days (%d new to ctui-web), the "
             "newest among the recent ones\n",
             nv, nv == 1 ? "" : "s", CTUI_WM_WEB_IMPORT_DAYS, fresh);
    }
    ctui_wm_visited_free(&v);
    ctui_wm_web_recent_free(&r);
    pl->visits_free(vs, nv);
  }
  ctui_wm_plugin_unload_all();
  return bad;
}

/* `check [KEY...]`: each site searched for "test", every answer said */
static int check(int argc, char **argv) {
  CTUI_WM_SITES s = {0};
  ctui_wm_sites_load(&s);
  CTUI_WM_FETCH *fx = ctui_wm_web_fetcher();
  if (!fx) {
    ctui_wm_sites_free(&s);
    return 1;
  }
  unsigned *ids = calloc((size_t)(s.n ? s.n : 1), sizeof *ids);
  int left = 0, bad = 0;
  for (int i = 0; i < s.n; i++) {
    const CTUI_WM_SITE *e = &s.sites[i];
    int want = argc == 0;
    for (int k = 0; k < argc && !want; k++) {
      want = ctui_wm_sites_find(&s, argv[k], strlen(argv[k])) == e;
    }
    char url[4096];
    if (want && ctui_wm_sites_url(e, "test", url, sizeof url) == 0) {
      ids[i] = ctui_wm_web_ask(fx, url, "text/html");
      left += ids[i] != 0;
    }
  }
  while (left > 0) {
    struct pollfd p = {.fd = ctui_wm_fetch_fd(fx), .events = POLLIN};
    if (poll(&p, 1, CTUI_WM_WEB_TIMEOUT_MS + 5000) <= 0) {
      printf("%d didn't answer\n", left);
      bad = 1;
      break;
    }
    CTUI_WM_FETCHED r;
    while (ctui_wm_fetch_take(fx, &r)) {
      for (int i = 0; i < s.n; i++) {
        if (ids[i] != r.id) {
          continue;
        }
        int ok = r.status >= 200 && r.status < 300;
        char st[16];
        snprintf(st, sizeof st, "%d", r.status);
        bad |= !ok;
        printf("%-8s %-4s %s%s%s\n", s.sites[i].key,
               ok         ? "ok"
               : r.status ? st
                          : "--",
               s.sites[i].name, r.status ? "" : ": ", r.status ? "" : r.err);
        ids[i] = 0;
        left--;
      }
      ctui_wm_fetched_free(&r);
    }
  }
  free(ids);
  ctui_wm_fetch_free(fx);
  ctui_wm_sites_free(&s);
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
