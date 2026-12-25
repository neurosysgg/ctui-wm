#ifndef CTUI_WM_PROMPTVIEW_H
#define CTUI_WM_PROMPTVIEW_H

#include "agents/prompt.h"
#include "base/hubconn.h"
#include "base/kittyctl.h"

#include "look/drawn.h"
#include "widgets/hover.h"

#include "ctui.h"

/* The prompt popup (`ctui-wm prompt-popup`, hub role "prompt"): the
 * question the agents queue in the supervisor (prompt.h) -- a title, the
 * text (wrapped), its fields, an error line, and the buttons. It fits its
 * panel to the question, like the notification popup, and closes once
 * nothing is queued.
 *
 * Keys: typing fills the focused field (secret ones show dots),
 * backspace, ctrl+u clears it, ctrl+w a word back; Tab / down and
 * shift+Tab / up move between fields; Enter goes to the next field, and
 * on the last one (or with none) answers; Esc or ctrl+c cancels; ctrl+r
 * shows / hides secrets. Mouse: the buttons, and a click on a field
 * focuses it. Losing the focus keeps it open (look something up, come
 * back). While the prompt is busy (the answer is being checked) only a
 * cancel counts.
 *
 * What's typed is wiped (explicit_bzero) once sent, and when the prompt
 * changes or the popup goes. */

enum {
  CTUI_WM_PROMPTVIEW_SEND = 1, /* send the message written to out */
  CTUI_WM_PROMPTVIEW_REDRAW = 2,
};

typedef struct {
  char label[64];
  int secret;
  char input[512];
} CTUI_WM_PROMPTVIEW_FIELD;

typedef struct {
  unsigned char fg, bg, dim_fg, title_fg, error_fg, sel_fg, sel_bg;

  /* the prompt shown (have: one is) */
  int have;
  unsigned id;
  int round;
  char title[256], text[1024], error[256], accept[64];
  int busy;
  int sent; /* answered: waiting for the supervisor's next word */
  CTUI_WM_PROMPTVIEW_FIELD fields[CTUI_WM_PROMPT_MAX_FIELDS];
  int field_count;
  int focus;  /* the field typing goes to */
  int reveal; /* ctrl+r: secrets in the clear */

  /* the last render's layout: the first field's row, the buttons' row and
   * their columns [from, to) */
  int field_row, button_row;
  int accept_from, accept_to, cancel_from, cancel_to;

  /* fitting the panel: its lines now, the frame's share of them, the
   * most it may take */
  int panel_lines, frame_lines, max_lines;
  CTUI_WM_KITTY kitty;
  CTUI_WM_HUBCONN conn;
  /* in a look: the fields sunken, the buttons raised */
  CTUI_DRAWN_UNDER under;
  CTUI_WM_HOVER hover; /* what the pointer is on (hover.h) */
} CTUI_WM_PROMPTVIEW;

CTUI_WM_PROMPTVIEW ctui_wm_promptview_make(void);

/* takes the supervisor's {"prompt": ...}: 1 if it's one (have says
 * whether a prompt is up); a new prompt or round starts with empty input */
int ctui_wm_promptview_load(CTUI_WM_PROMPTVIEW *view, const CTUI_JSON *msg);

/* rows the prompt takes at width w */
int ctui_wm_promptview_height(const CTUI_WM_PROMPTVIEW *view, int w);

void ctui_wm_promptview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* a key / a click at (row, col) of the widget: CTUI_WM_PROMPTVIEW_* flags;
 * with SEND, out (empty) holds the answer or cancel for the hub -- in one
 * allocation, never regrown, so ctui_wm_promptview_wipe_buf() wipes every
 * copy of what was typed */
int ctui_wm_promptview_key(CTUI_WM_PROMPTVIEW *view,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress,
                           CTUI_BUF *out);
int ctui_wm_promptview_click(CTUI_WM_PROMPTVIEW *view, int row, int col,
                             CTUI_BUF *out);
/* wipes and frees such a message */
void ctui_wm_promptview_wipe_buf(CTUI_BUF *buf);

/* wipes every field's input */
void ctui_wm_promptview_wipe(CTUI_WM_PROMPTVIEW *view);

/* after init: connects to the hub, turns on mouse and focus reports */
void ctui_wm_promptview_setup(CTUI_WIDGET *self);

#endif
