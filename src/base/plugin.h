#ifndef CTUI_WM_PLUGIN_H
#define CTUI_WM_PLUGIN_H

#include "base/config.h"
#include "query/query.h"
#include "json/json.h"

#include "ctui.h"

#include <poll.h>
#include <stddef.h>
#include <stdint.h>

/* Plugins: shared objects (plugins/NAME.so, installed in
 * <prefix>/lib/ctui-wm/) loaded with dlopen() when something needs them,
 * so their libraries stay out of every other ctui-wm process. A plugin
 * uses ctui and ctui-wm straight from the binary (it's linked -rdynamic)
 * and exports one vtable, `const CTUI_WM_PLUGIN ctui_wm_plugin`:
 *   - a NULL slot is "not implemented": the slots it fills are what it
 *     can do (the lock screen fills `lock`), so the host checks a slot
 *     rather than a list of capabilities;
 *   - `init` is required (ctui_wm_plugin_validate());
 *   - GUI slots deal in ctui types (a CTUI_WIDGET for a whole element);
 *   - slots are only ever appended: `size` is the struct the plugin was
 *     built with, and slots past it read as NULL. CTUI_WM_PLUGIN_ABI goes
 *     up only when a slot's meaning changes, and config_size catches a
 *     plugin built against another CTUI_WM_CONFIG (a partial install).
 *
 * A plugin may use other plugins (meta's image fields over pix): it lists
 * them in `uses`, and the loader loads them first (depth first, each once),
 * hands them over through `bind` and only then calls its `init`. A missing
 * required one, or a cycle, fails the load with the chain in the message
 * ("deep -> meta -> pix: no pix.so"); a missing optional one is logged and
 * handed over as NULL. A plugin never calls the loader itself: an app isn't
 * linked -rdynamic.
 *
 * Where NAME.so is looked for, first match wins: each directory in
 * $CTUI_WM_PLUGIN_PATH (':'-separated), plugins/ next to the binary (the
 * build tree), ../lib/ctui-wm/ from it (installed). */

#define CTUI_WM_PLUGIN_ABI 1

/* a service a plugin runs inside the supervisor (the `service` slot), driven
 * from its main loop like the built-in ones. Its state reaches widgets as
 * brightness rows (brightness.h's "displays" in the battery snapshot:
 * plugins/wiz's lights) or extras by a battery (plugins/hidpp's mice);
 * widgets' commands about them come back through
 * `command`. Every function may be NULL but free. */
typedef struct CTUI_WM_SERVICE CTUI_WM_SERVICE;
struct CTUI_WM_SERVICE {
  void *impl;
  /* display objects for the "displays" array, each after a ',' when *n is
   * non-zero (counted up) */
  void (*displays)(CTUI_WM_SERVICE *s, CTUI_BUF *out, int *n);
  /* a widget's hub command: 1 if it was the service's (and handled) */
  int (*command)(CTUI_WM_SERVICE *s, const CTUI_JSON *msg);
  /* one pollfd for the main loop (0: none), and handling it */
  int (*prepare)(CTUI_WM_SERVICE *s, struct pollfd *pfd);
  void (*dispatch)(CTUI_WM_SERVICE *s, const struct pollfd *pfd, long now_ms);
  /* ms until tick wants to run (-1: never), and running it */
  long (*next_ms)(CTUI_WM_SERVICE *s, long now_ms);
  void (*tick)(CTUI_WM_SERVICE *s, long now_ms);
  void (*free)(CTUI_WM_SERVICE *s); /* the service itself too */
  /* the host's: called after something shown changed */
  void (*changed)(CTUI_WM_SERVICE *s, void *userdata);
  void *userdata;
  /* extras for the battery snapshot's "extras" array, each after a ','
   * when *n is non-zero (counted up): {"serial", "note", "widget", "arg",
   * ...}, what the battery widget shows by the UPower device with that
   * Serial (plugins/hidpp's mice: "1600 dpi", its name opens "widget"
   * with "arg" as a popup). Appended: a service built before it has
   * none, so the host only reads it from services that set it (plugins
   * are installed together, config_size catches the rest) */
  void (*extras)(CTUI_WM_SERVICE *s, CTUI_BUF *out, int *n);
};

/* reading archives (the `archive` slot, plugins/archive: libarchive), for
 * ctui-files' archive view. Uses nothing of the host's: an app loading it
 * isn't linked -rdynamic. */
typedef struct {
  char *path; /* inside the archive: no leading "./" or '/', no trailing
               * '/'; '/' between folders */
  long long size;
  long long mtime;
  unsigned mode; /* permission bits */
  int is_dir, is_link;
} CTUI_WM_ARCHIVE_ENTRY;

typedef struct {
  /* every entry of archive (a folder only implied by a path inside it is
   * not listed), malloc'd into *out, count in *n: 0, or -1 with why in
   * err */
  int (*list)(const char *archive, CTUI_WM_ARCHIVE_ENTRY **out, int *n,
              char *err, size_t err_cap);
  void (*list_free)(CTUI_WM_ARCHIVE_ENTRY *e, int n);
  /* the n entries named (paths as list() gives them; a folder brings
   * everything below it) written below dest, their paths inside kept.
   * Nothing lands outside dest (".." and absolute paths refused, links
   * not followed). 0, or -1 with why in err */
  int (*extract)(const char *archive, const char *const *members, int n,
                 const char *dest, char *err, size_t err_cap);
} CTUI_WM_ARCHIVE_OPS;

/* HTTP/1.1 (the `net` slot, plugins/net: its own small client, TLS by
 * mbedtls), for what fetches from the net: the weather widget (from a
 * child of its zone, so no zone maps TLS), ctui-mail's token refresh,
 * src/web's fetches. Uses nothing of the host's, like `archive`. */
typedef struct {
  const char *method; /* NULL: "GET" */
  const char *url;    /* http:// or https:// */
  /* a body to send (POST), with its type; NULL: none */
  const char *content_type;
  const char *body;
  size_t body_len;
  const char *const *headers; /* extra "Name: value" lines, NULL-ended;
                               * NULL: none */
  int timeout_ms;             /* the whole exchange, redirects included;
                               * 0: 30 s */
  size_t max;                 /* the most a reply may be; 0: 8 MiB */
  /* while http() gathers a reply's body: its bytes so far and its
   * Content-Length (0: not said), on the calling thread, after each
   * read; NULL: not wanted. A redirect's body isn't counted. */
  void (*progress)(void *ctx, size_t got, size_t total);
  void *progress_ctx;
  /* cookies (ctui-web's jar), on the calling thread: before each request
   * (a redirect's too) the Cookie header's value for its URL into out
   * (its length; 0 = none), and each reply's header lines (a redirect's
   * too) handed over with the URL they answered; NULL: none */
  size_t (*cookie)(void *ctx, const char *url, char *out, size_t cap);
  void (*replied)(void *ctx, const char *url, const char *headers, size_t len);
  void *cookie_ctx;
  const char *agent; /* the User-Agent; NULL: "ctui-wm" */
  /* each redirect's next address, before it's asked (ctui-web's lists),
   * on the calling thread: 0 follows it -- as it is, or as rewritten into
   * out (cap bytes; left "" = as it is); non-zero stops there, the
   * request failing with why (why_cap bytes). NULL: all followed */
  int (*hop)(void *ctx, const char *url, char *out, size_t cap, char *why,
             size_t why_cap);
  void *hop_ctx;
} CTUI_WM_HTTP_REQ;

/* what ctui-web's requests and its pages' scripts say they are: the
 * Firefox of the day on Linux (the crowd's string, not a rare one of our
 * own; bump it with Firefox's releases), and the language it asks for */
#define CTUI_WM_HTTP_BROWSER                                                   \
  "Mozilla/5.0 (X11; Linux x86_64; rv:157.0) Gecko/20100101 Firefox/157.0"
#define CTUI_WM_HTTP_LANGUAGE "en-US,en;q=0.5"

typedef struct {
  int status; /* the last reply's (after redirects) */
  char *body; /* malloc'd, NUL-terminated: free() it (the headers too) */
  size_t len;
  /* the last reply's header lines ("Name: value" each ending in CRLF or
   * LF), in body's allocation after it; header() looks one up */
  const char *headers;
  size_t headers_len;
  /* where the reply came from when redirects moved it (the fragment
   * dropped), in body's allocation after the headers; NULL: req->url */
  const char *url;
} CTUI_WM_HTTP_REPLY;

/* where http_stream() hands a reply as it arrives */
typedef struct {
  /* the last reply's status and headers are in rep (its body ""), before
   * any of the body; optional. Non-zero stops (http_stream() returns 0) */
  int (*head)(void *ctx, const CTUI_WM_HTTP_REPLY *rep);
  /* the next piece of the body, decoded. Non-zero stops */
  int (*body)(void *ctx, const char *buf, size_t n);
  void *ctx;
} CTUI_WM_HTTP_SINK;

typedef struct {
  /* req, following up to 5 redirects (a GET's; a POST's 301 / 302 /
   * 303 as a GET without its body, as browsers do; others come back as
   * they are). 0 when a reply came, whatever its status (rep filled), or
   * -1 with why in err ("resolving X: ...", "timed out", "TLS: ...") */
  int (*http)(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep, char *err,
              size_t err_cap);
  /* header name's value in rep (any case, the first; trimmed) copied into
   * val: 1, or 0 if there is none (or it doesn't fit) */
  int (*header)(const CTUI_WM_HTTP_REPLY *rep, const char *name, char *val,
                size_t cap);
  /* req the same way, its body handed to sink as it arrives instead of
   * gathered: no size limit (req->max unused); req->timeout_ms covers
   * everything up to the headers, then each wait for more of the body
   * (an endless one runs until the sink stops it). rep gets the status
   * and headers (body ""; free() it). 0 when the body came to its end
   * or the sink stopped it, -1 with why in err (a body cut short too:
   * "the reply ended inside its body") */
  int (*http_stream)(const CTUI_WM_HTTP_REQ *req, const CTUI_WM_HTTP_SINK *sink,
                     CTUI_WM_HTTP_REPLY *rep, char *err, size_t err_cap);
} CTUI_WM_NET_OPS;

/* an animation's frame: w x h RGBA (straight alpha, malloc'd), shown
 * gap_ms */
typedef struct {
  unsigned char *rgba;
  int gap_ms;
} CTUI_WM_IMAGE_FRAME;

/* a web page's pictures (the `image` slot, plugins/img: libpng,
 * libjpeg-turbo, giflib, libwebp; plugins/svg: librsvg), for ctui-web.
 * Uses nothing of the host's, like `archive`. */
typedef struct {
  /* what data starts as: 'p' PNG, 'j' JPEG, 'g' GIF, 'w' WebP, 0 none
   * (NULL: a decoder of one kind, svg's) */
  int (*kind)(const void *data, size_t len);
  /* data (len bytes) into a malloc'd *w x *h RGBA buffer (straight
   * alpha) in *rgba, scaled down to fit max x max (0: as it is), its own
   * size in *nw x *nh (NULL: not wanted): 0, or -1 with why in err */
  int (*decode)(const void *data, size_t len, int max, unsigned char **rgba,
                int *w, int *h, int *nw, int *nh, char *err, size_t err_cap);
  /* an animated GIF / WebP's frames, each whole (composed as the format
   * says), scaled as decode() does: at most max_frames, and no more once
   * they hold budget bytes (the animation cut there); *n of them in a
   * malloc'd *frames, *w x *h each, its own size in *nw x *nh. 0 (a still
   * one: n 1), or -1 with why in err (NULL: none, decode() it) */
  int (*frames)(const void *data, size_t len, int max, int max_frames,
                size_t budget, CTUI_WM_IMAGE_FRAME **frames, int *n, int *w,
                int *h, int *nw, int *nh, char *err, size_t err_cap);
} CTUI_WM_IMAGE_OPS;

/* A page's scripts (the `script` slot, plugins/qjs: quickjs-ng; web v2
 * set 4). The plugin is the engine and the JavaScript side of the page
 * (document, elements, events, timers, dialogs, storage); all it does to
 * the page goes through the host's table below, which is engine-agnostic
 * (ts-engine.md's s1): the page's tree, its listeners and timers, the
 * user's dialogs stay the host's. Uses nothing of the host's (like
 * `net`): strings come back malloc'd, the plugin free()s them. */

/* a node of the host's page: its slot and generation (dom.h's ref),
 * packed; 0 none. One that's gone answers kind() 0, and everything about
 * it nothing. */
typedef uint64_t CTUI_WM_SCRIPT_NODE;

enum {
  CTUI_WM_SCRIPT_GONE = 0,
  CTUI_WM_SCRIPT_ELEMENT = 1, /* the DOM's nodeType numbers */
  CTUI_WM_SCRIPT_TEXT = 3,
  CTUI_WM_SCRIPT_DOCUMENT = 9,
};

/* a node's relative (rel()) */
enum {
  CTUI_WM_SCRIPT_PARENT,
  CTUI_WM_SCRIPT_FIRST,
  CTUI_WM_SCRIPT_LAST,
  CTUI_WM_SCRIPT_NEXT,
  CTUI_WM_SCRIPT_PREV,
};

/* what a script tells the user (log()) */
enum { CTUI_WM_SCRIPT_LOG, CTUI_WM_SCRIPT_WARN, CTUI_WM_SCRIPT_ERROR };

typedef struct {
  void *ctx;
  /* the tree: the document, a node's kind, its name (lower case;
   * malloc'd), an element by id, a selector's first / all matches below
   * root (into out, at most cap; how many, -1 for a bad selector), a
   * relative (CTUI_WM_SCRIPT_PARENT...) */
  CTUI_WM_SCRIPT_NODE (*document)(void *ctx);
  int (*kind)(void *ctx, CTUI_WM_SCRIPT_NODE n);
  char *(*name)(void *ctx, CTUI_WM_SCRIPT_NODE n);
  CTUI_WM_SCRIPT_NODE (*by_id)(void *ctx, const char *id);
  int (*query)(void *ctx, CTUI_WM_SCRIPT_NODE root, const char *sel,
               CTUI_WM_SCRIPT_NODE *out, int cap);
  CTUI_WM_SCRIPT_NODE (*rel)(void *ctx, CTUI_WM_SCRIPT_NODE n, int which);
  /* an attribute (malloc'd; NULL none), set (value NULL: removed): 0 or
   * -1; the names it has, NUL after each, an empty one at the end */
  char *(*attr)(void *ctx, CTUI_WM_SCRIPT_NODE n, const char *name);
  int (*set_attr)(void *ctx, CTUI_WM_SCRIPT_NODE n, const char *name,
                  const char *value);
  char *(*attr_names)(void *ctx, CTUI_WM_SCRIPT_NODE n);
  /* textContent and innerHTML, read (malloc'd) and written (0 or -1:
   * HTML parsed by the host's parser, as a fragment) */
  char *(*text)(void *ctx, CTUI_WM_SCRIPT_NODE n);
  int (*set_text)(void *ctx, CTUI_WM_SCRIPT_NODE n, const char *text);
  char *(*html)(void *ctx, CTUI_WM_SCRIPT_NODE n);
  int (*set_html)(void *ctx, CTUI_WM_SCRIPT_NODE n, const char *html);
  /* made (detached), put in (before 0: at the end), taken out */
  CTUI_WM_SCRIPT_NODE (*create)(void *ctx, const char *tag);
  CTUI_WM_SCRIPT_NODE (*create_text)(void *ctx, const char *text);
  int (*insert)(void *ctx, CTUI_WM_SCRIPT_NODE n, CTUI_WM_SCRIPT_NODE parent,
                CTUI_WM_SCRIPT_NODE before);
  int (*remove)(void *ctx, CTUI_WM_SCRIPT_NODE n);
  /* events: type on n heard, the script's hear() called with cookie;
   * unlisten() takes the same */
  int (*listen)(void *ctx, CTUI_WM_SCRIPT_NODE n, const char *type, int cookie);
  void (*unlisten)(void *ctx, CTUI_WM_SCRIPT_NODE n, const char *type,
                   int cookie);
  /* a timer: the script's timer() with cookie after ms (again every ms
   * when repeat); its id (> 0), or -1. clear_timer() stops one */
  int (*set_timer)(void *ctx, int ms, int repeat, int cookie);
  void (*clear_timer)(void *ctx, int id);
  /* the user, who answers before the call returns (a modal box): alert,
   * confirm (1 OK), prompt (the text malloc'd; NULL: cancelled) */
  void (*alert)(void *ctx, const char *msg);
  int (*confirm)(void *ctx, const char *msg);
  char *(*prompt)(void *ctx, const char *msg, const char *def);
  /* localStorage (the host's to keep: the session, for now) */
  char *(*store_get)(void *ctx, const char *key);
  void (*store_set)(void *ctx, const char *key, const char *value);
  void (*log)(void *ctx, int level, const char *msg);
  /* a page to show (a location set; window.open() without open()): the
   * host's to open (or not), url as the script wrote it */
  void (*go)(void *ctx, const char *url);
  /* the page's own address (location, document.URL: a frame's is its
   * own), malloc'd; NULL none */
  char *(*address)(void *ctx);
  /* the page's <script> element running now (document.currentScript,
   * where document.write() writes), 0 none */
  CTUI_WM_SCRIPT_NODE (*current)(void *ctx);
  /* a request (XMLHttpRequest, fetch(); js-subset j1b): method (NULL
   * GET), url as written, headers as "Name: value" lines each ended by
   * \n (NULL none), a body of n bytes (NULL none). Answered later by
   * the engine's answer() with cookie: 0. Refused at once (another
   * site's, an address that isn't one; why logged), answer() never
   * called: -1. abort() drops one: its answer never comes */
  int (*request)(void *ctx, const char *method, const char *url,
                 const char *headers, const char *body, size_t n, int cookie);
  void (*abort)(void *ctx, int cookie);
  /* document.cookie: read (malloc'd; NULL none) and written (one
   * cookie, Set-Cookie's syntax) */
  char *(*cookie_get)(void *ctx);
  void (*cookie_set)(void *ctx, const char *value);
  /* history.pushState() / replaceState()'s address: the page's own from
   * now on (shown, reloaded, what its links resolve against), nothing
   * loaded. 0, or -1: not the page's origin (refused) */
  int (*set_address)(void *ctx, const char *url);
  /* the viewport in px as @media sees it (a cell 8 x 16); a media
   * query's answer (1: it holds); an element's computed style as
   * "property: value; ..." of what the terminal honours (malloc'd; NULL
   * none) */
  void (*viewport)(void *ctx, int *w, int *h);
  int (*media)(void *ctx, const char *query);
  char *(*computed)(void *ctx, CTUI_WM_SCRIPT_NODE n);
  /* text onto the user's clipboard: 0, or -1 (not while the user's own
   * event is heard, as browsers ask; or the app has none) */
  int (*copy)(void *ctx, const char *text);
  /* a synchronous request (XMLHttpRequest's open(..., false)) waited
   * for: request() sent it with cookie; at most ms, the app standing
   * still and the time not counted against the budget. 1: answered (the
   * engine's reply() / answer() called before this returns), 0: not in
   * time (it still runs: abort() it), -1: no such request */
  int (*wait)(void *ctx, int cookie, int ms);
  /* a form sent by POST from a script (form.submit()): url as written,
   * the body's type and n bytes -- the host's to send, asked about as
   * the user's own form is */
  void (*post)(void *ctx, const char *url, const char *type, const char *body,
               size_t n);
  /* the entries the page pushed (history.pushState) that Back goes
   * through before it leaves the page: how many now (the host's Back
   * calls the engine's __historyBack() while there are) */
  void (*history)(void *ctx, int depth);
  /* a <script src> a script made and put into the document (js-subset
   * j3a; a parsed one never comes here), n the element, src as written:
   * the host's to judge as it judges the page's linked ones, fetch and
   * run (n its currentScript), then run the engine's __scriptDone(cookie,
   * ok) -- later, never inside this call. 0 on its way, -1 refused at
   * once (why logged; __scriptDone not called) */
  int (*load)(void *ctx, CTUI_WM_SCRIPT_NODE n, const char *src, int cookie);
  /* an element's focus(): the page's focus moves to n while a field is
   * typed into, its control selected once what the scripts changed shows
   * (Vue's search box made again, then focused); no "focus" events heard
   * for it */
  void (*focus)(void *ctx, CTUI_WM_SCRIPT_NODE n);
  /* window.open(url): a page in a window of its own (the browser's new
   * tab), url as written -- the host's to open or refuse (a pop-up: not
   * while the user's own event is heard). NULL: go()'s */
  void (*open)(void *ctx, const char *url);
} CTUI_WM_SCRIPT_HOST;

typedef struct CTUI_WM_SCRIPT CTUI_WM_SCRIPT;

/* an event as hear_ev() tells it (js-subset j1c) */
enum {
  CTUI_WM_SCRIPT_SHIFT = 1 << 0,
  CTUI_WM_SCRIPT_ALT = 1 << 1,
  CTUI_WM_SCRIPT_CTRL = 1 << 2,
};
typedef struct {
  const char *type;
  CTUI_WM_SCRIPT_NODE target, current;
  const char *key; /* a key's ("Enter", "a"), else NULL */
  unsigned mods;   /* CTUI_WM_SCRIPT_SHIFT.. */
  int button;      /* a click's: 0 the main one */
  int x, y;        /* where a click was, in px of the page; -1 none */
  /* the same while one event goes up the tree (each node with listeners
   * told in turn), another for the next */
  unsigned serial;
} CTUI_WM_SCRIPT_EVENT;

/* a request's answer as reply() tells it: status (HTTP's; 0 failed,
 * err says why), its Content-Type, its body (n bytes), the address it
 * came from (after redirects), its header lines ("Name: value\r\n"
 * each; the Set-Cookie ones left out; NULL none) */
typedef struct {
  int status;
  const char *type;
  const char *body;
  size_t n;
  const char *url;
  const char *err;
  const char *headers;
} CTUI_WM_SCRIPT_REPLY;

/* the outcome of an event a script heard (hear()'s, bits) */
enum { CTUI_WM_SCRIPT_CANCEL = 1, CTUI_WM_SCRIPT_STOP = 2 };

typedef struct {
  /* an engine for one page (one frame's document), host kept: each run
   * of its code at most budget_ms (then stopped, an error logged); NULL
   * without memory */
  CTUI_WM_SCRIPT *(*open)(const CTUI_WM_SCRIPT_HOST *host, int budget_ms);
  /* src (n bytes) run as a classic script named name (errors' file):
   * 0, or -1 (its error logged through the host) */
  int (*run)(CTUI_WM_SCRIPT *s, const char *src, size_t n, const char *name);
  /* an event its listener cookie (listen()) hears: type at target, now
   * at current; key a keydown's (else NULL). CTUI_WM_SCRIPT_* bits */
  int (*hear)(CTUI_WM_SCRIPT *s, int cookie, const char *type,
              CTUI_WM_SCRIPT_NODE target, CTUI_WM_SCRIPT_NODE current,
              const char *key);
  /* timer cookie (set_timer()) is due */
  void (*timer)(CTUI_WM_SCRIPT *s, int cookie);
  void (*close)(CTUI_WM_SCRIPT *s);
  /* the bytes the engine holds for this page now (its heap) */
  size_t (*memory)(CTUI_WM_SCRIPT *s);
  /* request cookie's answer (the host's request()): status (HTTP's; 0
   * failed, err says why), its Content-Type, its body (n bytes), the
   * address it came from (after redirects) */
  void (*answer)(CTUI_WM_SCRIPT *s, int cookie, int status, const char *type,
                 const char *body, size_t n, const char *url, const char *err);
  /* hear() with the event's details (NULL: hear() is used) */
  int (*hear_ev)(CTUI_WM_SCRIPT *s, int cookie, const CTUI_WM_SCRIPT_EVENT *ev);
  /* answer() with the reply's headers too (NULL: answer() is used) */
  void (*reply)(CTUI_WM_SCRIPT *s, int cookie, const CTUI_WM_SCRIPT_REPLY *r);
} CTUI_WM_SCRIPT_OPS;

/* a Mozilla profile's secrets (the `moz` slot, plugins/moz: NSS), for
 * ctui-mail's accounts (Thunderbird's) and later the password manager (a
 * browser's). Finding the profile and reading its logins.json are
 * plugins/moz/profile.h and logins.h, linked by their callers; this is
 * the key database. Read-only, one profile open at a time per process.
 * Uses nothing of the host's, like `archive`. */
typedef struct {
  /* the key database of the profile at dir opened (closing one open
   * before): 0, 1 when its primary password has to be given first
   * (unlock()), or -1 with why in err */
  int (*open)(const char *dir, char *err, size_t err_cap);
  /* the primary password: 0, or -1 (a wrong one) with why in err */
  int (*unlock)(const char *password, char *err, size_t err_cap);
  /* one of logins.json's encrypted values (base64) decrypted: a new
   * string -- explicit_bzero() a secret before free() -- or NULL with why
   * in err */
  char *(*decrypt)(const char *enc, char *err, size_t err_cap);
  void (*close)(void);
} CTUI_WM_MOZ_OPS;

/* a password store (the `pass` slot): the logins saved for a site, to
 * fill a page's login form with -- plugins/moz's over a Firefox-based
 * browser's profile (Zen, Firefox: notes/password-manager.md), read
 * live, never written; our own vault later behind the same slot. Secrets
 * decrypted only when asked for. One store open at a time per process. */
typedef struct {
  char *id;         /* the store's own, for secret() */
  char *origin;     /* the site it's for: "https://github.com" */
  char *user;       /* its user name, "" none */
  char *user_field; /* the form's fields' names when it was saved, */
  char *pass_field; /* "" unknown */
  long long used;   /* last used, Unix ms (0 never) */
} CTUI_WM_PASS_LOGIN;

typedef struct {
  /* the store at source opened (closing one open before): a browser's
   * root (~/.config/zen: its profile in use) or a profile's directory.
   * Nothing decrypted yet. 0, or -1 with why in err */
  int (*open)(const char *source, char *err, size_t err_cap);
  /* how many logins a form on a page at origin ("https://host[:port]")
   * may take, reading the store again if it changed: needs no primary
   * password, decrypts nothing. 0 when none or nothing is open */
  int (*count)(const char *origin);
  /* the logins for a form at origin posting to action (its origin; NULL:
   * not checked), the site's own before an http one's, then the most
   * recently used first, their user names decrypted. *out malloc'd (free
   * with logins_free), *n of them: 0; 1 when the primary password has to
   * be given first (unlock(), then again); -1 with why in err */
  int (*find)(const char *origin, const char *action, CTUI_WM_PASS_LOGIN **out,
              int *n, char *err, size_t err_cap);
  void (*logins_free)(CTUI_WM_PASS_LOGIN *l, int n);
  /* the primary password: 0, or -1 (a wrong one) with why in err */
  int (*unlock)(const char *password, char *err, size_t err_cap);
  /* login id's password: a new string -- explicit_bzero() it before
   * free() -- or NULL with why in err */
  char *(*secret)(const char *id, char *err, size_t err_cap);
  void (*close)(void);
} CTUI_WM_PASS_OPS;

/* pictures beyond plugins/img's (the `pix` slot, plugins/pix: ctui-rs's
 * libctuirs_pix.a, lightcraft's Rust codecs; notes/rust-bridge.md): TIFF,
 * BMP, PSD's composite, JPEG XL, camera RAW (its embedded preview), JPEG /
 * PNG / WebP / GIF's first frame too. Its `image` slot decodes them for
 * ctui-web when img's kind() doesn't know them (kind(): 't' TIFF, 'b' BMP,
 * 'd' PSD, 'x' JPEG XL, 'r' RAW, img's letters for the rest); this one
 * makes ctui-files' thumbnails and reads what a picture says about itself.
 * Uses nothing of the host's, like `archive`. */
typedef struct {
  /* data (len bytes) as a thumbnail fitting max x max (max > 0): an
   * embedded preview at least that big when there is one (EXIF, MPF, a
   * RAW's), else a scaled decode; as the image slot's decode() */
  int (*thumb)(const void *data, size_t len, int max, unsigned char **rgba,
               int *w, int *h, int *nw, int *nh, char *err, size_t err_cap);
  /* w x h RGBA as a malloc'd PNG (*png_len bytes) with a tEXt chunk for
   * each pair of the NULL-ended key, value, ... list text (NULL: none): 0,
   * or -1 with why in err */
  int (*png)(const unsigned char *rgba, int w, int h, const char *const *text,
             unsigned char **png, size_t *png_len, char *err, size_t err_cap);
  /* what data says about itself as malloc'd JSON (free() it): {"format",
   * "raw", "summary": {make, model, lens_model, capture_time,
   * exposure_time, f_number, iso, focal_length, orientation, gps, ...},
   * "tags": [{"group", "tag", "name", "value"}, ...]}; NULL with why in
   * err */
  char *(*meta_json)(const void *data, size_t len, char *err, size_t err_cap);
} CTUI_WM_PIX_OPS;

/* a Mozilla profile's bookmarks and history (the `places` slot,
 * plugins/moz: SQLite, places.sqlite), for ctui-web's import from
 * Firefox / Zen. Read from a copy (the browser may be running), never
 * written. Uses nothing of the host's. */
typedef struct {
  char *url; /* NULL: a folder */
  char *title;
  int depth; /* 0 at the top; in the folder before it one deeper */
} CTUI_WM_PLACES_MARK;

typedef struct {
  char *url, *title; /* title "" when the page had none */
  long long when;    /* its last visit, Unix seconds */
} CTUI_WM_PLACES_VISIT;

typedef struct {
  /* the profile the browser under root uses (~/.config/zen,
   * ~/.mozilla/firefox: plugins/moz/profile.h) into out: 0, or -1 with
   * why in err */
  int (*profile)(const char *root, char *out, size_t cap, char *err,
                 size_t err_cap);
  /* the profile at dir's bookmarks: its toolbar's, menu's, other and
   * mobile ones (those it has), each a folder at the top, links and
   * folders in their order (separators and queries left out). *out
   * malloc'd (free with marks_free), *n of them: 0, or -1 with why */
  int (*bookmarks)(const char *dir, CTUI_WM_PLACES_MARK **out, int *n,
                   char *err, size_t err_cap);
  void (*marks_free)(CTUI_WM_PLACES_MARK *m, int n);
  /* its pages visited since since (Unix seconds), newest first, at most
   * max (hidden ones -- a frame's, a redirect's -- left out): as above */
  int (*history)(const char *dir, long long since, int max,
                 CTUI_WM_PLACES_VISIT **out, int *n, char *err, size_t err_cap);
  void (*visits_free)(CTUI_WM_PLACES_VISIT *v, int n);
} CTUI_WM_PLACES_OPS;

/* a photo editor's engine (the `photo` slot, plugins/photo: ctui-rs's
 * libctuirs_photo.a, lightcraft's develop pipeline and codecs, photocraft's
 * filters, adjustments, selections and painting; notes/rust-bridge.md),
 * for ctui-photo. The picture is the caller's w x h straight 8-bit sRGB
 * RGBA, changed in place; a mask w x h bytes of coverage (0 out, 255 in;
 * NULL: everything). Buffers and strings handed back are malloc'd. Each
 * call is ctuirs/photo.h's of the same name (see there); err may be
 * NULL. */
typedef struct CTUI_WM_PHOTO_DEV CTUI_WM_PHOTO_DEV; /* a develop session */

typedef struct {
  float size, hardness, opacity, flow, spacing; /* px, 0-1 x3, of the size */
  float color[4];                               /* straight sRGB 0-1 */
  int aliased;                                  /* the pencil */
} CTUI_WM_PHOTO_BRUSH;

typedef struct {
  const char *(*version)(void);
  const char *(*kind)(const void *data, size_t len);
  int (*decode)(const void *data, size_t len, int max, unsigned char **rgba,
                int *w, int *h, char *err, size_t err_cap);
  int (*encode)(const unsigned char *rgba, int w, int h, const char *fmt,
                int quality, unsigned char **out, size_t *out_len, char *err,
                size_t err_cap);
  /* the Filter / Adjustments catalog (JSON) and applying an item of it:
   * 0 done, 1 cancelled, -1; *progress per mille, from other threads */
  char *(*catalog)(void);
  int (*apply)(unsigned char *rgba, int w, int h, const unsigned char *mask,
               const char *json, const int *cancel, int *progress, char *err,
               size_t err_cap);
  /* Camera Raw */
  char *(*dev_controls)(void);
  CTUI_WM_PHOTO_DEV *(*dev_open)(const void *data, size_t len, int max_edge,
                                 char *err, size_t err_cap);
  CTUI_WM_PHOTO_DEV *(*dev_open_rgba)(const unsigned char *rgba, int w, int h,
                                      int max_edge, char *err, size_t err_cap);
  int (*dev_size)(const CTUI_WM_PHOTO_DEV *d, int *w, int *h, int *nw, int *nh,
                  int *raw);
  int (*dev_get)(const CTUI_WM_PHOTO_DEV *d, const char *id, double *v);
  int (*dev_set)(CTUI_WM_PHOTO_DEV *d, const char *id, double v);
  char *(*dev_settings)(const CTUI_WM_PHOTO_DEV *d);
  int (*dev_merge)(CTUI_WM_PHOTO_DEV *d, const char *json, char *err,
                   size_t err_cap);
  int (*dev_reset)(CTUI_WM_PHOTO_DEV *d, int auto_tone);
  int (*dev_render)(CTUI_WM_PHOTO_DEV *d, int max_w, int max_h, int draft,
                    unsigned char **rgba, int *w, int *h, unsigned int *hist,
                    char *err, size_t err_cap);
  void (*dev_free)(CTUI_WM_PHOTO_DEV *d);
  /* selections into out */
  int (*wand)(const unsigned char *rgba, int w, int h, int x, int y,
              double tolerance, int contiguous, int aa, unsigned char *out);
  int (*polygon)(const double *xy, int n, int w, int h, int aa,
                 unsigned char *out);
  int (*modify)(unsigned char *mask, int w, int h, const char *op, double r,
                char *err, size_t err_cap);
  int (*select)(const unsigned char *rgba, int w, int h, const char *what,
                unsigned char *out, char *err, size_t err_cap);
  /* painting */
  int (*stroke)(unsigned char *rgba, int w, int h,
                const CTUI_WM_PHOTO_BRUSH *brush, const double *xy, int n,
                const unsigned char *mask, int *box);
  int (*bucket)(unsigned char *rgba, int w, int h, int x, int y,
                double tolerance, int contiguous, int aa, const float *color,
                double opacity, const unsigned char *mask);
  int (*gradient)(unsigned char *rgba, int w, int h, const double *xy,
                  const char *shape, const float *fg, const float *bg,
                  double opacity, const unsigned char *mask);
  int (*fill_aware)(unsigned char *rgba, int w, int h,
                    const unsigned char *mask, char *err, size_t err_cap);
  /* dodge / burn / sponge along a stroke piece (appended) */
  int (*retouch)(unsigned char *rgba, int w, int h, const char *kind,
                 const char *range, double strength, double size,
                 double hardness, const double *xy, int n,
                 const unsigned char *mask, int *box);
} CTUI_WM_PHOTO_OPS;

/* what a file says about itself, by kind (the `meta` slot, plugins/meta;
 * notes/files-search.md): an audio file's tags, length and format, a
 * picture's size and camera line, for ctui-files' search, columns and
 * preview. Fields are ctui's query fields (query/query.h), one table for
 * every kind, so a name means the same everywhere (`title` a song's or,
 * later, a document's); the host appends them to its own (an AGE's `of`
 * counts in this table). Each provider reads only what it needs from the
 * file's head and tail, with a cap on any block. Uses pix (optional) for a
 * photo's EXIF. */
#define CTUI_WM_META_COVER 1 /* read(): an embedded picture too */

typedef struct {
  const char *kind;           /* the provider that read it: "audio", "image" */
  CTUI_QUERY_VALUE *v;        /* the slot's nfields values, by its fields;
                               * text in the record's own memory */
  const unsigned char *cover; /* with CTUI_WM_META_COVER, if there is one */
  size_t cover_len;
  const char *cover_mime; /* "image/jpeg", ... */
} CTUI_WM_META_REC;

typedef struct {
  const CTUI_QUERY_FIELD *fields;
  const char *const *help; /* a line for each field: what `--fields` says */
  int nfields;
  /* the provider that takes a file by its name and MIME type (by name;
   * no I/O): its kind, NULL for none. What's worth opening */
  const char *(*kind)(const char *name, const char *mime);
  /* the file open at fd (name: its name, mime: its type by name), read
   * from the start with pread() (fd's offset untouched): 0 with *out
   * set (free() it with free below), 1 when no provider takes it, -1 with why
   * in err (it isn't what its name says, or a read failed) */
  int (*read)(int fd, const char *name, const char *mime, int flags,
              CTUI_WM_META_REC **out, char *err, size_t err_cap);
  void (*free)(CTUI_WM_META_REC *r);
  /* bumped whenever a reader reads something differently: what a cache
   * kept of its records (with nfields) is stale */
  int version;
} CTUI_WM_META_OPS;

/* a plugin another one uses (its `uses` list, ended by a NULL name) */
typedef struct {
  const char *name;
  int required; /* 0: loaded if it's there, NULL in bind() if not */
} CTUI_WM_PLUGIN_USE;

typedef struct CTUI_WM_PLUGIN CTUI_WM_PLUGIN;
struct CTUI_WM_PLUGIN {
  /* what the plugin was built against */
  int abi;
  size_t size;        /* sizeof(CTUI_WM_PLUGIN) */
  size_t config_size; /* sizeof(CTUI_WM_CONFIG) */
  const char *name;   /* its file's NAME */

  /* required: 0, or -1 (logged) if it can't run */
  int (*init)(const CTUI_WM_CONFIG *cfg);
  /* before it's unloaded */
  void (*fini)(void);

  /* `ctui-wm lock` (plugins/lock/lock.h): the exit status */
  int (*lock)(const CTUI_WM_CONFIG *cfg, int preview, int ready_fd);

  /* a widget: `"widget": "NAME"` in a zone's content, when no built-in
   * widget has that name. Like a zone.h builder: the widget built from
   * settings (its content object), or NULL with why in err. Called by
   * `ctui-wm check` too, so it only builds: anything it starts (fds,
   * timers) goes through ctui_wm_after_init(). A zone using it negotiates
   * kitty graphics (ctui_wm_zone_kitty()) */
  CTUI_WIDGET *(*widget)(const CTUI_JSON *settings, char *err, size_t err_cap);

  /* `ctui-wm wm` (plugins/river/rwm.h): river's window manager, re-reading
   * config_path on SIGHUP; the exit status */
  int (*wm)(const CTUI_WM_CONFIG *cfg, const char *config_path);

  /* the supervisor's service for this plugin's top-level config object
   * (plugins/wiz: "lights", plugins/hidpp: "mouse"), started now; NULL
   * with why in err */
  CTUI_WM_SERVICE *(*service)(const CTUI_WM_CONFIG *cfg, long now_ms, char *err,
                              size_t err_cap);
  /* reading archives (ctui-files) */
  const CTUI_WM_ARCHIVE_OPS *archive;
  /* HTTP (the weather widget) */
  const CTUI_WM_NET_OPS *net;
  /* a Mozilla profile's key database (ctui-mail) */
  const CTUI_WM_MOZ_OPS *moz;
  /* decoding a web page's pictures (ctui-web) */
  const CTUI_WM_IMAGE_OPS *image;
  /* a Mozilla profile's bookmarks and history (ctui-web's import) */
  const CTUI_WM_PLACES_OPS *places;
  /* a page's scripts (ctui-web's frames) */
  const CTUI_WM_SCRIPT_OPS *script;
  /* a password store (ctui-web's login forms) */
  const CTUI_WM_PASS_OPS *pass;
  /* pictures beyond img's: thumbnails, metadata (ctui-files) */
  const CTUI_WM_PIX_OPS *pix;
  /* a photo editor's engine (ctui-photo) */
  const CTUI_WM_PHOTO_OPS *photo;
  /* the plugins this one uses (see the top), NULL-name ended; NULL: none.
   * bind is required with it */
  const CTUI_WM_PLUGIN_USE *uses;
  /* before init: used[i] is uses[i]'s vtable, NULL for an optional one
   * missing. The vtables stay valid until ctui_wm_plugin_unload_all();
   * the array itself is the loader's (copy what's kept) */
  void (*bind)(const CTUI_WM_PLUGIN *const *used);
  /* what a file says about itself (ctui-files) */
  const CTUI_WM_META_OPS *meta;
};

/* how a plugin fills in the fields every one has */
#define CTUI_WM_PLUGIN_HEADER(NAME)                                            \
  .abi = CTUI_WM_PLUGIN_ABI, .size = sizeof(CTUI_WM_PLUGIN),                   \
  .config_size = sizeof(CTUI_WM_CONFIG), .name = (NAME)

/* whether p (size bytes of it) is a usable plugin called name: 0, or -1
 * with why in err */
int ctui_wm_plugin_validate(const CTUI_WM_PLUGIN *p, size_t size,
                            const char *name, char *err, size_t err_cap);

/* finds, loads, validates and inits plugin name, the plugins it uses
 * first: its vtable (slots past what it was built with are NULL), or NULL
 * with why in err. What it used stays loaded when it fails itself */
const CTUI_WM_PLUGIN *ctui_wm_plugin_load(const char *name,
                                          const CTUI_WM_CONFIG *cfg, char *err,
                                          size_t err_cap);
/* fini and dlclose every loaded plugin, a user before what it uses */
void ctui_wm_plugin_unload_all(void);

#endif
