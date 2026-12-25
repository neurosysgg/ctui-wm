#ifndef CTUI_WM_FILES_SAVED_H
#define CTUI_WM_FILES_SAVED_H

#include <limits.h>
#include <stddef.h>

/* Saved searches (notes/files-search.md f5): a name, the query and where
 * it starts, kept in $XDG_CONFIG_HOME/ctui-files/searches.json --
 *
 *   [{"name": "Boards", "query": "artist:boards", "in": "~/Music"}]
 *
 * written whole on every change (ctui's jsonedit: a temp file renamed in,
 * the last one as .bak); "~" is home, so the file follows a renamed home.
 * The side panel lists them under "Searches". */

#define CTUI_WM_FILES_SAVED_MAX 32

typedef struct {
  char name[128];
  char query[1024];
  char in[PATH_MAX]; /* a folder, home's as "~/..." */
} CTUI_WM_FILES_SAVED_ITEM;

typedef struct {
  CTUI_WM_FILES_SAVED_ITEM items[CTUI_WM_FILES_SAVED_MAX];
  int count;
} CTUI_WM_FILES_SAVED;

/* the file's path into out: 0, or -1 without a home */
int ctui_wm_files_saved_path(char *out, size_t cap);

/* path's searches into `saved` (none when it's missing or broken: logged);
 * entries without a name or query, and names seen before, left out */
void ctui_wm_files_saved_load(CTUI_WM_FILES_SAVED *saved, const char *path);

/* `saved` into path (its folder made): 0, or -1 with err */
int ctui_wm_files_saved_write(const CTUI_WM_FILES_SAVED *saved,
                              const char *path, char *err, size_t cap);

/* name added (at the end), or the one called that changed in place: its
 * index, or -1 when `saved` is full or a value doesn't fit. in: a folder,
 * written as "~/..." when it's under home */
int ctui_wm_files_saved_put(CTUI_WM_FILES_SAVED *saved, const char *name,
                            const char *query, const char *in,
                            const char *home);

/* item i taken out */
void ctui_wm_files_saved_remove(CTUI_WM_FILES_SAVED *saved, int i);

/* item's folder with "~" as home into out (cap bytes) */
void ctui_wm_files_saved_dir(const CTUI_WM_FILES_SAVED_ITEM *item,
                             const char *home, char *out, size_t cap);

#endif
