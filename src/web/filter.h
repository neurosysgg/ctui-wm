#ifndef CTUI_WM_WEB_FILTER_H
#define CTUI_WM_WEB_FILTER_H

#include <stddef.h>

/* What a page may fetch, by filter lists in uBlock Origin's / Adblock
 * Plus's syntax -- the network rules, a subset (the user's call, session
 * 150: a built-in default and the user's own, as uBlock Origin has;
 * scripts and their requests first, the rest is privacy-v1):
 *
 *   ! a comment                    [Adblock Plus 2.0]  (skipped)
 *   ||analytics.example^           the host and those under it
 *   |https://x.test/a              the address starts so (... | ends so)
 *   /api/event$xhr,1p              anywhere in it; * any run, ^ a
 *                                  separator (or the end)
 *   @@||example.org/js/app.js      an exception: never blocked
 *   example.org  /  0.0.0.0 example.org   a host (hosts-file lines too)
 *
 * Options after $: script, xhr (xmlhttprequest), image, stylesheet (css),
 * subdocument (frame), ping, other -- and ~ before one: all but it --;
 * third-party (3p) / first-party (1p, ~third-party), domain= (from=;
 * a|~b), match-case, important (taken as a plain one). A rule with an
 * option not known is left out (it may mean more than it blocks, as
 * uBlock Origin does); regex rules (/.../) and element hiding (##, #@#,
 * #?#, #$#) too, counted for privacy-v1.
 *
 * Matching is by the address and the page it's fetched for: a rule
 * blocks when its pattern, its types and its parties all hold and no
 * exception does. */

typedef struct CTUI_WM_FILTER CTUI_WM_FILTER;

/* what's fetched (a rule's types: none said = all) */
enum {
  CTUI_WM_FILTER_SCRIPT = 1 << 0,
  CTUI_WM_FILTER_XHR = 1 << 1,
  CTUI_WM_FILTER_IMAGE = 1 << 2,
  CTUI_WM_FILTER_STYLESHEET = 1 << 3,
  CTUI_WM_FILTER_SUBDOCUMENT = 1 << 4,
  CTUI_WM_FILTER_PING = 1 << 5,
  CTUI_WM_FILTER_OTHER = 1 << 6,
  CTUI_WM_FILTER_ALL = (1 << 7) - 1,
};

/* the counts of what a list held */
typedef struct {
  int rules;    /* taken: blocking ones and exceptions */
  int cosmetic; /* element hiding, left for privacy-v1 */
  int skipped;  /* a regex, an option not known, a broken line */
} CTUI_WM_FILTER_COUNTS;

/* the built-in default list (analytics and beacons a site runs as its
 * own: the "third party off" rule lets them through) */
extern const char CTUI_WM_FILTER_DEFAULT[];

CTUI_WM_FILTER *ctui_wm_filter_new(void);
void ctui_wm_filter_free(CTUI_WM_FILTER *f);
/* a list's text (n bytes) added, its rules named after source in why()
 * ("default", a path): the counts of what it held into *c (NULL: not
 * wanted). 0, or -1 without memory (the rules before it kept) */
int ctui_wm_filter_add(CTUI_WM_FILTER *f, const char *text, size_t n,
                       const char *source, CTUI_WM_FILTER_COUNTS *c);
/* the rules held */
int ctui_wm_filter_count(const CTUI_WM_FILTER *f);
/* url (absolute) fetched as type (CTUI_WM_FILTER_*) for page (the
 * document's address; NULL / "": none, first-party) blocked: 1 with the
 * rule that did it into why ("RULE (SOURCE)"; NULL: not wanted), 0 not */
int ctui_wm_filter_match(const CTUI_WM_FILTER *f, const char *url,
                         const char *page, int type, char *why, size_t cap);
/* a type's word in rules ("script", "xhr", ...) and back: its
 * CTUI_WM_FILTER_* (0 not one) */
int ctui_wm_filter_type(const char *word);

/* ctui-web's filters (its own file in the state folder, beside
 * script-sites: the user's rules, "! default: off" in it turning the
 * built-in list off), read once for the app: path NULL keeps only the
 * built-in list. 0, or -1 without memory */
int ctui_wm_filter_open(const char *path);
void ctui_wm_filter_close(void);
/* the app's filters (NULL: none opened: nothing is blocked) */
const CTUI_WM_FILTER *ctui_wm_filter_app(void);
/* the built-in list on (1) or off by the user's file */
int ctui_wm_filter_app_default(void);
/* the counts: the built-in list's, the user's file's */
void ctui_wm_filter_app_counts(CTUI_WM_FILTER_COUNTS *def,
                               CTUI_WM_FILTER_COUNTS *user);
/* the built-in list turned on / off in the user's file (written, made
 * with a comment saying how if it wasn't there): 0, or -1 */
int ctui_wm_filter_set_default(const char *path, int on);

#endif
