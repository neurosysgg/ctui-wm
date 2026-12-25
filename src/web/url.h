#ifndef CTUI_WM_WEB_URL_H
#define CTUI_WM_WEB_URL_H

#include <stddef.h>

/* URLs as pages and feeds write them, any scheme (plugins/net's
 * cserve_url_resolve() is the HTTP client's own, for a redirect's
 * Location on a parsed http(s) URL). Pure: the tests and the fuzzer take
 * it as is. */

/* ref resolved against base (RFC 3986 5.2): an absolute ref stays as it
 * is (dot segments removed), "//host/x" takes base's scheme, "/x" its
 * host, "?q" and "#f" its path, "x" / "../x" go from its folder; a
 * fragment of base's is dropped. Into out: 0, or -1 if it doesn't fit or
 * a relative ref has no absolute base (scheme:...) to go from. */
int ctui_wm_url_join(const char *base, const char *ref, char *out, size_t cap);

/* url's origin, "scheme://host[:port]" in lower case (its userinfo,
 * path, query and fragment dropped, a scheme's default port too: http's
 * 80, https' 443), into out: 0, or -1 (no scheme or no host: "about:x",
 * "file:///x", or it doesn't fit) */
int ctui_wm_url_origin(const char *url, char *out, size_t cap);

/* 1 if `text` starts with a scheme ("https:", "gemini:", ...) */
int ctui_wm_url_has_scheme(const char *text);

/* a file's path as typed (absolute, "~/x" under home, else relative to
 * cwd) as a file:// URL into out, percent-encoded, "." and ".." resolved:
 * 0, or -1 (no home / cwd to go from, too long) */
int ctui_wm_url_of_path(const char *path, const char *cwd, const char *home,
                        char *out, size_t cap);

#endif
