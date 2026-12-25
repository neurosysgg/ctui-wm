#ifndef CTUI_WM_FILES_DND_H
#define CTUI_WM_FILES_DND_H

#include "json/buf.h"

#include <limits.h>
#include <stddef.h>

/* Drag and drop through kitty's protocol for terminal programs (OSC 72,
 * kitty 0.47+), both ways, as files: text/uri-list.
 *
 * Drops in: kitty reports a drag moving over the window (t=m, a cell),
 * we answer whether a drop there would be taken (copy, or not at all);
 * on the drop (t=M) we ask for the text/uri-list, collect its chunks and
 * hand the files to dropped(), then tell kitty the drop is done.
 *
 * Drags out: kitty reports the drag gesture (t=o, a cell); when source()
 * has files there we offer text/uri-list and text/plain (copy), send
 * both at once with a text icon, start the drag and answer any later
 * data request (t=e:x=5).
 *
 * The protocol stays in here (tested with a writer that captures what we
 * send); where the files are and what a drop does is the caller's. */

typedef struct CTUI_WM_FILES_DND CTUI_WM_FILES_DND;
struct CTUI_WM_FILES_DND {
  /* the folder a drop at cell (x, y) goes into, written into out: 0, or
   * -1 when nothing may be dropped there */
  int (*target)(int x, int y, char *out, size_t cap, void *userdata);
  /* the files a drag from cell (x, y) carries: their absolute paths
   * (malloc'd array of malloc'd strings) and count, 0 for none */
  int (*source)(int x, int y, char ***paths, void *userdata);
  /* a drop's files arrived (absolute local paths, the caller frees
   * nothing: they're freed after the call), for dir */
  void (*dropped)(char **paths, int count, const char *dir, void *userdata);
  /* where our escape codes go (NULL: stdout) */
  void (*write)(const char *text, size_t len, void *userdata);
  void *ud;

  int on;
  /* a drag over us: the offered MIME list, what we last answered (-1:
   * nothing yet), and after the drop where it goes and the data so far */
  char *offered;
  int answered;
  int wanted; /* 1-based index of text/uri-list in the drop's list */
  char dir[PATH_MAX];
  CTUI_BUF b64;
  /* our own drag: the two texts offered (uri-list, plain) */
  char *out[2];
};

/* says we take drops and start drags (on), or no longer (off: before
 * exit, or before handing the terminal to another program) */
void ctui_wm_files_dnd_enable(CTUI_WM_FILES_DND *dnd, int on);
/* an OSC 72 body (what follows "72;") from the terminal; 1 if it changed
 * anything the caller shows (a drop arrived), else 0 */
int ctui_wm_files_dnd_osc(CTUI_WM_FILES_DND *dnd, const char *body);
/* drops whatever is in flight, silently */
void ctui_wm_files_dnd_free(CTUI_WM_FILES_DND *dnd);

/* one key's integer from an OSC 72 metadata part ("t=m:x=3:y=1"): 0 with
 * *out set, -1 if absent. The t key is a letter: its code comes back. */
int ctui_wm_files_dnd_key(const char *meta, char key, long *out);
/* RFC 4648 base64 (padding optional, anything else not in the alphabet
 * skipped) into out: how many bytes */
size_t ctui_wm_files_b64_decode(const char *in, size_t len, char *out);

#endif
