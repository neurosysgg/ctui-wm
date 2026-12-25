#ifndef CTUI_WM_MARKUP_VIEW_H
#define CTUI_WM_MARKUP_VIEW_H

#include "markup/markup.h"

#include "ctui.h"
#include "widgets/scrollbar.h"
#include "widgets/style.h"

/* A read-only pane showing a markup document (markup.h), laid out at the
 * pane's width on render (again when it changes), scrolled like a
 * textview. Links: Tab / Shift+Tab select the next / previous one (the
 * view scrolls to it; HTML's tabindex= honoured: -1 skipped, the
 * positive ones first), a click on one selects it; what following one means
 * (open it, show another file) is the app's: ctui_wm_markup_view_link().
 *
 * Keys: up/down, pgup/pgdn (space too), home/end, Tab, Shift+Tab. Mouse:
 * the wheel, three rows; a left click on a link. A document longer than
 * the pane gets a scrollbar in its last column where the style has a
 * control hook (ctui's widgets/scrollbar.h), laid out a column narrower. */
/* a page's form control where the last draw put it */
typedef struct {
  int row, col, cols; /* in the view's cells */
  int ctl;            /* CMARKUP_CTL_* bits, never EDGE */
  /* a FOCUS's: its text's colour, the panel it is on (CTUI_LOOK_CTL_TINT-
   * style: 0x1000000 | 0xRRGGBB; 0 = the paper's) */
  uint32_t ink, ground;
} CTUI_WM_MARKUP_VIEW_CTL;

typedef struct {
  CMARKUP_MARKUP *doc; /* the view's (set takes it) */
  CMARKUP_LINES lines;
  int top;         /* the first line shown */
  int page, width; /* the last render's rows, the layout's columns */
  int sel;         /* the selected link, -1 = none */
  const CTUI_STYLE *style;
  /* a cell per CMARKUP_* role (colours and attributes; a run's own
   * attributes are added), NULL = colours from style. With them, the
   * whole pane is painted in TEXT's first (a page's paper) */
  const CTUI_CELL *roles;
  /* where the next layout puts the view (ctui_wm_markup_view_anchor,
   * _place): an anchor's id, else a first line + 1; "" / 0 = none */
  char goto_anchor[256];
  int goto_top;
  /* the element whose link the next layout selects (view_focus()): its
   * node + 1, 0 none */
  int goto_node;
  /* an element marked (the SEL role over its text; view_node()): the
   * model spans [mark_from, mark_to), none when they're equal */
  int mark_from, mark_to;
  CTUI_SCROLLBAR bar;
  int bar_shown; /* by the last render */
  /* 1: the app draws a page's form controls under their text (the look's,
   * in kitty): their edges ("[ ", " ▾ ]", ☐) are left blank, their text
   * is in CONTROL's colours (a chip's in its own: laid out with
   * CMARKUP_LAYOUT_CHIPS) over the terminal's own background (which
   * shows an image below the text), and each draw lists where they are
   * in ctls (nctls; the view's); laid out with frames too
   * (CMARKUP_LAYOUT_FRAMES: lines.frames), the cells over them on
   * the terminal's background as well */
  int controls;
  int laid_controls; /* controls when last laid out (chips or not) */
  /* with controls: the colours a run's background (a highlight, a
   * badge) and a fieldset's legend are painted in, by
   * CMARKUP_CSS_PANEL_* (CTUI_LOOK_CTL_TINT-style: 0x1000000 | 0xRRGGBB;
   * 0 none) -- the app's (pagectl.h) */
  uint32_t panels[CMARKUP_CSS_PANELS];
  CTUI_WM_MARKUP_VIEW_CTL *ctls;
  int nctls, ctls_cap;
  /* whether a link (its URL as written) was followed before: drawn in
   * VISITED then; NULL = none are. Asked once per link and layout, kept
   * in vis (the view's) until ctui_wm_markup_view_revisit(). */
  int (*visited)(void *ctx, const char *url);
  void *visited_ctx;
  unsigned char *vis; /* by link: 0 not asked, 1 no, 2 yes */
  int nvis;
  /* each link's tabindex= (its element's; 0 unsaid), made once a layout:
   * Tab skips a negative one, goes to the positive ones first (lowest
   * first) -- NULL when no link has one; ntabs -1 not looked yet */
  int *tabs;
  int ntabs, tabs_up;
  /* with controls: picture `image` (the model's images) as kitty's image id
   * for a box cols x rows cells big (ctui_gfx_kitty_place_file()), 0 =
   * not there (yet: its alt text as laid out); NULL = none are. Each draw
   * puts the placeholders of those there over their boxes. */
  unsigned (*picture)(void *ctx, int image, int cols, int rows);
  void *picture_ctx;
  /* the app's clock for what moves (ms, set before each draw; 0 = none:
   * <blink> shows, a <marquee> stands still); the draw sets moving when
   * something shown moves -- draw again on the next tick then */
  long long clock_ms;
  int moving;
  int keep_span; /* the next layout's first line: this model span's + 1
                  * (ctui_wm_markup_view_relayout()); 0 none */
  /* 1: never a scrollbar -- a framed page fitted to its box, which
   * doesn't scroll inside (drawn in part when the box is partly shown) */
  int nobar;
} CTUI_WM_MARKUP_VIEW;

/* shows doc (the view frees it, and the one it showed), from the top */
void ctui_wm_markup_view_set(CTUI_WM_MARKUP_VIEW *view, CMARKUP_MARKUP *doc);
void ctui_wm_markup_view_free(CTUI_WM_MARKUP_VIEW *view);

/* With controls (above), the selected link keeps its colours, over the
 * terminal's background, listed in ctls as a FOCUS (one a row it is on):
 * the app draws 95's dotted focus rectangle under it. */

/* 1 if the view changed */
int ctui_wm_markup_view_key(CTUI_WM_MARKUP_VIEW *view,
                            const CTUI_KEYPRESS_EVENT_DATA *keypress);
/* 1 if the view changed, 2 if a link was clicked (now selected) */
int ctui_wm_markup_view_mouse(CTUI_WM_MARKUP_VIEW *view,
                              const CTUI_WIDGET *self,
                              const CTUI_MOUSE_EVENT_DATA *mouse);

/* the next link selected (dir 1) or the previous one (-1), scrolled to:
 * Tab's and Shift+Tab's, for an app whose Tab means something else. 1
 * if one was. */
int ctui_wm_markup_view_select(CTUI_WM_MARKUP_VIEW *view, int dir);

/* the line anchor id (a URL's fragment without '#';
 * cmarkup_anchor_line()) scrolled to the top -- once laid out if
 * the view isn't yet: 1, or 0 if the document has no such anchor */
int ctui_wm_markup_view_anchor(CTUI_WM_MARKUP_VIEW *view, const char *id);

/* the view put back where it was (a page gone back to): top as its first
 * line (once laid out, when it isn't yet) and link sel selected (-1 none) */
void ctui_wm_markup_view_place(CTUI_WM_MARKUP_VIEW *view, int top, int sel);

/* the link that is the HTML document's element node selected, scrolled
 * to when it's off the page -- once laid out if the view isn't yet (a
 * script's focus()): 1, 0 if laid out and node isn't a link */
int ctui_wm_markup_view_focus(CTUI_WM_MARKUP_VIEW *view, int node);

/* the HTML document's element node (markup_dom()) marked, and scrolled to
 * when it isn't all in view: 1, or 0 if it shows nothing (then no mark) */
int ctui_wm_markup_view_node(CTUI_WM_MARKUP_VIEW *view, int node);

/* the selected link's URL as written, NULL if none */
const char *ctui_wm_markup_view_link(const CTUI_WM_MARKUP_VIEW *view);
/* the link drawn at the screen cell (row, col) of self by the last
 * render (the pointer's): its index, -1 if none; its URL as written,
 * NULL for -1 */
int ctui_wm_markup_view_link_at(const CTUI_WM_MARKUP_VIEW *view,
                                const CTUI_WIDGET *self, int row, int col);
const char *ctui_wm_markup_view_link_url(const CTUI_WM_MARKUP_VIEW *view,
                                         int link);
/* where link starts in the last render: *row, *col in self (0-based);
 * -1 if it isn't shown */
int ctui_wm_markup_view_link_cell(const CTUI_WM_MARKUP_VIEW *view, int link,
                                  int *row, int *col);
/* where link's text is in the last render, its edges left out (a field's
 * "[ " and " ]"): *row, *col in self (0-based), *cols wide (on its first
 * line); -1 if it isn't shown */
int ctui_wm_markup_view_link_box(const CTUI_WM_MARKUP_VIEW *view, int link,
                                 int *row, int *col, int *cols);
/* link's target= (the frame it opens in), NULL if it has none */
const char *ctui_wm_markup_view_link_target(const CTUI_WM_MARKUP_VIEW *view,
                                            int link);
/* link's title= (what a tooltip would say), NULL if it has none */
const char *ctui_wm_markup_view_link_title(const CTUI_WM_MARKUP_VIEW *view,
                                           int link);

/* laid out again on the next render (the document changed: a picture's
 * size became known), the first line shown kept by what it shows */
void ctui_wm_markup_view_relayout(CTUI_WM_MARKUP_VIEW *view);

/* frame f's picture (a FRAME_IMAGE's, from picture), 0 none */
unsigned ctui_wm_markup_view_picture(const CTUI_WM_MARKUP_VIEW *view,
                                     const CMARKUP_FRAME *frame);

/* the links' visited asked again (one was followed) */
void ctui_wm_markup_view_revisit(CTUI_WM_MARKUP_VIEW *view);

/* the cell a role is drawn in (roles, else the style's colours) */
CTUI_CELL ctui_wm_markup_view_cell(const CTUI_WM_MARKUP_VIEW *view, int role);

/* `view` laid out for self as a draw would lay it out (its width; a column
 * less for a scrollbar), when it isn't yet: 0, or -1 without memory --
 * for whoever reads its lines or top before drawing */
int ctui_wm_markup_view_ready(CTUI_WM_MARKUP_VIEW *view,
                              const CTUI_WIDGET *self);
/* `view` drawn into self (a widget whose data is something else) */
void ctui_wm_markup_view_draw(CTUI_WM_MARKUP_VIEW *view, CTUI_WIDGET *self,
                              CTUI_COMPOSITOR *comp);
/* the same, self's widget_data the view */
void ctui_wm_markup_view_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

#endif
