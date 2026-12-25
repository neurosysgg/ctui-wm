#ifndef CTUI_WM_WEB_BOOKMARKS_H
#define CTUI_WM_WEB_BOOKMARKS_H

#include <stddef.h>

/* ctui-web's bookmarks (n6, the Bookmarks menu): a file in Netscape's own
 * format, $XDG_DATA_HOME/ctui-web/bookmarks.html -- the one every browser
 * still imports and exports, so a Firefox export dropped there is read as
 * it is. Its links and folders are read in order, each with its depth (a
 * folder's links one deeper, after it); what's added goes at the end, at
 * the top, and the file is written again (to a temporary file, renamed
 * in). */

typedef struct {
  char *url; /* NULL: a folder */
  char *title;
  int depth; /* 0 at the top; in the folder before it one deeper */
} CTUI_WM_BOOKMARK;

typedef struct {
  CTUI_WM_BOOKMARK *b;
  int n, cap;
  char path[4096]; /* "" = memory only */
} CTUI_WM_BOOKMARKS;

/* $XDG_DATA_HOME/ctui-web/bookmarks.html (~/.local/share/... without it)
 * into out: 0, or -1 */
int ctui_wm_bookmarks_path(char *out, size_t cap);

/* text[0..len) (a bookmarks file) read into `bookmarks` (emptied first; path
 * kept): how many came, -1 without memory */
int ctui_wm_bookmarks_parse(CTUI_WM_BOOKMARKS *bookmarks, const char *text,
                            size_t len);
/* `bookmarks` loaded from path (NULL: memory only; a missing file is none):
 * 0, or -1 without memory */
int ctui_wm_bookmarks_load(CTUI_WM_BOOKMARKS *bookmarks, const char *path);
void ctui_wm_bookmarks_free(CTUI_WM_BOOKMARKS *bookmarks);

/* url (title: "" = the URL) added at the end, at the top, and the file
 * written: 1, 0 if it was there already (nothing done), -1 (no memory,
 * the file can't be written: logged) */
int ctui_wm_bookmarks_add(CTUI_WM_BOOKMARKS *bookmarks, const char *url,
                          const char *title);

/* `bookmarks` in Netscape's format into a malloc'd string (*len its length):
 * NULL without memory */
char *ctui_wm_bookmarks_format(const CTUI_WM_BOOKMARKS *bookmarks, size_t *len);

/* the top-level folder titled title (made at the end if there's none)
 * holding in[0..count) -- their depths one deeper -- instead of what it held,
 * the rest as it was, and the file written (an import done again
 * refreshes its folder): 0, or -1 (no memory: `bookmarks` as it was; the file
 * can't be written: logged) */
int ctui_wm_bookmarks_set_folder(CTUI_WM_BOOKMARKS *bookmarks,
                                 const char *title, const CTUI_WM_BOOKMARK *in,
                                 int count);

/* folder's parent folder (an index), -1 the top; -1 for the top itself */
int ctui_wm_bookmarks_parent(const CTUI_WM_BOOKMARKS *bookmarks, int folder);

#endif
