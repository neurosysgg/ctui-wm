/* Another browser's bookmarks and history into ctui-web's (import.h). */
#include "import.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ctui_wm_web_import_marks(CTUI_WM_BOOKMARKS *bm, const char *name,
                             const CTUI_WM_PLACES_MARK *marks, int n) {
  CTUI_WM_BOOKMARK *b = malloc(sizeof *b * (size_t)(n > 0 ? n : 1));
  if (!b) {
    return -1;
  }
  int links = 0;
  for (int i = 0; i < n; i++) {
    /* the same strings: set_folder copies them */
    b[i] = (CTUI_WM_BOOKMARK){marks[i].url, marks[i].title, marks[i].depth};
    links += marks[i].url != NULL;
  }
  char folder[160];
  snprintf(folder, sizeof folder, "From %s", name);
  int rc = ctui_wm_bookmarks_set_folder(bm, folder, b, n);
  free(b);
  return rc == 0 ? links : -1;
}

int ctui_wm_web_import_visits(CTUI_WM_VISITED *v, CTUI_WM_WEB_RECENT *r,
                              const CTUI_WM_PLACES_VISIT *visits, int n) {
  int fresh = 0;
  /* oldest first: each is v's latest visit of it when it comes */
  for (int i = n - 1; i >= 0; i--) {
    if (!ctui_wm_visited_has(v, visits[i].url)) {
      int k = ctui_wm_visited_add(v, visits[i].url, visits[i].when);
      if (k < 0) {
        return -1;
      }
      fresh += k;
    }
  }
  int m = n < CTUI_WM_WEB_RECENT_MAX ? n : CTUI_WM_WEB_RECENT_MAX;
  CTUI_WM_WEB_RECENT_PAGE *p = malloc(sizeof *p * (size_t)(m > 0 ? m : 1));
  if (!p) {
    return -1;
  }
  for (int i = 0; i < m; i++) {
    /* the strings only lent: merge copies them */
    p[i] = (CTUI_WM_WEB_RECENT_PAGE){visits[i].when, visits[i].url,
                                     visits[i].title};
  }
  int rc = ctui_wm_web_recent_merge(r, p, m);
  free(p);
  return rc == 0 ? fresh : -1;
}
