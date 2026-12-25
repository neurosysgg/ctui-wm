#ifndef CTUI_WM_WEB_PAGE_H
#define CTUI_WM_WEB_PAGE_H

#include "markup/view.h"
#include "web/fetch.h"
#include "web/filter.h"
#include "web/userstyles.h"
#include "web/visited.h"

#include <stddef.h>

/* The page view (PLAN.md "Integrations", i5): what ctui-feeds' linked
 * pages and ctui-web show. A URL is fetched through the app's fetcher (the
 * cache in front), turned into UTF-8 (the Content-Type's charset, else
 * the page's own), parsed by its type -- HTML in reader mode
 * (markup_page(); `r` shows all of it, from the copy kept), markdown,
 * plain text -- and shown in a markup view. Links are followed inside it:
 * relative ones against the page's <base> or its URL after redirects,
 * "#name" scrolled to, the history kept both ways with each page's place
 * (first line, selected link) and, for the last few, its bytes, so going
 * back needs no net. What isn't a page (another scheme, a PDF, an image)
 * is handed to the app (ctui_wm_page_key(): OUTSIDE, p->outside).
 *
 * The page's linked style sheets (<link rel=stylesheet>) are fetched
 * through the same fetcher once it's shown and kept a while by URL (a
 * site's pages share theirs): the page is parsed again, its place kept,
 * when the last one it waits for comes.
 *
 * The app owns the fetcher and reads its results: each goes to
 * ctui_wm_page_take() first, which takes the page's own. */

/* URLs the app makes pages of its own (i6b: a site's search as its
 * results, a wiki's article through its API). resolve: 1 if url (no
 * fragment) is one, what to fetch instead into out; 0 = fetched as it is.
 * convert: the fetched body (of url's resolve) made a page -- 0 with HTML
 * in out, 1 to show the body as it came, -1 with why in err. real: 1 if
 * url's own document (resolve's way round it) has scripts, as a wiki's
 * article has: asked about though its page of ours has none (NULL =
 * never). */
typedef struct {
  int (*resolve)(void *ctx, const char *url, char *out, size_t cap);
  int (*convert)(void *ctx, const char *url, const char *body, size_t len,
                 const char *type, CTUI_BUF *out, char *err, size_t err_cap);
  void *ctx;
  int (*real)(void *ctx, const char *url);
} CTUI_WM_PAGE_SOURCE;

typedef struct {
  char *url;  /* its fragment kept */
  char *body; /* its bytes as they came (NULL once dropped: fetched again) */
  size_t len;
  char type[128];
  int top, sel;    /* its place when left */
  char title[160]; /* its title when left ("" for the one shown) */
} CTUI_WM_PAGE_STOP;

/* a linked style sheet, kept by its URL */
typedef struct {
  char *url;  /* absolute, without a fragment */
  char *body; /* NULL: still coming (job), or it failed */
  size_t len;
  unsigned job;  /* its fetch running, 0 = none */
  unsigned used; /* the last show() that asked for it */
} CTUI_WM_PAGE_SHEET;

/* a page's picture, kept by its URL (n5) */
typedef struct {
  char *url; /* absolute, without a fragment (a data: URI as it is) */
  /* decoded, scaled down to fit CTUI_WM_PAGE_PIC_MAX px; NULL while it
   * comes (job) or when it failed */
  unsigned char *rgba;
  int w, h;
  /* an animated GIF / WebP: the frames after rgba (w x h each, NULL
   * none), how long rgba itself shows */
  CTUI_WM_IMAGE_FRAME *more;
  int nmore, gap0;
  int nw, nh; /* its own size */
  unsigned job;
  int failed;
  /* the filter lists blocked it (1; judged again for each page asking)
   * or a redirect of it (2: kept so): rgba its stand-in
   * (ctui_wm_page_standin()) */
  int blocked;
  unsigned used; /* the last show() that asked for it */
} CTUI_WM_PAGE_PIC;

/* the largest side a picture is kept at */
#define CTUI_WM_PAGE_PIC_MAX 1600

/* a request a page's scripts made, and its result once it came */
typedef struct {
  unsigned job;
  int came;
  CTUI_WM_FETCHED r;
} CTUI_WM_PAGE_ASKED;

/* the dev console's: a request the document being shown made (Network) */
typedef struct {
  char *url;
  unsigned job;  /* while it runs */
  char kind;     /* 'd' the document, 's' a sheet, 'p' a picture,
                  * 'j' a script's linked script, 'x' a script's request */
  int status;    /* HTTP's; 0 failed or still coming */
  int from;      /* CTUI_WM_FETCH_* */
  char type[48]; /* Content-Type, cut */
  size_t len;
  long long t0, ms; /* when it started (monotonic ms), how long it took */
  int done;
  char *rule; /* not fetched: the filter rule that blocked it (filter.h:
                 "RULE (LIST)"), NULL fetched */
} CTUI_WM_PAGE_REQ;

/* ... and something it says (Console) */
enum {
  CTUI_WM_PAGE_INFO = 0,
  CTUI_WM_PAGE_WARN,
  CTUI_WM_PAGE_ERROR,
};

typedef struct {
  int level; /* CTUI_WM_PAGE_INFO.. */
  char text[240];
} CTUI_WM_PAGE_MSG;

/* each at most a document (the oldest go) */
#define CTUI_WM_PAGE_LOG_MAX 400

typedef struct {
  CTUI_WM_MARKUP_VIEW view; /* its style/roles are the app's to set */
  CTUI_WM_FETCH *fx;
  const CTUI_WM_PAGE_SOURCE *src; /* the app's to set, NULL = none */
  int reader;                     /* reader mode (on after init) */
  /* the app draws the page's iframes in their boxes (the markup's
   * CMARKUP_IFRAME_BOX); 0: their link lines */
  int iframes;
  int source; /* the page's source as it came, as plain text (View's) */
  /* shown: its URL (after redirects, its fragment kept; NULL = none yet),
   * bytes, title (the page's <title>, else the URL) */
  CTUI_WM_PAGE_STOP cur;
  char title[256];
  char base[4096]; /* what its links resolve against */
  char target[64]; /* <base target>: its links' frame unless they say */
  /* a link followed with a target (its target=, else the page's <base
   * target>) other than _self, its URL made absolute: the app's to open
   * where that names (ctui-web's frames; aim_ctx tells the pages apart)
   * -- 1 if it did, 0 = opened here as any link; NULL = always here */
  int (*aim)(void *ctx, const char *url, const char *target);
  void *aim_ctx;
  /* the fetch running (0 none), for want (the URL asked for) */
  unsigned job;
  char *want;
  int want_push; /* the shown page goes onto the back stack when it comes */
  int want_src;  /* src resolved it: its body is converted when it comes */
  int refreshes; /* meta refreshes followed in a row */
  char err[256]; /* the last fetch's failure, "" if none */
  char outside[4096]; /* KEY_OUTSIDE's URL */
  CTUI_WM_PAGE_STOP *back, *fwd;
  int nback, nfwd, capback, capfwd;
  /* the linked sheets kept; shows counts show()s (CTUI_WM_PAGE_SHEET.used) */
  CTUI_WM_PAGE_SHEET *sheets;
  int nsheets, capsheets;
  unsigned shows;
  int sheets_came; /* one the shown page asked for came since it was shown */
  /* the linked scripts its scripts asked for (web v2 set 4: scripts.h),
   * kept by URL as the sheets are */
  CTUI_WM_PAGE_SHEET *js;
  int njs, capjs;
  /* the requests its scripts made (ctui_wm_page_request()) */
  CTUI_WM_PAGE_ASKED *asked;
  int nasked, capasked;
  /* the place show() was asked for and where it put the view: a re-show
   * for the sheets asks the same while the view hasn't moved */
  int shown_top, shown_sel, placed_top, placed_sel;
  /* the pages followed (the app's to set, NULL = none kept): each page
   * shown is added -- the URL asked for and where it led -- and the view
   * draws links to them as visited */
  CTUI_WM_VISITED *visited;
  /* the pictures (the app's to set, NULL = none fetched: their alt text
   * stays): those the shown page has are fetched as it's shown, decoded
   * through it and kept a while by URL, the page laid out again (its
   * place kept) as each comes */
  const CTUI_WM_IMAGE_OPS *img;
  /* the SVG decoder, asked for the first time a picture is an SVG (the
   * app's: it loads it then; NULL, or returning NULL = SVGs fail) */
  const CTUI_WM_IMAGE_OPS *(*svg)(void *ctx);
  /* the decoder for what img's kind() doesn't know (TIFF, PSD, JPEG XL,
   * camera RAW: plugins/pix), asked the first time one comes (the app's:
   * it loads it then; NULL, or returning NULL = those fail) */
  const CTUI_WM_IMAGE_OPS *(*more)(void *ctx);
  /* the app's ad and tracker lists (filter.h; NULL, or none opened:
   * nothing blocked) */
  const CTUI_WM_FILTER_APP *filters;
  /* the user's own style sheets (userstyles.h; NULL: none) */
  CTUI_WM_USERSTYLES *styles;
  void *decoders_ctx; /* given to svg() and more() */
  CTUI_WM_PAGE_PIC *pics;
  int npics, cappics;
  /* the document's requests and messages (a new one asked for starts
   * them again) */
  CTUI_WM_PAGE_REQ *reqs;
  int nreqs, capreqs;
  CTUI_WM_PAGE_MSG *msgs;
  int nmsgs, capmsgs;
  /* the shown document's form controls and <details> as worked
   * (markup.h's state): kept while it's the one shown the same way (its
   * body, reader mode), from scratch for another */
  CMARKUP_STATE form;
  const char *form_body;
  int form_reader;
  int field; /* the text field the app asks the text of (FIELD), -1 none */
  /* the element the focus is on (the selected link's: page_events.c), a
   * ref into the shown document's tree; node -1 none */
  CMARKUP_DOM_REF focus;
  /* a script moved the focus (focus(), while a field is typed into):
   * the next settle selects its element's control, wherever the tree's
   * change put it */
  int focus_set;
  /* its scripts run (the app let them, web v2 set 4): the document is
   * shown whole, never as "an app" (markup.h's state); back to 0 when
   * another document is shown */
  int scripted;
  /* trees made: one more each time the document is parsed (not on a
   * restyle, which keeps its tree) -- what holds nodes of the shown tree
   * (a page's scripts) knows it went */
  unsigned trees;
  int app; /* the document is an app (markup.h's CMARKUP_PAGE) */
  /* the computed styles a script asked for (page_computed()), for the
   * tree (trees) as it was (version) */
  CMARKUP_CSS_STYLES *computed;
  unsigned computed_tree;
  uint32_t computed_version;
  /* the input being handled (page_key(), page_mouse(), page_keydown()):
   * the keys held, where a click was (the page's cells; -1 none) and its
   * button -- what the events it makes say */
  struct {
    unsigned mods;
    int x, y, button;
  } in;
  /* how long the document's last parse or restyle took (ms): one slower
   * than CTUI_WM_PAGE_LIVE_MS isn't restyled for the pointer or the focus
   * moving (its events are still told) */
  long long styled_ms;
  int restyle; /* the state changed: parsed again when next drawn
                * (ctui_wm_page_settle()), where it is (1) or at the
                * fragment (2: a new :target) */
  /* the app's own pages (about:home, ...): url's page as HTML into html
   * (0; shown whole, reader mode or not), another URL to go to instead
   * into to (1: a search sent from the home page), -1 not one of its
   * own. Opened, followed, gone back to and reloaded like any page, but
   * at once, without the fetcher. NULL: only http(s). */
  int (*local)(void *ctx, const char *url, CTUI_BUF *html, char *to,
               size_t cap);
  void *local_ctx;
  /* the site its requests are made for, for cookies (fetch_as()): "" the
   * page's own (each hop's), the shown page's site for its sheets and
   * pictures; a frame's page is given its top page's by the app */
  char party[256];
  /* a frame's page: its top page's address (malloc'd, set by the app with
   * party), what the lists judge its own address and redirects by, as
   * they judged the frame; NULL: a top page */
  char *top;
  /* a form sent by POST, waiting for the app's word (PAGE_POST): where to,
   * what (post_len bytes), its Content-Type */
  char *post_url, *post_body;
  size_t post_len;
  char post_type[96];
  /* the app's word on a sheet, picture or frame the shown document asks
   * for (on top of ctui_wm_page_may_fetch()'s rule): 1 fetched, 0 not --
   * those counted in blocked, the shown document's (ctui-mail's remote
   * content, asked for per sender). NULL: all are */
  int (*may)(void *ctx, const char *url);
  void *may_ctx;
  int blocked;
  int counting; /* show()'s: blocked counts while it parses */
  /* the filter lists' (filter.h): what they kept the shown document from
   * fetching (each address once; in the Network log with its rule);
   * shows_blocked: the document shown is the blocked page (a filter kept
   * the page itself from loading), pass: the address its "Go there
   * anyway" lets through once */
  int filtered, shows_blocked;
  char *pass;
  /* the app's: the site of url trusted by the user (the blocked page's
   * "Trust this site"; the filters read again): 0, or -1. NULL: the
   * page offers none */
  int (*trust)(void *ctx, const char *url);
  void *trust_ctx;
  /* the element hiding sheet the shown document was styled with (its
   * rules: hidden) */
  CTUI_BUF hide_css;
  int hidden;
  /* the app's own bytes for a picture's URL (ctui-mail's cid: parts): 0
   * with them in *body, *len (the app's, read at once), -1 not one of
   * its own. NULL: none */
  int (*bytes)(void *ctx, const char *url, const char **body, size_t *len);
  void *bytes_ctx;
} CTUI_WM_PAGE;

/* a message for the dev console's Console (and ctui.log) */
void ctui_wm_page_msg(CTUI_WM_PAGE *page, int level, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
/* why the shown document's element node looks as it does
 * (cmarkup_css_explain() over the sheets it has: none fetched for it),
 * appended to out: 0, -1 (not an element, not an HTML page) */
int ctui_wm_page_explain(CTUI_WM_PAGE *page, int node, CTUI_BUF *out);
/* the shown document's element node's computed style as a page's
 * scripts see it (getComputedStyle()): what the terminal honours, as
 * CSS ("display: none; visibility: visible; color: rgb(0, 0, 0); ..."),
 * appended to out -- the cascade run over the sheets it has once per
 * change of the tree. 0, -1 (not an element, not an HTML page) */
int ctui_wm_page_computed(CTUI_WM_PAGE *page, int node, CTUI_BUF *out);

/* `page` empty (nothing shown), fetching through `fetch` */
void ctui_wm_page_init(CTUI_WM_PAGE *page, CTUI_WM_FETCH *fetch);
void ctui_wm_page_free(CTUI_WM_PAGE *page);

/* url (absolute, any fragment) opened: fetched (a same-page "#name"
 * only scrolled), the page shown now going onto the back stack once it
 * comes. 0, or -1 (not http(s): nothing done; out of memory) */
int ctui_wm_page_open(CTUI_WM_PAGE *page, const char *url);
/* the form waiting (PAGE_POST) sent: its reply shown as a followed link's
 * (the page now on the back stack), a redirect after it a GET; 0, or -1
 * (none waits, no memory). Either way it no longer waits. */
int ctui_wm_page_post(CTUI_WM_PAGE *page);
/* a form to send by POST staged (url absolute, http(s)): it waits as the
 * user's own does (PAGE_POST) for ctui_wm_page_post(); 0, or -1 (not
 * http(s), no memory: nothing waits) */
int ctui_wm_page_post_set(CTUI_WM_PAGE *page, const char *url, const char *type,
                          const char *body, size_t len);
/* the form waiting dropped (not sent) */
void ctui_wm_page_post_drop(CTUI_WM_PAGE *page);
/* the shown page fetched again past the cache */
int ctui_wm_page_reload(CTUI_WM_PAGE *page);
/* stops the fetch running */
void ctui_wm_page_stop(CTUI_WM_PAGE *page);
/* the same, and the shown page's sheets and pictures still coming (the
 * Stop button's) */
void ctui_wm_page_stop_all(CTUI_WM_PAGE *page);
/* back / forward one page: 1, or 0 if there's none that way */
int ctui_wm_page_back(CTUI_WM_PAGE *page);
int ctui_wm_page_forward(CTUI_WM_PAGE *page);
/* delta pages back (negative) or forward at once (Go's list): 1, or 0
 * if there aren't that many that way */
int ctui_wm_page_go(CTUI_WM_PAGE *page, int delta);
/* a page's history made again (ctui-web's tabs reopened): url, titled
 * title, put behind (fwd 0: the oldest first) or ahead of the shown page
 * (fwd 1: the farthest first), its place top / sel -- fetched when it's
 * gone to. 0, or -1 (no memory) */
int ctui_wm_page_history_add(CTUI_WM_PAGE *page, int fwd, const char *url,
                             const char *title, int top, int sel);
/* url shown as a page gone back to is: fetched, put back at top / sel
 * (-1: its top) once it comes, nothing put on the back stack. 0, or -1
 * (no memory) */
int ctui_wm_page_resume(CTUI_WM_PAGE *page, const char *url, int top, int sel);
/* html (the app's own page: Help's) shown under url ("about:keys"), the
 * page shown going onto the back stack: 0, or -1 without memory */
int ctui_wm_page_show_html(CTUI_WM_PAGE *page, const char *url,
                           const char *html);
/* body (len bytes of type, a Content-Type: HTML, markdown, plain text)
 * shown under url as if it came from there -- its links, pictures and
 * sheets resolved against it (a feed's item at its link, a README at
 * its raw file's URL) -- the page shown going onto the back stack: 0,
 * or -1 without memory. Reloading it fetches url. */
int ctui_wm_page_show(CTUI_WM_PAGE *page, const char *url, const char *body,
                      size_t len, const char *type);
/* the shown page and its history dropped, the fetch running stopped (a
 * new mail, a new feed item): what the app set and what's kept by URL
 * (sheets, pictures) stay */
void ctui_wm_page_clear(CTUI_WM_PAGE *page);
/* the page's source shown (as plain text) or the page again */
void ctui_wm_page_set_source(CTUI_WM_PAGE *page, int on);
/* reader mode on or off, the shown page parsed again */
void ctui_wm_page_set_reader(CTUI_WM_PAGE *page, int on);

/* a fetch result: 1 if it was the page's (taken: shown, or its error in
 * page->err; `fetched` freed either way), 0 if it's someone else's (`fetched`
 * untouched) */
int ctui_wm_page_take(CTUI_WM_PAGE *page, CTUI_WM_FETCHED *fetched);

/* the fetches the page waits for -- itself, the linked sheets the shown
 * page asked for, its pictures -- running or queued: how many (0 = done), their
 * bodies' bytes so far in *got, their sizes in *total (one whose size isn't
 * known counts what it has, so got == total then says nothing) */
int ctui_wm_page_loading(const CTUI_WM_PAGE *page, long long *got,
                         long long *total);

/* the shown document's picture img (its markup's images) as it is kept:
 * NULL while it comes, when it failed or isn't asked for */
const CTUI_WM_PAGE_PIC *ctui_wm_page_picture(const CTUI_WM_PAGE *page, int img);
/* picture img's stand-in when the filter lists blocked it: a quiet box
 * drawn at `px_w` x `px_h` px (made again when that changes), else NULL */
const CTUI_WM_PAGE_PIC *ctui_wm_page_standin(CTUI_WM_PAGE *page, int img,
                                             int px_w, int px_h);

/* a request the shown document's scripts make (XMLHttpRequest, fetch():
 * scripts.h), req's url absolute: sent like its sheets (its site's
 * cookies as the page's party), never cached, in the dev console's
 * Network ('x'); its result goes through ctui_wm_page_take() and waits
 * there. Its id, 0 without memory */
unsigned ctui_wm_page_request(CTUI_WM_PAGE *page, const CSERVE_HTTP_REQ *req);
/* a request the filter lists block (by rule why) answered at once by
 * the stand-in named (filter.h's resources: 200, its body), logged as
 * blocked with it: its id (like ctui_wm_page_request()'s), 0 none */
unsigned ctui_wm_page_request_standin(CTUI_WM_PAGE *page, const char *url,
                                      const char *why, const char *standin);
/* request id's result once it came: 1 with it moved into *fetched (the
 * caller's to free: ctui_wm_fetched_free()), 0 not yet. Stopped
 * (ctui_wm_page_stop_all()), one comes failed (status 0, "stopped") */
int ctui_wm_page_answer(CTUI_WM_PAGE *page, unsigned id,
                        CTUI_WM_FETCHED *fetched);
/* request id's result waited for, at most ms (a synchronous XMLHttpRequest:
 * the app stands still meanwhile): 1 with it moved into *fetched as answer()
 * does, 0 not in time (it still runs), -1 no such request */
int ctui_wm_page_wait(CTUI_WM_PAGE *page, unsigned id, int ms,
                      CTUI_WM_FETCHED *fetched);
/* request id no longer wanted: cancelled, or its result dropped */
void ctui_wm_page_request_drop(CTUI_WM_PAGE *page, unsigned id);

/* the linked script url (absolute) the shown document's scripts want
 * (scripts.h): 1 with its bytes in *body, *len (*body NULL: it failed),
 * 0 while it comes (fetched the first time it's asked for: its result
 * goes through ctui_wm_page_take()), -1 if it
 * may not be fetched for `page` (page_may_load()) or without memory */
int ctui_wm_page_script(CTUI_WM_PAGE *page, const char *url, const char **body,
                        size_t *len);

/* ref (a link as written) made absolute against the shown page into out:
 * 0, or -1 */
int ctui_wm_page_resolve(const CTUI_WM_PAGE *page, const char *ref, char *out,
                         size_t cap);
/* the selected link as an absolute URL, else the page's own: 0, or -1 if
 * there's neither */
int ctui_wm_page_link(const CTUI_WM_PAGE *page, char *out, size_t cap);

/* 1 if url may be fetched for `page` (a sheet, a picture, a frame, a link):
 * http(s) always, a file:// one only while `page` shows a file or one of the
 * app's own pages */
int ctui_wm_page_may_fetch(const CTUI_WM_PAGE *page, const char *url);
/* the same for what the shown document asks for -- a sheet, a picture, a
 * frame, a script (type: CTUI_WM_FILTER_*; 0 not filtered) -- with the
 * filter lists' word on it (ctui_wm_page_filtered()) and the app's (page->may;
 * counted in page->blocked when it says no) */
int ctui_wm_page_may_load(CTUI_WM_PAGE *page, const char *url, int type);
/* the same, saying why not into rule (cap bytes): the filter lists'
 * rule, "" when the app or the address said no */
int ctui_wm_page_may_load_why(CTUI_WM_PAGE *page, const char *url, int type,
                              char *rule, size_t cap);
/* `page`, a frame's page (its party set) whose url the lists block by rule:
 * its stand-in shown, a quiet line naming the host with a link loading
 * it this once. 0, or -1 */
int ctui_wm_page_frame_blocked(CTUI_WM_PAGE *page, const char *url,
                               const char *rule);
/* url (absolute) fetched as type (CTUI_WM_FILTER_*) for the shown
 * document blocked by the app's filter lists: 1, logged once (the
 * Network's kind -- 'p', 's', 'j', 'x', 'f' a frame --, the console),
 * counted in page->filtered; 0 not */
int ctui_wm_page_filtered(CTUI_WM_PAGE *page, char kind, const char *url,
                          int type);
/* url's request (kind as above) blocked by rule why, logged in the
 * Network and counted, without a console line (the caller says it its
 * way): 1, 0 already logged */
int ctui_wm_page_blocked_req(CTUI_WM_PAGE *page, char kind, const char *url,
                             const char *why);

/* the selected link followed: an http(s) one opened here (a file:// one
 * from a local page), "#name"
 * scrolled to. What it did (CTUI_WM_PAGE_*) */
int ctui_wm_page_follow(CTUI_WM_PAGE *page);
/* the same for a URL as written on the page (a page's menu's item) */
int ctui_wm_page_follow_url(CTUI_WM_PAGE *page, const char *line);
/* link followed when it's a form control, a <summary> or a label
 * (ctui_wm_page_follow() does it for the selected one): a check box or
 * radio button toggled, a <details> opened or closed, a form reset (the
 * page parsed again, its place kept) or sent by GET (opened) -- DONE; a
 * text field: FIELD (page->field), the app asks for its text, then
 * ctui_wm_page_field_text(); a form sent by POST: POST (not done, the
 * action in page->outside); NONE if link isn't one */
int ctui_wm_page_control(CTUI_WM_PAGE *page, int link);
/* page->field's text now: the page parsed again or its form sent (as Enter
 * in a browser's field): what it did, as ctui_wm_page_control() */
int ctui_wm_page_field_text(CTUI_WM_PAGE *page, const char *text);
/* select link's option item (its menu's) chosen: DONE, or NONE */
int ctui_wm_page_pick(CTUI_WM_PAGE *page, int link, int item);
/* page->field's text as typed so far (a field typed into in place): its
 * listeners hear "input" (none: nothing happens). final: the typing is
 * over without Enter (Tab, a click away): the text kept, "change" heard,
 * the form not sent -- DONE; else NONE */
int ctui_wm_page_field_typed(CTUI_WM_PAGE *page, const char *text, int final);

/* The shown document's login form (page_login.c), for a password store
 * to fill (ctui-web's saved logins: notes/password-manager.md): its
 * first password field shown, the user name field before it in the same
 * form, where the form goes. */
typedef struct {
  int pass;         /* the password field's node, */
  int user;         /* the user name's (-1 none found), */
  int form;         /* their <form>'s (-1: fields outside one) */
  unsigned trees;   /* in the tree that was (CTUI_WM_PAGE.trees) */
  char origin[512]; /* the page's ("https://host[:port]") */
  char action[512]; /* the form's action's, else the page's */
  int get;          /* the form goes by GET: the password in the URL */
} CTUI_WM_PAGE_LOGIN;

/* the shown document's login form into `login`: 1, or 0 (none shown, or the
 * page has no origin to match logins to: a file, about:) */
int ctui_wm_page_login_form(const CTUI_WM_PAGE *page,
                            CTUI_WM_PAGE_LOGIN *login);
/* f's fields filled as if typed: the user name field (named user_field
 * in the form when it has one by that name or id, else f's guess; user
 * NULL: left alone) and the password, each heard as "input" and
 * "change"; never sent. 0, or -1 (another document by now) */
int ctui_wm_page_login_fill(CTUI_WM_PAGE *page, const CTUI_WM_PAGE_LOGIN *login,
                            const char *user_field, const char *user,
                            const char *pass);

/* The shown document's events (page_events.c; dom.h's dispatch): what the
 * user does is told to the listeners on its tree -- a link or control
 * followed is a "click" on its element first (a listener cancelling it:
 * not followed), a form sent a "submit" on the form, a text field's
 * "input" / "change", the selection moving "blur" / "focus", a key the
 * app passes "keydown" (ctui_wm_page_keydown()). A listener changing the
 * tree restyles the page. Nothing listens unless someone listened
 * (cmarkup_dom_edit() + dom_listen(): the tests, a script host
 * later). */

/* type at node told up the tree (key: a keydown's): 1 if its default
 * action may go ahead */
int ctui_wm_page_fire(CTUI_WM_PAGE *page, const char *type, int node,
                      const char *key);
/* the focus where the selected link is now: "blur" / "focus" when it
 * moved (page_key() and page_mouse() do it; an app moving the selection
 * itself calls it) */
void ctui_wm_page_focus_moved(CTUI_WM_PAGE *page);
/* a key before the app's own: "keydown" at the focus (else the body):
 * 1 if a listener cancelled it (the app leaves it alone) */
int ctui_wm_page_keydown(CTUI_WM_PAGE *page,
                         const CTUI_KEYPRESS_EVENT_DATA *keypress);
/* the input the events made next come from (page->in): the keys held
 * (CTUI_MOD_*), where a click was in the page's cells (-1: not one), its
 * button; page_key(), page_mouse() and page_keydown() set it themselves
 * (and put it back to none after) */
void ctui_wm_page_input(CTUI_WM_PAGE *page, unsigned mods, int x, int y,
                        int button);
/* a restyle quicker than this follows the pointer and the focus; a
 * slower one would lag each move (GitHub's repo page restyles in 0.4 s,
 * MDN's in 55 ms; Hacker News's, BBC News's in 3-12 ms) */
#define CTUI_WM_PAGE_LIVE_MS 40

/* the pointer at `mouse`'s cell of self (the view's widget; `mouse` NULL: it
 * left the page): :hover where it is now (markup.h's state), and when the
 * element under it changed "mouseout" / "mouseleave" at the one it left,
 * "mouseover" / "mouseenter" at the one it's over; "mousemove" there each
 * time. 1 if the page waits for a restyle now (it looks otherwise: a rule of
 * its :hover, a listener's change) */
int ctui_wm_page_hover(CTUI_WM_PAGE *page, const CTUI_WIDGET *self,
                       const CTUI_MOUSE_EVENT_DATA *mouse);
/* the element at screen cell (row, col) of self (the view's widget), -1
 * none: a click's target, the inspector's pick */
int ctui_wm_page_node_at(const CTUI_WM_PAGE *page, const CTUI_WIDGET *self,
                         int row, int col);

/* the shown HTML document's tree changed (the inspector's): an edit of
 * node (markup.h's CMARKUP_EDIT_*: an attribute set or removed, a
 * text, the node taken out), kept with the controls' -- shown once
 * settled, kept while the page is shown the same way (a sheet arriving
 * parses it again, the edits made again). 0, or -1 (no such node, no
 * tree, no memory) */
int ctui_wm_page_edit(CTUI_WM_PAGE *page, int op, int node, const char *name,
                      const char *value);

/* A change to the document's state (a control worked, the fragment :target
 * matches, an edit) restyles it whole -- cascaded and laid out again from
 * the tree it has, the edits since made to it -- but not at once: the
 * page is marked, and the changes made before it's next drawn cost one
 * restyle (a browser's style recalc per frame; ts-engine.md s0). The web
 * view settles each page it draws; anyone else reading the page's view
 * after a change settles it first. */
void ctui_wm_page_restyle(CTUI_WM_PAGE *page);
/* the restyle waiting done, the view where it was (its first line, the
 * link selected): 1 if there was one */
int ctui_wm_page_settle(CTUI_WM_PAGE *page);

enum {
  CTUI_WM_PAGE_NONE = 0, /* not the page's: the app's key */
  CTUI_WM_PAGE_DONE,     /* taken (scrolled, followed, went back, ...) */
  CTUI_WM_PAGE_OUTSIDE,  /* a link it doesn't show: p->outside, the app's */
  CTUI_WM_PAGE_START,    /* back with nothing before: the app's (ctui-feeds
                          * goes back to the item's text) */
  CTUI_WM_PAGE_FIELD,    /* a text field followed: the app's (p->field) */
  CTUI_WM_PAGE_POST,     /* a form sent by POST: waiting in p->post_*
                          * for the app's ctui_wm_page_post() (or _drop) */
};

/* the view's keys, and Enter (follow the selected link), Backspace /
 * Alt+Left (back), Alt+Right (forward), ctrl+r / F5 (reload past the
 * cache), Esc while loading (stop). What it did (CTUI_WM_PAGE_*) */
int ctui_wm_page_key(CTUI_WM_PAGE *page,
                     const CTUI_KEYPRESS_EVENT_DATA *keypress);
/* the mouse: the view's; a click on a link follows it */
int ctui_wm_page_mouse(CTUI_WM_PAGE *page, const CTUI_WIDGET *self,
                       const CTUI_MOUSE_EVENT_DATA *mouse);

#endif
