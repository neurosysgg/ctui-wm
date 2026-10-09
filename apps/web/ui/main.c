/* ctui-web (PLAN.md "Integrations", i5 + i6): a page in reader mode
 * (`ctui-web URL`, browser.c; i5), and the site searches' words (i6a: the
 * launcher opens `gh ctui` in the browser, base/sites.h); a search's
 * results and Wiki come with i6b. */
#define _DEFAULT_SOURCE

#include "browser.h"
#include "dump_scripts.h"
#include "home.h"
#include "import.h"
#include "inspect.h"
#include "opensearch.h"
#include "passwords.h"
#include "siteimport.h"

#include "app/appshell.h"
#include "base/charset.h"
#include "base/jsonedit.h"
#include "base/plugin.h"
#include "base/sites.h"
#include "http.h"
#include "markup/markup.h"
#include "net.h"
#include "web/cookies.h"
#include "web/feed.h"
#include "web/fetch.h"
#include "web/filter.h"
#include "web/url.h"
#include "webview/scripts.h"

#include "ctui.h"

#include <errno.h>
#include <glob.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const CTUI_WM_NET_OPS NET = {.http = ctui_wm_net_http,
                                    .header = ctui_wm_http_reply_header,
                                    .http_stream = ctui_wm_net_http_stream};

#define TIMEOUT_MS 20000

static void usage(FILE *f) {
  fprintf(f,
          "usage: ctui-web [URL | WORDS]   a page, in reader mode (no URL: "
          "the home page)\n"
          "       ctui-web WORD ...\n"
          "  open URL|WORDS        the page (words: the default site's "
          "search, `gh ctui` GitHub's)\n"
          "  search KEY QUERY...   the URL searching a site (KEY ?: the "
          "default one)\n"
          "  sites                 the site searches the launcher knows "
          "(`gh ctui`)\n"
          "  sites add PAGE [KEY]  a site's own search, found from its page "
          "(OpenSearch)\n"
          "  sites add URL KEY [NAME]   one by hand: a URL with {q} (or %%s) "
          "for the query\n"
          "  sites remove KEY      gone from the launcher (a shipped one "
          "stays gone)\n"
          "  sites default KEY     the site `? query` searches\n"
          "  sites import zen|firefox [PROFILE]   the searches you added in "
          "the browser\n"
          "  sites import bangs FILE KEY...       those bangs from your copy "
          "of\n"
          "                        DuckDuckGo's list "
          "(https://duckduckgo.com/bang.js)\n"
          "  sites check [KEY...]  each site's search tried; what doesn't "
          "answer\n"
          "  import zen|firefox [PROFILE]   the browser's bookmarks (a folder "
          "\"From Zen\",\n"
          "                        done again: refreshed) and its last %d "
          "days of history\n"
          "                        (visited links, the recent pages)\n"
          "  passwords [zen|firefox|PROFILE|off]   where saved logins come "
          "from (p on a\n"
          "                        login form fills one): a browser's "
          "profile, read live;\n"
          "                        nothing until you say\n"
          "  scripts [ask|off|allow SITE|never SITE|forget SITE]   which "
          "sites' pages\n"
          "                        run their scripts (asked once per site; "
          "no word: the\n"
          "                        decisions kept)\n"
          "  filters [default on|off | test URL [PAGE] [TYPE] | builtin |\n"
          "           lists | subscribe URL | unsubscribe URL|N | update "
          "[--all]]\n"
          "                        "
          "what a page may not fetch "
          "(uBlock Origin's rules:\n"
          "                        a built-in list, subscribed lists -- "
          "uBlock Origin's\n"
          "                        defaults, kept fresh in the background "
          "-- and yours,\n"
          "                        in the file it names; test: the rule "
          "that blocks URL,\n"
          "                        TYPE script unless said; update: the "
          "lists due now)\n"
          "  home [--90s]          the shipped home page's source: "
          "make your own in\n"
          "                        ~/.config/ctui-web/home.html from it "
          "(--90s: a 1997 one)\n"
          "  dump [URL|FILE|-] [--all] [--width=N] [--no-css] [--color] "
          "[--frames]\n"
          "       [--source] [--cell=WxH] [--scripts]\n"
          "                        the page as text, laid out (reader mode "
          "unless --all;\n"
          "                        a URL's linked sheets too unless --no-css; "
          "--color: the\n"
          "                        page's colours as the terminal's; "
          "--frames: as where\n"
          "                        controls are drawn, what's drawn under "
          "the text listed\n"
          "                        and the page's own menus; "
          "--source: the source,\n"
          "                        coloured as View > Document Source; "
          "--cell: pictures\n"
          "                        sized for cells of W x H px, 8x16 "
          "unsaid; --scripts: a\n"
          "                        URL whole once its scripts ran, as if its "
          "site were\n"
          "                        allowed (nothing kept), then its console)\n"

          "  query SELECTOR [URL|FILE|-] [--html | --attr=NAME | --path | "
          "--tree | --count |\n"
          "       --why]\n"
          "                        the elements a CSS selector picks out of "
          "a page (stdin\n"
          "                        without one): their text, a line each; "
          "--why: the rules\n"
          "                        each matches and what was computed (the "
          "dev console's\n"
          "                        Styles)\n"
          "Yours are in %s.\n",
          CTUI_WM_WEB_IMPORT_DAYS, ctui_wm_sites_user_path());
}

/* --- the net --- */

static CTUI_WM_FETCH *fetcher(void) {
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(&NET, 4, NULL);
  if (!fx) {
    fprintf(stderr, "ctui-web: can't start fetching\n");
  } else {
    ctui_wm_fetch_pace(fx, NULL, 1000);
  }
  return fx;
}

/* accept: the Accept header's value, NULL for none */
static unsigned ask(CTUI_WM_FETCH *fx, const char *url, const char *accept) {
  char line[256];
  snprintf(line, sizeof line, "Accept: %s", accept ? accept : "");
  const char *hs[] = {line, NULL};
  CTUI_WM_HTTP_REQ req = {.url = url,
                          .headers = accept ? hs : NULL,
                          .timeout_ms = TIMEOUT_MS,
                          .max = 4u << 20};
  return ctui_wm_fetch_get(fx, &req, 0, NULL);
}

/* url fetched, waiting for it: 0 with r filled (its status may be any),
 * -1 if it never came */
static int get(CTUI_WM_FETCH *fx, const char *url, const char *accept,
               CTUI_WM_FETCHED *r) {
  unsigned id = ask(fx, url, accept);
  while (id) {
    struct pollfd p = {.fd = ctui_wm_fetch_fd(fx), .events = POLLIN};
    if (poll(&p, 1, TIMEOUT_MS + 5000) <= 0) {
      return -1;
    }
    while (ctui_wm_fetch_take(fx, r)) {
      if (r->id == id) {
        return 0;
      }
      ctui_wm_fetched_free(r);
    }
  }
  return -1;
}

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

static int search(int argc, char **argv) {
  if (argc < 1) {
    usage(stderr);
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
  CTUI_WM_FETCH *fx = fetcher();
  if (!fx) {
    return 1;
  }
  int rc = 1;
  CTUI_WM_FETCHED r = {0};
  if (get(fx, url, NULL, &r) != 0 || r.status != 200) {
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
        get(fx, desc, CTUI_WM_OPENSEARCH_TYPE ", application/xml", &r) != 0 ||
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
    usage(stderr);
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
  usage(stderr);
  return 2;
}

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
  CTUI_WM_FETCH *fx = ctui_wm_fetch_new(&NET, 4, NULL);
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
static int filters(int argc, char **argv) {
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
    usage(stderr);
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

/* `passwords [FROM]`: where saved logins come from, said, or set (to a
 * store that opens) */
/* `ctui-web scripts ...`: the sites' script decisions shown or changed */
static int scripts(int argc, char **argv) {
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
    usage(stderr);
    return 2;
  }
  if (rc != 0) {
    fprintf(stderr, "ctui-web: %s: can't be written\n", path);
  }
  ctui_wm_scripts_sites_close(&st);
  return rc != 0;
}

static int passwords(const char *from) {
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

/* `import zen|firefox [PROFILE]`: the browser's bookmarks (a folder "From
 * Zen" of ours) and its history (visited links, the recent pages) through
 * the moz plugin (SQLite) */
static int import_places(const char *browser, const char *profile) {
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
  CTUI_WM_FETCH *fx = fetcher();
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
      ids[i] = ask(fx, url, "text/html");
      left += ids[i] != 0;
    }
  }
  while (left > 0) {
    struct pollfd p = {.fd = ctui_wm_fetch_fd(fx), .events = POLLIN};
    if (poll(&p, 1, TIMEOUT_MS + 5000) <= 0) {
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

static int sites(int argc, char **argv) {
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
  usage(stderr);
  return 2;
}

/* --- queries --- */

static void read_all(FILE *f, CTUI_BUF *b) {
  char chunk[65536];
  for (;;) {
    size_t k = fread(chunk, 1, sizeof chunk, f);
    ctui_buf_add(b, chunk, k);
    if (k < sizeof chunk) {
      return;
    }
  }
}

/* the page from where (a URL, a file, "-" = stdin) as UTF-8 into b: 0,
 * or -1 (said). url (NULL: not wanted): where a URL's redirects led, ""
 * for a file named by its path. A file:// URL is read by the fetcher, as
 * the browser does */
static int page_text(const char *where, CTUI_BUF *b, char *url, size_t cap) {
  if (url) {
    url[0] = '\0';
  }
  char *raw = NULL;
  size_t n = 0;
  char type[128] = "";
  if (!strncmp(where, "http://", 7) || !strncmp(where, "https://", 8) ||
      !strncmp(where, "file://", 7)) {
    CTUI_WM_FETCH *fx = fetcher();
    CTUI_WM_FETCHED r;
    if (!fx || get(fx, where, "text/html, */*;q=0.5", &r) != 0) {
      fprintf(stderr, "ctui-web: %s didn't answer\n", where);
      ctui_wm_fetch_free(fx);
      return -1;
    }
    if (r.status != 200 || !r.body) {
      fprintf(stderr, "ctui-web: %s: %s\n", where,
              !r.status         ? r.err
              : where[0] == 'f' ? "no such file"
                                : "not found (HTTP)");
      ctui_wm_fetched_free(&r);
      ctui_wm_fetch_free(fx);
      return -1;
    }
    raw = r.body;
    n = r.len;
    r.body = NULL;
    snprintf(type, sizeof type, "%s", r.type);
    if (url) {
      snprintf(url, cap, "%s", r.url ? r.url : where);
    }
    ctui_wm_fetched_free(&r);
    ctui_wm_fetch_free(fx);
  } else {
    CTUI_BUF in = {0};
    if (!strcmp(where, "-")) {
      read_all(stdin, &in);
    } else {
      FILE *f = fopen(where, "rb");
      if (!f) {
        fprintf(stderr, "ctui-web: %s: %s\n", where, strerror(errno));
        return -1;
      }
      read_all(f, &in);
      fclose(f);
    }
    raw = in.s;
    n = in.len;
  }
  char cs[64] = "";
  if (!ctui_wm_charset_of_type(type, cs, sizeof cs)) {
    ctui_wm_charset_sniff(raw ? raw : "", n < 4096 ? n : 4096, cs, sizeof cs);
  }
  if (!raw || ctui_wm_charset_utf8(cs, raw, n, b) != 0 || !b->s) {
    free(b->s);
    *b = (CTUI_BUF){0};
    ctui_buf_add(b, raw ? raw : "", n);
  }
  free(raw);
  return 0;
}

static int query_why(const CTUI_WM_DOM *d, const char *sel, const char *url);

static int query(int argc, char **argv) {
  const char *sel = NULL, *where = "-", *attr = NULL;
  int how = CTUI_WM_QUERY_TEXT, count = 0, pos = 0, why = 0;
  for (int i = 0; i < argc; i++) {
    if (!strcmp(argv[i], "--html")) {
      how = CTUI_WM_QUERY_HTML;
    } else if (!strncmp(argv[i], "--attr=", 7) && argv[i][7]) {
      how = CTUI_WM_QUERY_ATTR;
      attr = argv[i] + 7;
    } else if (!strcmp(argv[i], "--path")) {
      how = CTUI_WM_QUERY_PATH;
    } else if (!strcmp(argv[i], "--tree")) {
      how = CTUI_WM_QUERY_TREE;
    } else if (!strcmp(argv[i], "--count")) {
      count = 1;
    } else if (!strcmp(argv[i], "--why")) {
      why = 1;
    } else if (argv[i][0] == '-' && argv[i][1] == '-') {
      usage(stderr);
      return 2;
    } else if (pos == 0) {
      sel = argv[i];
      pos++;
    } else if (pos == 1) {
      where = argv[i];
      pos++;
    } else {
      usage(stderr);
      return 2;
    }
  }
  if (!sel) {
    usage(stderr);
    return 2;
  }
  CTUI_BUF page = {0};
  char url[4096];
  if (page_text(where, &page, url, sizeof url) != 0) {
    return 1;
  }
  CTUI_WM_DOM *d = ctui_wm_dom_parse(page.s ? page.s : "", page.len);
  free(page.s);
  if (!d) {
    fprintf(stderr, "ctui-web: out of memory\n");
    return 1;
  }
  if (why) {
    int rc = query_why(d, sel, url);
    ctui_wm_dom_free(d);
    return rc;
  }
  CTUI_BUF out = {0};
  char err[256];
  int n = ctui_wm_inspect_query(d, sel, how, attr, &out, err, sizeof err);
  ctui_wm_dom_free(d);
  if (n < 0) {
    fprintf(stderr, "ctui-web: %s: %s\n", sel, err);
    free(out.s);
    return 2;
  }
  if (count) {
    printf("%d\n", n);
  } else if (out.len) {
    fwrite(out.s, 1, out.len, stdout);
  }
  free(out.s);
  return n > 0 ? 0 : 1;
}

/* dump's linked sheets: fetched as the page asks, kept until it's laid
 * out */
typedef struct {
  char *body;
  size_t len;
  char *url; /* where it came from, after redirects */
} GOT;

typedef struct {
  CTUI_WM_FETCH *fx;
  const char *url; /* the page's, after redirects */
  const CTUI_WM_MARKUP_PAGE *info;
  GOT *got;
  int n;
} SHEETS;

static const char *dump_sheet(void *ctx, const char *from, const char *href,
                              size_t *len, const char **where) {
  SHEETS *sh = ctx;
  char base[4096], url[4096];
  /* an @import is relative to its sheet */
  if (from) {
    snprintf(base, sizeof base, "%s", from);
  } else if (!sh->info->base[0] || ctui_wm_url_join(sh->url, sh->info->base,
                                                    base, sizeof base) != 0) {
    snprintf(base, sizeof base, "%s", sh->url);
  }
  if (ctui_wm_url_join(base, href, url, sizeof url) != 0 ||
      (strncmp(url, "https://", 8) && strncmp(url, "http://", 7))) {
    return NULL;
  }
  /* one asked for again (two pages' links, an @import cycle) */
  for (int i = 0; i < sh->n; i++) {
    if (!strcmp(sh->got[i].url, url)) {
      *len = sh->got[i].len;
      *where = sh->got[i].url;
      return sh->got[i].body;
    }
  }
  GOT *g = realloc(sh->got, sizeof *g * (size_t)(sh->n + 1));
  if (!g) {
    return NULL;
  }
  sh->got = g;
  CTUI_WM_FETCHED r;
  /* one at a time, as a page view would (all at once): no gap */
  if (!sh->fx && (sh->fx = fetcher())) {
    ctui_wm_fetch_pace(sh->fx, NULL, 0);
  }
  if (!sh->fx) {
    return NULL;
  }
  if (get(sh->fx, url, "text/css,*/*;q=0.1", &r) != 0) {
    fprintf(stderr, "ctui-web: %s didn't answer\n", url);
    return NULL;
  }
  const char *body = NULL;
  char *at = r.url ? r.url : strdup(url);
  if (at && r.status == 200 && r.body && strncmp(r.type, "text/html", 9)) {
    sh->got[sh->n++] = (GOT){.body = r.body, .len = r.len, .url = at};
    body = r.body;
    *len = r.len;
    *where = at;
    r.body = NULL;
    r.url = NULL;
  } else {
    fprintf(stderr, "ctui-web: %s: no sheet (HTTP %d)\n", url, r.status);
    if (at != r.url) {
      free(at);
    }
  }
  ctui_wm_fetched_free(&r);
  return body;
}

/* query --why: each match's rules and what was computed (the dev
 * console's Styles), a URL's linked sheets fetched as dump does */
static int query_why(const CTUI_WM_DOM *d, const char *sel, const char *url) {
  char err[256];
  CTUI_WM_CSS_SEL *x = ctui_wm_css_sel_parse(sel, err, sizeof err);
  if (!x) {
    fprintf(stderr, "ctui-web: %s: %s\n", sel, err);
    return 2;
  }
  int *m = NULL;
  int n = ctui_wm_css_select(x, d, 0, &m);
  ctui_wm_css_sel_free(x);
  CTUI_WM_MARKUP_PAGE info = {0};
  SHEETS sh = {.url = url, .info = &info};
  CTUI_WM_CSS_LINKED linked = {.get = dump_sheet, .ctx = &sh};
  CTUI_WM_CSS_MEDIA media = ctui_wm_markup_media();
  CTUI_WM_CSS_SHEET **sheets = NULL;
  int ns = n > 0 ? ctui_wm_css_page_sheets(d, &media, url[0] ? &linked : NULL,
                                           &sheets)
                 : 0;
  for (int i = 0; i < n && ns >= 0; i++) {
    CTUI_BUF out = {0};
    ctui_wm_inspect_label(d, m[i], 200, &out);
    ctui_buf_add(&out, "\n", 1);
    ctui_wm_css_explain(d, sheets, ns, &media, m[i], &out);
    printf("%s%.*s", i ? "\n" : "", (int)out.len, out.s ? out.s : "");
    free(out.s);
  }
  ctui_wm_css_sheets_free(sheets, ns > 0 ? ns : 0);
  for (int i = 0; i < sh.n; i++) {
    free(sh.got[i].body);
    free(sh.got[i].url);
  }
  free(sh.got);
  ctui_wm_fetch_free(sh.fx);
  free(m);
  return n > 0 ? 0 : 1;
}

static int dump(int argc, char **argv) {
  const char *where = "-";
  int all = 0, width = 80, css = 1, color = 0, frames = 0, source = 0;
  int run = 0;
  for (int i = 0; i < argc; i++) {
    if (!strcmp(argv[i], "--all")) {
      all = 1;
    } else if (!strcmp(argv[i], "--scripts")) {
      run = 1;
    } else if (!strcmp(argv[i], "--frames")) {
      frames = 1;
    } else if (!strcmp(argv[i], "--source")) {
      source = 1;
    } else if (!strcmp(argv[i], "--no-css")) {
      css = 0;
    } else if (!strcmp(argv[i], "--color")) {
      color = 1;
    } else if (!strncmp(argv[i], "--width=", 8) && atoi(argv[i] + 8) > 0) {
      width = atoi(argv[i] + 8);
    } else if (!strncmp(argv[i], "--cell=", 7)) {
      /* pictures as on a screen whose cells are W x H px */
      int cw = 0, ch = 0;
      if (sscanf(argv[i] + 7, "%dx%d", &cw, &ch) != 2 || cw <= 0 || ch <= 0) {
        usage(stderr);
        return 2;
      }
      ctui_wm_markup_set_cell(cw, ch);
    } else if (argv[i][0] == '-' && argv[i][1]) {
      usage(stderr);
      return 2;
    } else {
      where = argv[i];
    }
  }
  if (run) {
    /* a page and its scripts: the whole page, its own way (not as a file) */
    return ctui_wm_web_dump_scripts(&NET, where, width, 2000);
  }
  CTUI_BUF page = {0};
  char url[4096];
  if (page_text(where, &page, url, sizeof url) != 0) {
    return 1;
  }
  ctui_wm_markup_set_viewport(width, 25, 0);
  /* a URL's linked sheets come too (a file's would be relative to what?) */
  CTUI_WM_MARKUP_PAGE info;
  SHEETS sh = {.url = url, .info = &info};
  CTUI_WM_CSS_LINKED linked = {.get = dump_sheet, .ctx = &sh};
  /* a source: a stylesheet's by its name, else HTML's */
  size_t ul = strlen(where);
  int sheet = ul > 4 && !strcasecmp(where + ul - 4, ".css");
  CTUI_WM_MARKUP *m =
      source ? ctui_wm_markup_source(page.s ? page.s : "", page.len,
                                     sheet ? CTUI_WM_MARKUP_SOURCE_CSS
                                           : CTUI_WM_MARKUP_SOURCE_HTML)
             : ctui_wm_markup_page(page.s ? page.s : "", page.len, !all, &info,
                                   css && url[0] ? &linked : NULL);
  free(page.s);
  for (int i = 0; i < sh.n; i++) {
    free(sh.got[i].body);
    free(sh.got[i].url);
  }
  free(sh.got);
  ctui_wm_fetch_free(sh.fx);
  CTUI_WM_MARKUP_LINES l = {0};
  int flags =
      frames ? CTUI_WM_MARKUP_LAYOUT_CHIPS | CTUI_WM_MARKUP_LAYOUT_FRAMES : 0;
  if (!m || ctui_wm_markup_layout_as(m, width, flags, &l) != 0) {
    ctui_wm_markup_free(m);
    fprintf(stderr, "ctui-web: out of memory\n");
    return 1;
  }
  for (int i = 0; i < l.nlines; i++) {
    const CTUI_WM_MARKUP_LINE *x = &l.lines[i];
    for (uint32_t r = x->run; r < x->run + x->nrun; r++) {
      const CTUI_WM_MARKUP_RUN *run = &l.runs[r];
      /* as the view draws them: on text and code */
      static const char *const sgr[] = {"",   "2",  "31", "33",
                                        "32", "36", "34", "35"};
      int on = color && run->hue && run->hue < sizeof sgr / sizeof *sgr &&
               (run->role == CTUI_WM_MARKUP_TEXT ||
                run->role == CTUI_WM_MARKUP_CODE);
      if (on) {
        printf("\x1b[%sm", sgr[run->hue]);
      }
      fwrite(l.text + run->off, 1, run->len, stdout);
      if (on) {
        fputs("\x1b[m", stdout);
      }
    }
    fputc('\n', stdout);
  }
  /* what the look draws under the text: lines, columns, style (CSS's
   * border styles, then field / info / warning / error), sides, px,
   * flush, depth, background, ink, a legend's gap */
  for (int i = 0; i < l.nframes; i++) {
    const CTUI_WM_MARKUP_FRAME *f = &l.frames[i];
    printf("frame %d-%d col %d+%d style %d sides %x px %d flush %d depth %d "
           "fill %d ink %d gap %d+%d",
           f->first, f->last, f->col, f->cols, f->style, f->sides, f->px,
           f->flush, f->depth, f->fill, f->ink, f->gap, f->gap_cols);
    if (f->style == CTUI_WM_MARKUP_FRAME_IMAGE) {
      printf(" img %d", f->img);
    }
    printf("\n");
  }
  /* the page's CSS-only menus: the link each drops from, its items */
  const CTUI_WM_MARKUP_MENU *mn;
  int nm = frames ? ctui_wm_markup_menus(m, &mn) : 0;
  for (int i = 0; i < nm; i++) {
    printf("menu from link %d (%s):", mn[i].link,
           mn[i].link < l.nlinks ? l.links[mn[i].link] : "?");
    for (int k = 0; k < mn[i].nitems; k++) {
      printf(mn[i].items[k].label ? " [%s -> %s]" : " ---",
             mn[i].items[k].label, mn[i].items[k].href);
    }
    printf("\n");
  }
  ctui_wm_markup_lines_free(&l);
  ctui_wm_markup_free(m);
  return 0;
}

int main(int argc, char **argv) {
  /* ctui's log pointed at the state dir, as the other apps' words */
  CTUI_WM_APPSHELL sh;
  if (ctui_wm_appshell_init(&sh, "web", &argc, argv) != 0) {
    return 2;
  }
  if (argc >= 2 && !strcmp(argv[1], "search")) {
    return search(argc - 2, argv + 2);
  }
  if (argc >= 2 && !strcmp(argv[1], "sites")) {
    return sites(argc - 2, argv + 2);
  }
  if (argc >= 3 && argc <= 4 && !strcmp(argv[1], "import") &&
      (!strcmp(argv[2], "zen") || !strcmp(argv[2], "firefox"))) {
    return import_places(argv[2], argc > 3 ? argv[3] : NULL);
  }
  if (argc >= 2 && !strcmp(argv[1], "scripts")) {
    return scripts(argc - 2, argv + 2);
  }
  if (argc >= 2 && !strcmp(argv[1], "filters")) {
    return filters(argc - 2, argv + 2);
  }
  if (argc >= 2 && argc <= 3 && !strcmp(argv[1], "passwords")) {
    return passwords(argc > 2 ? argv[2] : NULL);
  }
  if (argc >= 2 && !strcmp(argv[1], "home")) {
    /* the shipped home page's source, to make one's own from */
    if (argc > 3 || (argc == 3 && strcmp(argv[2], "--90s"))) {
      usage(stderr);
      return 2;
    }
    fputs(argc == 3 ? ctui_wm_web_home_90s : ctui_wm_web_home_default, stdout);
    return 0;
  }
  if (argc >= 2 && !strcmp(argv[1], "dump")) {
    return dump(argc - 2, argv + 2);
  }
  if (argc >= 2 && !strcmp(argv[1], "query")) {
    return query(argc - 2, argv + 2);
  }
  if (argc >= 2 && (!strcmp(argv[1], "help") || !strcmp(argv[1], "--help") ||
                    !strcmp(argv[1], "-h"))) {
    usage(stdout);
    return 0;
  }
  /* the page view: `ctui-web`, `ctui-web URL`, `ctui-web open WORDS...` */
  int from = argc >= 2 && !strcmp(argv[1], "open") ? 2 : 1;
  if (from == 1 && argc == 2 && argv[1][0] == '-') {
    usage(stderr);
    return 2;
  }
  if (from == 1 && argc > 2) {
    usage(stderr);
    return 2;
  }
  CTUI_BUF start = {0};
  if (from == 1 && argc == 2 && !ctui_wm_url_has_scheme(argv[1]) &&
      argv[1][0] != '/' && argv[1][0] != '.' && argv[1][0] != '~' &&
      access(argv[1], F_OK) == 0) {
    /* `ctui-web page.html`: the file here, not a host named so */
    ctui_buf_printf(&start, "./");
  }
  for (int i = from; i < argc; i++) {
    ctui_buf_printf(&start, "%s%s", i > from ? " " : "", argv[i]);
  }
  int rc = ctui_wm_web_browser(&sh, &NET, start.s);
  free(start.s);
  return rc;
}
