#ifndef CTUI_WM_APPSHELL_H
#define CTUI_WM_APPSHELL_H

#include "json/buf.h"

#include "ctui.h"
#include "look/look.h"
#include "look/picto.h"
#include "node/ui.h"
#include "widgets/style.h" /* ctui's */

/* a path's room here: PATH_MAX, without asking every includer for the
 * feature macro <limits.h> hides it behind under -std=c11 */
#define CTUI_WM_APPSHELL_PATH 4096

/* The shell every built-in app runs in (apps/NAME/ -> ctui-NAME: files,
 * settings, vms). An app runs in any terminal on its own, and integrates
 * when the supervisor's hub answers:
 * - colours: the config's "apps" object (config.h), over ctui's defaults;
 *   a config that doesn't load leaves the defaults (logged)
 * - the log: $XDG_STATE_HOME/ctui-wm/apps/NAME.log, not the cwd (a file
 *   manager's cwd is the user's)
 * - --popup: an overlay the supervisor opened (a file chooser): it closes
 *   when it loses the focus, and Esc should close it too (the app's
 *   router asks ctui_wm_appshell_esc_quits())
 * - opening: a file with its default app (a terminal app in a new tab of
 *   the terminal zone, in the file's directory), or a command in a tab,
 *   through the hub ({"cmd":"app"}, super_launcher.c); without one, a
 *   terminal program runs in the app's own terminal (ctui steps aside:
 *   ctui_suspend()) and anything else detached
 *
 * - driven from outside: with $CTUI_UI_NODES=1 (or --ui-nodes, which sets
 *   it) the app publishes ctui's ui/ control nodes as ctui-NAME (its
 *   screen, input as triggers: node/ui.h, notes/ui-nodes.md), what the
 *   screens' harness drives it through
 *
 * Shell flags, taken out of argv (the rest is the app's): --popup,
 * --config=PATH, --ui-nodes, --link=FD (the supervisor's: a popup's link
 * to ctui-host, drawn over instead of a terminal). */
typedef struct {
  const char *name;
  int popup;
  int hub; /* the supervisor answered at init */
  /* a popup's frame, like the supervisor's other popups (the config's
   * "popups"; widgets/frame.h): drawn or not, its stroke, round corners */
  int frame, frame_rounded;
  unsigned char frame_rgb[3];
  /* the config's "apps" colours; with a "look" (below) its control hook
   * is ours, so the app widgets' toggles, sliders and progress bars are
   * drawn in it (widgets/drawn.h) -- in kitty, else their glyphs */
  CTUI_STYLE style;
  CTUI_LOOK look; /* the config's "look" (look/lookconf.h) */
  int has_look;
  char config[CTUI_WM_APPSHELL_PATH];
  char log[CTUI_WM_APPSHELL_PATH];
  char log_note[768]; /* what init had to say, logged once the log opens */
  CTUI_UI *ui;        /* ui/ published (ctui_ui_auto()), NULL when not */
  /* set by the app before setup when it runs in a window of its own
   * (ctui's vk/host.h) instead of a terminal: the look is drawn there
   * whatever the environment says about kitty */
  int window;
  int link_fd; /* --link's: its surface on ctui-host, 0 without one */
} CTUI_WM_APPSHELL;

/* the app's screen, after init: over --link's when there's one (it or
 * nothing), over the link of the ctui-term pane it
 * runs in when there's one ($CTUI_TERM_LINK: its cells drawn as they are,
 * input as events -- notes/terminal.md t4; the look drawn, *mode
 * CTUI_GFX_KITTY), else the terminal (ctui_init(verbosity, `mode`)); its
 * size into rows x cols. 0, or -1 (no terminal either) */
int ctui_wm_appshell_start(CTUI_WM_APPSHELL *shell, int verbosity,
                           CTUI_GFX_MODE *mode, int *rows, int *cols);
/* screen's frames to the link (nothing on a terminal): after
 * ctui_app_init(), before ctui_app_run() */
void ctui_wm_appshell_attach(CTUI_WM_APPSHELL *shell, CTUI_SCREEN *screen);
/* after ctui_app_run(), before the screen's freed: the link closed */
void ctui_wm_appshell_stop(CTUI_WM_APPSHELL *shell);
/* 1 while the app draws over a link (a pane's, --link's) */
int ctui_wm_appshell_linked(void);
/* an OSC escape (whole: ESC ] ... ST or BEL) to the terminal, or over
 * the link when there's one (OSC 52's copy, kitty's 72) */
void ctui_wm_appshell_osc(const char *bytes, size_t len);
/* `text` (`len` bytes) onto the clipboard: OSC 52, as above */
void ctui_wm_appshell_copy(const char *text, size_t len);

/* before ctui_init(): takes the shell flags out of argv, loads the colours,
 * points ctui's log at the state dir (creating it). 0, or -1 for a bad
 * flag (a message on stderr) */
int ctui_wm_appshell_init(CTUI_WM_APPSHELL *shell, const char *name, int *argc,
                          char **argv);

/* a control of the app's own (a meter, a bar in a table's row) over cols
 * cells of row at col, the way the app widgets' are: non-zero when drawn
 * in the look, 0 = draw the glyphs */
int ctui_wm_appshell_control(const CTUI_WM_APPSHELL *shell, CTUI_WIDGET *self,
                             CTUI_COMPOSITOR *comp, int row, int col, int cols,
                             const CTUI_CONTROL *control, unsigned char bg);

/* a status line's panel (95's status bar) under cols cells of rows of
 * self's rows from row, at col: 1 when it's drawn (in the look, in kitty) --
 * the app then writes its text there on the style's background, which shows it;
 * 0 = as without one. Like the app widgets' controls under text, it's gone once
 * a later widget draws over it. */
int ctui_wm_appshell_panel(CTUI_WIDGET *self, int row, int col, int cols,
                           int rows);

/* app's render hooks keep what the app widgets put under their text
 * (buttons, fields, group boxes, a dialog's frame, panels): one list for
 * the frame, a placement dropped once a later widget draws over its cells,
 * the text over a button / field / panel in the look's ink. Setup does it
 * where controls are drawn; ctui_wm_appshell_under_shown(): how many are
 * shown after the last frame. */
void ctui_wm_appshell_under_hooks(const CTUI_WM_APPSHELL *shell, CTUI_APP *app);
int ctui_wm_appshell_under_shown(void);

/* The apps' own chrome in the look (appshell_look.c): each is drawn in
 * the look, in kitty, and returns 1; 0 = nothing drawn, the app draws its
 * glyphs as before. Those under text leave the cells to the caller (on
 * the style's background, its plain, dim or title colour: the look's
 * text then). */

/* the rule between two panes, down rows cells of col from row: the look's
 * splitter over the cells, on bg */
int ctui_wm_appshell_splitter(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                              int col, int rows, unsigned char bg);

/* a popup's box over rows rows of cols cells from (row, col), its cells
 * cleared: 95's window in the look (a dialog's frame, the face inside),
 * else drawn ╭─╮; title (or NULL) on its top edge, hint (or NULL) at the
 * right of its last row inside. Always drawn; 1 in the look. */
int ctui_wm_appshell_box(const CTUI_WM_APPSHELL *shell, CTUI_WIDGET *self,
                         CTUI_COMPOSITOR *comp, int row, int col, int cols,
                         int rows, const char *title, const char *hint);

/* `style` (a copy of the shell's style) as an unfocused pane's: its tables'
 * and sidebars' selection in the look's face, not the accent (95's list
 * that hasn't the focus) */
void ctui_wm_appshell_unfocused(CTUI_STYLE *style);

/* a panel sunk into the face round rows rows of cols cells from (row,
 * col): its first row and outer columns the face (a heading there in the
 * look's text), the well inside them (95's client edge, 2 px, along the
 * cells' outer sides; the cells' own background in it), so side by side
 * panels have the face between them. The caller leaves the edge cells
 * blank. */
int ctui_wm_appshell_sunken(CTUI_WIDGET *self, int row, int col, int cols,
                            int rows);

/* a list box (sunken, the groove inside) round rows rows of cols cells
 * from (row, col): the lines go inside its edges, a column in each side */
int ctui_wm_appshell_listbox(CTUI_WIDGET *self, int row, int col, int cols,
                             int rows);

/* a list's line: text over cols cells of row from col (a column in); the
 * selected one a bar across them, the look's accent (else the style's
 * selection). Always drawn. */
void ctui_wm_appshell_list_row(const CTUI_WM_APPSHELL *shell, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int row, int col,
                               int cols, const char *text, int sel);

/* an etched line across cols cells of row from col (a rule between a
 * message's headers and its text): the caller leaves the cells blank */
int ctui_wm_appshell_groove(CTUI_WIDGET *self, int row, int col, int cols);

/* pictogram `look_picto` (value of max its state; off: greyed) over the 2
 * cells of row from col on the cells' own background, its accent part in tint
 * (0xRRGGBB, or -1 for the look's accent): 2, or when it isn't drawn here (no
 * look, outside kitty, max_w < 2) text in fg / bg cut to max_w, and its width
 * (0 for NULL: a table's cell_icon, whose cell then shows its text) */
int ctui_wm_appshell_picto(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                           int col, int max_w, CTUI_LOOK_PICTO look_picto,
                           int value, int max, int off, long tint,
                           const char *text, unsigned char fg,
                           unsigned char bg);

/* the face behind a row of tabs (or buttons), cols cells of row from col */
int ctui_wm_appshell_bar(CTUI_WIDGET *self, int row, int col, int cols);

/* a tab (95's property sheet's) under cols cells of row from col, its
 * label the caller's text: cur the one shown, raised and open to what's
 * below, the others behind it; hover: one behind it under the pointer,
 * its face lit */
int ctui_wm_appshell_sheet_tab(CTUI_WIDGET *self, int row, int col, int cols,
                               int cur, int hover);

/* a splitter the user drags between two panes (notes/hover.md h5): where
 * it was dragged to, kept for the session */
typedef struct {
  int at;       /* its column from the panes' left edge (0: the app's own) */
  int dragging; /* held */
} CTUI_WM_APPSHELL_SPLIT;

/* its column: the dragged one kept within [lo, hi], else def */
int ctui_wm_appshell_split_at(const CTUI_WM_APPSHELL_SPLIT *split, int def,
                              int lo, int hi);

/* a mouse report for the splitter shown at absolute column col, over the
 * rows [row0, row1), its panes from column x0: the resize arrows over it
 * (and while it's held); a left press on it takes it, a motion moves it
 * (at = the pointer's column - x0), a release lets go. 1 when it took the
 * report: the app lays its panes out again (ctui_wm_appshell_relayout) */
int ctui_wm_appshell_split_mouse(CTUI_WM_APPSHELL_SPLIT *split,
                                 const CTUI_MOUSE_EVENT_DATA *mouse, int x0,
                                 int col, int row0, int row1);

/* every widget of app laid out again (ctui lays out on a resize only): a
 * splitter moved, a row came or went */
void ctui_wm_appshell_relayout(CTUI_APP *app);

/* a motion with no button held: only what's under the pointer follows it
 * (hover); an app's handler asks its widgets about it -- each clears its
 * own when the pointer is elsewhere -- and redraws only on a change */
static inline int ctui_wm_appshell_hovering(const CTUI_MOUSE_EVENT_DATA *m) {
  return m->action == CTUI_MOUSE_MOTION && m->button < 0;
}

/* after ctui_app_init(): mouse reports (every motion: hover), the kitty
 * keyboard protocol (ctrl/shift+Enter), and in a popup focus reports, closing
 * it on focus loss (a focus handler registered on owner). Esc stops being
 * ctui's quit key: apps have dialogs to cancel first. */
void ctui_wm_appshell_setup(CTUI_WM_APPSHELL *shell, CTUI_APP *app,
                            CTUI_WIDGET *owner);

/* the terminal's window title (kitty's tab title too, in the terminal
 * zone's strip): title, control bytes dropped. The first call saves the
 * title the terminal had (xterm's title stack, which kitty keeps too),
 * given back when the app exits; a program run here meanwhile
 * (ctui_wm_appshell_run_here) gets ours set again after it. */
void ctui_wm_appshell_title(const char *title);

/* whether Esc with nothing else to cancel should quit: in a popup */
int ctui_wm_appshell_esc_quits(const CTUI_WM_APPSHELL *shell);

/* after the run, before ctui_app_free(): what setup started that holds on
 * to the app (its ui/ nodes) let go of */
void ctui_wm_appshell_done(CTUI_WM_APPSHELL *shell);

/* opens path (made absolute) with its default app: through the hub, else
 * here (mime.h): a terminal app in this terminal, others detached. 0, or
 * -1 if nothing could be started */
int ctui_wm_appshell_open(const CTUI_WM_APPSHELL *shell, const char *path);

/* runs argv in this terminal, in cwd (NULL = ours), ctui suspended
 * meanwhile (the app redraws once it's back); its exit status, or -1 if
 * it couldn't be started */
int ctui_wm_appshell_run_here(const char *cwd, char *const argv[]);

/* a terminal program (an editor): in a tab when the hub answers, else
 * here. 0, or -1 */
int ctui_wm_appshell_terminal(const CTUI_WM_APPSHELL *shell, const char *cwd,
                              char *const argv[]);

/* runs argv in a new tab of the terminal zone, in cwd (made absolute;
 * NULL = the app's cwd): 0, or -1 without a hub (the caller runs it some
 * other way) */
int ctui_wm_appshell_tab(const CTUI_WM_APPSHELL *shell, const char *cwd,
                         char *const argv[]);

/* a file picked with ctui-files' chooser, run in this terminal (ctui
 * suspended meanwhile, like ctui_wm_appshell_run_here(); the picks come
 * back through a file, --chooser-out). mode: "open" or "save"; dir: where
 * to start (NULL: the cwd); name: a save's suggested name (or NULL);
 * title: the chooser's header (or NULL); filters: NULL-terminated
 * "NAME\tglob:*.wav\tglob:*.flac" specs (or NULL). The path into out:
 * 1 picked, 0 cancelled, -1 ctui-files couldn't be run. */
int ctui_wm_appshell_choose(const CTUI_WM_APPSHELL *shell, const char *mode,
                            const char *dir, const char *name,
                            const char *title, const char *const *filters,
                            char *out, size_t cap);

/* the argv choose() runs (for the tests): ctui-files beside our own binary
 * (a build tree, an install), else PATH's; freed with free() (one block) */
char **ctui_wm_appshell_choose_argv(const CTUI_WM_APPSHELL *shell,
                                    const char *mode, const char *dir,
                                    const char *name, const char *title,
                                    const char *const *filters,
                                    const char *out_file);

/* the hub messages the two above send (for the tests): 0, or -1 if a
 * path can't be made absolute. out is freed by the caller. */
int ctui_wm_appshell_open_msg(const char *path, CTUI_BUF *out);
int ctui_wm_appshell_tab_msg(const char *cwd, char *const argv[],
                             CTUI_BUF *out);

#endif
