#ifndef CTUI_WM_TERM_VT_H
#define CTUI_WM_TERM_VT_H

/* One terminal pane's emulation (notes/terminal.md t1): a libghostty-vt
 * terminal fed a program's output, kept as a grid of CTUI_CELLs for a
 * widget to draw, and the keys and mouse a ctui app gets turned into what
 * the program asked for (the kitty keyboard protocol, SGR mouse, ...).
 * The emulation is the library's; this file maps it onto ctui's types.
 * libghostty's types stay inside vt.c: only ctui-term and its test link
 * the library. */

#include "ctui.h"

#include <stddef.h>
#include <stdint.h>

typedef struct CTUI_WM_TERM_VT CTUI_WM_TERM_VT;

/* what the program asks of its terminal: bytes back to it (answers to
 * queries) and its title changing (both may be NULL) */
typedef struct {
  void (*reply)(void *ctx, const void *data, size_t n);
  void (*title)(void *ctx, const char *title);
  void *ctx;
} CTUI_WM_TERM_VT_HOOKS;

/* a rows x cols terminal keeping scrollback lines of history; pal the
 * look's 16 colours + fg + bg (0xRRGGBB, kittyconf.h's order) or NULL
 * for libghostty's defaults. NULL on failure (logged) */
CTUI_WM_TERM_VT *ctui_wm_term_vt_new(int rows, int cols, size_t scrollback,
                                     const uint32_t *pal,
                                     const CTUI_WM_TERM_VT_HOOKS *hooks);
void ctui_wm_term_vt_free(CTUI_WM_TERM_VT *vt);

/* the program's output, in pieces cut anywhere */
void ctui_wm_term_vt_feed(CTUI_WM_TERM_VT *vt, const void *data, size_t n);

/* a new size (a cell cw x ch pixels, 0 when unknown): the screen reflows,
 * the grid follows. 0, or -1 */
int ctui_wm_term_vt_resize(CTUI_WM_TERM_VT *vt, int rows, int cols, int cw,
                           int ch);

/* the screen as cells now: the rows that changed since the last call
 * brought up to date. Returns the grid (rows x cols, row-major) and
 * whether anything changed; the cursor's cell into *crow / *ccol, -1
 * when hidden or scrolled away */
const CTUI_CELL *ctui_wm_term_vt_cells(CTUI_WM_TERM_VT *vt, int *changed,
                                       int *crow, int *ccol);

/* the bytes a key sends the program into out (cap bytes): their count,
 * 0 for none. release: a key let go (sent only when the program asked
 * for releases). Brings a scrolled-back view to the bottom */
size_t ctui_wm_term_vt_key(CTUI_WM_TERM_VT *vt,
                           const CTUI_KEYPRESS_EVENT_DATA *k, int release,
                           char *out, size_t cap);

/* a mouse event at the pane's cell (row, col), pixel (px, py) inside it
 * (-1: from the cell), a cell cw x ch pixels: the bytes for the program
 * when it tracks the mouse, else 0 -- a wheel then scrolls the view
 * (*scrolled set) */
size_t ctui_wm_term_vt_mouse(CTUI_WM_TERM_VT *vt,
                             const CTUI_MOUSE_EVENT_DATA *m, int row, int col,
                             int px, int py, int cw, int ch, int *scrolled,
                             char *out, size_t cap);

/* the view moved by delta rows (negative: back into the history) */
void ctui_wm_term_vt_scroll(CTUI_WM_TERM_VT *vt, int delta);

/* the screen's text, a line per row (the tests', a selection's later) */
size_t ctui_wm_term_vt_text(CTUI_WM_TERM_VT *vt, char *out, size_t cap);

#endif
