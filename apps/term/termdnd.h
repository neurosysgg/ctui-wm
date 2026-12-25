#ifndef CTUI_WM_TERM_DND_H
#define CTUI_WM_TERM_DND_H

/* kitty's drag and drop protocol (OSC 72, its docs' dnd-protocol) as
 * ctui-term speaks it to its panes' programs, over the host's Wayland
 * drag and drop (ctui's link: CTUI_LINK_DND). The terminal's half:
 *
 * - drops in: a pane that said t=a hears the drag over it (t=m, the
 *   types on the first and when they change; x=-1 when it left), its
 *   answer (t=m:o=;types) is the host's ACCEPT, the drop's t=M, then the
 *   data it asks for (t=r:x=) read from the host's pipe and sent to it
 *   base64 in chunks, its t=r:o= the host's FINISH.
 * - drags out: a pane that said t=o:x=1 gets t=o when the left button,
 *   pressed over it, has moved far enough; it offers types (t=o:o=),
 *   sends data ahead (t=p), starts it (t=P:x=-1: the host's START, t=E OK
 *   once it's on); the drag's events come back as t=e, data the drop
 *   wants that wasn't sent ahead is asked for (t=e:x=5) and written into
 *   the host's pipe as it comes (t=e:y=).
 *
 * Local only: a machine id is taken and ignored, a remote file's request
 * (t=r:y=, t=r:Y=) refused with EINVAL; the drag's picture (t=p:x=-N) is
 * read and dropped. Writes to a pane queue here while its pty is full
 * (the UI watches it for writing while ctui_wm_term_dnd_pending()); all
 * of the pane's other input goes through the queue meanwhile, so nothing
 * lands inside a code. No libghostty, no UI: the tests drive it. */

#include "link/link.h"

#include <stddef.h>

typedef struct CTUI_WM_TERM_DND CTUI_WM_TERM_DND;

/* a place in a pane: its id (0: none), the cell and pixel in it */
typedef struct {
  int pane;
  int row, col, px, py;
} CTUI_WM_TERM_DND_AT;

typedef struct {
  /* bytes to a pane's program: how many its pty took (-1: it's gone) */
  long (*to_pane)(void *ctx, int pane, const char *bytes, size_t len);
  /* the pane's pty watched for writing (on 1) or not (0) */
  void (*pane_writable)(void *ctx, int pane, int is_on);
  /* a message to the host (ctui_link_dnd()): 0, or -1 */
  int (*host)(void *ctx, const CTUI_LINK_DND *link_dnd, const char *mimes);
  /* the pane under the window's cell row, col (pixel px, py from the
   * cells' origin) into *at: 0, -1 for none */
  int (*locate)(void *ctx, int row, int col, int px, int py,
                CTUI_WM_TERM_DND_AT *at);
  /* fd watched for events (CTUI_IO_READ / CTUI_IO_WRITE, 0: no more) */
  void (*watch)(void *ctx, int fd, unsigned events);
  /* a drag of ours started: the window gets no release for the press */
  void (*grab_lost)(void *ctx);
  void *ctx;
} CTUI_WM_TERM_DND_OPS;

/* how far the pointer moves with the button held before it's a drag
 * gesture, in pixels */
#define CTUI_WM_TERM_DND_THRESHOLD 8

CTUI_WM_TERM_DND *ctui_wm_term_dnd_new(const CTUI_WM_TERM_DND_OPS *ops);
void ctui_wm_term_dnd_free(CTUI_WM_TERM_DND *dnd);

/* an OSC 72 body from pane's program */
void ctui_wm_term_dnd_code(CTUI_WM_TERM_DND *dnd, int pane, const char *body,
                           size_t len);
/* a message from the host (CTUI_LINK_DND_CAN ..), fd its (owned: closed
 * or kept) */
void ctui_wm_term_dnd_host(CTUI_WM_TERM_DND *dnd, const CTUI_LINK_DND *link_dnd,
                           const char *mimes, int fd);
/* a watched fd ready */
void ctui_wm_term_dnd_ready(CTUI_WM_TERM_DND *dnd, int fd);
/* the left button over the window: CTUI_MOUSE_PRESS, MOTION (held) or
 * RELEASE at at (the pane's place), wpx, wpy the window's pixels. 1 when
 * the gesture went to the pane (t=o) */
int ctui_wm_term_dnd_mouse(CTUI_WM_TERM_DND *dnd, int action,
                           const CTUI_WM_TERM_DND_AT *at, int wpx, int wpy);

/* pane's queue: its bytes waiting for the pty, and those of the pane's
 * other input while there are some (ctui_wm_term_dnd_write: 1 when it
 * took them -- queued behind the rest --, 0 when the caller writes them
 * itself) */
size_t ctui_wm_term_dnd_pending(const CTUI_WM_TERM_DND *dnd, int pane);
int ctui_wm_term_dnd_write(CTUI_WM_TERM_DND *dnd, int pane, const char *buf,
                           size_t text_len);
/* its pty writable again: the queue on */
void ctui_wm_term_dnd_pane_writable(CTUI_WM_TERM_DND *dnd, int pane);
/* the pane gone: its drop, drag and queue with it */
void ctui_wm_term_dnd_pane_gone(CTUI_WM_TERM_DND *dnd, int pane);

/* the pane said it takes drops / offers drags (for the tests) */
int ctui_wm_term_dnd_accepts(const CTUI_WM_TERM_DND *dnd, int pane);
int ctui_wm_term_dnd_offers(const CTUI_WM_TERM_DND *dnd, int pane);

#endif
