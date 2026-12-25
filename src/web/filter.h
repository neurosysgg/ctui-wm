#ifndef CTUI_WM_WEB_FILTER_H
#define CTUI_WM_WEB_FILTER_H

#include "web/fetch.h"
#include "json/buf.h"

#include <stddef.h>

/* What a page may fetch, by filter lists in uBlock Origin's / Adblock
 * Plus's syntax -- the network rules (session 150: a built-in default
 * and the user's own, as uBlock Origin has; privacy-v1, session 169:
 * uBlock Origin's whole, indexed for lists of 100 000 rules):
 *
 *   ! a comment                    [Adblock Plus 2.0]  (skipped)
 *   ||analytics.example^           the host and those under it
 *   |https://x.test/a              the address starts so (... | ends so)
 *   /api/event$xhr,1p              anywhere in it; * any run, ^ a
 *                                  separator (or the end)
 *   /^https?:\/\/[a-z]{8}\.com\//   a regex (JavaScript's: what POSIX's
 *                                  can't say is skipped)
 *   @@||example.org/js/app.js      an exception: never blocked
 *   example.org  /  0.0.0.0 example.org   a host (hosts-file lines too)
 *
 * Options after $: the types below (script, xhr / xmlhttprequest, image,
 * stylesheet / css, subdocument / frame, ping / beacon, media, font,
 * websocket, object, document / doc, popup / popunder, other, all) --
 * and ~ before one: all but it --; third-party (3p) / first-party (1p,
 * ~third-party), strict3p / strict1p (by host, not site), domain= /
 * from= (the page's: a|~b), to= / denyallow= (the address's),
 * match-case, important (over exceptions), badfilter (takes the same
 * rule without it out), reason= (said, ignored); redirect= /
 * redirect-rule= / removeparam= and an exception's generichide /
 * specifichide / elemhide are held for privacy-v1's later steps (a
 * $redirect= one blocks meanwhile). A rule with an option not known is
 * left out (it may mean more than it blocks, as uBlock Origin does), as
 * are element hiding (##, #@#, #?#, #$#: counted for pv4).
 *
 * A rule without types is for all but document and popup -- a host's
 * own (||host^ and nothing more) for the document too: the page itself
 * is blocked. Matching is by the address and the page it's fetched for:
 * a rule blocks when its pattern, its types and its parties all hold and
 * no exception does (an important one: whatever the exceptions). */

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
  CTUI_WM_FILTER_MEDIA = 1 << 7,
  CTUI_WM_FILTER_FONT = 1 << 8,
  CTUI_WM_FILTER_WEBSOCKET = 1 << 9,
  CTUI_WM_FILTER_OBJECT = 1 << 10,
  CTUI_WM_FILTER_DOCUMENT = 1 << 11, /* the page itself */
  CTUI_WM_FILTER_POPUP = 1 << 12,    /* a window a page opens */
  CTUI_WM_FILTER_ALL = (1 << 13) - 1,
};

/* the counts of what a list held */
typedef struct {
  int rules;    /* taken: blocking ones and exceptions */
  int cosmetic; /* element hiding taken (##, #@#) */
  int skipped;  /* an option not known, a regex POSIX can't say, a
                   broken line */
} CTUI_WM_FILTER_COUNTS;

/* the built-in default list (analytics and beacons a site runs as its
 * own: the "third party off" rule lets them through) */
extern const char CTUI_WM_FILTER_DEFAULT[];

CTUI_WM_FILTER *ctui_wm_filter_new(void);
/* f's last holder gone: freed (one each new() and ref()). Read-only once
 * built, so any thread may match with it while it's held */
void ctui_wm_filter_free(CTUI_WM_FILTER *filter);
/* `filter` held once more (a request judged by it on a worker, while the app
 * may read its lists anew): `filter` (NULL: NULL) */
CTUI_WM_FILTER *ctui_wm_filter_ref(const CTUI_WM_FILTER *filter);
/* a list's text (`len` bytes) added, its rules named after source in why()
 * ("default", a path): the counts of what it held into *counts (NULL: not
 * wanted). 0, or -1 without memory (the rules before it kept) */
int ctui_wm_filter_add(CTUI_WM_FILTER *filter, const char *text, size_t len,
                       const char *source, CTUI_WM_FILTER_COUNTS *counts);
/* the rules held */
int ctui_wm_filter_count(const CTUI_WM_FILTER *filter);
/* url (absolute) fetched as type (CTUI_WM_FILTER_*) for page (the
 * document's address; NULL / "": none, first-party) blocked: 1 with the
 * rule that did it into why ("RULE (SOURCE)"; NULL: not wanted), 0 not */
int ctui_wm_filter_match(const CTUI_WM_FILTER *filter, const char *url,
                         const char *page, int type, char *why, size_t cap);
/* a type's word in rules ("script", "xhr", ...) and back: its
 * CTUI_WM_FILTER_* (0 not one) */
int ctui_wm_filter_type(const char *word);

/* ctui-web's filters (its own file in the state folder, beside
 * script-sites: the user's rules, "! default: off" in it turning the
 * built-in list off), read for the app with the built-in list and the
 * subscribed lists kept in the same folder (below): path NULL keeps only
 * the built-in list. Again: read anew. 0, or -1 without memory */
#define CTUI_WM_FILTER_LISTS_MAX 64 /* the subscribed lists' counts kept */
typedef struct {
  CTUI_WM_FILTER *f;
  int def; /* the built-in list on */
  CTUI_WM_FILTER_COUNTS cdef, cuser;
  CTUI_WM_FILTER_COUNTS clists[CTUI_WM_FILTER_LISTS_MAX];
  int nlists;
} CTUI_WM_FILTER_APP;
/* into a (zeroed to start; the app's, its pages point to it) */
int ctui_wm_filter_open(CTUI_WM_FILTER_APP *app, const char *path);
void ctui_wm_filter_close(CTUI_WM_FILTER_APP *app);
/* a's filters (a NULL or none opened: NULL, nothing is blocked) */
const CTUI_WM_FILTER *ctui_wm_filter_app(const CTUI_WM_FILTER_APP *app);
/* the built-in list on (1) or off by the user's file */
int ctui_wm_filter_app_default(const CTUI_WM_FILTER_APP *app);
/* the counts: the built-in list's, the user's file's */
void ctui_wm_filter_app_counts(const CTUI_WM_FILTER_APP *app,
                               CTUI_WM_FILTER_COUNTS *def,
                               CTUI_WM_FILTER_COUNTS *user);
/* the counts of subscribed list i (as ctui_wm_filter_lists_read()
 * orders them; none kept yet: zeros): 0, or -1 past the last */
int ctui_wm_filter_app_list(const CTUI_WM_FILTER_APP *app, int i,
                            CTUI_WM_FILTER_COUNTS *counts);
/* page (its address) trusted: an exception for it as a document
 * (@@||site^$document, uBlock Origin's way) -- the lists do nothing on
 * it: nothing blocked, hidden, cleaned or stood in for */
int ctui_wm_filter_trusted(const CTUI_WM_FILTER *filter, const char *page);
/* site ("example.org") trusted (on) or not in the user's file at path:
 * its "@@||site^$document" line added / removed. 0, or -1 */
int ctui_wm_filter_trust(const char *path, const char *site, int on);
/* the sites trusted in the user's file at path (its "@@||site^$document"
 * lines), i from 0: 1 with it in out, 0 past the last (or no file) */
int ctui_wm_filter_trust_list(const char *path, int i, char *out, size_t cap);
/* the built-in list turned on / off in the user's file (written, made
 * with a comment saying how if it wasn't there): 0, or -1 */
int ctui_wm_filter_set_default(const char *path, int on);

/* url (absolute, fetched as type for page) without the query parameters
 * the $removeparam rules take off it (=name, =/regex/ on "name=value",
 * none: all; an exception, @@...$removeparam[=name], keeps them) into out:
 * how many went (their names into said, comma-separated; NULL: not
 * wanted), 0 none (out untouched) */
int ctui_wm_filter_clean(const CTUI_WM_FILTER *filter, const char *url,
                         const char *page, int type, char *out, size_t cap,
                         char *said, size_t saidcap);
/* url (fetched as type for page) blocked, and a rule saying what stands
 * in for it -- the blocking one's $redirect=, else a $redirect-rule= that
 * holds --: the stand-in's name ("noop.js", "1x1.gif:5"; its rule into
 * why), NULL none (not blocked, or blocked with no stand-in) */
const char *ctui_wm_filter_redirect(const CTUI_WM_FILTER *filter,
                                    const char *url, const char *page, int type,
                                    char *why, size_t cap);
/* the stand-in named (uBlock Origin's names and their aliases; a
 * ":priority" after it ignored) as body (len bytes) and its Content-Type:
 * 0, or -1 not one ctui-web has */
int ctui_wm_filter_resource(const char *name, const char **body, size_t *len,
                            const char **type);

/* --- element hiding (filter_hide.c; privacy-v1 pv4) ---
 *
 * uBlock Origin's cosmetic rules: `example.com,~www.example.com##SEL`
 * (a site's own; entities too: google.*), `##SEL` (on every page; one
 * whose selector starts with a .class or an #id only where the page has
 * it), `#@#SEL` exceptions (generic, or a site's), and `@@||site^$
 * generichide / specifichide / elemhide` turning them off on a page. The
 * rest of the # kinds (#?# procedural, #$#, ##+js scriptlets, ##^ HTML
 * filtering) and selectors with uBlock Origin's own pseudo-classes
 * (:has-text, :upward, ...) are left out (counted: skipped). */

/* the sheet hiding what the rules name on page (its address) for a tree
 * holding the classes and ids names (".cls", "#id"; `total` of them): a rule
 * "SEL{display:none!important}" each, appended to css. How many */
int ctui_wm_filter_hide(const CTUI_WM_FILTER *filter, const char *page,
                        const char *const *names, int total, CTUI_BUF *css);

/* --- subscribed lists (filter_lists.c; privacy-v1 pv3) ---
 *
 * In ctui-web's state folder (dir): `lists`, the subscribed lists'
 * addresses one a line (! comments) -- without it, uBlock Origin's
 * defaults below --, and `lists.d/`, each one's kept copy (its
 * !#include files, beside it on its site, put in where they're named).
 * A copy is due once it's older than its "! Expires:" (4 days if it
 * doesn't say; 1 hour .. 14 days). ctui_wm_filter_open() reads the kept
 * copies between the built-in list and the user's file. */

/* uBlock Origin's: uBlock filters, uBlock Privacy, EasyList,
 * EasyPrivacy, Peter Lowe's (NULL-ended) */
extern const char *const CTUI_WM_FILTER_LISTS_DEFAULT[];

typedef struct {
  char *url;
  char title[96];    /* its kept copy's "! Title:", else its file's name */
  long long fetched; /* its kept copy's time (0: none yet) */
  long long expires; /* in seconds */
  long long bytes;   /* the kept copy's */
} CTUI_WM_FILTER_LIST;

/* the subscribed lists into *out (malloc'd): their count, -1 without
 * memory */
int ctui_wm_filter_lists_read(const char *dir, CTUI_WM_FILTER_LIST **out);
void ctui_wm_filter_lists_free(CTUI_WM_FILTER_LIST *list, int count);
/* url subscribed (on) or not (the lists file written, made from the
 * defaults if there was none): 0, 1 nothing to do, -1 not written */
int ctui_wm_filter_lists_set(const char *dir, const char *url, int on);
/* `list` to be fetched again by now (unix seconds) */
int ctui_wm_filter_list_due(const CTUI_WM_FILTER_LIST *list, long long now);
/* where the list at url is kept */
void ctui_wm_filter_list_path(const char *dir, const char *url, char *out,
                              size_t cap);
/* a list's "! Expires:" in seconds (the default, the bounds) */
long long ctui_wm_filter_list_expires(const char *text, size_t len);

/* the lists due (all: force) fetched on fx, each with its includes, kept
 * as they come; their results are handed in through take(). NULL:
 * nothing due (or no memory) */
typedef struct CTUI_WM_FILTER_UPDATE CTUI_WM_FILTER_UPDATE;
CTUI_WM_FILTER_UPDATE *ctui_wm_filter_update_start(CTUI_WM_FETCH *fetch,
                                                   const char *dir, int force,
                                                   long long now);
/* `fetched` one of u's: 1, taken (and freed); 0 not u's */
int ctui_wm_filter_update_take(CTUI_WM_FILTER_UPDATE *update,
                               CTUI_WM_FETCHED *fetched);
/* 1 once every list came or failed (*kept, *failed: how many) */
int ctui_wm_filter_update_done(const CTUI_WM_FILTER_UPDATE *update, int *kept,
                               int *failed);
/* what came of list i ("EasyList: kept (2068 KB)", "URL: HTTP 404"; ""
 * while it comes), NULL past the last */
const char *ctui_wm_filter_update_said(const CTUI_WM_FILTER_UPDATE *update,
                                       int i);
/* its fetches still running cancelled */
void ctui_wm_filter_update_free(CTUI_WM_FILTER_UPDATE *update);

#endif
