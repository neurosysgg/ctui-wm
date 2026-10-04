/* ctui-web's page scripts (web v2 set 4; browser_internal.h): asked
 * every time a page shows frames with scripts of their own -- for now only
 * the SCP wiki's authors' [[html]] blocks (webview/iframes.h) -- run on
 * plugins/qjs (loaded the first time they may run), their alert /
 * confirm / prompt as boxes the script waits on (ctui's run loop runs
 * meanwhile: ctui_app_run_until()), a page they open shown after they
 * return, their timers on a clock of their own. */
#define _GNU_SOURCE

#include "browser_internal.h"

#include "webview/iframes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* a box of ours open: the question (ASK), or a script waiting on its
 * dialog (ALERT, CONFIRM, PROMPT) */
enum { SDLG_NONE, SDLG_ASK, SDLG_ALERT, SDLG_CONFIRM, SDLG_PROMPT };
static int g_sdlg;
static volatile int g_answered;
static int g_button; /* the one picked, -1 cancelled */
static char g_sdlg_text[1024];
static char g_entry_text[1024];
static CTUI_ENTRY g_entry = {.buf = g_entry_text, .cap = sizeof g_entry_text};
/* a page a script opened, shown once it returned */
static char *g_go;

/* the top page's own (a block opened as a page: the text tier's frames are
 * links to them) */
static CTUI_WM_SCRIPTS_SLOT g_top;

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
  long a = ctui_wm_scripts_slot_next_ms(&g_top, now);
  long b = ctui_wm_iframes_scripts_next_ms(now);
  long next = a < 0 ? b : b < 0 || a < b ? a : b;
  if (next >= 0) {
    clock_at(next);
  }
}

void ctui_wm_web_br_scripts_fetched(void) {
  if (ctui_wm_scripts_slot_running(&g_top) ||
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

static const CTUI_WM_SCRIPT_UI UI = {
    .alert = ui_alert, .confirm = ui_confirm, .prompt = ui_prompt, .go = ui_go};

int ctui_wm_web_br_scripts_dlg_done(int button) {
  if (g_sdlg == SDLG_NONE) {
    return 0;
  }
  if (g_sdlg == SDLG_ASK) {
    g_sdlg = SDLG_NONE;
    int yes = button == 0;
    const CTUI_WM_SCRIPT_OPS *ops = yes ? engine() : NULL;
    ctui_wm_scripts_slot_decide(&g_top, &g_wv.page, yes, ops, &UI);
    ctui_wm_iframes_scripts_decide(yes, ops, &UI);
    ctui_wm_web_br_status(0, yes ? "the frames' scripts run"
                                 : "the frames' scripts don't run");
    return 1;
  }
  g_button = button;
  g_answered = 1;
  return 1;
}

/* --- asking, and the clock --- */

int ctui_wm_web_br_scripts_tick(void) {
  if (g_sdlg != SDLG_NONE) {
    return 0; /* a box of ours is open: nothing into the scripts meanwhile */
  }
  if (g_go) {
    char *u = g_go;
    g_go = NULL;
    ctui_wm_web_br_go(u);
    free(u);
    return 1;
  }
  int n = ctui_wm_iframes_scripts_waiting() +
          ctui_wm_scripts_slot_judge(&g_top, &g_wv.page);
  if (n && !g_dlg.open && !g_editing) {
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
    g_sdlg = SDLG_ASK;
    return 1;
  }
  int fired = 0;
  long long now = now_ms();
  ctui_wm_scripts_slot_tick(&g_top, &g_wv.page, now, &fired);
  ctui_wm_iframes_scripts_tick(now, &fired);
  clock_set();
  return fired > 0;
}

void ctui_wm_web_br_scripts_free(void) {
  clock_stop();
  ctui_wm_scripts_slot_drop(&g_top);
  free(g_go);
  g_go = NULL;
  ctui_wm_scripts_storage_clear();
}
