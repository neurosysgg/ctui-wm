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
/* the site the question's about ("": the blocks) */
/* a page a script opened, shown once it returned */
/* the page a script's form waits in to be sent (PAGE_POST), asked about
 * once it returned */

/* the top page's own are its tab's (ui->tab->scripts; a block opened as a
 * page: the text tier's frames are links to them). A tab not shown has
 * its scripts paused: their timers fire once it's shown again */

static long long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* their own clock: a timer of theirs due in 10 ms fires then, not on the
 * app's next tick (TICK_MS) -- one ctui timer, set for the soonest, and
 * for a moment after a fetch came (a linked script they wait for) */

static void clock_stop(WEB_UI *ui) {
  if (ui->sc.clock) {
    ctui_timer_cancel(ui->sc.clock);
    ui->sc.clock = NULL;
  }
}

static int on_clock(CTUI_WIDGET *self, CTUI_EVENT *event) {
  WEB_UI *ui = self->widget_data;
  (void)event;
  clock_stop(ui); /* once: set again for the next one */

  return ctui_wm_web_br_scripts_tick(ui);
}

/* the clock set for ms from now, unless it goes sooner already; at least
 * 1 ms: one set at 0 inside ctui's timer pass would fire in that pass */
static void clock_at(WEB_UI *ui, long ms) {
  long long now = now_ms();
  ms = ms < 1 ? 1 : ms;

  if (ui->sc.clock && ui->sc.clock_due <= now + ms) {
    return;
  }

  clock_stop(ui);
  ui->sc.clock = ctui_timer_register((int)ms, &ui->status_w, on_clock);
  ui->sc.clock_due = now + ms;
}

/* the clock set for their soonest timer */
static void clock_set(WEB_UI *ui) {
  long long now = now_ms();
  long page_ms = ctui_wm_scripts_slot_next_ms(&ui->tab->scripts, now);
  long frames_ms = ctui_wm_iframes_scripts_next_ms(&ui->wv->iframes, now);
  long next = page_ms < 0                            ? frames_ms
              : frames_ms < 0 || page_ms < frames_ms ? page_ms
                                                     : frames_ms;

  if (next >= 0) {
    clock_at(ui, next);
  }
}

void ctui_wm_web_br_scripts_fetched(WEB_UI *ui) {
  if (ctui_wm_scripts_slot_running(&ui->tab->scripts) ||
      ctui_wm_iframes_scripts_running(&ui->wv->iframes)) {
    clock_at(ui, 0);
  }
}

/* the engine (plugins/qjs: quickjs-ng, ~1 MB), loaded the first time a
 * page's scripts may run; NULL if it can't be */
static const CTUI_WM_SCRIPT_OPS *engine(WEB_UI *ui) {
  if (!ui->sc.tried) {
    ui->sc.tried = 1;
    char err[256];
    const CTUI_WM_PLUGIN *plugin =
        ctui_wm_plugin_load("qjs", NULL, err, sizeof err);

    ui->sc.ops = plugin ? plugin->script : NULL;
    if (!ui->sc.ops) {
      ctui_wm_web_br_status(ui, 1, "scripts can't run: %s",
                            plugin ? "qjs.so has no script slot" : err);
    }
  }

  return ui->sc.ops;
}

/* --- the boxes a script waits on --- */

/* the box open, the run loop run until it's answered: the button picked,
 * -1 cancelled (or the app quit meanwhile) */
static int wait_box(WEB_UI *ui, int kind, const char *title, const char *text,
                    const char *b0, const char *b1, int entry) {
  ui->dlg = (CTUI_DIALOG){.title = title,
                          .text = text,
                          .buttons = {b0, b1},
                          .button_count = b1 ? 2 : 1,
                          .progress = -1,
                          .entry = entry ? &ui->sc.entry : NULL,
                          .style = &ui->sh->style,
                          .open = 1};
  ui->sc.sdlg = kind;
  ui->sc.answered = 0;
  ui->sc.button = -1;
  int ok = ctui_app_run_until(&ui->app, ui->screen, 0, &ui->sc.answered);

  ui->sc.sdlg = SDLG_NONE;
  ui->dlg.open = 0;
  return ok ? ui->sc.button : -1;
}

/* the script's words, cut to the box's text */
static const char *says(WEB_UI *ui, const char *msg) {
  snprintf(ui->sc.sdlg_text, sizeof ui->sc.sdlg_text, "%s", msg);
  return ui->sc.sdlg_text;
}

static void ui_alert(void *ctx, const char *msg) {
  WEB_UI *ui = ctx;
  wait_box(ui, SDLG_ALERT, "The page says", says(ui, msg), "OK", NULL, 0);
}

static int ui_confirm(void *ctx, const char *msg) {
  WEB_UI *ui = ctx;
  return wait_box(ui, SDLG_CONFIRM, "The page asks", says(ui, msg), "OK",
                  "Cancel", 0) == 0;
}

static char *ui_prompt(void *ctx, const char *msg, const char *def) {
  WEB_UI *ui = ctx;
  ctui_entry_set(&ui->sc.entry, def ? def : "");
  int button = wait_box(ui, SDLG_PROMPT, "The page asks", says(ui, msg), "OK",
                        "Cancel", 1);

  return button == 0 ? strdup(ui->sc.entry_text) : NULL;
}

static void ui_go(void *ctx, const char *url) {
  WEB_UI *ui = ctx;
  free(ui->sc.go);
  ui->sc.go = strdup(url);
}

/* what a script copies (navigator.clipboard), while the user acts */
static void ui_copy(void *ctx, const char *text) {
  WEB_UI *ui = ctx;
  ctui_wm_web_br_copy(ui, text);
}

/* a form a script sent by POST: asked about once the script returned */
static void ui_post(void *ctx, CTUI_WM_PAGE *page) {
  WEB_UI *ui = ctx;
  ui->sc.post = page;
}

/* window.open while the user acts: a new tab, shown */
static void ui_open(void *ctx, const char *url) {
  WEB_UI *ui = ctx;
  ctui_wm_web_br_tab_later(ui, url, 1, "");
}

/* the boxes and acts scripts ask for (the browser's ui_init()) */
void ctui_wm_web_br_scripts_ui(WEB_UI *ui) {
  ui->sc.ui = (CTUI_WM_SCRIPT_UI){.alert = ui_alert,
                                  .confirm = ui_confirm,
                                  .prompt = ui_prompt,
                                  .go = ui_go,
                                  .copy = ui_copy,
                                  .post = ui_post,
                                  .open = ui_open,
                                  .ctx = ui,
                                  .storage = &ui->sc.storage};
}

/* the top page shown as the source's (a wiki's article from its API)
 * fetched again as its own page, its scripts let: once per URL (resolve
 * keeps to the source if the site's decision didn't come through) */
static void real_page(WEB_UI *ui) {
  const char *page_url = ui->wv->page.cur.url;
  if (!page_url || !strcmp(ui->sc.real_last, page_url)) {
    return;
  }

  snprintf(ui->sc.real_last, sizeof ui->sc.real_last, "%s", page_url);
  ctui_wm_page_reload(&ui->wv->page);
}

/* the top page's and its frames' that wait on site ("": the blocks) let
 * run or not */
static void decide(WEB_UI *ui, const char *site, int yes) {
  const CTUI_WM_SCRIPT_OPS *ops = yes ? engine(ui) : NULL;
  const char *top = ctui_wm_scripts_slot_asks(&ui->tab->scripts);

  if (ui->tab->scripts.are == CTUI_WM_SCRIPTS_WAITING &&
      (site[0] ? top && !strcmp(top, site) : !top)) {
    int real = ui->tab->scripts.real;
    ctui_wm_scripts_slot_decide(&ui->tab->scripts, &ui->wv->page, yes, ops,
                                &ui->sc.ui);

    if (yes && real && ops) {
      real_page(ui);
    }
  }

  ctui_wm_iframes_scripts_decide(&ui->wv->iframes, site[0] ? site : NULL, yes,
                                 ops, &ui->sc.ui);
}

/* the question's buttons about a site */
enum { ASK_ALWAYS, ASK_THIS_TIME, ASK_NEVER, ASK_NOT_NOW };

int ctui_wm_web_br_scripts_dlg_done(WEB_UI *ui, int button) {
  if (ui->sc.sdlg == SDLG_NONE) {
    return 0;
  }

  if (ui->sc.sdlg == SDLG_ASK) {
    ui->sc.sdlg = SDLG_NONE;
    if (!ui->sc.ask_site[0]) {
      int yes = button == 0;
      decide(ui, "", yes);
      ctui_wm_web_br_status(ui, 0,
                            yes ? "the frames' scripts run"
                                : "the frames' scripts don't run");

      return 1;
    }

    static const int POLICY[] = {CTUI_WM_SCRIPT_SITE_ALLOW,
                                 CTUI_WM_SCRIPT_SITE_SESSION,
                                 CTUI_WM_SCRIPT_SITE_NEVER};
    if (button >= ASK_ALWAYS && button <= ASK_NEVER &&
        ctui_wm_scripts_sites_decide(&ui->sc.sites, ui->sc.ask_site,
                                     POLICY[button]) != 0) {
      ctui_wm_web_br_status(ui, 1, "scripts: the decision couldn't be written");
    }

    int yes = button == ASK_ALWAYS || button == ASK_THIS_TIME;
    decide(ui, ui->sc.ask_site, yes);

    if (button == ASK_NEVER) {
      ctui_wm_web_br_status(ui, 0,
                            "%s: scripts never run (ctui-web scripts "
                            "forget %s)",
                            ui->sc.ask_site, ui->sc.ask_site);
    }

    else if (!yes) {
      ctui_wm_web_br_status(ui, 0, "%s: scripts not run this time",
                            ui->sc.ask_site);
    }

    return 1;
  }

  ui->sc.button = button;
  ui->sc.answered = 1;
  return 1;
}

/* --- asking, and the clock --- */

/* the question about site's scripts ("": the blocks', `block_count` of them) */
static void ask(WEB_UI *ui, const char *site, int block_count) {
  snprintf(ui->sc.ask_site, sizeof ui->sc.ask_site, "%s", site);
  if (site[0]) {
    snprintf(ui->sc.sdlg_text, sizeof ui->sc.sdlg_text,
             "%s's pages have scripts. Run them? Only the page's own and "
             "%s's scripts run (other sites' are refused), their storage "
             "kept for this session only. \"This time\" lasts until "
             "ctui-web quits; Always and Never are kept (ctui-web "
             "scripts).",
             site, site);
    ui->dlg =
        (CTUI_DIALOG){.title = "Scripts",
                      .text = ui->sc.sdlg_text,
                      .buttons = {"Always", "This time", "Never", "Not now"},
                      .button_count = 4,
                      .focus = ASK_NOT_NOW,
                      .progress = -1,
                      .style = &ui->sh->style,
                      .open = 1};
  }

  else {
    /* asked each time a page shows them (the user's call, session 145) */
    snprintf(ui->sc.sdlg_text, sizeof ui->sc.sdlg_text,
             "This page has %d part%s with scripts of %s own, written by "
             "the page's authors (Wikidot [[html]] blocks: only the wiki's "
             "own files fetched, storage for this session only). Run them "
             "this time?",
             block_count, block_count == 1 ? "" : "s",
             block_count == 1 ? "its" : "their");
    ui->dlg = (CTUI_DIALOG){.title = "Scripts",
                            .text = ui->sc.sdlg_text,
                            .buttons = {"Run", "Not now"},
                            .button_count = 2,
                            .focus = 1,
                            .progress = -1,
                            .style = &ui->sh->style,
                            .open = 1};
  }

  ui->sc.sdlg = SDLG_ASK;
}

int ctui_wm_web_br_scripts_tick(WEB_UI *ui) {
  if (ui->sc.sdlg != SDLG_NONE) {
    return 0; /* a box of ours is open: nothing into the scripts meanwhile */
  }

  if (ui->sc.go) {
    char *url = ui->sc.go;
    ui->sc.go = NULL;
    ui->sc.post = NULL;
    ctui_wm_web_br_go(ui, url);
    free(url);

    return 1;
  }

  if (ui->sc.post) {
    /* the page shown (a frame's that went meanwhile: dropped) */
    CTUI_WM_PAGE *page = ui->sc.post;
    ui->sc.post = NULL;

    if (page == ctui_wm_web_br_pg(ui) || page == &ui->wv->page) {
      ctui_wm_web_br_post_ask(ui, page);
      return 1;
    }
  }

  int count = ctui_wm_iframes_scripts_waiting(&ui->wv->iframes, &ui->sc.sites) +
              ctui_wm_scripts_slot_judge(&ui->tab->scripts, &ui->wv->page, NULL,
                                         &ui->sc.sites);
  int changed = 0;

  if (ctui_wm_scripts_slot_allowed(&ui->tab->scripts) ||
      ctui_wm_iframes_scripts_allowed(&ui->wv->iframes)) {
    /* their site's decided already: run without a word (the top page's
     * first, which shows it whole: its frames are made again) */
    const CTUI_WM_SCRIPT_OPS *ops = engine(ui);
    if (ctui_wm_scripts_slot_allowed(&ui->tab->scripts)) {
      int real = ui->tab->scripts.real;
      ctui_wm_scripts_slot_decide(&ui->tab->scripts, &ui->wv->page, ops != NULL,
                                  ops, &ui->sc.ui);

      if (real && ops) {
        real_page(ui);
      }
    }

    ctui_wm_iframes_scripts_start(&ui->wv->iframes, ops, &ui->sc.ui);
    changed = 1;
  }

  if (count && !ui->dlg.open && !ui->editing) {
    const char *site = ctui_wm_scripts_slot_asks(&ui->tab->scripts);
    site = site ? site : ctui_wm_iframes_scripts_asks(&ui->wv->iframes);
    ask(ui, site ? site : "", count);

    return 1;
  }

  /* the terminal resized (the view's settled on its new size) */
  if (ui->wv->vp_cols != ui->sc.vp_cols || ui->wv->vp_rows != ui->sc.vp_rows) {
    int was = ui->sc.vp_cols;
    ui->sc.vp_cols = ui->wv->vp_cols;
    ui->sc.vp_rows = ui->wv->vp_rows;

    if (was) {
      ctui_wm_scripts_slot_resized(&ui->tab->scripts);
      ctui_wm_iframes_scripts_resized(&ui->wv->iframes);
    }
  }

  int fired = 0;
  int ran;
  int refused;
  long long now = now_ms();

  ctui_wm_scripts_slot_tick(&ui->tab->scripts, &ui->wv->page, now, &fired);
  ctui_wm_iframes_scripts_tick(&ui->wv->iframes, now, &fired);

  if (ctui_wm_scripts_slot_done(&ui->tab->scripts, &ran, &refused)) {
    ctui_wm_web_br_status(ui, 0, "scripts: %d run, %d refused%s", ran, refused,
                          refused ? " (F12: which)" : "");
  }

  clock_set(ui);
  return fired > 0 || changed;
}

void ctui_wm_web_br_reader(WEB_UI *ui, CTUI_WM_PAGE *page) {
  if (page == &ui->wv->page &&
      ctui_wm_scripts_slot_reader(&ui->tab->scripts, page)) {
    ctui_wm_web_br_status(ui, 0,
                          ui->tab->scripts.are == CTUI_WM_SCRIPTS_PAUSED
                              ? "reader mode: the page's content, its "
                                "scripts stopped"
                              : "the whole page, its scripts run");
    if (ui->tab->scripts.are == CTUI_WM_SCRIPTS_ALLOWED) {
      const CTUI_WM_SCRIPT_OPS *ops = engine(ui);
      ctui_wm_scripts_slot_decide(&ui->tab->scripts, page, ops != NULL, ops,
                                  &ui->sc.ui);
    }

    return;
  }

  ctui_wm_page_set_reader(page, !page->reader);
  ctui_wm_web_br_status(ui, 0,
                        page->reader ? "reader mode: the page's content"
                                     : "the whole page");
}

/* the subscribed filter lists being fetched (those due at the start) */

void ctui_wm_web_br_scripts_init(WEB_UI *ui, CTUI_WM_FETCH *fetch) {
  char path[4096];
  ctui_wm_scripts_sites_open(
      &ui->sc.sites,
      ctui_wm_cookies_path("script-sites", path, sizeof path) == 0 ? path
                                                                   : NULL);

  if (ctui_wm_cookies_path("filters", path, sizeof path) != 0) {
    ctui_wm_filter_open(&ui->sc.filters, NULL);
    return;
  }

  ctui_wm_filter_open(&ui->sc.filters, path);
  *strrchr(path, '/') = '\0';
  ui->sc.lists =
      ctui_wm_filter_update_start(fetch, path, 0, (long long)time(NULL));
}

int ctui_wm_web_br_filters_off(WEB_UI *ui) {
  const char *page_url = ui->wv->page.cur.url;
  return page_url && !ui->wv->page.shows_blocked &&
         ctui_wm_filter_trusted(ctui_wm_filter_app(&ui->sc.filters), page_url);
}

/* url's site trusted (on) or not in the user's file, the filters read
 * again: 0, or -1 (said in the status line) */
static int trust(WEB_UI *ui, const char *url, int on) {
  char path[4096];
  char site[128];

  if (ctui_wm_cookies_url_site(url, site, sizeof site) != 0 ||
      ctui_wm_cookies_path("filters", path, sizeof path) != 0) {
    ctui_wm_web_br_status(ui, 1, "this page has no site to trust");
    return -1;
  }

  if (ctui_wm_filter_trust(path, site, on) != 0) {
    ctui_wm_web_br_status(ui, 1, "%s: the filters file can't be written", path);
    return -1;
  }

  ctui_wm_filter_open(&ui->sc.filters, path);
  if (!on && ctui_wm_filter_trusted(ctui_wm_filter_app(&ui->sc.filters), url)) {
    ctui_wm_web_br_status(ui, 1,
                          "%s: a subscribed list trusts it (not yours to "
                          "undo here)",
                          site);
    return 0;
  }

  ctui_wm_web_br_status(ui, 0,
                        on ? "%s trusted: the filter lists do nothing on "
                             "it (F turns them on again)"
                           : "%s: the filter lists on again",
                        site);
  return 0;
}

int ctui_wm_web_br_trust_url(void *ctx, const char *url) {
  WEB_UI *ui = ctx;
  return trust(ui, url, 1);
}

void ctui_wm_web_br_filters_toggle(WEB_UI *ui) {
  CTUI_WM_PAGE *page = &ui->wv->page;
  if (!page->cur.url || strncasecmp(page->cur.url, "http", 4)) {
    ctui_wm_web_br_status(ui, 1, "not a web page: no filters to turn off");
    return;
  }

  if (trust(ui, page->cur.url, !ctui_wm_web_br_filters_off(ui)) == 0) {
    ctui_wm_page_reload(page);
  }
}

int ctui_wm_web_br_filters_take(WEB_UI *ui, CTUI_WM_FETCHED *fetched) {
  if (!ctui_wm_filter_update_take(ui->sc.lists, fetched)) {
    return 0;
  }

  int kept;
  if (ctui_wm_filter_update_done(ui->sc.lists, &kept, NULL)) {
    ctui_wm_filter_update_free(ui->sc.lists);
    ui->sc.lists = NULL;
    char path[4096];

    if (kept && ctui_wm_cookies_path("filters", path, sizeof path) == 0) {
      /* what comes next is judged by them; what's shown stays */
      ctui_wm_filter_open(&ui->sc.filters, path);
    }
  }

  return 1;
}

int ctui_wm_web_br_scripts_can_back(WEB_UI *ui) {
  return ctui_wm_scripts_slot_can_back(&ui->tab->scripts);
}

int ctui_wm_web_br_scripts_back(WEB_UI *ui) {
  return ctui_wm_scripts_slot_back(&ui->tab->scripts);
}

void ctui_wm_web_br_scripts_away(WEB_UI *ui) {
  ui->sc.post = NULL;
  free(ui->sc.go);
  ui->sc.go = NULL;
  clock_stop(ui);
}

void ctui_wm_web_br_scripts_free(WEB_UI *ui) {
  ctui_wm_filter_update_free(ui->sc.lists);
  ui->sc.lists = NULL;
  ui->sc.post = NULL;
  ctui_wm_scripts_sites_close(&ui->sc.sites);
  ctui_wm_filter_close(&ui->sc.filters);
  clock_stop(ui);
  free(ui->sc.go);
  ui->sc.go = NULL;
  ctui_wm_scripts_storage_clear(&ui->sc.storage);
}
