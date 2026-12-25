#ifndef CTUI_WM_DIRS_H
#define CTUI_WM_DIRS_H

#include "json/buf.h"
#include "json/json.h"

#include <stddef.h>

/* Recent directories (notes/dial.md): where the user goes, ranked the
 * way the launcher's history is (how often, how recently). One file in
 * the state dir, $XDG_STATE_HOME/ctui-wm/dirs.json, shared by whoever
 * hears of a directory: ctui-dial (the folder a pick opened), ctui-term
 * (the panes' working directories as they change) and the Meta
 * launcher, which offers them. Each writer adds under an flock and
 * renames a temp file into place, so two at once lose nothing.
 *
 * $HOME and / are never kept: every shell starts there.
 *
 * The programs' folders (notes/dial.md: "claude ran in these three") are
 * the same entries with a program's name, in a file of their own beside
 * it (progs.json, ctui_wm_dirs_progs_path()): ctui-term notes a program
 * that stayed in front of a pane for a while, the dial offers a tile's
 * program's folders. A program and a folder are one entry. */

typedef struct {
  char *path; /* absolute */
  char *prog; /* progs.json's: the program run there; NULL in dirs.json */
  int count;
  long last; /* unix seconds */
} CTUI_WM_DIR;

typedef struct {
  CTUI_WM_DIR *d;
  int count, cap;
  int max; /* kept, the weakest go first; 0 = CTUI_WM_DIRS_MAX */
} CTUI_WM_DIRS;

#define CTUI_WM_DIRS_MAX 100

void ctui_wm_dirs_free(CTUI_WM_DIRS *dirs);

/* a directory's weight now: the launcher's (0..999) */
int ctui_wm_dirs_weight(const CTUI_WM_DIR *dir, long now);

/* one more visit of path at now (home and / ignored, a trailing /
 * dropped); 1 if kept */
int ctui_wm_dirs_add(CTUI_WM_DIRS *dirs, const char *path, long now);
/* the same for prog run in path (one entry per program and folder; a
 * program's are kept, at most, as many as the file's) */
int ctui_wm_dirs_add_prog(CTUI_WM_DIRS *dirs, const char *prog,
                          const char *path, long now);
/* the indices of prog's entries (in ds' order: rank first), at most max;
 * how many */
int ctui_wm_dirs_of_prog(const CTUI_WM_DIRS *dirs, const char *prog, int *out,
                         int max);

/* sorted best first at now */
void ctui_wm_dirs_rank(CTUI_WM_DIRS *dirs, long now);

/* drops the entries exists() says are gone (NULL: stat()'s a directory);
 * how many went */
int ctui_wm_dirs_prune(CTUI_WM_DIRS *dirs, int (*exists)(const char *path));

/* {"dirs":[{"path","prog"?,"count","last"},...]}; load replaces ds'
 * entries with such an object's (1 if it had them) */
void ctui_wm_dirs_json(const CTUI_WM_DIRS *dirs, CTUI_BUF *out);
int ctui_wm_dirs_load(CTUI_WM_DIRS *dirs, const CTUI_JSON *obj);

/* the file: missing = empty (0), unreadable = empty (-1); written via a
 * temp file */
int ctui_wm_dirs_read(CTUI_WM_DIRS *dirs, const char *file);
int ctui_wm_dirs_write(const CTUI_WM_DIRS *dirs, const char *file);

/* the shared file's path into out ($XDG_STATE_HOME/ctui-wm/dirs.json,
 * else ~/.local/state/...); its directory made */
void ctui_wm_dirs_path(char *out, size_t cap);
/* the programs' file beside it (progs.json) */
void ctui_wm_dirs_progs_path(char *out, size_t cap);

/* path visited at now, in the file: read, added, written, under an
 * exclusive flock of FILE.lock. 0, or -1 (nothing written) */
int ctui_wm_dirs_note(const char *file, const char *path, long now);
/* the same for prog run in path (progs.json) */
int ctui_wm_dirs_note_prog(const char *file, const char *prog, const char *path,
                           long now);

#endif
