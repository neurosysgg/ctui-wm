#ifndef CTUI_WM_APPSHELL_H
#define CTUI_WM_APPSHELL_H

#include "base/json.h"

#include "ctui.h"
#include "look/look.h"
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
 * Shell flags, taken out of argv (the rest is the app's): --popup,
 * --config=PATH. */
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
  CTUI_WM_LOOK look; /* the config's "look" (look/lookconf.h) */
  int has_look;
  char config[CTUI_WM_APPSHELL_PATH];
  char log[CTUI_WM_APPSHELL_PATH];
  char log_note[768]; /* what init had to say, logged once the log opens */
} CTUI_WM_APPSHELL;

/* before ctui_init(): takes the shell flags out of argv, loads the colours,
 * points ctui's log at the state dir (creating it). 0, or -1 for a bad
 * flag (a message on stderr) */
int ctui_wm_appshell_init(CTUI_WM_APPSHELL *sh, const char *name, int *argc,
                          char **argv);

/* a control of the app's own (a meter, a bar in a table's row) over cols
 * cells of row at col, the way the app widgets' are: non-zero when drawn
 * in the look, 0 = draw the glyphs */
int ctui_wm_appshell_control(const CTUI_WM_APPSHELL *sh, CTUI_WIDGET *self,
                             CTUI_COMPOSITOR *comp, int row, int col, int cols,
                             const CTUI_CONTROL *c, unsigned char bg);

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
void ctui_wm_appshell_under_hooks(const CTUI_WM_APPSHELL *sh, CTUI_APP *app);
int ctui_wm_appshell_under_shown(void);

/* after ctui_app_init(): mouse reports (with drags), the kitty keyboard
 * protocol (ctrl/shift+Enter), and in a popup focus reports, closing it
 * on focus loss (a focus handler registered on owner). Esc stops being
 * ctui's quit key: apps have dialogs to cancel first. */
void ctui_wm_appshell_setup(CTUI_WM_APPSHELL *sh, CTUI_APP *app,
                            CTUI_WIDGET *owner);

/* the terminal's window title (kitty's tab title too, in the terminal
 * zone's strip): title, control bytes dropped. The first call saves the
 * title the terminal had (xterm's title stack, which kitty keeps too),
 * given back when the app exits; a program run here meanwhile
 * (ctui_wm_appshell_run_here) gets ours set again after it. */
void ctui_wm_appshell_title(const char *title);

/* whether Esc with nothing else to cancel should quit: in a popup */
int ctui_wm_appshell_esc_quits(const CTUI_WM_APPSHELL *sh);

/* opens path (made absolute) with its default app: through the hub, else
 * here (mime.h): a terminal app in this terminal, others detached. 0, or
 * -1 if nothing could be started */
int ctui_wm_appshell_open(const CTUI_WM_APPSHELL *sh, const char *path);

/* runs argv in this terminal, in cwd (NULL = ours), ctui suspended
 * meanwhile (the app redraws once it's back); its exit status, or -1 if
 * it couldn't be started */
int ctui_wm_appshell_run_here(const char *cwd, char *const argv[]);

/* a terminal program (an editor): in a tab when the hub answers, else
 * here. 0, or -1 */
int ctui_wm_appshell_terminal(const CTUI_WM_APPSHELL *sh, const char *cwd,
                              char *const argv[]);

/* runs argv in a new tab of the terminal zone, in cwd (made absolute;
 * NULL = the app's cwd): 0, or -1 without a hub (the caller runs it some
 * other way) */
int ctui_wm_appshell_tab(const CTUI_WM_APPSHELL *sh, const char *cwd,
                         char *const argv[]);

/* a file picked with ctui-files' chooser, run in this terminal (ctui
 * suspended meanwhile, like ctui_wm_appshell_run_here(); the picks come
 * back through a file, --chooser-out). mode: "open" or "save"; dir: where
 * to start (NULL: the cwd); name: a save's suggested name (or NULL);
 * title: the chooser's header (or NULL); filters: NULL-terminated
 * "NAME\tglob:*.wav\tglob:*.flac" specs (or NULL). The path into out:
 * 1 picked, 0 cancelled, -1 ctui-files couldn't be run. */
int ctui_wm_appshell_choose(const CTUI_WM_APPSHELL *sh, const char *mode,
                            const char *dir, const char *name,
                            const char *title, const char *const *filters,
                            char *out, size_t cap);

/* the argv choose() runs (for the tests): ctui-files beside our own binary
 * (a build tree, an install), else PATH's; freed with free() (one block) */
char **ctui_wm_appshell_choose_argv(const CTUI_WM_APPSHELL *sh,
                                    const char *mode, const char *dir,
                                    const char *name, const char *title,
                                    const char *const *filters,
                                    const char *out_file);

/* the hub messages the two above send (for the tests): 0, or -1 if a
 * path can't be made absolute. out is freed by the caller. */
int ctui_wm_appshell_open_msg(const char *path, CTUI_WM_BUF *out);
int ctui_wm_appshell_tab_msg(const char *cwd, char *const argv[],
                             CTUI_WM_BUF *out);

#endif
