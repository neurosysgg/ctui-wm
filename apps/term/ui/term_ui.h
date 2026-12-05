#ifndef CTUI_WM_TERM_UI_H
#define CTUI_WM_TERM_UI_H

/* ctui-term's screen: the state main.c and termstrip.c share */

#include "base/hubconn.h"
#include "base/kittyconf.h"
#include "ctui.h"
#include "link/hostwin.h"
#include "node/ui.h"
#include "termctl.h"
#include "termglide.h"
#include "termmux.h"
#include "vt.h"
#include "widgets/popmenu.h"
#include "widgets/tabstrip.h"

#include <sys/types.h>

#define TERM_SCROLLBACK 10000
#define TERM_PASTE_MS 500
#define TERM_TICK_MS 100
/* the cursor's blink, kitty's defaults: on and off a half each, still
 * after that long without a key */
#define TERM_BLINK_MS 500
#define TERM_BLINK_STOP_MS 15000
#define TERM_MAX_PLACES 128
#define TERM_MAX_REAP 64
/* drag and drop's pipes watched at once (termdrop.c) */
#define TERM_DND_WATCHES 16
/* the borders: the focused pane's in the look's accent, the rest grey */
#define TERM_ACCENT 0x8058c8
#define TERM_BORDER 0x585858

typedef struct TERM_UI TERM_UI;
/* a ctui app drawing a pane over the link (termlink.c) */
typedef struct TERM_LINKED TERM_LINKED;
struct CTUI_LINK;
struct CTUI_WM_TERM_DND;

/* a pane's terminal: the mux's CTUI_WM_TERM_PANE.data */
typedef struct {
  TERM_UI *ui;
  int id; /* the mux's pane id */
  CTUI_WM_TERM_VT *vt;
  CTUI_IO_WATCH *watch;
  int fd;
  pid_t pid;
  int rows, cols;
  /* the history's view gliding by pixels (termglide.h): the pixels the
   * screen is drawn up by, a scroll layer's offset over the pane */
  CTUI_WM_TERM_GLIDE glide;
  int glide_dy;
  /* the find bar: open, its needle, where it is */
  int finding;
  char needle[256];
  int found; /* the search's answer: -1 none */
  size_t index, total;
  /* its pictures on the host (termpics.c): what each shows, its id there,
   * the frame they were last drawn in */
  struct TERM_PIC *pics;
  int npics;
  unsigned pics_frame;
  /* a ctui app on its pty drawing over the link instead (termlink.c);
   * NULL: the terminal's cells */
  TERM_LINKED *linked;
  /* the working directory last added to the recent folders (termcwd.c);
   * NULL: none yet */
  char *noted;
  uint64_t started_ms; /* its program's start, for --on-exit's guard */
  /* the program in front of its shell (termcwd.c): its group, since
   * when, whether its folder went into the programs' file */
  pid_t front;
  uint64_t front_ms;
  int front_noted;
} TERM_PANE;

struct TERM_UI {
  CTUI_APP app;
  CTUI_SCREEN *screen;
  CTUI_WIDGET strip_w; /* the top strip_rows: termstrip.c */
  CTUI_WIDGET grid_w;
  CTUI_WM_TABSTRIP strip;
  int strip_rows;
  CTUI_HOSTWIN *hostwin;
  /* a zone ("SCREEN/ZONE", --zone): the supervisor's hub hears where
   * the keyboard is (termsock.c), so the WM's super+shift+arrow comes
   * to the panes as move-pane */
  const char *zone;
  CTUI_WM_HUBCONN hub;
  int hub_told;    /* the focus it last heard, -1 none */
  char *hub_state; /* the tabs' state it last heard (NULL: none) */
  int hub_dirty;   /* the tabs may have changed since */
  CTUI_WM_TERM_MUX mux;
  CTUI_WM_TERM_KEYS keys; /* a zone's "keys" (--key=), run as verbs */
  char **prog;    /* the first pane's program; later ones get the shell */
  char *shell[2]; /* $SHELL */
  /* --blank: a blank tab's program, the first pane's too without -e
   * (ctui-dial, notes/dial.md); NULL: the shell. With it the panes'
   * folders go into the recent folders (termcwd.c, launcher/dirs.h) */
  char *blank[2];
  /* --on-exit=blank: a pane whose shell ends gets the blank program again
   * instead of closing (the dial's "on_exit": "dial") */
  int on_exit_blank;
  char dirs_file[4096];
  char progs_file[4096]; /* the programs' folders (launcher/dirs.h) */
  unsigned cwd_ticks;    /* the tick's count, for termcwd.c's reads */
  uint32_t pal[CTUI_WM_KITTY_COLOURS];
  int have_pal;
  int rows, cols;
  /* the screen's scroll layers handed to the panes' apps this frame (ctui's
   * core/screen.h): each app's own, at its pane's place */
  int nlayer;
  CTUI_TIMER *glide_timer; /* while a pane's view glides */
  int status;              /* the last program's exit, for ours */
  int grab;                /* the pane a left press went to (a selection), 0 */
  int focused;             /* the window has the keyboard */
  uint64_t blink_from;     /* ms: the last key (or the focus), blinking from */
  int blink_off;           /* the cursor in its off half: not drawn */
  int told;                /* the pane last told it has the focus, 0 */
  const char *pointer;     /* the shape last asked for */
  char *title;             /* the window's, last set */
  int over_strip;          /* the pointer is over the strip */
  int strip_scroll;        /* a fine scroll's rest over the strip */
  int running;             /* ctui_app_init() done: panes get watched */
  /* the strip's right-click menu (termstrip.c), drawn over everything by
   * overlay_w, and what it's for */
  CTUI_WIDGET overlay_w;
  CTUI_POPMENU menu;
  CTUI_POPMENU_ITEM items[16], arrange[4];
  char labels[2][96];
  int menu_tab, menu_group;
  /* the control socket (termsock.c): `ctui-wm ctl`'s verbs */
  int listen_fd;
  CTUI_IO_WATCH *listen_watch;
  char *sock_path;
  /* ui/ and term/ as control nodes ($CTUI_UI_NODES; termsock.c) */
  CTUI_UI *uinodes;
  CTUI_NODE *n_tabs;
  /* the rename prompt on the last row: 0 none, else what it renames */
  int renaming, rename_id;
  char rename[128];
  /* programs hung up on and not gone yet: the tick reaps them */
  pid_t reap[TERM_MAX_REAP];
  int reaps;
  unsigned frame; /* grid_render()'s count: panes not drawn in it hide */
  /* drag and drop (termdrop.c, kitty's OSC 72 over the host's): the
   * link's app end, the protocol, its pipes' watches */
  struct CTUI_LINK *link;
  struct CTUI_WM_TERM_DND *dnd;
  struct {
    int fd;
    CTUI_IO_WATCH *w;
  } dnd_w[TERM_DND_WATCHES];
  int dnd_nw;
  /* the socket ctui apps in the panes link to ($CTUI_TERM_LINK) */
  int link_fd;
  CTUI_IO_WATCH *link_watch;
  char *link_path;
};

/* after a change to the mux: sizes, the title, the focus reports; quits
 * when the last tab went */
void term_ui_changed(TERM_UI *ui);
/* a pane the mux just made: a shell in it, or it goes again. 0/-1 */
int term_ui_spawn(TERM_UI *ui, CTUI_WM_TERM_PANE *p);
/* the same running line first, in an interactive shell that stays */
int term_ui_spawn_line(TERM_UI *ui, CTUI_WM_TERM_PANE *p, const char *line);
/* a blank tab's program (--blank) in p, else the shell; titled by the
 * shell's name, which it execs. 0/-1 */
int term_ui_spawn_blank(TERM_UI *ui, CTUI_WM_TERM_PANE *p);
/* a blank new tab where the focused pane is */
void term_ui_new_tab(TERM_UI *ui);
/* the blank program in p in place of its idle shell (`dial`, super+d),
 * in the shell's folder; 0, or -1 with why in why (no --blank, a
 * program running in front of the shell) */
int term_ui_redial(TERM_UI *ui, CTUI_WM_TERM_PANE *p, char *why, size_t cap);
/* in a pane --on-exit reopened: ctrl+d in the dial then closes it */
#define TERM_REOPENED_ENV "CTUI_WM_DIAL_REOPENED"

/* termcwd.c: the panes' working directories, read from /proc (the
 * foreground process group's, else the shell's) */
/* p's cwd brought up to date; with --blank a new one is noted */
void term_ui_cwd_refresh(TERM_UI *ui, CTUI_WM_TERM_PANE *p);
/* the focused pane's: before a new tab or split copies it */
void term_ui_cwd_focused(TERM_UI *ui);
/* from the tick: every pane's, every TERM_CWD_TICKS ticks */
void term_ui_cwd_tick(TERM_UI *ui);
#define TERM_CWD_TICKS 20
/* a program in front this long goes into the programs' folders */
#define TERM_PROG_MS 10000
/* the pointer's shape (a CSS cursor name), asked for when it changes */
void term_ui_pointer(TERM_UI *ui, const char *shape);

/* a pane by its mux id; the one at the window's cell row, col and its
 * place in the grid (r: the grid widget's cells) -- NULL for none */
TERM_PANE *term_ui_pane(TERM_UI *ui, int id);
TERM_PANE *term_ui_pane_at(TERM_UI *ui, int row, int col, CTUI_WM_TERM_RECT *r);

/* a pane's title (its program set it), the clipboard set to text (a
 * program's OSC 52): main.c's, for the link too */
void term_ui_pane_title(TERM_PANE *tp, const char *title);
const char *term_ui_pane_title_of(TERM_PANE *tp);
void term_ui_clip_text(TERM_UI *ui, const char *data, size_t n);

/* ctui apps over the link (termlink.c, notes/terminal.md t4): the socket
 * ($CTUI_TERM_LINK for the panes) opened before the first pane, watched
 * once the loop runs, closed at the end */
int term_link_open(TERM_UI *ui);
void term_link_watch(TERM_UI *ui);
void term_link_close(TERM_UI *ui);
/* the pane's app when it's drawing it (not aside), NULL */
TERM_LINKED *term_link_shown(const TERM_PANE *tp);
/* its cells into the pane's place r (the widget's), its pictures there */
void term_link_draw(TERM_PANE *tp, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    CTUI_WM_TERM_RECT r);
/* after a frame: the pictures of linked panes it didn't draw go */
void term_link_frame_done(TERM_UI *ui);
/* the pointer's shape it asked for (NULL: not linked) */
const char *term_link_pointer(const TERM_PANE *tp);
/* the pane's size changed: the app's grid follows */
void term_link_resized(TERM_PANE *tp);
/* input for the pane (keys, the mouse at the pane's cells, focus): 1 when
 * its app took it */
int term_link_event(TERM_PANE *tp, const CTUI_EVENT *ev);
/* a whole OSC 72 code for the pane (termdnd's): 1 when its app took it */
int term_link_osc(TERM_PANE *tp, const char *b, size_t n);
/* the pane going: its apps' links closed */
void term_link_pane_gone(TERM_PANE *tp);

/* drag and drop over the window (termdrop.c): on link (NULL: none);
 * before the panes start, after they've gone */
void term_drop_init(TERM_UI *ui, struct CTUI_LINK *link);
void term_drop_free(TERM_UI *ui);

/* a pane's pictures (termpics.c, the kitty graphics protocol): sent to
 * the host where they changed, the pane's top left cell at row0, col0 of
 * the screen (0-based); after its cells in a frame. term_pics_hide()
 * takes away those of panes the frame didn't draw (another tab's),
 * term_pics_drop() a pane's own */
void term_pics_draw(TERM_PANE *tp, int row0, int col0);
void term_pics_hide(TERM_UI *ui);
void term_pics_drop(TERM_PANE *tp);

/* the tab strip (termstrip.c): its widget's render and layout, and the
 * mouse over it (1 when something changed) */
void term_strip_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void term_strip_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int term_strip_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);
/* the menu and the rename prompt: their keys first (1 when taken), the
 * overlay widget (full size, last) drawing them */
int term_strip_key(TERM_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *k);
int term_strip_modal(const TERM_UI *ui);
void term_overlay_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void term_overlay_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* "arrange-menu", "rename", "rename-group" asked for by a verb: the
 * active tab's menu of presets, the prompt. 0/-1 */
int term_strip_ask(TERM_UI *ui, const char *what);

/* the control socket (termsock.c): listening at path (made unique and
 * private under $XDG_RUNTIME_DIR/ctui-wm/ when NULL; 0/-1), its clients
 * taken once ctui_app_init() ran (term_sock_watch()); closed and removed
 * at the end */
/* a verb line (termctl.h) done on the mux, as the socket's are; its
 * CTUI_WM_TERM_CTL_* (the reply logged, the screen told) */
int term_ctl_run(TERM_UI *ui, const char *line);
int term_sock_open(TERM_UI *ui, const char *path);
void term_sock_watch(TERM_UI *ui);
void term_sock_close(TERM_UI *ui);
/* a zone's hub connection (--zone): started after ctui_app_init();
 * term_hub_report() tells it the keyboard's whereabouts and the tabs (the
 * window list, Alt+Tab: what the kitty zone's strip says) when they
 * changed since it last heard (the tick retries one it missed);
 * term_hub_dirty() marks the tabs as maybe changed */
void term_hub_start(TERM_UI *ui);
void term_hub_report(TERM_UI *ui);
void term_hub_dirty(TERM_UI *ui);
void term_hub_free(TERM_UI *ui);
/* the nodes, when $CTUI_UI_NODES asks for them: ui/ (node/ui.h),
 * term/tabs (`ls`'s JSON, kept current) and term/ctl (a verb written, its
 * reply read back); after ctui_app_init(). term_nodes_update() after a
 * change, term_nodes_close() before ctui_app_free() */
void term_nodes_open(TERM_UI *ui);
void term_nodes_update(TERM_UI *ui);
void term_nodes_close(TERM_UI *ui);

#endif
