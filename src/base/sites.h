#ifndef CTUI_WM_SITES_H
#define CTUI_WM_SITES_H

#include <stddef.h>

/* The site-search registry (PLAN.md "Integrations", i6a): most sites'
 * search is one URL with the query in it, so a site is data -- a key or
 * two, a name, a template. The launcher opens `gh ctui` as GitHub's
 * results page; ctui-web adds sites (OpenSearch discovery, imported
 * lists) and, later, shows results itself.
 *
 * Two files of one shape, the shipped list (sites.json beside the
 * binary's share/ctui-wm, or data/ in the tree) and the user's
 * ($XDG_CONFIG_HOME/ctui-wm/sites.json), merged: an entry of the user's
 * replaces the shipped one of the same key, null removes it.
 *
 *   {"default": "ddg",                          // `? query`
 *    "sites": {
 *      "gh": {"name": "GitHub",
 *             "url": "https://github.com/search?q={q}",
 *             "home": "https://github.com",     // optional: an empty query
 *             "aliases": ["github"],            // optional: more keys
 *             "charset": "windows-1251",        // optional: not UTF-8
 *             "suggest": "...{q}", "feed": "...{q}",  // optional (i6b)
 *             "results": {...}, "wiki": {...}}, // optional: below
 *      "yt": null}}                             // a shipped one gone
 *
 * ctui-web shows a site's results itself (i6b) when the entry says how
 * to get them, first of: "wiki" (a MediaWiki: its api.php, and its
 * article URLs with {t} for the title), "results" (a JSON API: where the
 * list is and each result's fields), "feed" (OpenSearch's RSS/Atom
 * results); else it shows the results page as a page.
 *
 *   "wiki": {"api": "https://en.wikipedia.org/w/api.php",
 *            "page": "https://en.wikipedia.org/wiki/{t}"}
 *   "results": {"url": "https://api.github.com/search/repositories?q={q}",
 *               "list": "items",               // a dot path to the array
 *               "title": "full_name",
 *               "link": ["html_url", "https://github.com/{full_name}"],
 *               "text": "description",
 *               "extra": ["language", "★ {stargazers_count}"],
 *               "html": false}                 // text is HTML (snippets)
 *
 * A field is a dot path into a result ("package.links.npm", "tags.0"),
 * or, holding a {, a template of them ("★ {stars}"; in a link, their
 * values URL-escaped); what comes out empty is left out, and a link's
 * list gives its first non-empty one. "list" left out: the url is a page
 * shown as it is (a site's plainer results page).
 *
 * `{q}` is the query percent-encoded (every byte but A-Z a-z 0-9 - . _ ~,
 * so it fits a query and a path alike), in the site's charset first.
 * Keys are matched in any case. Pure but for the loading: the tests take
 * it as is. */

/* a JSON API's results (above); NULL members for what wasn't given */
typedef struct {
  char *url, *list, *title, *text;
  char **link, **extra;
  int nlink, nextra;
  int html;
} CTUI_WM_SITE_RESULTS;

typedef struct {
  char *key; /* lower case */
  char **aliases;
  int naliases;
  char *name, *url;
  char *home, *charset, *suggest, *feed; /* NULL if not given */
  CTUI_WM_SITE_RESULTS *results;         /* NULL if not given */
  char *wiki_api, *wiki_page;            /* both, or both NULL */
  int user;                              /* from the user's file */
} CTUI_WM_SITE;

typedef struct {
  CTUI_WM_SITE *sites;
  int n, cap;
  char *def; /* the default site's key, NULL if none */
} CTUI_WM_SITES;

/* json (one file's text) merged into `site_list`, user = whether it's the
 * user's file: 0, or -1 with why in err (`site_list` unchanged then). An
 * entry without a url (or name) is skipped, not an error: a note in err, 0
 * returned. */
int ctui_wm_sites_merge(CTUI_WM_SITES *site_list, const char *json, int user,
                        char *err, size_t err_cap);
/* the shipped list, then the user's (a missing file is no error; a
 * broken one is logged and skipped) */
void ctui_wm_sites_load(CTUI_WM_SITES *sites);
void ctui_wm_sites_free(CTUI_WM_SITES *sites);

/* the user's file: $XDG_CONFIG_HOME/ctui-wm/sites.json, else ~/.config/...
 * (static buffer) */
const char *ctui_wm_sites_user_path(void);
/* the shipped file: $CTUI_WM_SITES_SHIPPED, else data/sites.json beside
 * the binary (the tree), else ../share/ctui-wm/sites.json from it: 1 with
 * it in out, 0 if there's none */
int ctui_wm_sites_shipped_path(char *out, size_t cap);

/* the site key (key[0..len), a key or an alias, any case) names, or NULL */
const CTUI_WM_SITE *ctui_wm_sites_find(const CTUI_WM_SITES *sites,
                                       const char *key, size_t len);
/* the default site (`? query`), or NULL */
const CTUI_WM_SITE *ctui_wm_sites_default(const CTUI_WM_SITES *sites);

/* tmpl (a url, suggest or feed template) with query in it, into out;
 * charset as the site's (NULL: UTF-8). An empty query with a site at hand
 * is ctui_wm_sites_url()'s business. 0, or -1 if it doesn't fit. */
int ctui_wm_sites_fill(const char *tmpl, const char *charset, const char *query,
                       char *out, size_t cap);
/* what searching site for query opens: its results page, or for an empty
 * query its home (else its template's scheme://host/). 0, or -1. */
int ctui_wm_sites_url(const CTUI_WM_SITE *site, const char *query, char *out,
                      size_t cap);

#endif
