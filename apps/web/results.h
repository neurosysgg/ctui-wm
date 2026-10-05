#ifndef CTUI_WM_WEB_RESULTS_H
#define CTUI_WM_WEB_RESULTS_H

#include "base/json.h"
#include "base/sites.h"
#include "web/page.h"

#include <stddef.h>

/* ctui-web's own pages (PLAN.md "Integrations", i6b): a site's search
 * shown as its results, a wiki's articles through its API -- the page
 * view's source (web/page.h), so they live in its history like any page
 * and `o` opens the site's own. Which URL is which comes from the
 * registry (base/sites.h: "wiki", "results", "feed"): a site's results
 * URL (its "url" filled, what the launcher and the address bar open)
 * fetches its API instead and turns the answer into a list of results;
 * a wiki's article URL ("page" filled) fetches the article's HTML from
 * api.php, so its links (the same article URLs) stay in the app. Pure:
 * the tests feed it answers. */

/* url as tmpl with mark ("{q}", "{t}") filled: 1 with the value decoded
 * into out (percent escapes, '+' in a query, the site's charset to
 * UTF-8), 0 if it isn't. The value can't hold '&', '#' (or '?', '/' in a
 * path). */
int ctui_wm_results_match(const char *tmpl, const char *mark,
                          const char *charset, const char *url, char *out,
                          size_t cap);

/* a result's field (base/sites.h: a dot path, or a template of them) as
 * text into out; escape = URL-escape the values put into a template */
void ctui_wm_results_field(const CTUI_WM_JSON *item, const char *field,
                           int escape, CTUI_WM_BUF *out);

/* the page source over sites (which stays the caller's) */
int ctui_wm_results_resolve(void *sites, const char *url, char *out,
                            size_t cap);
int ctui_wm_results_convert(void *sites, const char *url, const char *body,
                            size_t len, const char *type, CTUI_WM_BUF *out,
                            char *err, size_t err_cap);
/* url is a wiki's article (resolved to its API): its own page has the
 * wiki's scripts */
int ctui_wm_results_article(void *sites, const char *url);

#endif
