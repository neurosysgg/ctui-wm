#ifndef CTUI_WM_HOVER_H
#define CTUI_WM_HOVER_H

#include "ctui.h"

/* Hover for the zone widgets (notes/hover.md h3): what a click under the
 * pointer would do, lit while drawing, the pointer's shape said
 * (ctui_pointer_shape()). Each widget keeps its own CTUI_WM_HOVER (zeroed:
 * nothing under the pointer) and, on a motion with no button held, asks
 * its click test about the cell under it: a hit's key (its command's
 * hash, 0 for none) is all it takes to know when to redraw -- only when
 * the pointer moves onto another thing, not every cell. Every widget in a
 * zone gets every motion, so one the pointer has left clears its own. */
typedef struct {
  int row, col;      /* widget-relative, where the pointer was */
  unsigned long key; /* what a click there would do (0: nothing) */
} CTUI_WM_HOVER;

/* a motion with no button held: only hover follows it */
static inline int ctui_wm_hover_motion(const CTUI_MOUSE_EVENT_DATA *m) {
  return m->action == CTUI_MOUSE_MOTION && m->button < 0;
}

/* a key for what a click would do (its command); 0 for NULL or "" */
unsigned long ctui_wm_hover_key(const char *cmd);

/* the pointer at widget-relative (row, col) of the widget h is for, or
 * off it (row < 0); key what a click there would do, shape the pointer's
 * there (NULL: the arrow; claimed when on it). 1 if what's under the
 * pointer changed: a redraw */
int ctui_wm_hover_follow(CTUI_WM_HOVER *h, int row, int col, unsigned long key,
                         const char *shape);

/* while drawing: the pointer is on a hit in row from col0 up to col1
 * (exclusive) */
int ctui_wm_hover_on(const CTUI_WM_HOVER *h, int row, int col0, int col1);

/* ctui_wm_hover_follow() for a widget whose click test writes the hub
 * command a click would send (most zone widgets': click(data, row, col,
 * out, cap), non-zero for a hit): the hand over a hit */
int ctui_wm_hover_click(CTUI_WM_HOVER *h, const CTUI_WIDGET *self,
                        const CTUI_MOUSE_EVENT_DATA *mouse, const void *data,
                        int (*click)(const void *data, int row, int col,
                                     char *out, size_t cap));

#endif
