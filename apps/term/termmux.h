#ifndef CTUI_WM_TERM_MUX_H
#define CTUI_WM_TERM_MUX_H

/* ctui-term's multiplexer (notes/terminal.md t2): tabs, each a tree of
 * panes split in two with a bias, tabs in foldable nested groups, and a
 * split tab's header (folded, layout, name). This is the state itself, not
 * a projection of kitty's `ls` the way src/mux.c's model is. The group
 * planning (group left, ungroup, fold, dissolve, rename, moves) and the
 * presets' cells are mux.c's: ctui_wm_term_mux_view() hands its planners
 * a CTUI_WM_MUX, and the plans come back through _regroup() and
 * _move_runs().
 *
 * Pure: no ptys, no terminals, no drawing. A pane carries the UI's data
 * (its terminal and pty), freed through the mux's free_data hook; a pane
 * the model makes (a new tab, a split, a preset's or an arrange's spare
 * cell) is handed back for the UI to start a shell in. */

#include "mux.h"

typedef struct {
  int x, y, w, h;
} CTUI_WM_TERM_RECT;

typedef enum {
  CTUI_WM_TERM_LEFT,
  CTUI_WM_TERM_RIGHT,
  CTUI_WM_TERM_UP,
  CTUI_WM_TERM_DOWN,
} CTUI_WM_TERM_DIR;

typedef struct {
  int id;        /* unique in the mux, from 1, never reused */
  char *title;   /* the program's (OSC 0/2), NULL until it sets one */
  char *cwd;     /* where its shell starts (and was, if told), or NULL */
  unsigned seen; /* the mux's serial when it last had the focus */
  void *data;    /* the UI's */
} CTUI_WM_TERM_PANE;

/* a node of a tab's tree: a pane (split 0) or two children side by side
 * (CTUI_WM_TERM_SIDE: kid[0] left) or one above the other
 * (CTUI_WM_TERM_STACK: kid[0] on top) */
enum { CTUI_WM_TERM_LEAF, CTUI_WM_TERM_SIDE, CTUI_WM_TERM_STACK };
typedef struct CTUI_WM_TERM_NODE {
  int split;
  double bias; /* kid[0]'s share, 0..1 */
  struct CTUI_WM_TERM_NODE *kid[2], *up;
  CTUI_WM_TERM_PANE pane; /* a leaf's */
} CTUI_WM_TERM_NODE;

typedef struct {
  int id;
  CTUI_WM_TERM_NODE *root;   /* never NULL: a tab has a pane */
  int focus;                 /* the focused pane's id */
  unsigned seen;             /* the serial when it was last active */
  CTUI_WM_MUX_GROUP *groups; /* its group path, outermost first */
  int depth;
  int panes_folded;   /* a split tab's header folded in the strip */
  char *panes_layout; /* the preset it was arranged as, "" if none */
  char *panes_name;   /* the header's name, "" if none */
  char *name;         /* a single pane's name over its title, NULL if none */
} CTUI_WM_TERM_TAB;

typedef struct {
  CTUI_WM_TERM_TAB **tabs;
  int tab_count, tab_cap;
  int active; /* index into tabs, -1 when there are none */
  int next_tab, next_pane;
  unsigned serial; /* bumped on every focus change */
  void (*free_data)(void *data);
} CTUI_WM_TERM_MUX;

void ctui_wm_term_mux_init(CTUI_WM_TERM_MUX *mux, void (*free_data)(void *));
void ctui_wm_term_mux_free(CTUI_WM_TERM_MUX *mux);

/* --- lookups (NULL when absent) --- */
CTUI_WM_TERM_TAB *ctui_wm_term_mux_active(const CTUI_WM_TERM_MUX *mux);
CTUI_WM_TERM_TAB *ctui_wm_term_mux_tab(const CTUI_WM_TERM_MUX *mux, int tab_id);
int ctui_wm_term_mux_tab_index(const CTUI_WM_TERM_MUX *mux, int tab_id);
/* *tab gets the tab holding it (tab may be NULL) */
CTUI_WM_TERM_PANE *ctui_wm_term_mux_pane(const CTUI_WM_TERM_MUX *mux,
                                         int pane_id, CTUI_WM_TERM_TAB **tab);
/* the active tab's focused pane */
CTUI_WM_TERM_PANE *ctui_wm_term_mux_focused(const CTUI_WM_TERM_MUX *mux);
/* t's panes in order (left to right, top to bottom: the tree's): how
 * many; out (cap entries, may be NULL) gets them */
int ctui_wm_term_mux_panes(const CTUI_WM_TERM_TAB *tab, CTUI_WM_TERM_PANE **out,
                           int cap);
/* `tab`'s pane number `nth`, from 1 in that order */
CTUI_WM_TERM_PANE *ctui_wm_term_mux_nth(const CTUI_WM_TERM_TAB *tab, int nth);
/* what the strip shows for `tab`: a split tab's header name, else its preset's
 * label, else "Split"; a single pane's name, else its title, else "" */
const char *ctui_wm_term_mux_tab_label(const CTUI_WM_TERM_TAB *tab);

/* --- tabs and panes --- */

/* a new tab with one pane (cwd copied, may be NULL), active: at the end,
 * or right after the active tab when that's in a group, joining its
 * groups (mux.c's new tab). The new pane */
CTUI_WM_TERM_PANE *ctui_wm_term_mux_new_tab(CTUI_WM_TERM_MUX *mux,
                                            const char *cwd);
/* pane_id split: the new pane beside it (CTUI_WM_TERM_SIDE, on the right)
 * or below it (STACK), taking share (0..1) of the space; the focus stays.
 * Its cwd is pane_id's. The new pane, NULL if pane_id isn't there */
CTUI_WM_TERM_PANE *ctui_wm_term_mux_split(CTUI_WM_TERM_MUX *mux, int pane_id,
                                          int split, double share);
/* pane_id goes (its data freed): its sibling takes the parent's place; a
 * tab left empty goes too (ctui_wm_term_mux_close_tab). The focus moves to
 * the pane focused last. 0, -1 if not there */
int ctui_wm_term_mux_close(CTUI_WM_TERM_MUX *mux, int pane_id);
/* a tab and its panes go; the active one becomes its left neighbour (the
 * first if it was first). 0/-1 */
int ctui_wm_term_mux_close_tab(CTUI_WM_TERM_MUX *mux, int tab_id);

/* the tab made active, its focused pane keeping the focus. 0/-1 */
int ctui_wm_term_mux_focus_tab(CTUI_WM_TERM_MUX *mux, int tab_id);
/* the pane focused, its tab made active. 0/-1 */
int ctui_wm_term_mux_focus(CTUI_WM_TERM_MUX *mux, int pane_id);

/* --- geometry --- */

/* one rectangle of a tab laid out: a pane's (pane set) or a border's
 * (pane NULL; split says which way it divides) */
typedef struct {
  CTUI_WM_TERM_PANE *pane;
  int split;
  CTUI_WM_TERM_RECT r;
} CTUI_WM_TERM_PLACE;

/* `tab` laid out in area, in cells: each split gives its first child bias of
 * what's left after a one-cell border, each side at least one cell where
 * there's room. Panes and borders into out (cap entries): how many there
 * are (more than cap: the rest not written). A pane left no room is not
 * there. */
int ctui_wm_term_mux_layout(const CTUI_WM_TERM_TAB *tab, CTUI_WM_TERM_RECT area,
                            CTUI_WM_TERM_PLACE *out, int cap);
/* the pane at cell (x, y) of `tab` laid out in area, NULL on a border */
CTUI_WM_TERM_PANE *ctui_wm_term_mux_at(const CTUI_WM_TERM_TAB *tab,
                                       CTUI_WM_TERM_RECT area, int x, int y);
/* the pane next to the active tab's focused one towards dir (in area):
 * the one along that edge overlapping it most, the one focused last on a
 * tie; NULL at the edge */
CTUI_WM_TERM_PANE *ctui_wm_term_mux_neighbour(const CTUI_WM_TERM_MUX *mux,
                                              CTUI_WM_TERM_RECT area,
                                              CTUI_WM_TERM_DIR dir);
/* the focus moved there. 0, -1 at the edge */
int ctui_wm_term_mux_focus_dir(CTUI_WM_TERM_MUX *mux, CTUI_WM_TERM_RECT area,
                               CTUI_WM_TERM_DIR dir);
/* the focused pane swapped with that neighbour (their places, not their
 * contents: the focus follows the pane). 0, -1 at the edge */
int ctui_wm_term_mux_move_pane(CTUI_WM_TERM_MUX *mux, CTUI_WM_TERM_RECT area,
                               CTUI_WM_TERM_DIR dir);
/* the border on the focused pane's dir side moved by delta (share of its
 * split, 0..1) towards dir: the pane grows. 0, -1 if there's none */
int ctui_wm_term_mux_grow(CTUI_WM_TERM_MUX *mux, CTUI_WM_TERM_DIR dir,
                          double delta);

/* --- presets (mux.h's ctui_wm_mux_layouts) --- */

/* the focused pane split into a preset: halves, stack, 55/27.5 (the new
 * pane a third) or quad. The new panes into made (up to 3): how many,
 * -1 for an unknown name */
int ctui_wm_term_mux_preset(CTUI_WM_TERM_MUX *mux, const char *name,
                            CTUI_WM_TERM_PANE **made);
/* the active tab rebuilt as preset name (mux.c's arrange plan): the
 * focused pane in the first cell, the rest in their order, each keeping
 * its terminal; a cell left over gets a new pane (into made, cap entries),
 * panes past the preset's cells share its last cell evenly, one above the
 * other. The header shows the preset. How many were made, -1 for an
 * unknown name */
int ctui_wm_term_mux_arrange(CTUI_WM_TERM_MUX *mux, const char *name,
                             CTUI_WM_TERM_PANE **made, int cap);
/* tab_id's panes after its first each into a tab of their own, right
 * after it, in its groups, in their order; tab_id stays active. 0, -1 if
 * it has one pane */
int ctui_wm_term_mux_unsplit(CTUI_WM_TERM_MUX *mux, int tab_id);

/* --- the strip's header and names --- */

/* t's header: layout and name (NULL = keep), folded 0/1 (-1 toggles) */
void ctui_wm_term_mux_set_panes(CTUI_WM_TERM_TAB *tab, const char *layout,
                                int folded, const char *name);
/* a split tab's header name, else its one pane's ("" = the title again) */
void ctui_wm_term_mux_rename_tab(CTUI_WM_TERM_TAB *tab, const char *name);
/* a pane's title (the program's OSC 2), NULL clears it */
void ctui_wm_term_mux_set_title(CTUI_WM_TERM_PANE *pane, const char *title);

/* --- groups, through mux.c's planners --- */

/* the model as mux.c's CTUI_WM_MUX (free with ctui_wm_mux_free): a tab
 * per tab with its group path, header and focus age, a window per pane
 * (ids the panes', `last` the focused one), no strips. What the planners,
 * ctui_wm_mux_summary() and the strip's drawing take. */
void ctui_wm_term_mux_view(const CTUI_WM_TERM_MUX *mux, CTUI_WM_MUX *out);
/* a plan made on a view of `mux` written back: each tab's path, then the
 * active tab moved regroup->move places right. 0/-1 */
int ctui_wm_term_mux_regroup(CTUI_WM_TERM_MUX *mux,
                             const CTUI_WM_MUX_REGROUP *regroup);
/* the neighbouring runs of tabs [a0, a1) and [a1, b1) swapped (a
 * plan_move_group / plan_move_tab); the active tab stays active. 0/-1 */
int ctui_wm_term_mux_move_runs(CTUI_WM_TERM_MUX *mux, int a0, int a1, int b1);

/* plan + write back, as `ctui-wm ctl` and the menus use them; each 0, or
 * -1 when the plan had nothing to do */
int ctui_wm_term_mux_group_left(CTUI_WM_TERM_MUX *mux);
int ctui_wm_term_mux_ungroup(CTUI_WM_TERM_MUX *mux);
int ctui_wm_term_mux_fold(CTUI_WM_TERM_MUX *mux, int group_id, int fold);
int ctui_wm_term_mux_dissolve(CTUI_WM_TERM_MUX *mux, int group_id);
int ctui_wm_term_mux_rename_group(CTUI_WM_TERM_MUX *mux, int group_id,
                                  const char *name);
int ctui_wm_term_mux_move_group(CTUI_WM_TERM_MUX *mux, int group_id, int dir);
int ctui_wm_term_mux_move_tab(CTUI_WM_TERM_MUX *mux, int tab_id, int dir);
/* going to a group: its tab used last, made active. 0/-1 */
int ctui_wm_term_mux_goto_group(CTUI_WM_TERM_MUX *mux, int group_id);

#endif
