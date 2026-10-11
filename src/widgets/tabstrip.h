#ifndef CTUI_WM_WIDGETS_TABSTRIP_H
#define CTUI_WM_WIDGETS_TABSTRIP_H

#include "look/drawn.h"
#include "widgets/hover.h"

#include "ctui.h"
#include "mux.h"

/* The "terminal" content: the tab strip of a kitty-window multiplexer (see
 * mux.h for the model). One instance runs in every tab, pinned to the top
 * `rows` lines (the tabs wrap onto the extra lines). It redraws from `ls`
 * whenever kitty's watcher sends it SIGUSR1, and it keeps its own tab healthy:
 * a fresh tab gets a shell, a tab whose last shell exited closes (or gets a new
 * shell if it's the only tab), and focus that lands on the strip goes back to
 * the tab's last window. One strip (ctui_wm_mux_repairer()) also gives the
 * visible tab a strip if it lacks one: a strip that crashed, or a tab kitty's
 * own new_tab made (a hidden tab gets its strip once it's switched to). The
 * visible strip also tells the supervisor the tabs and the zone's focus
 * ({"cmd":"tab","action":"state"}: the window list, Alt+Tab). Clicks:
 * left = switch tab, middle = close tab, "+" = new tab, wheel = previous/next
 * tab; on a header (a group's, a split tab's): left = go there, there
 * already fold/unfold, middle = close all of it, right = its menu. In a
 * look (`drawn`) the tabs are 95's property-sheet tabs: the one on screen
 * raised and open to the terminal under it, the others behind the sheet's
 * edge with their titles dimmed, the headers in the accent, "+" a raised
 * button. */

typedef struct {
  /* settings */
  const char *socket;   /* our zone's kitty socket (ctui_wm_zone_socket());
                         * any other $KITTY_LISTEN_ON is someone else's
                         * kitty -- a dev run -- and is left alone */
  int rows;             /* strip height in lines */
  const char *zone;     /* "SCREEN/ZONE", for the tab menu (supervisor) */
  const char *shell;    /* argv[0] for new shells, NULL = kitty's shell */
  unsigned char fg, bg; /* inactive tabs */
  unsigned char active_fg, active_bg;
  unsigned char idle_fg, idle_bg; /* the active tab while the keyboard is
                                   * elsewhere (a window, a bar) */
  int drawn; /* in the look: the strip's window on its face (the zone sets
              * it, with the colours) */

  /* state */
  CTUI_WM_KITTY kitty;
  int in_kitty;    /* 0 = standalone dev run, nothing to control */
  int had_windows; /* our tab has held a real window at some point */
  CTUI_WM_MUX mux;
  int self_tab; /* id of the tab we live in */
  int pipe_rd;  /* SIGUSR1 self-pipe, read end */
  CTUI_TIMER *debounce;
  long refreshed_ms; /* when the last refresh ran (monotonic) */
  /* tabs this strip gave a strip lately, so a refresh before the new one
   * has tagged itself doesn't add another */
  struct {
    int tab_id;
    long at_ms;
  } repaired[8];
  struct {
    int row;        /* on this line of the strip */
    int col0, col1; /* [col0, col1) */
    int tab_id;     /* 0 = the "+" button or a group */
    int group;      /* a group's header: its id */
    int window;     /* a pane's entry: its window id */
    int panes;      /* a split tab's header */
  } hits[64];
  int hit_count;
  char *reported;         /* the last state sent to the supervisor */
  long adopt_until_ms;    /* an Unsplit's strip: waits for its pane till then */
  CTUI_DRAWN_UNDER under; /* the drawn tabs under the titles */
  CTUI_WM_HOVER hover;    /* the hit under the pointer (hover.h) */
} CTUI_WM_TABSTRIP;

/* defaults for every setting above */
CTUI_WM_TABSTRIP ctui_wm_tabstrip_make(void);

void ctui_wm_tabstrip_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* call once after ctui_app_init(): hooks up kitty, SIGUSR1, the mouse and
 * the resize handler, then does the first refresh */
void ctui_wm_tabstrip_setup(CTUI_WIDGET *self);

/* re-reads `ls` and enforces the invariants above; 1 if anything visible
 * changed */
int ctui_wm_tabstrip_refresh(CTUI_WIDGET *self);

#endif
