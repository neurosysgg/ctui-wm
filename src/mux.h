#ifndef CTUI_WM_MUX_H
#define CTUI_WM_MUX_H

#include "base/kittyctl.h"

/* The terminal multiplexer of a "terminal" zone, as seen through kitty's
 * `ls`. kitty itself is the only owner of the state: every tab is a real
 * kitty tab (the tab bar hidden), and every tab carries one "strip"
 * window -- a ctui-wm zone process tagged with the user var ctui_wm=strip,
 * pinned to the top of the tab's splits layout, drawing the tab strip. The
 * rest of the tab is ordinary kitty windows in whatever splits the user
 * made. So there's nothing to sync or restore: each strip reads `ls`
 * whenever kitty says something changed (the watcher, see super.c) and
 * draws that. */

#define CTUI_WM_STRIP_VAR "ctui_wm"
#define CTUI_WM_STRIP_VALUE "strip"

/* Tab groups: foldable folders of whole tabs, nested to any depth, each
 * group a run of neighbouring tabs. Stored in kitty like everything else:
 * the strip window of every tab carries its path, outermost group first,
 * in this user var: "ID,FOLDED,NAME/ID,FOLDED,NAME..." (NAME with '%',
 * ',' and '/' as %25, %2C, %2F). A group's id is unique in the zone; its
 * folded flag and name are repeated in every member (all written
 * together). A tab without a strip is in no group. */
#define CTUI_WM_GROUP_VAR "ctui_wm_group"

/* A tab split into panes shows in the strip like a group of its own: a
 * header, then one entry per pane. Its strip window carries the header's
 * state in this user var: "FOLDED,LAYOUT,NAME" (LAYOUT one of
 * ctui_wm_mux_layouts, set by an arrange, empty for a tab split by hand;
 * NAME the user's, shown instead of the layout's, may hold commas) */
#define CTUI_WM_PANES_VAR "ctui_wm_panes"

/* "X,Y" (logical px in the zone) set on a terminal zone's active window by
 * the supervisor when a click gave the zone the keyboard: the zone's
 * kitty watcher focuses the pane there (river sends the click before the
 * keyboard, and kitty only switches panes on a click while focused) */
#define CTUI_WM_CLICK_VAR "ctui_wm_click"

typedef struct {
  int id;
  int is_strip;
  int is_focused; /* has keyboard focus (at most one window overall) */
  int lines;
  char *title;
  char *cwd; /* NULL if kitty didn't say */
} CTUI_WM_MUX_WINDOW;

typedef struct {
  int id;
  int folded;
  char *name;
} CTUI_WM_MUX_GROUP;

typedef struct {
  int id;
  int is_active;
  char *title;   /* of `last` -- the strip's own title never shows */
  int strip;     /* the strip window's id, 0 if the tab has none; of two,
                  * the one on top (else the first) */
  int strips;    /* strip windows: more than 1 = the others close themselves */
  int strip_top; /* the strip is where it belongs: on top, full width */
  int last;      /* most recently active non-strip window, 0 if none */
  CTUI_WM_MUX_WINDOW *windows;
  int window_count;
  CTUI_WM_MUX_GROUP *groups; /* its group path, outermost first */
  int depth;
  int panes;          /* real (non-strip) windows */
  double focused_at;  /* kitty's last_focused_at, newest of its real
                       * windows (monotonic s; 0 = never) */
  int panes_folded;   /* CTUI_WM_PANES_VAR's */
  char *panes_layout; /* CTUI_WM_PANES_VAR's, "" if none */
  char *panes_name;   /* CTUI_WM_PANES_VAR's, "" if none */
} CTUI_WM_MUX_TAB;

/* owns everything it points to. Deliberately not the parsed `ls` itself:
 * every tab has a strip holding one of these, and `ls` grows with the tab
 * count (~5 KiB of JSON per tab), so keeping it would make the strips'
 * memory quadratic in tabs. */
typedef struct {
  CTUI_WM_MUX_TAB *tabs;
  int tab_count;
  int focused;       /* the panel has the keyboard (a window is_focused) */
  char **strip_argv; /* NULL-terminated argv of some strip, to clone one */
} CTUI_WM_MUX;

/* builds the model from a parsed `listing` and frees `listing`; the first
 * OS window is the zone's panel. 0/-1. */
int ctui_wm_mux_from_ls(CTUI_WM_MUX *mux, CTUI_JSON *listing);
/* `ls` + ctui_wm_mux_from_ls() */
int ctui_wm_mux_load(CTUI_WM_MUX *mux, const CTUI_WM_KITTY *kitty);
void ctui_wm_mux_free(CTUI_WM_MUX *mux);

/* lookups; NULL if absent */
CTUI_WM_MUX_TAB *ctui_wm_mux_active_tab(const CTUI_WM_MUX *mux);
CTUI_WM_MUX_TAB *ctui_wm_mux_tab_of(const CTUI_WM_MUX *mux, int window_id);
CTUI_WM_MUX_WINDOW *ctui_wm_mux_window(const CTUI_WM_MUX *mux, int window_id);
/* the window with keyboard focus, else the active tab's `last` */
CTUI_WM_MUX_WINDOW *ctui_wm_mux_focused(const CTUI_WM_MUX *mux);

/* --- actions --- */

/* opens a new tab with its own strip (at the end; right after the active
 * one when that is in a group, whose groups it joins), which then
 * fills it with a shell in cwd (NULL: the focused window's) -- running
 * the command line cmd first, if not NULL (the launcher's shift+Enter).
 * 0/-1. */
int ctui_wm_mux_new_tab(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                        const char *cwd, const char *cmd);

/* the strip that repairs tabs without one: the lowest strip window id, so
 * exactly one strip acts however many were nudged (0 if none) */
int ctui_wm_mux_repairer(const CTUI_WM_MUX *mux);

/* gives tab_id (which has no strip but a real window, next_to) a strip
 * cloned from another tab's; the new strip moves itself to the top (it
 * sees CTUI_WM_STRIP_REPAIR in its environment). Its window id, or -1 */
int ctui_wm_mux_add_strip(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                          int tab_id, int next_to);

/* switches to tab_id and puts focus on its last real window, not its
 * strip */
int ctui_wm_mux_focus_tab(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                          int tab_id);

/* the id of `tab`'s pane number `nth` (from 1, in the strip's order: kitty's,
 * strip left out); 0 if `tab` has fewer */
int ctui_wm_mux_pane(const CTUI_WM_MUX_TAB *tab, int nth);

/* splits the focused window into one of the main-zone sub-layouts
 * (KZones "Docked to Widgets"): "halves" (left | right), "stack"
 * (top / bottom), "55/27.5" (two thirds | one third) or "quad". 0, or -1
 * for an unknown name / no window to split. */
int ctui_wm_mux_layout(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                       const char *name);

/* --- tab groups --- */

/* parses a CTUI_WM_GROUP_VAR value into *out (malloc'd, free with
 * ctui_wm_mux_groups_free()); the depth. Broken entries are skipped. */
int ctui_wm_mux_groups_parse(const char *text, CTUI_WM_MUX_GROUP **out);
/* the var's value for a path (malloc'd) */
char *ctui_wm_mux_groups_format(const CTUI_WM_MUX_GROUP *group, int depth);
void ctui_wm_mux_groups_free(CTUI_WM_MUX_GROUP *group, int depth);

/* what a group change does to each tab's path, worked out on the model
 * alone (tested without kitty). new_paths/new_depths get one path per
 * tab (a copy of the old one where unchanged); *move is how many places
 * the active tab has to move right (ungroup from the middle of a group
 * moves it past the group's end). 0, or -1 when there's nothing to do. */
typedef struct {
  CTUI_WM_MUX_GROUP **paths;
  int *depths;
  int count;
  int move;
} CTUI_WM_MUX_REGROUP;
/* the active tab joins its left neighbour: into the neighbour's group one
 * level deeper per call where the neighbour is deeper, else both into a
 * new group ("Group N") */
int ctui_wm_mux_plan_group_left(const CTUI_WM_MUX *mux,
                                CTUI_WM_MUX_REGROUP *regroup);
/* the active tab leaves its innermost group */
int ctui_wm_mux_plan_ungroup(const CTUI_WM_MUX *mux,
                             CTUI_WM_MUX_REGROUP *regroup);
/* group_id folds (fold 1), unfolds (0) or toggles (-1) */
int ctui_wm_mux_plan_fold(const CTUI_WM_MUX *mux, int group_id, int fold,
                          CTUI_WM_MUX_REGROUP *regroup);
/* group_id goes away, its tabs stay where they are one level up */
int ctui_wm_mux_plan_dissolve(const CTUI_WM_MUX *mux, int group_id,
                              CTUI_WM_MUX_REGROUP *regroup);
/* group_id gets name (not empty) */
int ctui_wm_mux_plan_rename(const CTUI_WM_MUX *mux, int group_id,
                            const char *name, CTUI_WM_MUX_REGROUP *regroup);
/* moving group_id one place left (dir < 0) or right among its siblings
 * (tabs and whole groups in the same parent) swaps two neighbouring runs
 * of tabs, [*a0, *a1) and [*a1, *b1); -1 at its parent's edge */
int ctui_wm_mux_plan_move_group(const CTUI_WM_MUX *mux, int group_id, int dir,
                                int *a0, int *a1, int *b1);
/* the active tab's innermost group's id, 0 if it's in none */
int ctui_wm_mux_innermost_group(const CTUI_WM_MUX *mux);
void ctui_wm_mux_regroup_free(CTUI_WM_MUX_REGROUP *regroup);

/* writes a plan to kitty: the paths that changed onto their strips, then
 * the move. 0/-1 */
int ctui_wm_mux_regroup_apply(const CTUI_WM_KITTY *kitty,
                              const CTUI_WM_MUX *mux,
                              const CTUI_WM_MUX_REGROUP *regroup);

/* plan + apply, for `ctui-wm ctl group|ungroup` and the menus */
int ctui_wm_mux_group_left(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux);
int ctui_wm_mux_ungroup(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux);
int ctui_wm_mux_fold(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                     int group_id, int fold);
int ctui_wm_mux_dissolve(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                         int group_id);
int ctui_wm_mux_rename(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                       int group_id, const char *name);
/* plan_move_group, then the tabs moved in kitty (the active tab stays
 * active) */
int ctui_wm_mux_move_group(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                           int group_id, int dir);
/* the same for tab_id alone: past its neighbour among its siblings (a tab
 * or a whole group), staying in its groups */
int ctui_wm_mux_plan_move_tab(const CTUI_WM_MUX *mux, int tab_id, int dir,
                              int *a0, int *a1, int *b1);
int ctui_wm_mux_move_tab(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                         int tab_id, int dir);

/* where going to group_id lands: its tab used last (focused_at), else its
 * first; NULL if no tab is in it */
const CTUI_WM_MUX_TAB *ctui_wm_mux_group_target(const CTUI_WM_MUX *mux,
                                                int group_id);

/* Unsplit: tab's panes after the first each into a tab of their own,
 * right after it and in its groups, in their order (a new strip each,
 * which adopts the pane instead of starting a shell: CTUI_WM_STRIP_ADOPT).
 * Each new tab is on screen for its move (the strip back on top is a
 * layout action there); tab_id is again at the end. 0/-1 */
int ctui_wm_mux_unsplit(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                        int tab_id);
#define CTUI_WM_STRIP_ADOPT "CTUI_WM_STRIP_ADOPT"

/* whether window_id touches the top of its tab's panes in a parsed `ls`
 * tab (layout_state): moving it up would swap it with the strip */
int ctui_wm_mux_at_top(const CTUI_JSON *tab, int window_id);
/* swaps the active tab's focused pane with its neighbour towards dir
 * ("left", "right", "top", "bottom"; never with the strip). 0, or -1 if
 * there's nothing there */
int ctui_wm_mux_move_pane(const CTUI_WM_KITTY *kitty, const char *dir);

/* the list of layout names above, NULL-terminated */
extern const char *const ctui_wm_mux_layouts[];

/* a layout's short name for the strip ("Halves", ...); "Split" for none
 * or an unknown one */
const char *ctui_wm_mux_layout_label(const char *name);

/* tab's panes header: layout and name (NULL = keep the tab's), folded 0/1
 * (-1 = toggle), written to its strip. 0/-1 */
int ctui_wm_mux_set_panes(const CTUI_WM_KITTY *kitty,
                          const CTUI_WM_MUX_TAB *tab, const char *layout,
                          int folded, const char *name);
/* what the header shows: the name, else the layout's label */
const char *ctui_wm_mux_panes_label(const CTUI_WM_MUX_TAB *tab);

/* renames tab: a split tab's header (ctui_wm_mux_set_panes), else its
 * window's title (kitty's, over the one the shell sets; "" gives the
 * shell's back). 0/-1 */
int ctui_wm_mux_rename_tab(const CTUI_WM_KITTY *kitty,
                           const CTUI_WM_MUX_TAB *tab, const char *name);
/* what renaming tab starts from: the header's name or the tab's title */
const char *ctui_wm_mux_tab_name(const CTUI_WM_MUX_TAB *tab);

/* the tabs as the window list shows them (winlist.h), a JSON array into
 * out: in order, each group's header {"group":ID,"name","depth","folded",
 * "count"} before its tabs, each tab {"tab":ID,"title","depth","panes",
 * "folded","active"}, and after a split tab its panes {"tab":ID,
 * "window":ID,"title","depth","active"} one level deeper, the active one
 * its focused pane. A folded group's tabs and a folded split tab's panes
 * are left out (the one you're in stays, as in the strip), and so are the
 * headers inside a folded group.
 * Tab titles are ctui_wm_mux_tab_name()'s, all cut to
 * CTUI_WM_MUX_SUMMARY_COLS columns. */
#define CTUI_WM_MUX_SUMMARY_COLS 40
void ctui_wm_mux_summary(const CTUI_WM_MUX *mux, CTUI_BUF *out);

/* one cell of an arrangement: split off cell `parent` (an earlier one),
 * side by side (horizontal) or below it */
typedef struct {
  int parent;
  int horizontal;
} CTUI_WM_MUX_CELL;

/* the cells for arranging `window_count` windows as layout name: the layout's
 * own cells (cell 0 = the anchor, the rest in order), then one more for each
 * window beyond them, each stacked below the one before. *bias gets cell 0's
 * share of its first split in % (0 = even). The cell count, or -1 for an
 * unknown name / more than cap cells. */
int ctui_wm_mux_arrange_plan(const char *name, int window_count,
                             CTUI_WM_MUX_CELL *cells, int cap, double *bias);

/* in one tab of `ls` (with its "layout_state" and "groups"): 1 if
 * window_id's split is side by side, 0 if one above the other, -1 if the
 * window isn't in a split. top is set when window_id's split is the
 * whole tab with the window on top (a strip where it belongs). */
int ctui_wm_mux_split_of(const CTUI_JSON *tab, int window_id, int *top);

/* re-arranges the active tab's windows (the focused one first, then the
 * rest in kitty's order) into one of the layouts above, keeping every
 * window and its process: the others are parked in tabs of their own
 * (never shown) and brought back one by one next to the right cell. A
 * layout with more cells than windows gets new shells in the focused
 * window's directory; windows beyond its cells stack in its last one.
 * 0, or -1 (unknown name, nothing to arrange, kitty didn't answer). */
int ctui_wm_mux_arrange(const CTUI_WM_KITTY *kitty, const CTUI_WM_MUX *mux,
                        const char *name);

#endif
