#ifndef CTUI_WM_WEB_BOOKMARKS_H
#define CTUI_WM_WEB_BOOKMARKS_H

#include <stddef.h>

/* ctui-web's bookmarks (n6, the Bookmarks menu): a file in Netscape's own
 * format, $XDG_DATA_HOME/ctui-web/bookmarks.html -- the one every browser
 * still imports and exports, so a Firefox export dropped there is read as
 * it is. Its links are read in order, folders flattened; what's added
 * goes at the end and the file is written again (to a temporary file,
 * renamed in). */

typedef struct {
  char *url, *title;
} CTUI_WM_BOOKMARK;

typedef struct {
  CTUI_WM_BOOKMARK *b;
  int n, cap;
  char path[4096]; /* "" = memory only */
} CTUI_WM_BOOKMARKS;

/* $XDG_DATA_HOME/ctui-web/bookmarks.html (~/.local/share/... without it)
 * into out: 0, or -1 */
int ctui_wm_bookmarks_path(char *out, size_t cap);

/* s[0..n) (a bookmarks file) read into bm (emptied first; path kept): how
 * many came, -1 without memory */
int ctui_wm_bookmarks_parse(CTUI_WM_BOOKMARKS *bm, const char *s, size_t n);
/* bm loaded from path (NULL: memory only; a missing file is none): 0, or
 * -1 without memory */
int ctui_wm_bookmarks_load(CTUI_WM_BOOKMARKS *bm, const char *path);
void ctui_wm_bookmarks_free(CTUI_WM_BOOKMARKS *bm);

/* url (title: "" = the URL) added at the end and the file written: 1,
 * 0 if it was there already (nothing done), -1 (no memory, the file
 * can't be written: logged) */
int ctui_wm_bookmarks_add(CTUI_WM_BOOKMARKS *bm, const char *url,
                          const char *title);

/* bm in Netscape's format into a malloc'd string (*len its length): NULL
 * without memory */
char *ctui_wm_bookmarks_format(const CTUI_WM_BOOKMARKS *bm, size_t *len);

#endif
