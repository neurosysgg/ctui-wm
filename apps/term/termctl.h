#ifndef CTUI_WM_TERM_CTL_H
#define CTUI_WM_TERM_CTL_H

/* ctui-term's control verbs (notes/terminal.md t2d): what `ctui-wm ctl`
 * sends to a ctui-term's socket, one line of words, against the mux --
 * the same verbs the terminal zone's kitty took (docs/terminal.md
 * "ctui-wm ctl"), plus `ls`, `focus DIR` and `close-pane`. Pure: what
 * needs the screen (a shell started in a new pane, a menu or a prompt
 * drawn) goes through the hooks. */

#include "termmux.h"

/* the socket's name in a pane's environment, and the pane's id */
#define CTUI_WM_TERM_SOCKET_ENV "CTUI_WM_TERM_SOCKET"
#define CTUI_WM_TERM_PANE_ENV "CTUI_WM_TERM_PANE"

typedef struct {
  /* a shell in the mux's new pane p; 0, or -1 (p is closed again) */
  int (*spawn)(void *ctx, CTUI_WM_TERM_PANE *p);
  /* "arrange-menu", "rename", "rename-group" with no name: the screen's
   * own menu or prompt; 0/-1. NULL: those fail */
  int (*ask)(void *ctx, const char *what);
  void *ctx;
  CTUI_WM_TERM_RECT area; /* the panes' area, for directions */
} CTUI_WM_TERM_CTL;

enum {
  CTUI_WM_TERM_CTL_OK = 0,
  CTUI_WM_TERM_CTL_FAILED = 1, /* a known verb that couldn't be done */
  CTUI_WM_TERM_CTL_UNKNOWN = 2,
};

/* line (words, a newline or not) done on m; the reply's text appended to
 * reply ("ok", the state for `ls`, else why). CTUI_WM_TERM_CTL_* */
int ctui_wm_term_ctl(CTUI_WM_TERM_MUX *m, const char *line,
                     const CTUI_WM_TERM_CTL *c, CTUI_BUF *reply);

#endif
