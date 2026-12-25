/* Another browser's bookmarks and history into ctui-web's (import.h). */
#include "import.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ctui_wm_web_import_marks(CTUI_WM_BOOKMARKS *bookmarks, const char *name,
                             const CTUI_WM_PLACES_MARK *marks, int count) {
  CTUI_WM_BOOKMARK *bookmark =
      malloc(sizeof *bookmark * (size_t)(count > 0 ? count : 1));
  if (!bookmark) {
    return -1;
  }

  int links = 0;
  for (int i = 0; i < count; i++) {
    /* the same strings: set_folder copies them */
    bookmark[i] =
        (CTUI_WM_BOOKMARK){marks[i].url, marks[i].title, marks[i].depth};
    links += marks[i].url != NULL;
  }

  char folder[160];
  snprintf(folder, sizeof folder, "From %s", name);
  int rc = ctui_wm_bookmarks_set_folder(bookmarks, folder, bookmark, count);

  free(bookmark);
  return rc == 0 ? links : -1;
}

int ctui_wm_web_import_visits(CTUI_WM_VISITED *visited,
                              CTUI_WM_WEB_RECENT *recent,
                              const CTUI_WM_PLACES_VISIT *visits, int count) {
  int fresh = 0;
  /* oldest first: each is `visited`'s latest visit of it when it comes */
  for (int i = count - 1; i >= 0; i--) {
    if (!ctui_wm_visited_has(visited, visits[i].url)) {
      int added = ctui_wm_visited_add(visited, visits[i].url, visits[i].when);
      if (added < 0) {
        return -1;
      }

      fresh += added;
    }
  }

  int recent_count =
      count < CTUI_WM_WEB_RECENT_MAX ? count : CTUI_WM_WEB_RECENT_MAX;
  CTUI_WM_WEB_RECENT_PAGE *page =
      malloc(sizeof *page * (size_t)(recent_count > 0 ? recent_count : 1));

  if (!page) {
    return -1;
  }

  for (int i = 0; i < recent_count; i++) {
    /* the strings only lent: merge copies them */
    page[i] = (CTUI_WM_WEB_RECENT_PAGE){visits[i].when, visits[i].url,
                                        visits[i].title};
  }

  int rc = ctui_wm_web_recent_merge(recent, page, recent_count);
  free(page);
  return rc == 0 ? fresh : -1;
}
