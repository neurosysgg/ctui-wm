#ifndef CTUI_WM_WEBVIEW_SCRIPTS_H
#define CTUI_WM_WEBVIEW_SCRIPTS_H

#include "base/plugin.h"
#include "web/page.h"

/* A shown page's scripts (web v2 set 4): an engine (plugin.h's script
 * slot, plugins/qjs) given the page's tree through the host's table --
 * what they change goes to the tree the page keeps and shows at the next
 * draw (a restyle); their listeners are the tree's (dom.h's events), so
 * what the user does reaches them, and they can cancel it; their timers
 * are kept here, fired by ctui_wm_scripts_tick(); their alert / confirm
 * / prompt are the app's (ui); their localStorage lives for the session,
 * by origin; what they log goes to the page's console (F12).
 *
 * The page parsed again (a new tree: p->trees) leaves them holding
 * nodes of a tree that's gone: every call answers "gone" from then on,
 * and ctui_wm_scripts_stale() says so -- the owner closes them (and runs
 * the page's scripts again on the new tree if it wants). */

/* the user, answering before the call returns (a modal box) */
/* localStorage: the origins' items for the session (the app's, one for
 * all its pages; zeroed to start, ctui_wm_scripts_storage_clear() at
 * its end) */
typedef struct {
  struct CTUI_WM_SCRIPT_ITEM *items;
  int n, cap;
} CTUI_WM_SCRIPT_STORAGE;

typedef struct {
  void (*alert)(void *ctx, const char *msg);
  int (*confirm)(void *ctx, const char *msg);
  /* the text typed (malloc'd), NULL: cancelled */
  char *(*prompt)(void *ctx, const char *msg, const char *default_text);
  /* a page a script opens (a location set; window.open without open),
   * its address made absolute against the scripts' page; NULL: none is */
  void (*go)(void *ctx, const char *url);
  /* text a script copies (navigator.clipboard, execCommand("copy")),
   * only ever while the user's own event is heard; NULL: none is */
  void (*copy)(void *ctx, const char *text);
  /* a form a script sent by POST, waiting in `page` (ctui_wm_page_post_set()):
   * the app's to send, asked about as the user's own; NULL: none is */
  void (*post)(void *ctx, CTUI_WM_PAGE *page);
  /* a page a script opens in a window of its own (window.open, while
   * the user's own event is heard: else refused, a pop-up), its address
   * made absolute; NULL: go's */
  void (*open)(void *ctx, const char *url);
  void *ctx;
  /* where localStorage is kept; NULL: nowhere (each read finds nothing) */
  CTUI_WM_SCRIPT_STORAGE *storage;
} CTUI_WM_SCRIPT_UI;

typedef struct CTUI_WM_SCRIPTS CTUI_WM_SCRIPTS;

/* p's shown document's scripts, on ops' engine (origin: where its
 * localStorage is kept, "scheme://host[:port]"); budget_ms each run at
 * most (0: 1 s). NULL: no tree (not HTML), no memory */
CTUI_WM_SCRIPTS *ctui_wm_scripts_open(CTUI_WM_PAGE *page,
                                      const CTUI_WM_SCRIPT_OPS *ops,
                                      const CTUI_WM_SCRIPT_UI *ui,
                                      const char *origin, int budget_ms);
/* src (`len` bytes) run as a classic script (name: for its errors): 0, or -1
 * (logged to the page's console) */
int ctui_wm_scripts_run(CTUI_WM_SCRIPTS *scripts, const char *src, size_t len,
                        const char *name);
/* what a document's linked script (<script src>) is to its scripts */
enum {
  CTUI_WM_SCRIPTS_SKIP,   /* left out quietly */
  CTUI_WM_SCRIPTS_REFUSE, /* left out, logged */
  CTUI_WM_SCRIPTS_FETCH,  /* fetched (ctui_wm_page_script()) and run */
};
/* the document's own scripts run, in order -- its inline <script>s (a
 * classic script's type) and its linked ones as linked() says of each
 * (page: the document's address, src: the script's, absolute; NULL: all
 * refused), the linked ones' fetches all started at once -- then its
 * on...= attributes bound and DOMContentLoaded / load told. The order
 * is a browser's once the document's parsed: the plain ones as they
 * stand, then the `defer` ones, then the `async` ones (a linked one's
 * attributes; an inline one's are ignored). One still coming holds the
 * rest back: they go on in ctui_wm_scripts_tick() once it's in (or
 * failed). Linked ones past CTUI_WM_SCRIPTS_LINKED_MAX bytes in all are
 * refused, and one whose integrity= hash differs. A <script src> their
 * code puts into the document (the host's load()) is judged the same way
 * and run when its file is in, in tick(). 1 while they wait so
 * (ctui_wm_scripts_loading()), 0 all run */
int ctui_wm_scripts_run_page(CTUI_WM_SCRIPTS *scripts,
                             int (*linked)(const char *page, const char *src));
int ctui_wm_scripts_loading(const CTUI_WM_SCRIPTS *scripts);
/* ms until a timer is due from `now` (-1: none); and the due ones fired
 * (the page's scripts gone on first, when a linked one they waited for
 * came) */
long ctui_wm_scripts_next_ms(const CTUI_WM_SCRIPTS *scripts, long long now);
/* how many fired */
int ctui_wm_scripts_tick(CTUI_WM_SCRIPTS *scripts, long long now);
/* the viewport changed (the terminal resized; @media told already):
 * the window's resize, the media queries whose answer changed and the
 * ResizeObservers told */
void ctui_wm_scripts_resized(CTUI_WM_SCRIPTS *scripts);
/* 1 once the page's tree they were opened on is gone */
int ctui_wm_scripts_stale(const CTUI_WM_SCRIPTS *scripts);
/* the engine stopped, its listeners and timers gone -- once their code
 * returns, when it's running (a dialog waits inside it): `scripts` is the
 * caller's no more either way */
void ctui_wm_scripts_close(CTUI_WM_SCRIPTS *scripts);
/* every origin's localStorage in st forgotten (the session's end) */
void ctui_wm_scripts_storage_clear(CTUI_WM_SCRIPT_STORAGE *st);

/* the bytes of linked scripts a page runs at most, the ones its scripts
 * put in too (the light documents' are 3-200 KB, MediaWiki's ~1 MB, an
 * app's 5-16 MB): past them the rest aren't run */
#define CTUI_WM_SCRIPTS_LINKED_MAX (2 * 1024 * 1024)
/* body (len bytes) holds to a linked script's integrity= (Subresource
 * Integrity: the strongest of its sha256 / sha384 / sha512 hashes, any
 * of that kind; one naming none of them holds): 1, else 0 (not run) */
int ctui_wm_scripts_integrity(const char *meta, const char *body, size_t len);
/* what run_page() did so far: scripts run, linked ones refused (another
 * site's, past the cap) */
void ctui_wm_scripts_counts(const CTUI_WM_SCRIPTS *scripts, int *ran,
                            int *refused);
/* the entries the page pushed (history.pushState) that Back goes
 * through before it leaves the page */
int ctui_wm_scripts_history(const CTUI_WM_SCRIPTS *scripts);
/* Back inside the page: its last pushed entry's address shown again and
 * popstate told. 1 if there was one, 0 (none: the page itself goes) */
int ctui_wm_scripts_back(CTUI_WM_SCRIPTS *scripts);

/* Which ordinary pages run their scripts (notes/js-subset.md j1a, the
 * user's calls of session 149): asked once per site (cookies.h's notion
 * of one), the answer remembered -- for good (written to a decisions
 * file) or until the app quits. Lines of the file: "allow SITE", "never
 * SITE", and "off" (no page's asked about, none run); # comments, the
 * user may edit it. Without it opened, only Wikidot's blocks run (the
 * other apps showing pages). */
enum {
  CTUI_WM_SCRIPT_SITE_ASK = 0, /* not decided: asked */
  CTUI_WM_SCRIPT_SITE_ALLOW,   /* run, written */
  CTUI_WM_SCRIPT_SITE_NEVER,   /* not run, not asked, written */
  CTUI_WM_SCRIPT_SITE_SESSION, /* run until the app quits */
};
typedef struct {
  int on, off;
  char *path; /* NULL: none written */
  struct CTUI_WM_SCRIPT_DECISION *d;
  int n, cap;
} CTUI_WM_SCRIPT_SITES;
/* st's decisions read from path (missing: none yet; NULL: none kept, a
 * session's only): 0, or -1 (no memory). Opened again: the old ones
 * forgotten. st starts zeroed */
int ctui_wm_scripts_sites_open(CTUI_WM_SCRIPT_SITES *st, const char *path);
void ctui_wm_scripts_sites_close(CTUI_WM_SCRIPT_SITES *st);
/* 1 while opened (NULL: no decisions, 0) */
int ctui_wm_scripts_sites_on(const CTUI_WM_SCRIPT_SITES *st);
/* site's decision (CTUI_WM_SCRIPT_SITE_*; NEVER when "off") */
int ctui_wm_scripts_sites_policy(CTUI_WM_SCRIPT_SITES *st, const char *site);
/* site decided (ASK forgets it): ALLOW / NEVER / ASK written to the
 * file, SESSION kept in memory. 0, or -1 (no memory, not written) */
int ctui_wm_scripts_sites_decide(CTUI_WM_SCRIPT_SITES *st, const char *site,
                                 int policy);
/* "off" (1) or not, written */
int ctui_wm_scripts_sites_off(const CTUI_WM_SCRIPT_SITES *st);
int ctui_wm_scripts_sites_set_off(CTUI_WM_SCRIPT_SITES *st, int off);
/* the decisions written ("allow SITE" / "never SITE" lines, the
 * session's "this-time SITE" too), i from 0: 1 with it in out, 0 past
 * the last */
int ctui_wm_scripts_sites_list(const CTUI_WM_SCRIPT_SITES *st, int i, char *out,
                               size_t cap);
/* what an ordinary page's linked script is (CTUI_WM_SCRIPTS_*): its own
 * site's (http(s), the page's site: its other hosts too) and a known
 * library's from a CDN fetched, the rest refused (third party off: the
 * tracker list, session 149) */
int ctui_wm_scripts_site_linked(const char *page, const char *src);
/* url is a well-known library at a big CDN (js-subset j3a, the user's
 * call: jQuery and its family, Bootstrap, Popper, Underscore, Lodash at
 * code.jquery.com, cdnjs, Google's, jsDelivr, unpkg; https only): let
 * through though another site's -- fetched as any linked script is,
 * without the page's cookies or a Referer */
int ctui_wm_scripts_known_library(const char *url);

/* A page's scripts as its owner keeps them (a frame's, the top page's):
 * which pages may run scripts is decided here -- an author's [[html]]
 * block on Wikidot (its document on the wiki's wdfiles.com host:
 * ctui_wm_scripts_wikidot_block()) with scripts in it, asked each time
 * it's shown; an ordinary page by its site's decision (above), asked
 * once, a frame only when it's the top page's site's (another site's
 * runs nothing). A page shown as "an app" isn't asked about. Zeroed:
 * nothing judged yet. */
enum {
  CTUI_WM_SCRIPTS_UNJUDGED = 0,
  CTUI_WM_SCRIPTS_NONE,     /* not a page that runs its scripts */
  CTUI_WM_SCRIPTS_WAITING,  /* the user's word wanted */
  CTUI_WM_SCRIPTS_RUN,      /* let run */
  CTUI_WM_SCRIPTS_DECLINED, /* not this time */
  CTUI_WM_SCRIPTS_ALLOWED,  /* its site's decided: the owner starts them */
  CTUI_WM_SCRIPTS_PAUSED,   /* stopped for reader mode (slot_reader()) */
};

typedef struct {
  int are;          /* CTUI_WM_SCRIPTS_* */
  const char *body; /* the document judged (the page's cur.body) */
  CTUI_WM_SCRIPTS *s;
  const CTUI_WM_SCRIPT_OPS *ops;
  CTUI_WM_SCRIPT_UI ui;
  char site[128]; /* judged by its site's decision: the site, "" a block */
  int told;       /* its counts said once they'd all run */
  /* the page shown is the source's (a wiki's article from its API): its
   * own page is what runs, fetched again once let (page.h's real) */
  int real;
} CTUI_WM_SCRIPTS_SLOT;

/* url is an author's [[html]] block on Wikidot:
 * https://SITE.wdfiles.com/local--html/PAGE/HASH/HOST/ (the wiki's
 * /PAGE/html/HASH redirects there) */
int ctui_wm_scripts_wikidot_block(const char *url);
/* what a block's linked script is (CTUI_WM_SCRIPTS_*; the user's call,
 * session 147): Wikidot's own html-block-iframe.js skipped -- it tells
 * the page round the frame the frame's height, which we lay out
 * ourselves -- the block's own wiki's (SITE.wdfiles.com,
 * SITE.wikidot.com: its files) fetched, the rest (a CDN's jQuery)
 * refused. page: the block's address, src: the script's, absolute */
int ctui_wm_scripts_wikidot_linked(const char *page, const char *src);
/* `page` judged (again once it shows another document, which drops the old
 * one's scripts); top: the address of the `page` is a frame of (NULL: `page`
 * is the top page); by sites' decisions (NULL: only Wikidot's blocks).
 * 1 if it waits for the user's word */
int ctui_wm_scripts_slot_judge(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *page,
                               const char *top, CTUI_WM_SCRIPT_SITES *sites);
/* the site a waiting one asks about (NULL: none, or a block's question) */
const char *ctui_wm_scripts_slot_asks(const CTUI_WM_SCRIPTS_SLOT *slot);
/* 1 if its site's decision lets it run: the owner decides yes */
int ctui_wm_scripts_slot_allowed(const CTUI_WM_SCRIPTS_SLOT *slot);
/* the word on a waiting (or allowed) one: yes -- page parsed again as
 * scripted (shown whole), its scripts opened on ops' engine and run
 * (their dialogs ui's) -- or not this time. A real one (slot.real) never
 * runs: its owner fetches the page again (page.h's real), its own. */
void ctui_wm_scripts_slot_decide(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *page,
                                 int yes, const CTUI_WM_SCRIPT_OPS *ops,
                                 const CTUI_WM_SCRIPT_UI *ui);
/* reader mode toggled on `page` (the user's call, session 149: a page whose
 * scripts run is shown whole): running, they stop and `page` shows in reader
 * mode; stopped so, reader mode goes off and they're let run again (the
 * owner decides yes). 1 if it was either, 0: nothing of the slot's (the
 * caller toggles as ever) */
int ctui_wm_scripts_slot_reader(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *page);
/* their timers fired (how many into *fired), the page's scripts gone on
 * when a linked one they waited for came, started over on a new tree
 * when `page` was parsed again. A script's dialog runs the app's loop inside
 * this (and decide()): slot and `page` may be gone by the time it returns --
 * their owner checks */
void ctui_wm_scripts_slot_tick(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *page,
                               long long now_ms, int *fired);
/* 1 while its scripts run (let run, not closed) */
int ctui_wm_scripts_slot_running(const CTUI_WM_SCRIPTS_SLOT *slot);
/* Back inside the page first (history.pushState's entries, popstate
 * told): 1 if there's one to go to / it went there, 0 the page goes.
 * back() runs their code: a dialog inside runs the app's loop */
int ctui_wm_scripts_slot_can_back(const CTUI_WM_SCRIPTS_SLOT *slot);
int ctui_wm_scripts_slot_back(CTUI_WM_SCRIPTS_SLOT *slot);
/* once, when its page's scripts have all run: 1 with how many ran and
 * were refused (counts()), else 0 */
int ctui_wm_scripts_slot_done(CTUI_WM_SCRIPTS_SLOT *slot, int *ran,
                              int *refused);
/* its scripts told the viewport changed (scripts_resized()) */
void ctui_wm_scripts_slot_resized(CTUI_WM_SCRIPTS_SLOT *slot);
/* ms until its next timer is due (-1: none) */
long ctui_wm_scripts_slot_next_ms(const CTUI_WM_SCRIPTS_SLOT *slot,
                                  long long now_ms);
/* its scripts closed, the slot zeroed */
void ctui_wm_scripts_slot_drop(CTUI_WM_SCRIPTS_SLOT *slot);

#endif
