#ifndef CTUI_WM_WEB_COOKIES_H
#define CTUI_WM_WEB_COOKIES_H

#include <stddef.h>

/* ctui-web's cookies (PLAN.md "ctui-web as a 90s browser", the 90s gaps;
 * the privacy rules settled with the user in session 137):
 * - a site keeps none until it's allowed: a Set-Cookie from a site still
 *   to be asked about is dropped and the site noted as wanting them
 *   (wanted()), the app's to ask about; one said never to stays dropped
 * - allowed, its cookies live in memory and go when the jar does; kept
 *   ("keep me signed in"), they're also written to a cookies.txt
 *   (Netscape's format, 0600), its session cookies with them
 * - first-party only: a request carries cookies, and its reply's are
 *   taken, only when the URL's site is the party it's made for -- the
 *   page's own site for its sheets and pictures (and frames), each hop's
 *   own for the page itself; another site's never
 * - the decisions are a small text file of lines "keep SITE", "allow
 *   SITE", "never SITE" (the user may edit it; # comments), read at
 *   open, written again on each decision.
 * A "site" is a host's registrable domain, by a heuristic (there's no
 * public suffix list to read): the last two labels, three under a
 * country's second level ("co.uk", "com.au") and under the hosting
 * suffixes that give each user a name ("github.io", "pages.dev", ...);
 * an IP address or a one-label host is its own site.
 * Everything locks: fetch's workers call header() / take() from their
 * threads. */

typedef struct CTUI_WM_COOKIES CTUI_WM_COOKIES;

enum {
  CTUI_WM_COOKIES_ASK = 0, /* not decided: cookies dropped, noted */
  CTUI_WM_COOKIES_ALLOW,   /* in memory */
  CTUI_WM_COOKIES_KEEP,    /* in memory and on disk */
  CTUI_WM_COOKIES_NEVER,   /* dropped, not asked about again */
};

/* $XDG_STATE_HOME/ctui-web/NAME (~/.local/state/... without it) into out:
 * 0, or -1 if it doesn't fit (or there's no home) */
int ctui_wm_cookies_path(const char *name, char *out, size_t cap);

/* a jar reading its decisions from sites_path and the kept cookies from
 * jar_path (either NULL: nothing read or written; missing files are
 * empty ones, their folder made on the first write). NULL without
 * memory. */
CTUI_WM_COOKIES *ctui_wm_cookies_new(const char *sites_path,
                                     const char *jar_path);
/* the kept ones written if they changed, then freed */
void ctui_wm_cookies_free(CTUI_WM_COOKIES *cookies);

/* host's site (above), lower case, into out: 0, or -1 (it doesn't fit,
 * no host) */
int ctui_wm_cookies_site(const char *host, char *out, size_t cap);
/* url's site the same way (its host, port and userinfo dropped) */
int ctui_wm_cookies_url_site(const char *url, char *out, size_t cap);

/* site's decision (CTUI_WM_COOKIES_*) */
int ctui_wm_cookies_policy(CTUI_WM_COOKIES *cookies, const char *site);
/* site decided (ASK forgets the decision): written to the sites file.
 * ASK / NEVER drop the site's cookies, ALLOW takes them off the disk.
 * 0, or -1 (no memory, the file can't be written: decided still) */
int ctui_wm_cookies_decide(CTUI_WM_COOKIES *cookies, const char *site,
                           int policy);

/* the Cookie header's value for a request to url made for party (a site;
 * NULL: url's own), now (Unix seconds), into out: its length, 0 when
 * nothing goes (another site's request, a site not allowed, no cookie
 * matching, out too small) */
size_t ctui_wm_cookies_header(CTUI_WM_COOKIES *cookies, const char *url,
                              const char *party, long long now, char *out,
                              size_t cap);
/* the Set-Cookie lines among a reply's header lines (h, `len` bytes) from url,
 * made for party (as header()), taken at now: those the rules let in
 * stored, replacing or (expired) removing their namesakes. The number
 * stored or removed; a site still to be asked about is noted instead. */
int ctui_wm_cookies_take(CTUI_WM_COOKIES *cookies, const char *url,
                         const char *party, const char *h, size_t len,
                         long long now);
/* one Set-Cookie value from url (as take()) */
int ctui_wm_cookies_set(CTUI_WM_COOKIES *cookies, const char *url,
                        const char *party, const char *value, long long now);

/* document.cookie for a page at url (its own site's, as header() would
 * send them, the HttpOnly ones left out) into out: its length, 0 none */
size_t ctui_wm_cookies_script_get(CTUI_WM_COOKIES *cookies, const char *url,
                                  long long now, char *out, size_t cap);
/* document.cookie = value from a page at url: as a Set-Cookie of its
 * own site's (set()), but one saying HttpOnly, or replacing an HttpOnly
 * one, refused. 1 stored or removed, 0 not */
int ctui_wm_cookies_script_set(CTUI_WM_COOKIES *cookies, const char *url,
                               const char *value, long long now);

/* 1 if site was refused a cookie while still to be asked about since it
 * was last asked here (asked() clears it), else 0 */
int ctui_wm_cookies_wanted(CTUI_WM_COOKIES *cookies, const char *site);
void ctui_wm_cookies_asked(CTUI_WM_COOKIES *cookies, const char *site);
/* the cookies site holds (expired ones not counted) */
int ctui_wm_cookies_count(CTUI_WM_COOKIES *cookies, const char *site,
                          long long now);
/* site's cookies dropped (the decision stays): signed out */
void ctui_wm_cookies_forget(CTUI_WM_COOKIES *cookies, const char *site);

/* --- looking at the jar (the Sites window) --- */

/* a site the jar knows: one with a decision or a cookie */
typedef struct {
  char site[256];
  int policy;      /* CTUI_WM_COOKIES_* */
  int count;       /* its cookies (expired ones not counted) */
  int wanted;      /* refused one while still to be asked about */
  long long lasts; /* the latest Expires among them, 0 all session ones */
} CTUI_WM_COOKIES_SITE;

/* one cookie, copied out */
typedef struct {
  char *name, *value;
  char *domain; /* lower case, no leading dot */
  char *path;
  long long expires; /* Unix seconds; 0 = a session one */
  int host_only, secure, http_only;
} CTUI_WM_COOKIE;

/* every site known at now, by name, into *out (malloc'd, NULL none): their
 * count, -1 without memory */
int ctui_wm_cookies_sites(CTUI_WM_COOKIES *cookies, long long now,
                          CTUI_WM_COOKIES_SITE **out);
/* site's cookies at now, by name (then domain, path), copied into *out
 * (NULL none; ctui_wm_cookies_list_free()): their count, -1 without
 * memory */
int ctui_wm_cookies_list(CTUI_WM_COOKIES *cookies, const char *site,
                         long long now, CTUI_WM_COOKIE **out);
void ctui_wm_cookies_list_free(CTUI_WM_COOKIE *cookie, int count);
/* the cookie named name for domain and path removed (the kept ones
 * written again at the next save): 1, or 0 none such */
int ctui_wm_cookies_remove(CTUI_WM_COOKIES *cookies, const char *name,
                           const char *domain, const char *path);

/* the kept cookies written when they changed since the last time: 0, or
 * -1 (the file can't be written) */
int ctui_wm_cookies_save(CTUI_WM_COOKIES *cookies);

/* a cookie's Expires date (RFC 6265 5.1.1's lenient parse) as Unix
 * seconds, -1 if it isn't one */
long long ctui_wm_cookies_date(const char *text);

#endif
