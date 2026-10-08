/* ctui-web's page scripts (web v2 set 4, js-subset j1a;
 * browser_internal.h): asked every time a page shows the SCP wiki's
 * authors' [[html]] blocks (webview/iframes.h), once per site for an
 * ordinary page (its answer kept in script-sites, or for the session) --
 * run on
 * plugins/qjs (loaded the first time they may run), their alert /
 * confirm / prompt as boxes the script waits on (ctui's run loop runs
 * meanwhile: ctui_app_run_until()), a page they open shown after they
 * return, their timers on a clock of their own. */
#define _GNU_SOURCE

#include "browser_internal.h"

#include "web/filter.h"
#include "webview/iframes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* a box of ours open: the question (ASK), or a script waiting on its
 * dialog (ALERT, CONFIRM, PROMPT) */
enum { SDLG_NONE, SDLG_ASK, SDLG_ALERT, SDLG_CONFIRM, SDLG_PROMPT };
static int g_sdlg;
static volatile int g_answered;
static int g_button; /* the one picked, -1 cancelled */
static char g_sdlg_text[1024];
/* the site the question's about ("": the blocks) */
static char g_ask_site[128];
static char g_entry_text[1024];
static CTUI_ENTRY g_entry = {.buf = g_entry_text, .cap = sizeof g_entry_text};
/* a page a script opened, shown once it returned */
static char *g_go;
/* the page a script's form waits in to be sent (PAGE_POST), asked about
 * once it returned */
static CTUI_WM_PAGE *g_post;

/* the top page's own are its tab's (g_tab->scripts; a block opened as a
 * page: the text tier's frames are links to them). A tab not shown has
 * its scripts paused: their timers fire once it's shown again */

static long long now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* their own clock: a timer of theirs due in 10 ms fires then, not on the
 * app's next tick (TICK_MS) -- one ctui timer, set for the soonest, and
 * for a moment after a fetch came (a linked script they wait for) */
static CTUI_TIMER *g_clock;
static long long g_clock_due;

static void clock_stop(void) {
  if (g_clock) {
    ctui_timer_cancel(g_clock);
    g_clock = NULL;
  }
}

static int on_clock(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  clock_stop(); /* once: set again for the next one */
  return ctui_wm_web_br_scripts_tick();
}

/* the clock set for ms from now, unless it goes sooner already; at least
 * 1 ms: one set at 0 inside ctui's timer pass would fire in that pass */
static void clock_at(long ms) {
  long long now = now_ms();
  ms = ms < 1 ? 1 : ms;
  if (g_clock && g_clock_due <= now + ms) {
    return;
  }
  clock_stop();
  g_clock = ctui_timer_register((int)ms, &g_status_w, on_clock);
  g_clock_due = now + ms;
}

/* the clock set for their soonest timer */
static void clock_set(void) {
  long long now = now_ms();
  long a = ctui_wm_scripts_slot_next_ms(&g_tab->scripts, now);
  long b = ctui_wm_iframes_scripts_next_ms(now);
  long next = a < 0 ? b : b < 0 || a < b ? a : b;
  if (next >= 0) {
    clock_at(next);
  }
}

void ctui_wm_web_br_scripts_fetched(void) {
  if (ctui_wm_scripts_slot_running(&g_tab->scripts) ||
      ctui_wm_iframes_scripts_running()) {
    clock_at(0);
  }
}

/* the engine (plugins/qjs: quickjs-ng, ~1 MB), loaded the first time a
 * page's scripts may run; NULL if it can't be */
static const CTUI_WM_SCRIPT_OPS *engine(void) {
  static const CTUI_WM_SCRIPT_OPS *ops;
  static int tried;
  if (!tried) {
    tried = 1;
    char err[256];
    const CTUI_WM_PLUGIN *q = ctui_wm_plugin_load("qjs", NULL, err, sizeof err);
    ops = q ? q->script : NULL;
    if (!ops) {
      ctui_wm_web_br_status(1, "scripts can't run: %s",
                            q ? "qjs.so has no script slot" : err);
    }
  }
  return ops;
}

/* --- the boxes a script waits on --- */

/* the box open, the run loop run until it's answered: the button picked,
 * -1 cancelled (or the app quit meanwhile) */
static int wait_box(int kind, const char *title, const char *text,
                    const char *b0, const char *b1, int entry) {
  g_dlg = (CTUI_DIALOG){.title = title,
                        .text = text,
                        .buttons = {b0, b1},
                        .button_count = b1 ? 2 : 1,
                        .progress = -1,
                        .entry = entry ? &g_entry : NULL,
                        .style = &g_sh->style,
                        .open = 1};
  g_sdlg = kind;
  g_answered = 0;
  g_button = -1;
  int ok = ctui_app_run_until(&g_app, g_screen, 0, &g_answered);
  g_sdlg = SDLG_NONE;
  g_dlg.open = 0;
  return ok ? g_button : -1;
}

/* the script's words, cut to the box's text */
static const char *says(const char *msg) {
  snprintf(g_sdlg_text, sizeof g_sdlg_text, "%s", msg);
  return g_sdlg_text;
}

static void ui_alert(void *ctx, const char *msg) {
  (void)ctx;
  wait_box(SDLG_ALERT, "The page says", says(msg), "OK", NULL, 0);
}

static int ui_confirm(void *ctx, const char *msg) {
  (void)ctx;
  return wait_box(SDLG_CONFIRM, "The page asks", says(msg), "OK", "Cancel",
                  0) == 0;
}

static char *ui_prompt(void *ctx, const char *msg, const char *def) {
  (void)ctx;
  ctui_entry_set(&g_entry, def ? def : "");
  int b = wait_box(SDLG_PROMPT, "The page asks", says(msg), "OK", "Cancel", 1);
  return b == 0 ? strdup(g_entry_text) : NULL;
}

static void ui_go(void *ctx, const char *url) {
  (void)ctx;
  free(g_go);
  g_go = strdup(url);
}

/* what a script copies (navigator.clipboard), while the user acts */
static void ui_copy(void *ctx, const char *text) {
  (void)ctx;
  ctui_wm_web_br_copy(text);
}

/* a form a script sent by POST: asked about once the script returned */
static void ui_post(void *ctx, CTUI_WM_PAGE *p) {
  (void)ctx;
  g_post = p;
}

/* window.open while the user acts: a new tab, shown */
static void ui_open(void *ctx, const char *url) {
  (void)ctx;
  ctui_wm_web_br_tab_later(url, 1, "");
}

static const CTUI_WM_SCRIPT_UI UI = {.alert = ui_alert,
                                     .confirm = ui_confirm,
                                     .prompt = ui_prompt,
                                     .go = ui_go,
                                     .copy = ui_copy,
                                     .post = ui_post,
                                     .open = ui_open};

/* the top page shown as the source's (a wiki's article from its API)
 * fetched again as its own page, its scripts let: once per URL (resolve
 * keeps to the source if the site's decision didn't come through) */
static void real_page(void) {
  static char last[4096];
  const char *u = g_wv->page.cur.url;
  if (!u || !strcmp(last, u)) {
    return;
  }
  snprintf(last, sizeof last, "%s", u);
  ctui_wm_page_reload(&g_wv->page);
}

/* the top page's and its frames' that wait on site ("": the blocks) let
 * run or not */
static void decide(const char *site, int yes) {
  const CTUI_WM_SCRIPT_OPS *ops = yes ? engine() : NULL;
  const char *top = ctui_wm_scripts_slot_asks(&g_tab->scripts);
  if (g_tab->scripts.are == CTUI_WM_SCRIPTS_WAITING &&
      (site[0] ? top && !strcmp(top, site) : !top)) {
    int real = g_tab->scripts.real;
    ctui_wm_scripts_slot_decide(&g_tab->scripts, &g_wv->page, yes, ops, &UI);
    if (yes && real && ops) {
      real_page();
    }
  }
  ctui_wm_iframes_scripts_decide(site[0] ? site : NULL, yes, ops, &UI);
}

/* the question's buttons about a site */
enum { ASK_ALWAYS, ASK_THIS_TIME, ASK_NEVER, ASK_NOT_NOW };

int ctui_wm_web_br_scripts_dlg_done(int button) {
  if (g_sdlg == SDLG_NONE) {
    return 0;
  }
  if (g_sdlg == SDLG_ASK) {
    g_sdlg = SDLG_NONE;
    if (!g_ask_site[0]) {
      int yes = button == 0;
      decide("", yes);
      ctui_wm_web_br_status(0, yes ? "the frames' scripts run"
                                   : "the frames' scripts don't run");
      return 1;
    }
    static const int POLICY[] = {CTUI_WM_SCRIPT_SITE_ALLOW,
                                 CTUI_WM_SCRIPT_SITE_SESSION,
                                 CTUI_WM_SCRIPT_SITE_NEVER};
    if (button >= ASK_ALWAYS && button <= ASK_NEVER &&
        ctui_wm_scripts_sites_decide(g_ask_site, POLICY[button]) != 0) {
      ctui_wm_web_br_status(1, "scripts: the decision couldn't be written");
    }
    int yes = button == ASK_ALWAYS || button == ASK_THIS_TIME;
    decide(g_ask_site, yes);
    if (button == ASK_NEVER) {
      ctui_wm_web_br_status(0,
                            "%s: scripts never run (ctui-web scripts "
                            "forget %s)",
                            g_ask_site, g_ask_site);
    } else if (!yes) {
      ctui_wm_web_br_status(0, "%s: scripts not run this time", g_ask_site);
    }
    return 1;
  }
  g_button = button;
  g_answered = 1;
  return 1;
}

/* --- asking, and the clock --- */

/* the question about site's scripts ("": the blocks', n of them) */
static void ask(const char *site, int n) {
  snprintf(g_ask_site, sizeof g_ask_site, "%s", site);
  if (site[0]) {
    snprintf(g_sdlg_text, sizeof g_sdlg_text,
             "%s's pages have scripts. Run them? Only the page's own and "
             "%s's scripts run (other sites' are refused), their storage "
             "kept for this session only. \"This time\" lasts until "
             "ctui-web quits; Always and Never are kept (ctui-web "
             "scripts).",
             site, site);
    g_dlg =
        (CTUI_DIALOG){.title = "Scripts",
                      .text = g_sdlg_text,
                      .buttons = {"Always", "This time", "Never", "Not now"},
                      .button_count = 4,
                      .focus = ASK_NOT_NOW,
                      .progress = -1,
                      .style = &g_sh->style,
                      .open = 1};
  } else {
    /* asked each time a page shows them (the user's call, session 145) */
    snprintf(g_sdlg_text, sizeof g_sdlg_text,
             "This page has %d part%s with scripts of %s own, written by "
             "the page's authors (Wikidot [[html]] blocks: only the wiki's "
             "own files fetched, storage for this session only). Run them "
             "this time?",
             n, n == 1 ? "" : "s", n == 1 ? "its" : "their");
    g_dlg = (CTUI_DIALOG){.title = "Scripts",
                          .text = g_sdlg_text,
                          .buttons = {"Run", "Not now"},
                          .button_count = 2,
                          .focus = 1,
                          .progress = -1,
                          .style = &g_sh->style,
                          .open = 1};
  }
  g_sdlg = SDLG_ASK;
}

int ctui_wm_web_br_scripts_tick(void) {
  if (g_sdlg != SDLG_NONE) {
    return 0; /* a box of ours is open: nothing into the scripts meanwhile */
  }
  if (g_go) {
    char *u = g_go;
    g_go = NULL;
    g_post = NULL;
    ctui_wm_web_br_go(u);
    free(u);
    return 1;
  }
  if (g_post) {
    /* the page shown (a frame's that went meanwhile: dropped) */
    CTUI_WM_PAGE *p = g_post;
    g_post = NULL;
    if (p == ctui_wm_web_br_pg() || p == &g_wv->page) {
      ctui_wm_web_br_post_ask(p);
      return 1;
    }
  }
  int n = ctui_wm_iframes_scripts_waiting() +
          ctui_wm_scripts_slot_judge(&g_tab->scripts, &g_wv->page, NULL);
  int changed = 0;
  if (ctui_wm_scripts_slot_allowed(&g_tab->scripts) ||
      ctui_wm_iframes_scripts_allowed()) {
    /* their site's decided already: run without a word (the top page's
     * first, which shows it whole: its frames are made again) */
    const CTUI_WM_SCRIPT_OPS *ops = engine();
    if (ctui_wm_scripts_slot_allowed(&g_tab->scripts)) {
      int real = g_tab->scripts.real;
      ctui_wm_scripts_slot_decide(&g_tab->scripts, &g_wv->page, ops != NULL,
                                  ops, &UI);
      if (real && ops) {
        real_page();
      }
    }
    ctui_wm_iframes_scripts_start(ops, &UI);
    changed = 1;
  }
  if (n && !g_dlg.open && !g_editing) {
    const char *site = ctui_wm_scripts_slot_asks(&g_tab->scripts);
    site = site ? site : ctui_wm_iframes_scripts_asks();
    ask(site ? site : "", n);
    return 1;
  }
  /* the terminal resized (the view's settled on its new size) */
  static int cols, rows;
  if (g_wv->vp_cols != cols || g_wv->vp_rows != rows) {
    int was = cols;
    cols = g_wv->vp_cols;
    rows = g_wv->vp_rows;
    if (was) {
      ctui_wm_scripts_slot_resized(&g_tab->scripts);
      ctui_wm_iframes_scripts_resized();
    }
  }
  int fired = 0, ran, refused;
  long long now = now_ms();
  ctui_wm_scripts_slot_tick(&g_tab->scripts, &g_wv->page, now, &fired);
  ctui_wm_iframes_scripts_tick(now, &fired);
  if (ctui_wm_scripts_slot_done(&g_tab->scripts, &ran, &refused)) {
    ctui_wm_web_br_status(0, "scripts: %d run, %d refused%s", ran, refused,
                          refused ? " (F12: which)" : "");
  }
  clock_set();
  return fired > 0 || changed;
}

void ctui_wm_web_br_reader(CTUI_WM_PAGE *p) {
  if (p == &g_wv->page && ctui_wm_scripts_slot_reader(&g_tab->scripts, p)) {
    ctui_wm_web_br_status(0, g_tab->scripts.are == CTUI_WM_SCRIPTS_PAUSED
                                 ? "reader mode: the page's content, its "
                                   "scripts stopped"
                                 : "the whole page, its scripts run");
    if (g_tab->scripts.are == CTUI_WM_SCRIPTS_ALLOWED) {
      const CTUI_WM_SCRIPT_OPS *ops = engine();
      ctui_wm_scripts_slot_decide(&g_tab->scripts, p, ops != NULL, ops, &UI);
    }
    return;
  }
  ctui_wm_page_set_reader(p, !p->reader);
  ctui_wm_web_br_status(0, p->reader ? "reader mode: the page's content"
                                     : "the whole page");
}

/* the subscribed filter lists being fetched (those due at the start) */
static CTUI_WM_FILTER_UPDATE *g_lists;

void ctui_wm_web_br_scripts_init(CTUI_WM_FETCH *fx) {
  char path[4096];
  ctui_wm_scripts_sites_open(
      ctui_wm_cookies_path("script-sites", path, sizeof path) == 0 ? path
                                                                   : NULL);
  if (ctui_wm_cookies_path("filters", path, sizeof path) != 0) {
    ctui_wm_filter_open(NULL);
    return;
  }
  ctui_wm_filter_open(path);
  *strrchr(path, '/') = '\0';
  g_lists = ctui_wm_filter_update_start(fx, path, 0, (long long)time(NULL));
}

int ctui_wm_web_br_filters_off(void) {
  const char *u = g_wv->page.cur.url;
  return u && !g_wv->page.shows_blocked &&
         ctui_wm_filter_trusted(ctui_wm_filter_app(), u);
}

/* url's site trusted (on) or not in the user's file, the filters read
 * again: 0, or -1 (said in the status line) */
static int trust(const char *url, int on) {
  char path[4096], site[128];
  if (ctui_wm_cookies_url_site(url, site, sizeof site) != 0 ||
      ctui_wm_cookies_path("filters", path, sizeof path) != 0) {
    ctui_wm_web_br_status(1, "this page has no site to trust");
    return -1;
  }
  if (ctui_wm_filter_trust(path, site, on) != 0) {
    ctui_wm_web_br_status(1, "%s: the filters file can't be written", path);
    return -1;
  }
  ctui_wm_filter_open(path);
  if (!on && ctui_wm_filter_trusted(ctui_wm_filter_app(), url)) {
    ctui_wm_web_br_status(1,
                          "%s: a subscribed list trusts it (not yours to "
                          "undo here)",
                          site);
    return 0;
  }
  ctui_wm_web_br_status(0,
                        on ? "%s trusted: the filter lists do nothing on "
                             "it (F turns them on again)"
                           : "%s: the filter lists on again",
                        site);
  return 0;
}

int ctui_wm_web_br_trust_url(void *ctx, const char *url) {
  (void)ctx;
  return trust(url, 1);
}

void ctui_wm_web_br_filters_toggle(void) {
  CTUI_WM_PAGE *p = &g_wv->page;
  if (!p->cur.url || strncasecmp(p->cur.url, "http", 4)) {
    ctui_wm_web_br_status(1, "not a web page: no filters to turn off");
    return;
  }
  if (trust(p->cur.url, !ctui_wm_web_br_filters_off()) == 0) {
    ctui_wm_page_reload(p);
  }
}

int ctui_wm_web_br_filters_take(CTUI_WM_FETCHED *r) {
  if (!ctui_wm_filter_update_take(g_lists, r)) {
    return 0;
  }
  int kept;
  if (ctui_wm_filter_update_done(g_lists, &kept, NULL)) {
    ctui_wm_filter_update_free(g_lists);
    g_lists = NULL;
    char path[4096];
    if (kept && ctui_wm_cookies_path("filters", path, sizeof path) == 0) {
      /* what comes next is judged by them; what's shown stays */
      ctui_wm_filter_open(path);
    }
  }
  return 1;
}

int ctui_wm_web_br_scripts_can_back(void) {
  return ctui_wm_scripts_slot_can_back(&g_tab->scripts);
}

int ctui_wm_web_br_scripts_back(void) {
  return ctui_wm_scripts_slot_back(&g_tab->scripts);
}

void ctui_wm_web_br_scripts_away(void) {
  g_post = NULL;
  free(g_go);
  g_go = NULL;
  clock_stop();
}

void ctui_wm_web_br_scripts_free(void) {
  ctui_wm_filter_update_free(g_lists);
  g_lists = NULL;
  g_post = NULL;
  ctui_wm_scripts_sites_close();
  ctui_wm_filter_close();
  clock_stop();
  free(g_go);
  g_go = NULL;
  ctui_wm_scripts_storage_clear();
}
