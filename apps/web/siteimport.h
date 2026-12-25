#ifndef CTUI_WM_WEB_SITEIMPORT_H
#define CTUI_WM_WEB_SITEIMPORT_H

#include "base/sites.h"
#include "json/buf.h"

#include <stddef.h>

/* Sites for the registry (base/sites.h) from lists the user already has,
 * and the user's sites.json written back. Nothing here is shipped: an
 * importer reads the user's own copy. Pure: the tests take it as is. */

/* Mozilla's .mozlz4 (search.json.mozlz4, ...): "mozLz40\0", the size as
 * 4 bytes little-endian, one LZ4 block. Into *out (malloc'd,
 * NUL-terminated), its length in *len: 0, or -1 if it isn't one or is
 * broken. */
int ctui_wm_mozlz4(const char *text, size_t text_len, char **out, size_t *len);

/* a Firefox/Zen profile's search.json (decompressed): the engines the
 * user added -- the built-in ones carry no URL -- merged into out as the
 * user's. The key is the engine's first alias ("@gh" -> "gh"); one
 * without an alias gets its name's first word, lower case. How many were
 * taken, *skipped those without a GET results URL; -1 with err if json
 * isn't such a file. */
int ctui_wm_siteimport_firefox(const char *json, CTUI_WM_SITES *out,
                               int *skipped, char *err, size_t err_cap);

/* DuckDuckGo's bang list (a JSON array of {"t","s","u","d"}): the bangs
 * named in keys (NULL-terminated) merged into out as the user's; how many
 * were found, -1 with err if json isn't such a list */
int ctui_wm_siteimport_bangs(const char *json, const char *const *keys,
                             CTUI_WM_SITES *out, char *err, size_t err_cap);

/* site as its sites.json value ({"name":..,"url":..,...}) appended to b */
void ctui_wm_siteimport_entry(CTUI_BUF *buf, const CTUI_WM_SITE *site);

/* the user's file text (NULL: there's none yet) with site set under its
 * key -- only that member's bytes change: a new string, or NULL with err */
char *ctui_wm_siteimport_set(const char *text, const CTUI_WM_SITE *site,
                             char *err, size_t err_cap);
/* ... with key gone: its member taken out, and if shipped (a shipped site
 * of that key exists) set to null so it stays gone. A new string, or NULL
 * with err. */
char *ctui_wm_siteimport_remove(const char *text, const char *key, int shipped,
                                char *err, size_t err_cap);

/* a key for a site called name at url: the name's first word, its
 * letters and digits in lower case ("ArchWiki (en)" -> "archwiki"), else
 * the host's name without "www." up to the next dot ("https://www.
 * github.com/x" -> "github") */
void ctui_wm_siteimport_key(const char *name, const char *url, char *out,
                            size_t cap);

#endif
