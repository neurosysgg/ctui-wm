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
 * $HOME and / are never kept: every shell starts there. */

typedef struct {
  char *path; /* absolute */
  int count;
  long last; /* unix seconds */
} CTUI_WM_DIR;

typedef struct {
  CTUI_WM_DIR *d;
  int count, cap;
  int max; /* kept, the weakest go first; 0 = CTUI_WM_DIRS_MAX */
} CTUI_WM_DIRS;

#define CTUI_WM_DIRS_MAX 100

void ctui_wm_dirs_free(CTUI_WM_DIRS *ds);

/* a directory's weight now: the launcher's (0..999) */
int ctui_wm_dirs_weight(const CTUI_WM_DIR *d, long now);

/* one more visit of path at now (home and / ignored, a trailing /
 * dropped); 1 if kept */
int ctui_wm_dirs_add(CTUI_WM_DIRS *ds, const char *path, long now);

/* sorted best first at now */
void ctui_wm_dirs_rank(CTUI_WM_DIRS *ds, long now);

/* drops the entries exists() says are gone (NULL: stat()'s a directory);
 * how many went */
int ctui_wm_dirs_prune(CTUI_WM_DIRS *ds, int (*exists)(const char *path));

/* {"dirs":[{"path","count","last"},...]}; load replaces ds' entries with
 * such an object's (1 if it had them) */
void ctui_wm_dirs_json(const CTUI_WM_DIRS *ds, CTUI_BUF *out);
int ctui_wm_dirs_load(CTUI_WM_DIRS *ds, const CTUI_JSON *obj);

/* the file: missing = empty (0), unreadable = empty (-1); written via a
 * temp file */
int ctui_wm_dirs_read(CTUI_WM_DIRS *ds, const char *file);
int ctui_wm_dirs_write(const CTUI_WM_DIRS *ds, const char *file);

/* the shared file's path into out ($XDG_STATE_HOME/ctui-wm/dirs.json,
 * else ~/.local/state/...); its directory made */
void ctui_wm_dirs_path(char *out, size_t cap);

/* path visited at now, in the file: read, added, written, under an
 * exclusive flock of FILE.lock. 0, or -1 (nothing written) */
int ctui_wm_dirs_note(const char *file, const char *path, long now);

#endif
