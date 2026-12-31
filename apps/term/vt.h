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
#include "look/look.h"

#include <stddef.h>
#include <stdint.h>

typedef struct CTUI_WM_TERM_VT CTUI_WM_TERM_VT;

/* one representation of what a program puts on the clipboard */
typedef struct {
  const char *mime;
  const char *data;
  size_t len;
} CTUI_WM_TERM_VT_CLIP;

/* what the program asks of its terminal: bytes back to it (answers to
 * queries), its title changing, and (OSC 52, kitty's 5522) the clipboard
 * set to items -- n 0: emptied; 0 done, -1 not (any may be NULL) */
typedef struct {
  void (*reply)(void *ctx, const void *data, size_t len);
  void (*title)(void *ctx, const char *title);
  void *ctx;
  int (*clip)(void *ctx, const CTUI_WM_TERM_VT_CLIP *items, int count);
  /* kitty's OSC 72 (drag and drop): a code's body, taken out of the
   * stream before the emulation (osc72.h); NULL: dropped */
  void (*dnd)(void *ctx, const char *body, size_t len);
} CTUI_WM_TERM_VT_HOOKS;

/* a rows x cols terminal keeping scrollback lines of history; pal the
 * look's 16 colours + fg + bg (0xRRGGBB, kittyconf.h's order) or NULL
 * for libghostty's defaults. NULL on failure (logged) */
CTUI_WM_TERM_VT *ctui_wm_term_vt_new(int rows, int cols, size_t scrollback,
                                     const uint32_t *pal,
                                     const CTUI_WM_TERM_VT_HOOKS *hooks);
void ctui_wm_term_vt_free(CTUI_WM_TERM_VT *vt);

/* the look the program's drawn controls are painted in (ctui's look/wire.h:
 * an app over ssh says "a slider at 60 of 100", notes/remote-look.md), and
 * its question whether we do answered yes; NULL (to start): neither, a
 * control is dropped. Copied */
void ctui_wm_term_vt_set_look(CTUI_WM_TERM_VT *vt, const CTUI_LOOK *look);
/* a program's controls painted within so many ms: this many times the
 * pane's pixels, and this many more, at most. A few bytes ask for a
 * screenful, and whatever runs over there may ask for ever */
#define CTUI_WM_TERM_PAINT_MS 100
#define CTUI_WM_TERM_PAINT_PANES 8
#define CTUI_WM_TERM_PAINT_PX (1024u * 1024u)

/* the program's output, in pieces cut anywhere */
void ctui_wm_term_vt_feed(CTUI_WM_TERM_VT *vt, const void *data, size_t len);

/* a new size (a cell `cell_w` x `cell_h` pixels, 0 when unknown): the screen
 * reflows, the grid follows. 0, or -1 */
int ctui_wm_term_vt_resize(CTUI_WM_TERM_VT *vt, int rows, int cols, int cell_w,
                           int cell_h);

/* the screen as cells now: the rows that changed since the last call
 * brought up to date. Returns the grid (rows x cols, row-major) and
 * whether anything changed; the cursor's cell into *crow / *ccol, -1
 * when hidden or scrolled away. While the program holds its output
 * (synchronized output, mode 2026) the grid stays as it was, up to
 * CTUI_WM_TERM_HOLD_MS */
const CTUI_CELL *ctui_wm_term_vt_cells(CTUI_WM_TERM_VT *vt, int *changed,
                                       int *crow, int *ccol);

#define CTUI_WM_TERM_HOLD_MS 500

/* a kitty picture's placeholder character (its cells show the picture) */
#define CTUI_WM_TERM_PLACEHOLDER 0x10EEEEu
/* the pictures a screen keeps, at most (kitty's quota: 320 MB) */
#define CTUI_WM_TERM_IMAGE_BYTES (320ull * 1000 * 1000)

/* what's drawn over a cell (the grid's own colours stay the program's) */
enum {
  CTUI_WM_TERM_MARK_NONE = 0,
  CTUI_WM_TERM_MARK_SELECTED, /* in the selection */
  CTUI_WM_TERM_MARK_MATCH,    /* a search's match on screen */
  CTUI_WM_TERM_MARK_CURRENT,  /* the match the search is on */
};

/* the marks of the last ctui_wm_term_vt_cells(), a byte a cell */
const unsigned char *ctui_wm_term_vt_marks(const CTUI_WM_TERM_VT *vt);

/* the bytes a key sends the program into out (cap bytes): their count,
 * 0 for none. release: a key let go (sent only when the program asked
 * for releases). Brings a scrolled-back view to the bottom */
size_t ctui_wm_term_vt_key(CTUI_WM_TERM_VT *vt,
                           const CTUI_KEYPRESS_EVENT_DATA *data, int release,
                           char *out, size_t cap);

/* a mouse event at the pane's cell (row, col), pixel (px, py) inside it (-1:
 * from the cell), a cell `cell_w` x `cell_h` pixels: the bytes for the
 * program when it tracks the mouse, else 0 -- a wheel then scrolls the view
 * (*scrolled set): 3 lines a click, a fine scroll (CTUI_MOUSE_SCROLL) a line
 * per 40; to a program, a wheel report per click's worth (several in out at
 * once, as many as fit) */
size_t ctui_wm_term_vt_mouse(CTUI_WM_TERM_VT *vt,
                             const CTUI_MOUSE_EVENT_DATA *mouse, int row,
                             int col, int px, int py, int cell_w, int cell_h,
                             int *scrolled, char *out, size_t cap);

/* the view moved by delta rows (negative: back into the history) */
void ctui_wm_term_vt_scroll(CTUI_WM_TERM_VT *vt, int delta);
/* how many rows the view is back from the bottom; the most it can be into
 * *most (NULL: not wanted) */
int ctui_wm_term_vt_back(CTUI_WM_TERM_VT *vt, int *most);
/* the row below the screen as of the last ctui_wm_term_vt_cells() (cols
 * cells, after the grid), NULL at the bottom: there's none */
const CTUI_CELL *ctui_wm_term_vt_below(const CTUI_WM_TERM_VT *vt);
/* the program tracks the mouse: its wheel reports, not the view's */
int ctui_wm_term_vt_tracking(CTUI_WM_TERM_VT *vt);

/* the screen's text, a line per row (the tests') */
size_t ctui_wm_term_vt_text(CTUI_WM_TERM_VT *vt, char *out, size_t cap);

/* --- selecting with the mouse (libghostty's gestures: a drag selects
 * cells, a double click a word, a triple click a line) --- */

/* a repeat click's most time apart (a double click a word, a triple a
 * line) */
#define CTUI_WM_TERM_CLICK_MS 500

enum {
  CTUI_WM_TERM_SEL_PRESS,
  CTUI_WM_TERM_SEL_DRAG,
  CTUI_WM_TERM_SEL_RELEASE,
};

/* the left button at the pane's cell (row, col), pixel (px, py) (-1: from the
 * cell), a cell `cell_w` x `cell_h` pixels, t_ns a monotonic time (repeat
 * clicks). A press clears the selection the last one made */
void ctui_wm_term_vt_select(CTUI_WM_TERM_VT *vt, int what, int row, int col,
                            int px, int py, int cell_w, int cell_h,
                            uint64_t t_ns);

/* the selection's text (malloc'd, NUL-ended, trailing blanks trimmed,
 * wrapped lines joined), NULL when nothing is selected */
char *ctui_wm_term_vt_selection(CTUI_WM_TERM_VT *vt, size_t *len);
void ctui_wm_term_vt_select_clear(CTUI_WM_TERM_VT *vt);

/* --- pasting, searching, focus, the pointer --- */

/* text pasted (data modified in place: unsafe bytes blanked) as the
 * program asked for it -- bracketed (mode 2004) or newlines as CR: the
 * bytes for the pty (malloc'd) into *out, their count; 0 for none */
size_t ctui_wm_term_vt_paste(CTUI_WM_TERM_VT *vt, char *data, size_t len,
                             char **out);

/* a search for needle (UTF-8, as typed) through the screen and history:
 * dir 1 the next match (older lines first, as a find bar goes up), -1
 * the one before, 0 the needle changed. The view scrolls to the match,
 * its matches on screen marked. Its place into *index (0-based) of
 * *total; -1 without matches */
int ctui_wm_term_vt_search(CTUI_WM_TERM_VT *vt, const char *needle, int dir,
                           size_t *index, size_t *total);
/* the search closed, the view back at the bottom */
void ctui_wm_term_vt_search_end(CTUI_WM_TERM_VT *vt);

/* the focus came or went: the bytes for the program when it asked for
 * focus reports (mode 1004), else 0 */
size_t ctui_wm_term_vt_focus(CTUI_WM_TERM_VT *vt, int focused, char *out,
                             size_t cap);

/* the pointer shape the program asked for (OSC 22), as a CSS cursor name
 * for ctui_pointer_shape(): "text" over the text by default */
const char *ctui_wm_term_vt_pointer(CTUI_WM_TERM_VT *vt);

/* whether the cursor blinks: by default it does (kitty's default), a
 * program's DECSCUSR (CSI 2 q, a steady block) or mode 12 changes it.
 * As of the last ctui_wm_term_vt_cells() */
int ctui_wm_term_vt_cursor_blinks(CTUI_WM_TERM_VT *vt);

/* --- pictures (the kitty graphics protocol, notes/terminal.md t3) --- */

/* one placement as the pane shows it, clipped to its rows x cols: the
 * part sx, sy, sw x sh of image id (pixels as of generation gen) drawn
 * into w x h px at x, y px from the top left of cell (row, col), which
 * with the cells right and below it (cols x rows) covers it; z kitty's
 * (below 0 under the text, below CTUI_GFX_KITTY_Z_UNDER_BG under the
 * cells' backgrounds too). Two equal ones draw the same */
typedef struct {
  uint32_t id, placement;
  uint64_t gen;
  int sx, sy, sw, sh;
  int row, col, cols, rows;
  int x, y, w, h;
  int z;
} CTUI_WM_TERM_VT_IMAGE;

/* the placements as of the last ctui_wm_term_vt_cells(), into out (up to
 * cap; their count, all of them); *changed 1 when they may differ from
 * the last call's (0 when they're surely the same) */
int ctui_wm_term_vt_images(CTUI_WM_TERM_VT *vt, CTUI_WM_TERM_VT_IMAGE *out,
                           int cap, int *changed);
/* im's part as width x height RGBA, malloc'd; NULL if its pixels aren't
 * there (yet). Valid until the terminal next changes, as the list is */
unsigned char *ctui_wm_term_vt_image_rgba(CTUI_WM_TERM_VT *vt,
                                          const CTUI_WM_TERM_VT_IMAGE *image,
                                          int *width, int *height);
/* ms until an animation's next frame is due (as of the last cells()), -1
 * none playing */
long ctui_wm_term_vt_frame_due(const CTUI_WM_TERM_VT *vt);

/* clips a placement drawn at px rect (`left_px`, `top_px`, `px_w`, `px_h`) of
 * the pane (its origin the top-left cell's corner; px of `cell_w` x `cell_h`
 * cells, rows x cols of them) and its source part into im's cells and rects:
 * 0, or -1 when no part of it shows. Pure, for the tests */
int ctui_wm_term_vt_clip(CTUI_WM_TERM_VT_IMAGE *image, long left_px,
                         long top_px, long px_w, long px_h, int rows, int cols,
                         int cell_w, int cell_h);

#endif
