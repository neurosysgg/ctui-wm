#ifndef CTUI_WM_WEB_INSPECTOR_H
#define CTUI_WM_WEB_INSPECTOR_H

#include "inspect.h"

#include "web/page.h"

#include "ctui.h"
#include "widgets/entry.h"
#include "widgets/style.h"

/* The page view's look into the page (inspect.h): `s` a CSS selector
 * whose matches n / N step through, each marked on the page; `t` (F12)
 * the dev console as a panel under the page (d, or its switch: at the
 * right instead; Tab: the keys to the page and back; 1-4 its tabs): Elements,
 * the element tree, its cursor's element marked on the page (y: a selector for
 * it copied); Styles, why that element looks as it does (its rules, what was
 * computed); Network, the page's requests (Enter shows one, y copies its URL);
 * Console, what went wrong. Follows the page: a new document drops the matches
 * and the outline. */

typedef struct {
  CTUI_WM_PAGE *page;
  const CTUI_STYLE *style;
  /* the app's, handed ctx */
  void (*status)(void *ctx, int err, const char *fmt, ...);
  void (*copy)(void *ctx, const char *text);
  void (*open)(void *ctx, const char *url); /* a request's URL (Network) */
  void *ctx;
} CTUI_WM_INSPECTOR;

#define CTUI_WM_INSPECTOR_TABS 4 /* Elements, Styles, Network, Console */

/* its state: one per page view, handed to every function here */
typedef struct {
  CTUI_WM_INSPECTOR hooks;
  const CMARKUP_MARKUP *seen; /* the document the state is for */
  CTUI_WM_OUTLINE ol;
  int open;  /* the panel shown */
  int focus; /* the panel has the keys */
  int rows;  /* the panel's height at its last render */
  int tab;
  int side; /* docked at the page's right (else under it, Firefox's) */
  /* each tab but the tree: the first line shown, the cursor's (Network) */
  int top[CTUI_WM_INSPECTOR_TABS], cur[CTUI_WM_INSPECTOR_TABS];
  /* Styles: its text, for which element of which document */
  CTUI_BUF why;
  int why_node;
  const CMARKUP_MARKUP *why_doc;
  /* the status line's prompt: a selector, or an edit of the tree cursor's
   * node (edit) -- its start tag, its text */
  int prompt;
  CMARKUP_DOM_REF edit;
  char text[4096];
  CTUI_ENTRY entry;
  char last[512]; /* the selector run last */
  int *match;     /* its matches, in document order */
  int nmatch, at;
  char status[768];
  int blocked_only; /* the Network shows only what the filter lists blocked */
} CTUI_WM_INSPECTOR_UI;

void ctui_wm_inspector_init(CTUI_WM_INSPECTOR_UI *inspector,
                            const CTUI_WM_INSPECTOR *in);
/* the page looked at from now on (another tab's) */
void ctui_wm_inspector_page(CTUI_WM_INSPECTOR_UI *inspector,
                            CTUI_WM_PAGE *page);
void ctui_wm_inspector_free(CTUI_WM_INSPECTOR_UI *inspector);

/* a key: 1 if the inspector took it (the prompt's, the panel's while it
 * has the keys, s / n / N / t, Esc clearing a mark) */
int ctui_wm_inspector_key(CTUI_WM_INSPECTOR_UI *inspector,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress);
/* 1 while the console has the keys (its prompt, or its panel focused):
 * a page's field doesn't take what's typed then */
int ctui_wm_inspector_has_keys(CTUI_WM_INSPECTOR_UI *inspector);
/* node (an element of the page's, clicked on it) the tree's cursor while
 * the console is open (opened down to it, marked); -1 or closed: nothing */
void ctui_wm_inspector_pick(CTUI_WM_INSPECTOR_UI *inspector, int node);
/* the mouse in the panel (tree): 1 if taken */
int ctui_wm_inspector_mouse(CTUI_WM_INSPECTOR_UI *inspector,
                            const CTUI_WIDGET *tree,
                            const CTUI_MOUSE_EVENT_DATA *mouse);

/* the panel's width in a screen cols wide: docked at the side, else 0
 * (closed, or under the page) */
int ctui_wm_inspector_width(CTUI_WM_INSPECTOR_UI *inspector, int cols);
/* its height under a page area rows high: docked under it (the
 * default, Firefox's), else 0; d or the switch at its tab row's right end
 * moves it */
int ctui_wm_inspector_height(CTUI_WM_INSPECTOR_UI *inspector, int rows);
/* open and where, as a number that changes with either (lay out again
 * when it does) */
int ctui_wm_inspector_shape(CTUI_WM_INSPECTOR_UI *inspector);
/* the panel drawn into self */
void ctui_wm_inspector_render(CTUI_WM_INSPECTOR_UI *inspector,
                              CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* 1 while the selector prompt is open (then it draws itself into the
 * status line: ctui_wm_inspector_prompt()) */
int ctui_wm_inspector_prompting(CTUI_WM_INSPECTOR_UI *inspector);
void ctui_wm_inspector_prompt(CTUI_WM_INSPECTOR_UI *inspector,
                              CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int col,
                              int w);
/* what the status line says for it ("match 2 of 9: p.lead"), NULL = none */
const char *ctui_wm_inspector_status(CTUI_WM_INSPECTOR_UI *inspector);
/* its keys for the status line's hints */
const char *ctui_wm_inspector_hint(CTUI_WM_INSPECTOR_UI *inspector, int wide);

#endif
