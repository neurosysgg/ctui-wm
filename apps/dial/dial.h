#ifndef CTUI_WM_DIAL_H
#define CTUI_WM_DIAL_H

#include "base/config.h"
#include "launcher/dirs.h"
#include "launcher/launcher.h"

#include <stddef.h>

/* ctui-dial's logic (notes/dial.md): the rows a blank tab offers -- the
 * config's pinned tiles, the recent directories (dirs.h), and for a typed
 * line the launcher's candidates (launcher.h) -- and what picking one
 * makes the pane run. Plain data, no screen: tests/dial_test.c drives it.
 *
 * What a pick runs is always the shell in the end: a directory is a
 * shell there, a command line or a terminal app runs in an interactive
 * shell that stays (ctui-term's spawn_line() way), and a GUI app, a
 * file or a search starts elsewhere (the hub, else detached) and leaves
 * a shell here. The dial execs it: nothing of it stays in the pane. */

typedef enum {
  CTUI_WM_DIAL_ROW_TILE, /* cfg->tiles[index] */
  CTUI_WM_DIAL_ROW_DIR,  /* dirs.d[index] */
  CTUI_WM_DIAL_ROW_CAND, /* l->cands[index] */
} CTUI_WM_DIAL_ROW_KIND;

typedef struct {
  CTUI_WM_DIAL_ROW_KIND kind;
  int index;
  int key; /* its digit (1-9, then 0): a tile picked by it, a directory by
              alt+it; -1 none */
} CTUI_WM_DIAL_ROW;

#define CTUI_WM_DIAL_ROWS (CTUI_WM_DIAL_TILES + 50 + CTUI_WM_LAUNCHER_MAX)

typedef struct {
  const CTUI_WM_DIAL_CFG *cfg;
  CTUI_WM_LAUNCHER *l; /* apps, $PATH, the history: the caller's */
  CTUI_WM_DIRS dirs;   /* ranked */
  const char *home;
  const char *here; /* the dial's cwd: where a plain shell starts */
  long now;
  /* Tier 2 (zcomp.h): zsh's answer for the input being filtered, NULL
   * when there's none (yet): the launcher's own paths complete then */
  const char *zsh_rows;

  /* the last ctui_wm_dial_filter() */
  CTUI_WM_DIAL_ROW rows[CTUI_WM_DIAL_ROWS];
  int row_count;
  int tile_rows, dir_rows; /* the first tile_rows tiles, then dir_rows
                              directories, then candidates */
} CTUI_WM_DIAL;

/* dirs is taken over (ranked, gone ones pruned by the caller) */
void ctui_wm_dial_init(CTUI_WM_DIAL *d, const CTUI_WM_DIAL_CFG *cfg,
                       CTUI_WM_LAUNCHER *l, CTUI_WM_DIRS *dirs,
                       const char *here, long now);
void ctui_wm_dial_free(CTUI_WM_DIAL *d);

/* the rows for input: everything (the launcher's none) when it's empty,
 * else the tiles and directories it matches (case-insensitively, a
 * directory's last part first) and the launcher's candidates for it */
void ctui_wm_dial_filter(CTUI_WM_DIAL *d, const char *input);

/* a tile's label: its "label", else its dir (~ for home), its app's
 * Name, its line */
void ctui_wm_dial_tile_label(const CTUI_WM_DIAL *d, int i, char *out,
                             size_t cap);
/* path with home as ~ */
void ctui_wm_dial_tilde(const char *home, const char *path, char *out,
                        size_t cap);
/* path with a leading ~ (or a relative one against here) made absolute */
void ctui_wm_dial_expand(const char *home, const char *here, const char *path,
                         char *out, size_t cap);

typedef enum {
  CTUI_WM_DIAL_NONE,   /* nothing to do (a tile's app isn't installed) */
  CTUI_WM_DIAL_SHELL,  /* the shell in cwd */
  CTUI_WM_DIAL_LINE,   /* line run in the shell in cwd, the shell after */
  CTUI_WM_DIAL_GUI,    /* app id arg started elsewhere, the shell here */
  CTUI_WM_DIAL_OPEN,   /* the file arg opened elsewhere, the shell here */
  CTUI_WM_DIAL_SEARCH, /* the search arg (`!gh x`, its URL in url) */
} CTUI_WM_DIAL_ACT_KIND;

typedef struct {
  CTUI_WM_DIAL_ACT_KIND kind;
  char cwd[4096];
  char arg[4096];
  char url[4096];
} CTUI_WM_DIAL_ACT;

/* Enter on row (-1: the line as typed, or a plain shell for an empty
 * one), for input as filtered last. The kind. */
CTUI_WM_DIAL_ACT_KIND ctui_wm_dial_accept(const CTUI_WM_DIAL *d,
                                          const char *input, int row,
                                          CTUI_WM_DIAL_ACT *a);

/* row's index in d->rows for a key: digit 0-9 for tile (alt 0) or
 * directory (alt 1); -1 if none */
int ctui_wm_dial_key_row(const CTUI_WM_DIAL *d, int digit, int alt);

/* the argv that execs a's shell part: shell itself, or shell -ic with the
 * line eval'd and the shell exec'd after it (fish: its own form). Points
 * into a and shell; argv has room for 6. */
void ctui_wm_dial_argv(const char *shell, const CTUI_WM_DIAL_ACT *a,
                       char *argv[6]);

#endif
