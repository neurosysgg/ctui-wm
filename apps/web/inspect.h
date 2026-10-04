#ifndef CTUI_WM_WEB_INSPECT_H
#define CTUI_WM_WEB_INSPECT_H

#include "base/buf.h"
#include "markup/css.h"
#include "markup/dom.h"

/* ctui-web's look into a page (the user's ask, session 116): its element
 * tree as an outline to walk (folded, the way a browser's inspector shows
 * it), and CSS selectors over it -- the query engine the styles will use
 * (css.h), in the user's hands: `s` in the page view, `ctui-web query` on
 * the command line. */

/* --- the outline --- */

typedef struct {
  const CTUI_WM_DOM *d; /* NULL = none */
  uint8_t *open;        /* per node: its children shown */
  int nopen;            /* the nodes open has room for */
  int *rows;            /* the nodes shown, in order */
  int *depth;           /* each row's */
  int nrows, cap;
  int cur, top; /* the row the cursor is on, the first row shown */
} CTUI_WM_OUTLINE;

/* d outlined (NULL: none): the top elements (not a head, a script or a
 * style) and body open, and single children after them; the cursor on
 * the first row */
void ctui_wm_outline_set(CTUI_WM_OUTLINE *o, const CTUI_WM_DOM *d);
void ctui_wm_outline_free(CTUI_WM_OUTLINE *o);
/* the same tree changed (dom.h's edits): the rows made again, what was
 * open kept, the cursor on its node while it's shown, else the row it
 * was on */
void ctui_wm_outline_refresh(CTUI_WM_OUTLINE *o);
/* the node under the cursor, -1 if none */
int ctui_wm_outline_node(const CTUI_WM_OUTLINE *o);
/* node's ancestors opened, the cursor put on it: 1, or 0 if it isn't in
 * the outline (a blank text) */
int ctui_wm_outline_reveal(CTUI_WM_OUTLINE *o, int node);
/* the cursor's node opened (1) / closed (0) / flipped (-1): 1 if the
 * outline changed. Closing a closed one (or a leaf) goes to its parent,
 * opening an open one to its first child. */
int ctui_wm_outline_fold(CTUI_WM_OUTLINE *o, int open);
/* the cursor moved by n rows (clamped): 1 if it moved */
int ctui_wm_outline_move(CTUI_WM_OUTLINE *o, int n);
/* 1 if node has children the outline would show */
int ctui_wm_outline_has_kids(const CTUI_WM_OUTLINE *o, int node);

/* a node as the outline shows it: an element "div#main.card.big" (its
 * other attributes left out), a text node its text in quotes, cut to max
 * bytes; appended to b */
void ctui_wm_inspect_label(const CTUI_WM_DOM *d, int node, size_t max,
                           CTUI_WM_BUF *b);

/* --- queries --- */

enum {
  CTUI_WM_QUERY_TEXT, /* each match's text, a line each */
  CTUI_WM_QUERY_HTML, /* its HTML as written */
  CTUI_WM_QUERY_ATTR, /* an attribute's value (those that have it) */
  CTUI_WM_QUERY_PATH, /* a selector picking it out alone */
  CTUI_WM_QUERY_TREE, /* its subtree outlined, indented */
};

/* sel over the HTML d, each match written to out as how says (attr: the
 * attribute for CTUI_WM_QUERY_ATTR): the number of matches, or -1 with
 * why in err */
int ctui_wm_inspect_query(const CTUI_WM_DOM *d, const char *sel, int how,
                          const char *attr, CTUI_WM_BUF *out, char *err,
                          size_t cap);

#endif
