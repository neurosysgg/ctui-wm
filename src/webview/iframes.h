#ifndef CTUI_WM_APP_IFRAMES_H
#define CTUI_WM_APP_IFRAMES_H

#include "webview/panes.h"
#include "webview/scripts.h"

#include "web/fetch.h"
#include "web/page.h"

#include "ctui.h"

/* ctui-web's iframes (PLAN.md "Next", ctui-web v1): where frames are drawn
 * the page lays an <iframe> out as a box its size (the markup's
 * CMARKUP_IFRAME_BOX) and the page it names is a page of its own
 * drawn in that box, scrolling with the page round it. One that comes
 * back empty or fails (a player, a map, an ad: JavaScript's) goes back to
 * its link line, as do those past the first few. w / W and a click give
 * one the keys (its name in the status line); its links open in it, those
 * aimed elsewhere (_top, _blank, a name) in the top page. Only the top
 * page's: an iframe's own iframes are link lines. */

typedef struct {
  CTUI_WM_PANES_OPS ops;
  struct CTUI_WM_IFRAME *f;
  int n, focus; /* focus: -1 the page has the keys */
  /* frames made anew (drop()): a loop running a frame's scripts stops
   * when a dialog of theirs let the top page move on meanwhile */
  unsigned made;
  /* what they were made for: the top page's document, and whether it
   * was shown in reader mode (its iframes are others then: none, often) */
  const char *of_body, *of_url;
  int of_reader, of_scripted;
  /* the top page's address, kept: whose site its frames' scripts are
   * judged by */
  char top_url[4096];
} CTUI_WM_IFRAMES;

/* the top page's iframes' pages made like it (ops->setup), ops->top
 * opening a URL in its place; free: they're dropped (`iframes` can be synced
 * again) */
void ctui_wm_iframes_init(CTUI_WM_IFRAMES *iframes,
                          const CTUI_WM_PANES_OPS *ops);
void ctui_wm_iframes_free(CTUI_WM_IFRAMES *iframes);
/* what's drawn under the iframes (their pictures, controls) taken away,
 * the frames and their scripts kept: their view is hidden (another tab
 * shown) */
void ctui_wm_iframes_hide(CTUI_WM_IFRAMES *iframes);
/* each iframe's page restyled (ctui_wm_page_restyle(): @media changed) */
void ctui_wm_iframes_restyle(CTUI_WM_IFRAMES *iframes);

/* the pages made for top's document's iframes, when it shows another
 * document; those gone to their link lines marked in its document (laid
 * out again): call it before top is drawn. 1 if something changed */
int ctui_wm_iframes_sync(CTUI_WM_IFRAMES *iframes, CTUI_WM_PAGE *top);
/* drawn over top's boxes in self (top's widget, top drawn already) */
void ctui_wm_iframes_draw(CTUI_WM_IFRAMES *iframes, CTUI_WM_PAGE *top,
                          CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                          uint32_t paper, long long clock_ms);

/* the iframe with the keys and where it's drawn; NULL: the page has them */
CTUI_WM_PAGE *ctui_wm_iframes_focus(CTUI_WM_IFRAMES *iframes, CTUI_WIDGET **w);
/* the keys to the next iframe shown (dir 1) or the previous (-1), the
 * page between the last and the first; 0 if none is shown */
int ctui_wm_iframes_cycle(CTUI_WM_IFRAMES *iframes, int dir);
/* the iframe drawn at screen cell (row, col): its page and widget, NULL
 * if none; focus: it gets the keys (a click elsewhere gives them back) */
CTUI_WM_PAGE *ctui_wm_iframes_at(CTUI_WM_IFRAMES *iframes, int row, int col,
                                 CTUI_WIDGET **w, int focus);
/* the focused iframe's title (else its address) for the status line, ""
 * when the page has the keys */
const char *ctui_wm_iframes_name(const CTUI_WM_IFRAMES *iframes);

/* a fetch result that is an iframe's: 1 if taken (`fetched` freed), 0 if not */
int ctui_wm_iframes_take(CTUI_WM_IFRAMES *iframes, CTUI_WM_FETCHED *fetched);
/* their fetches as ctui_wm_page_loading()'s, added to *got, *total */
int ctui_wm_iframes_loading(CTUI_WM_IFRAMES *iframes, long long *got,
                            long long *total);
/* 1 if one shows something that moves (<blink>, <marquee>) */
int ctui_wm_iframes_moving(const CTUI_WM_IFRAMES *iframes);
/* every iframe's fetches stopped */
void ctui_wm_iframes_stop(CTUI_WM_IFRAMES *iframes);

/* Their scripts (web v2 set 4, js-subset j1a: webview/scripts.h): an
 * author's frame on Wikidot (an [[html]] block, its document on the
 * wiki's wdfiles.com host) when the user says so, each time a page
 * shows; one of the top page's own site by that site's decision (another
 * site's runs nothing, sites NULL: only blocks): how many frames with
 * scripts wait for a word */
int ctui_wm_iframes_scripts_waiting(CTUI_WM_IFRAMES *iframes,
                                    CTUI_WM_SCRIPT_SITES *sites);
/* the site one waits to be asked about (NULL: none, or only blocks) */
const char *ctui_wm_iframes_scripts_asks(const CTUI_WM_IFRAMES *iframes);
/* the word on the waiting ones -- those asking about site, or the
 * blocks (NULL): run their scripts (yes, on ops' engine, the user's
 * dialogs ui's) or not, for this showing of the page */
void ctui_wm_iframes_scripts_decide(CTUI_WM_IFRAMES *iframes, const char *site,
                                    int yes, const CTUI_WM_SCRIPT_OPS *ops,
                                    const CTUI_WM_SCRIPT_UI *ui);
/* 1 if one's site lets it run already; and those started */
int ctui_wm_iframes_scripts_allowed(const CTUI_WM_IFRAMES *iframes);
void ctui_wm_iframes_scripts_start(CTUI_WM_IFRAMES *iframes,
                                   const CTUI_WM_SCRIPT_OPS *ops,
                                   const CTUI_WM_SCRIPT_UI *ui);
/* their timers fired (now_ms: a monotonic clock; how many into *fired),
 * their pages' scripts gone on where a linked one came, a frame parsed
 * again started over on its new tree */
void ctui_wm_iframes_scripts_tick(CTUI_WM_IFRAMES *iframes, long long now_ms,
                                  int *fired);
/* their scripts told the viewport changed */
void ctui_wm_iframes_scripts_resized(CTUI_WM_IFRAMES *iframes);
/* 1 if one's scripts run */
int ctui_wm_iframes_scripts_running(const CTUI_WM_IFRAMES *iframes);
/* ms until one of their timers is due, -1 none */
long ctui_wm_iframes_scripts_next_ms(const CTUI_WM_IFRAMES *iframes,
                                     long long now_ms);

#endif
