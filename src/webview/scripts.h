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
typedef struct {
  void (*alert)(void *ctx, const char *msg);
  int (*confirm)(void *ctx, const char *msg);
  /* the text typed (malloc'd), NULL: cancelled */
  char *(*prompt)(void *ctx, const char *msg, const char *def);
  /* a page a script opens (window.open, a location set), its address
   * made absolute against the scripts' page; NULL: none is */
  void (*go)(void *ctx, const char *url);
  void *ctx;
} CTUI_WM_SCRIPT_UI;

typedef struct CTUI_WM_SCRIPTS CTUI_WM_SCRIPTS;

/* p's shown document's scripts, on ops' engine (origin: where its
 * localStorage is kept, "scheme://host[:port]"); budget_ms each run at
 * most (0: 1 s). NULL: no tree (not HTML), no memory */
CTUI_WM_SCRIPTS *ctui_wm_scripts_open(CTUI_WM_PAGE *p,
                                      const CTUI_WM_SCRIPT_OPS *ops,
                                      const CTUI_WM_SCRIPT_UI *ui,
                                      const char *origin, int budget_ms);
/* src (n bytes) run as a classic script (name: for its errors): 0, or -1
 * (logged to the page's console) */
int ctui_wm_scripts_run(CTUI_WM_SCRIPTS *s, const char *src, size_t n,
                        const char *name);
/* the document's own scripts run, in order: its inline <script>s (a
 * classic script's type, no src) -- a src= one is left out, logged
 * (fetching them is later work), as is one whose src skip() refuses
 * quietly (Wikidot's html-block-iframe.js) -- then its on...= attributes
 * bound and DOMContentLoaded / load told: how many ran */
int ctui_wm_scripts_run_page(CTUI_WM_SCRIPTS *s, int (*skip)(const char *src));
/* ms until a timer is due from now_ms (-1: none), and the due ones
 * fired */
long ctui_wm_scripts_next_ms(const CTUI_WM_SCRIPTS *s, long long now_ms);
/* how many fired */
int ctui_wm_scripts_tick(CTUI_WM_SCRIPTS *s, long long now_ms);
/* 1 once the page's tree they were opened on is gone */
int ctui_wm_scripts_stale(const CTUI_WM_SCRIPTS *s);
/* the engine stopped, its listeners and timers gone -- once their code
 * returns, when it's running (a dialog waits inside it): s is the
 * caller's no more either way */
void ctui_wm_scripts_close(CTUI_WM_SCRIPTS *s);
/* every origin's localStorage forgotten (the session's end) */
void ctui_wm_scripts_storage_clear(void);

/* A page's scripts as its owner keeps them (a frame's, the top page's):
 * which pages may run scripts is decided here -- for now only an author's
 * [[html]] block on Wikidot (its document on the wiki's wdfiles.com host:
 * ctui_wm_scripts_wikidot_block()) with scripts in it, and only once the
 * user says so, each time it's shown. Zeroed: nothing judged yet. */
enum {
  CTUI_WM_SCRIPTS_UNJUDGED = 0,
  CTUI_WM_SCRIPTS_NONE,     /* not a page that runs its scripts */
  CTUI_WM_SCRIPTS_WAITING,  /* the user's word wanted */
  CTUI_WM_SCRIPTS_RUN,      /* let run this time */
  CTUI_WM_SCRIPTS_DECLINED, /* not this time */
};

typedef struct {
  int are;          /* CTUI_WM_SCRIPTS_* */
  const char *body; /* the document judged (the page's cur.body) */
  CTUI_WM_SCRIPTS *s;
  const CTUI_WM_SCRIPT_OPS *ops;
  CTUI_WM_SCRIPT_UI ui;
} CTUI_WM_SCRIPTS_SLOT;

/* url is an author's [[html]] block on Wikidot:
 * https://SITE.wdfiles.com/local--html/PAGE/HASH/HOST/ (the wiki's
 * /PAGE/html/HASH redirects there) */
int ctui_wm_scripts_wikidot_block(const char *url);
/* p judged (again once it shows another document, which drops the old
 * one's scripts): 1 if it waits for the user's word */
int ctui_wm_scripts_slot_judge(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p);
/* the word on a waiting one: yes -- p parsed again as scripted, its
 * scripts opened on ops' engine and run (their dialogs ui's) -- or not */
void ctui_wm_scripts_slot_decide(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p,
                                 int yes, const CTUI_WM_SCRIPT_OPS *ops,
                                 const CTUI_WM_SCRIPT_UI *ui);
/* their timers fired (how many into *fired), started over on a new tree
 * when p was parsed again: ms until the next was due, -1 none. A
 * script's dialog runs the app's loop inside this (and decide()): slot
 * and p may be gone by the time it returns -- their owner checks */
long ctui_wm_scripts_slot_tick(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p,
                               long long now_ms, int *fired);
/* its scripts closed, the slot zeroed */
void ctui_wm_scripts_slot_drop(CTUI_WM_SCRIPTS_SLOT *slot);

#endif
