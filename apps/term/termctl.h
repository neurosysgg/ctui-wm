#ifndef CTUI_WM_TERM_CTL_H
#define CTUI_WM_TERM_CTL_H

/* ctui-term's control verbs (notes/terminal.md t2d): what `ctui-wm ctl`
 * sends to a ctui-term's socket, one line of words, against the mux --
 * the same verbs the terminal zone's kitty took (docs/terminal.md
 * "ctui-wm ctl"), plus `ls`, `focus DIR`, `close-pane` and `dial`. Pure: what
 * needs the screen (a shell started in a new pane, a menu or a prompt
 * drawn) goes through the hooks. */

#include "core/event.h"
#include "termmux.h"

/* the socket's name in a pane's environment, and the pane's id */
#define CTUI_WM_TERM_SOCKET_ENV "CTUI_WM_TERM_SOCKET"
#define CTUI_WM_TERM_PANE_ENV "CTUI_WM_TERM_PANE"

typedef struct {
  /* a shell in the mux's new pane p; 0, or -1 (p is closed again) */
  int (*spawn)(void *ctx, CTUI_WM_TERM_PANE *p);
  /* the same running line first, in an interactive shell that stays
   * (`launch`); NULL: `launch` with a line fails */
  int (*spawn_line)(void *ctx, CTUI_WM_TERM_PANE *p, const char *line);
  /* a blank tab's program in p (`new-tab`: ctui-dial, notes/dial.md);
   * NULL: spawn's shell */
  int (*spawn_blank)(void *ctx, CTUI_WM_TERM_PANE *p);
  /* `dial`: the blank program in place of p's idle shell; 0, or -1 with
   * why in why. NULL: `dial` fails */
  int (*redial)(void *ctx, CTUI_WM_TERM_PANE *p, char *why, size_t cap);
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

/* `launch DIR<TAB>LINE`'s separator: a new tab in DIR running LINE (the
 * launcher's shift+Enter); `launch DIR` a shell there. Also
 * `workspace PANE<TAB>LAYOUT<TAB>DIR<TAB>LINE...` (ctui-dial's
 * workspaces): pane PANE split into LAYOUT's preset, each new pane in
 * its order (quad: top right, bottom left, bottom right) running its
 * LINE in its DIR (an empty LINE: a shell, an empty DIR: PANE's), PANE
 * focused again */
#define CTUI_WM_TERM_LAUNCH_SEP '\t'

/* line (words, a newline or not) done on m; the reply's text appended to
 * reply ("ok", the state for `ls`, else why). CTUI_WM_TERM_CTL_* */
int ctui_wm_term_ctl(CTUI_WM_TERM_MUX *m, const char *line,
                     const CTUI_WM_TERM_CTL *c, CTUI_BUF *reply);

/* --- a zone's keys: chords run as verbs --- */

/* a terminal zone's "keys" (docs/terminal.md), the defaults merged in by
 * the supervisor, each a chord as ctui's keyname.h parses it and the
 * verb line it runs */
typedef struct {
  CTUI_KEYPRESS_EVENT_DATA key;
  char *line;
} CTUI_WM_TERM_KEY;

typedef struct {
  CTUI_WM_TERM_KEY *keys;
  int count;
} CTUI_WM_TERM_KEYS;

/* spec "CHORD VERB..." (`--key=`): a binding, replacing the chord's
 * earlier one; "CHORD" alone unbinds it. 0, or -1 (no such chord) */
int ctui_wm_term_keys_add(CTUI_WM_TERM_KEYS *ks, const char *spec);
/* the verb line k is bound to, NULL if none */
const char *ctui_wm_term_keys_find(const CTUI_WM_TERM_KEYS *ks,
                                   const CTUI_KEYPRESS_EVENT_DATA *k);
void ctui_wm_term_keys_free(CTUI_WM_TERM_KEYS *ks);

#endif
