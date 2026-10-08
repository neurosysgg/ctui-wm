#ifndef CTUI_WM_APP_PANES_H
#define CTUI_WM_APP_PANES_H

#include "web/fetch.h"
#include "web/page.h"

#include "ctui.h"

/* ctui-web's frames (PLAN.md "ctui-web as a 90s browser", the 90s gaps;
 * web/frames.h): when the page shown is a frameset, each of its frames is
 * a page of its own in a pane of the page's room, as in Netscape -- side
 * by side with a line between, each scrolled, followed and gone back in
 * on its own. One pane has the keys (a click in it, w / W): its lines
 * are drawn in the accent. A link with target= opens in the pane it
 * names; _blank in a window of its own (ops' blank: the browser's new
 * tab); _top, _parent and names no pane has, in the frameset's place
 * (the browser's top page). */

typedef struct {
  CTUI_WM_FETCH *fx;
  /* a pane's page made like the frameset's own: its colours, pictures,
   * visited links (the browser's) */
  void (*setup)(CTUI_WM_PAGE *p);
  /* url opened in the frameset's place */
  void (*top)(const char *url);
  /* url aimed at _blank: a window of its own (NULL: top) */
  void (*blank)(const char *url);
} CTUI_WM_PANES_OPS;

void ctui_wm_panes_init(const CTUI_WM_PANES_OPS *ops);
void ctui_wm_panes_free(void);

/* the panes made for top's document when it's a frameset, none when it
 * isn't -- done again only when top shows another document: 1 if they
 * changed */
int ctui_wm_panes_sync(CTUI_WM_PAGE *top);
/* how many there are */
int ctui_wm_panes_count(void);
/* each pane's page restyled (ctui_wm_page_restyle(): @media changed) */
void ctui_wm_panes_restyle(void);
/* the page with the keys and where it's drawn; NULL without panes */
CTUI_WM_PAGE *ctui_wm_panes_focus(CTUI_WIDGET **w);
/* the next pane (dir 1) or the previous (-1) given the keys */
void ctui_wm_panes_cycle(int dir);
/* the pane drawn at screen cell (row, col): its page and widget, NULL if
 * none (a line between); focus: it gets the keys */
CTUI_WM_PAGE *ctui_wm_panes_at(int row, int col, CTUI_WIDGET **w, int focus);
/* the focused pane's frame: its name (or its title) for the status line,
 * "" without panes */
const char *ctui_wm_panes_name(void);

/* placed in self (the page's widget) and drawn: each pane's page (its
 * controls on paper, the view's clock_ms set), the lines between in line,
 * those round the focused pane in focus */
void ctui_wm_panes_draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        uint32_t paper, const CTUI_CELL *line,
                        const CTUI_CELL *focus, long long clock_ms);
/* the frames' history (Netscape's): back undoes the last page a pane
 * went to, wherever it was; forward again. 1 if there was one */
int ctui_wm_panes_back(void);
int ctui_wm_panes_forward(void);
int ctui_wm_panes_can_back(void);
int ctui_wm_panes_can_forward(void);

/* a fetch result that is a pane's: 1 if taken (r freed), 0 if not */
int ctui_wm_panes_take(CTUI_WM_FETCHED *r);
/* the panes' fetches as ctui_wm_page_loading()'s, added to *got, *total */
int ctui_wm_panes_loading(long long *got, long long *total);
/* 1 if a pane shows something that moves (<blink>, <marquee>) */
int ctui_wm_panes_moving(void);
/* every pane's fetches stopped */
void ctui_wm_panes_stop(void);

#endif
