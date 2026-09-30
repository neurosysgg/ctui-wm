#ifndef CTUI_WM_MARKUP_VIEW_H
#define CTUI_WM_MARKUP_VIEW_H

#include "markup/markup.h"

#include "ctui.h"
#include "widgets/scrollbar.h"
#include "widgets/style.h"

/* A read-only pane showing a markup document (markup.h), laid out at the
 * pane's width on render (again when it changes), scrolled like a
 * textview. Links: Tab / Shift+Tab select the next / previous one (the
 * view scrolls to it), a click on one selects it; what following one means
 * (open it, show another file) is the app's: ctui_wm_markup_view_link().
 *
 * Keys: up/down, pgup/pgdn (space too), home/end, Tab, Shift+Tab. Mouse:
 * the wheel, three rows; a left click on a link. A document longer than
 * the pane gets a scrollbar in its last column where the style has a
 * control hook (ctui's widgets/scrollbar.h), laid out a column narrower. */
typedef struct {
  CTUI_WM_MARKUP *doc; /* the view's (set takes it) */
  CTUI_WM_MARKUP_LINES lines;
  int top;         /* the first line shown */
  int page, width; /* the last render's rows, the layout's columns */
  int sel;         /* the selected link, -1 = none */
  const CTUI_STYLE *style;
  /* a cell per CTUI_WM_MARKUP_* role (colours and attributes; a run's own
   * attributes are added), NULL = colours from style */
  const CTUI_CELL *roles;
  CTUI_SCROLLBAR bar;
  int bar_shown; /* by the last render */
} CTUI_WM_MARKUP_VIEW;

/* shows doc (the view frees it, and the one it showed), from the top */
void ctui_wm_markup_view_set(CTUI_WM_MARKUP_VIEW *v, CTUI_WM_MARKUP *doc);
void ctui_wm_markup_view_free(CTUI_WM_MARKUP_VIEW *v);

/* 1 if the view changed */
int ctui_wm_markup_view_key(CTUI_WM_MARKUP_VIEW *v,
                            const CTUI_KEYPRESS_EVENT_DATA *kp);
/* 1 if the view changed, 2 if a link was clicked (now selected) */
int ctui_wm_markup_view_mouse(CTUI_WM_MARKUP_VIEW *v, const CTUI_WIDGET *self,
                              const CTUI_MOUSE_EVENT_DATA *m);

/* the next link selected (dir 1) or the previous one (-1), scrolled to:
 * Tab's and Shift+Tab's, for an app whose Tab means something else. 1
 * if one was. */
int ctui_wm_markup_view_select(CTUI_WM_MARKUP_VIEW *v, int dir);

/* the selected link's URL as written, NULL if none */
const char *ctui_wm_markup_view_link(const CTUI_WM_MARKUP_VIEW *v);

/* v drawn into self (a widget whose data is something else) */
void ctui_wm_markup_view_draw(CTUI_WM_MARKUP_VIEW *v, CTUI_WIDGET *self,
                              CTUI_COMPOSITOR *comp);
/* the same, self's widget_data the view */
void ctui_wm_markup_view_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

#endif
