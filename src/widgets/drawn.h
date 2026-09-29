#ifndef CTUI_WM_DRAWN_H
#define CTUI_WM_DRAWN_H

#include "ctui.h"
#include "look/control.h"

/* Drawn controls (look/control.h) in a zone: each state painted once at
 * its cells' exact device pixels into a PNG named by its key
 * ($XDG_RUNTIME_DIR/ctui-wm/look-KEY.png, shared by every zone), then
 * placed and shown like an icon (icon.h: its ids, its LRU). A state that
 * comes back is just its id again. */

/* the image id for c over cols x rows cells in l, painting and placing it
 * the first time; 0 when icons are off (text instead) or the cell size is
 * unknown */
unsigned int ctui_wm_drawn_id(const CTUI_WM_CONTROL *c, const CTUI_WM_LOOK *l,
                              int cols, int rows);

/* shows it at (row, col) over bg; nothing for id 0 */
void ctui_wm_drawn_put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                       int col, unsigned int id, int cols, int rows,
                       unsigned char bg);

/* a cell's size in device px to paint at instead of asking the terminal
 * (TIOCGWINSZ): tests; 0, 0 asks again */
void ctui_wm_drawn_cell(int cw, int ch);

/* where the PNG of c drawn w x h px goes, into out (cap bytes) */
void ctui_wm_drawn_path(const CTUI_WM_CONTROL *c, const CTUI_WM_LOOK *l,
                        int w, int h, char *out, size_t cap);

#endif
