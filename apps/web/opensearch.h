#ifndef CTUI_WM_WEB_OPENSEARCH_H
#define CTUI_WM_WEB_OPENSEARCH_H

#include <stddef.h>

/* OpenSearch description documents (opensearch.org's 1.1, and Mozilla's
 * <SearchPlugin> with <Param> children): what a site's <link rel="search"
 * type="application/opensearchdescription+xml"> points at, and what
 * browsers add a search from. Read into a site of the registry
 * (base/sites.h): its name, the results page's template, the
 * suggestions' and a results feed's if it has them, the charset it wants.
 * Pure: the tests and the fuzzer take it as is. */

typedef struct {
  char name[128];     /* ShortName */
  char url[2048];     /* text/html results, as a sites.h template */
  char suggest[2048]; /* application/x-suggestions+json, "" if none */
  char feed[2048];    /* RSS/Atom results, "" if none */
  char charset[48];   /* InputEncoding if not UTF-8, else "" */
  char form[1024];    /* moz:SearchForm (the search page), "" if none */
} CTUI_WM_OPENSEARCH;

/* the type a <link> names and its Content-Type */
#define CTUI_WM_OPENSEARCH_TYPE "application/opensearchdescription+xml"

/* text[0..len) is a description document: its root is <OpenSearchDescription>
 * or <SearchPlugin> */
int ctui_wm_opensearch_is(const char *text, size_t len);

/* str[0..len) read into `opensearch`: 0, or -1 with why in err (not a
 * description, no GET results template it can fill) */
int ctui_wm_opensearch_parse(const char *str, size_t len,
                             CTUI_WM_OPENSEARCH *opensearch, char *err,
                             size_t err_cap);

/* an OpenSearch template (`{searchTerms}`, optional `{x?}` parameters,
 * `{inputEncoding}`, `{count}`, ...) as a sites.h one (`{q}`); the
 * other spellings of the query too -- a browser keyword's `%s`, a DDG
 * bang's `{{{s}}}`, `{q}` itself. 0, or -1 if it has a parameter it can't fill
 * or no query at all, or doesn't fit. */
int ctui_wm_opensearch_template(const char *text, char *out, size_t cap);

#endif
