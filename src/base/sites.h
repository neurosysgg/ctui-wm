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
 *             "suggest": "...{q}", "feed": "...{q}"},  // optional (i6b)
 *      "yt": null}}                             // a shipped one gone
 *
 * `{q}` is the query percent-encoded (every byte but A-Z a-z 0-9 - . _ ~,
 * so it fits a query and a path alike), in the site's charset first.
 * Keys are matched in any case. Pure but for the loading: the tests take
 * it as is. */

typedef struct {
  char *key; /* lower case */
  char **aliases;
  int naliases;
  char *name, *url;
  char *home, *charset, *suggest, *feed; /* NULL if not given */
  int user;                              /* from the user's file */
} CTUI_WM_SITE;

typedef struct {
  CTUI_WM_SITE *sites;
  int n, cap;
  char *def; /* the default site's key, NULL if none */
} CTUI_WM_SITES;

/* json (one file's text) merged into s, user = whether it's the user's
 * file: 0, or -1 with why in err (s unchanged then). An entry without a
 * url (or name) is skipped, not an error: a note in err, 0 returned. */
int ctui_wm_sites_merge(CTUI_WM_SITES *s, const char *json, int user, char *err,
                        size_t err_cap);
/* the shipped list, then the user's (a missing file is no error; a
 * broken one is logged and skipped) */
void ctui_wm_sites_load(CTUI_WM_SITES *s);
void ctui_wm_sites_free(CTUI_WM_SITES *s);

/* the user's file: $XDG_CONFIG_HOME/ctui-wm/sites.json, else ~/.config/...
 * (static buffer) */
const char *ctui_wm_sites_user_path(void);
/* the shipped file: $CTUI_WM_SITES_SHIPPED, else data/sites.json beside
 * the binary (the tree), else ../share/ctui-wm/sites.json from it: 1 with
 * it in out, 0 if there's none */
int ctui_wm_sites_shipped_path(char *out, size_t cap);

/* the site key (key[0..len), a key or an alias, any case) names, or NULL */
const CTUI_WM_SITE *ctui_wm_sites_find(const CTUI_WM_SITES *s, const char *key,
                                       size_t len);
/* the default site (`? query`), or NULL */
const CTUI_WM_SITE *ctui_wm_sites_default(const CTUI_WM_SITES *s);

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
