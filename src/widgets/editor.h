#ifndef CTUI_WM_WIDGETS_EDITOR_H
#define CTUI_WM_WIDGETS_EDITOR_H

#include "ctui.h"
#include "widgets/scrollbar.h"
#include "widgets/style.h"

#include <stddef.h>

/* A multi-line text input (ctui-mail's compose body; ctui-wm's until a
 * second app wants it, then ctui's). The text is one growable UTF-8 string
 * of lines ('\n'); tabs come in as four spaces, CRs and other control
 * bytes are dropped. Drawn soft-wrapped at the width: every byte sits on a
 * row, a break comes after the blanks ending a word (they hang past the
 * edge) or, in a word longer than a row, before the glyph that doesn't
 * fit.
 *
 * Keys: arrows (up/down by drawn row, keeping the column aimed for),
 * ctrl+left/right a word, home/end the drawn row, ctrl+home/end the text,
 * pgup/pgdn, shift with any of those selects, ctrl+a all; backspace,
 * delete, ctrl+w / ctrl+backspace a word back, ctrl+delete one ahead,
 * ctrl+k the rest of the line; enter a new line; ctrl+z undo, ctrl+y or
 * ctrl+shift+z redo (typing and deleting in a row undo as one). Typing
 * over a selection replaces it. Tab, Esc and the clipboard are the
 * caller's: selection() and insert() are what copy, cut and paste need.
 * Mouse: a click puts the cursor, a drag selects, the wheel scrolls, and
 * with a style's control hook a scrollbar shows in the last column when
 * the text is longer than the view. */

typedef struct {
  char *text; /* NUL-terminated; ctui_wm_editor_text() */
  size_t len, cap;
  size_t cursor; /* byte offsets; anchor == cursor: nothing selected */
  size_t anchor;
  size_t max; /* the most the text may hold (bytes; 0: 1 MiB) */
  int focused;
  const char *placeholder; /* dim while empty and unfocused; may be NULL */
  const CTUI_STYLE *style;
  int changed; /* set by every edit, cleared by the caller */
  /* its own */
  int goal;    /* the column up/down aim for (-1: the cursor's) */
  int top;     /* the first drawn row shown */
  int follow;  /* the cursor moved: the next draw scrolls to it (the
                * wheel and the bar scroll away from it) */
  int page;    /* rows shown at the last draw */
  int width;   /* columns of text at the last draw (80 before one) */
  size_t *row; /* the drawn rows' starts at width (row0 when out of
                * memory) */
  size_t row0;
  int nrows, rows_cap, rows_width;
  unsigned gen, rows_gen; /* the text's version, the rows' */
  int dragging;           /* a press in the text, selecting while it moves */
  CTUI_SCROLLBAR bar;
  int bar_shown;
  struct CTUI_WM_EDITOR_UNDO *undo, *redo; /* snapshots, newest last */
  int nundo, nredo, undo_cap, redo_cap;
  int run; /* the kind of the edit going on (typing, deleting): one undo */
} CTUI_WM_EDITOR;

/* `editor` ready and empty (zeroed first) */
void ctui_wm_editor_init(CTUI_WM_EDITOR *editor, const CTUI_STYLE *style);
void ctui_wm_editor_free(CTUI_WM_EDITOR *editor);

/* the text replaced (cleaned as typed text is), the cursor at cursor
 * (clamped), the undo history dropped: 0, or -1 out of memory / too long */
int ctui_wm_editor_set(CTUI_WM_EDITOR *editor, const char *text, size_t cursor);
static inline const char *ctui_wm_editor_text(const CTUI_WM_EDITOR *e) {
  return e->text ? e->text : "";
}

/* `text` (`len` bytes, cleaned) in place of the selection, or at the cursor;
 * one undo step. 1 if the text changed */
int ctui_wm_editor_insert(CTUI_WM_EDITOR *editor, const char *text, size_t len);
/* the selected text as a new string (its length in *len), or NULL when
 * nothing is selected */
char *ctui_wm_editor_selection(const CTUI_WM_EDITOR *editor, size_t *len);
/* the selection deleted (a cut, after taking it): 1 if it was there */
int ctui_wm_editor_delete_selection(CTUI_WM_EDITOR *editor);
int ctui_wm_editor_undo(CTUI_WM_EDITOR *editor);
int ctui_wm_editor_redo(CTUI_WM_EDITOR *editor);

/* one key: 1 if the text, the cursor or the view changed, 0 if it isn't
 * the editor's (Tab, Esc, ctrl+c/x/v, function keys, ...) */
int ctui_wm_editor_key(CTUI_WM_EDITOR *editor,
                       const CTUI_KEYPRESS_EVENT_DATA *keypress);
/* a mouse report for the editor drawn in self: 1 if it changed anything
 * (0 for one elsewhere; a held thumb or selection drag goes on wherever
 * the pointer is) */
int ctui_wm_editor_mouse(CTUI_WM_EDITOR *editor, const CTUI_WIDGET *self,
                         const CTUI_MOUSE_EVENT_DATA *mouse);

/* draws the editor (widget_data) over self, scrolled to show the cursor */
void ctui_wm_editor_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* where the cursor is: its drawn row and column (tests, status lines) */
void ctui_wm_editor_where(CTUI_WM_EDITOR *editor, int *row, int *col);

#endif
