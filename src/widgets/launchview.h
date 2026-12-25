#ifndef CTUI_WM_LAUNCHVIEW_H
#define CTUI_WM_LAUNCHVIEW_H

#include "base/hubconn.h"
#include "launcher/launcher.h"
#include "launcher/zcomp.h"

#include "look/drawn.h"
#include "widgets/scrollbar.h"

#include "ctui.h"

/* The launcher popup (`ctui-wm launcher-popup`, which the supervisor
 * launches for `ctui-wm launcher` -- bind that to Meta). The top row is
 * the command line (just type), below it the candidates launcher.h offers
 * for it, and a hint row at the bottom.
 * Keys: Enter runs the selection (or the line as typed when nothing is
 * selected), shift+Enter runs it in a new tab of the terminal zone,
 * ctrl+Enter moves the app's window into that zone; Tab completes (the
 * selection, else the common part), up/down/pgup/pgdn/shift+Tab move the
 * selection. The line edits like a shell's: left/right (ctrl: a word),
 * home/end, ctrl+a/e, backspace, delete, ctrl+w (a word before the
 * cursor), ctrl+u / ctrl+k (everything before / after it). What's before
 * the cursor is what completes; with text after it nothing is
 * preselected, and Tab keeps that text. Esc, ctrl+c or a click elsewhere
 * (focus loss) close it. Mouse: a click runs an entry,
 * hovering selects it, the wheel moves.
 * Arguments are completed by a zsh the popup starts (zcomp.h, Tier 2):
 * its answers come in asynchronously, the list stays as it was for up to
 * CTUI_WM_LAUNCHVIEW_ZSH_MS after a key, and Tab waits for the answer. */

/* before the list goes on without zsh */
#define CTUI_WM_LAUNCHVIEW_ZSH_MS 150

enum {
  CTUI_WM_LAUNCHVIEW_SEND = 1,  /* send the command written to out */
  CTUI_WM_LAUNCHVIEW_CLOSE = 2, /* close the popup (after sending) */
  CTUI_WM_LAUNCHVIEW_REDRAW = 4,
};

typedef struct {
  unsigned char fg, bg, dim_fg, sel_fg, sel_bg, prompt_fg;
  int hints;   /* the hint row (default on) */
  int use_zsh; /* Tier 2 (default on) */
  /* app ids offered even when NoDisplay (the pinned ones), NULL-terminated;
   * not owned */
  const char *const *pinned;

  CTUI_WM_LAUNCHER l;
  char input[1024];
  size_t after; /* the cursor: how many bytes of input follow it */
  int sel;      /* the selected candidate, -1 none */
  int top;      /* the first candidate on screen */

  /* the last render's layout; the list's scrollbar's column (-1: none) */
  int list_row, list_rows, bar_col;
  CTUI_SCROLLBAR bar;

  /* app icons (widgets/icon.h) by Icon= name: path NULL = not asked for
   * yet, "" = asked, no answer (yet, or none) */
  struct {
    char *name;
    char *path;
  } *icons;
  int icon_count;

  CTUI_WM_HUBCONN conn;

  CTUI_WM_ZCOMP zsh;
  CTUI_IO_WATCH *zsh_watch;
  CTUI_TIMER *zsh_timer;
  /* the apps and $PATH scanned once the first frame is out (~11 ms) */
  CTUI_TIMER *scan;
  int zsh_pending; /* the list waits for zsh's answer to input */
  int zsh_late;    /* ... and went on without it (it's slow) */
  /* in a look: the line a sunken field, the selection the accent bar */
  CTUI_DRAWN_UNDER under;
  /* while drawn: the selected row's text on the look's accent bar
   * (NULL: none) */
  const unsigned char *sel_rgb;
} CTUI_WM_LAUNCHVIEW;

CTUI_WM_LAUNCHVIEW ctui_wm_launchview_make(void);
void ctui_wm_launchview_free(CTUI_WM_LAUNCHVIEW *view);

/* recomputes the candidates for the input (after it or the history
 * changed); the first is selected unless the line has arguments. With
 * zsh running and arguments, asks zsh and keeps the list until the
 * answer is in (zsh_pending). */
void ctui_wm_launchview_refresh(CTUI_WM_LAUNCHVIEW *view);

/* takes the supervisor's {"launcher": {"history": [...]}}: ranks by it,
 * and offers its apps and the pinned ones even if they're NoDisplay; or
 * its {"launcher_icons": {"<Icon= name>": "<png>", ...}}. 1 if msg was
 * one of them */
int ctui_wm_launchview_load(CTUI_WM_LAUNCHVIEW *view, const CTUI_JSON *msg);

void ctui_wm_launchview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the icons renders wanted that the supervisor wasn't asked for yet, as
 * {"cmd":"launcher","action":"icons","names":[...]} (malloc'd; they count
 * as asked from now on); NULL if there are none. The render sends it when
 * icons are on. */
char *ctui_wm_launchview_icon_request(CTUI_WM_LAUNCHVIEW *view);

/* a key / a mouse action at widget-relative (row, col) (wheel: +1 up, -1
 * down, 0 for a click; motion: a hover), against the last render's
 * layout. Return CTUI_WM_LAUNCHVIEW_* bits; a command goes into out. */
int ctui_wm_launchview_key(CTUI_WM_LAUNCHVIEW *view,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress, char *out,
                           size_t cap);
int ctui_wm_launchview_mouse(CTUI_WM_LAUNCHVIEW *view, int row, int col,
                             int wheel, int motion, char *out, size_t cap);

/* indexes apps and $PATH, registers the hub connection and input; run
 * after ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_launchview_setup(CTUI_WIDGET *self);

#endif
