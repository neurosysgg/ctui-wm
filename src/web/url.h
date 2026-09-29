#ifndef CTUI_WM_WEB_URL_H
#define CTUI_WM_WEB_URL_H

#include <stddef.h>

/* URLs as pages and feeds write them, any scheme (plugins/net's
 * ctui_wm_url_resolve() is the HTTP client's own, for a redirect's
 * Location on a parsed http(s) URL). Pure: the tests and the fuzzer take
 * it as is. */

/* ref resolved against base (RFC 3986 5.2): an absolute ref stays as it
 * is (dot segments removed), "//host/x" takes base's scheme, "/x" its
 * host, "?q" and "#f" its path, "x" / "../x" go from its folder; a
 * fragment of base's is dropped. Into out: 0, or -1 if it doesn't fit or
 * a relative ref has no absolute base (scheme:...) to go from. */
int ctui_wm_url_join(const char *base, const char *ref, char *out,
                        size_t cap);

/* 1 if s starts with a scheme ("https:", "gemini:", ...) */
int ctui_wm_url_has_scheme(const char *s);

#endif
