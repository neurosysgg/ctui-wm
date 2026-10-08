#ifndef CTUI_WM_WEB_INSPECTOR_H
#define CTUI_WM_WEB_INSPECTOR_H

#include "web/page.h"

#include "ctui.h"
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
  void (*status)(int err, const char *fmt, ...);
  void (*copy)(const char *s);
  void (*open)(const char *url); /* a request's URL shown (Network) */
} CTUI_WM_INSPECTOR;

void ctui_wm_inspector_init(const CTUI_WM_INSPECTOR *in);
/* the page looked at from now on (another tab's) */
void ctui_wm_inspector_page(CTUI_WM_PAGE *p);
void ctui_wm_inspector_free(void);

/* a key: 1 if the inspector took it (the prompt's, the panel's while it
 * has the keys, s / n / N / t, Esc clearing a mark) */
int ctui_wm_inspector_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
/* 1 while the console has the keys (its prompt, or its panel focused):
 * a page's field doesn't take what's typed then */
int ctui_wm_inspector_has_keys(void);
/* node (an element of the page's, clicked on it) the tree's cursor while
 * the console is open (opened down to it, marked); -1 or closed: nothing */
void ctui_wm_inspector_pick(int node);
/* the mouse in the panel (tree): 1 if taken */
int ctui_wm_inspector_mouse(const CTUI_WIDGET *tree,
                            const CTUI_MOUSE_EVENT_DATA *m);

/* the panel's width in a screen cols wide: docked at the side, else 0
 * (closed, or under the page) */
int ctui_wm_inspector_width(int cols);
/* its height under a page area rows high: docked under it (the
 * default, Firefox's), else 0; d or the switch at its tab row's right end
 * moves it */
int ctui_wm_inspector_height(int rows);
/* open and where, as a number that changes with either (lay out again
 * when it does) */
int ctui_wm_inspector_shape(void);
/* the panel drawn into self */
void ctui_wm_inspector_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* 1 while the selector prompt is open (then it draws itself into the
 * status line: ctui_wm_inspector_prompt()) */
int ctui_wm_inspector_prompting(void);
void ctui_wm_inspector_prompt(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int col,
                              int w);
/* what the status line says for it ("match 2 of 9: p.lead"), NULL = none */
const char *ctui_wm_inspector_status(void);
/* its keys for the status line's hints */
const char *ctui_wm_inspector_hint(int wide);

#endif
