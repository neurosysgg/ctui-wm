#ifndef CTUI_WM_MOZ_PLACES_H
#define CTUI_WM_MOZ_PLACES_H

#include "base/plugin.h"

#include <stddef.h>

/* A Mozilla profile's places.sqlite (bookmarks, history) read for
 * ctui-web's import: the `places` slot (base/plugin.h says what each
 * does). The browser keeps the file open and its newest writes in
 * places.sqlite-wal, so both are copied into a scratch folder of their
 * own first and the copy is read (SQLite applies the log), then removed:
 * the profile is never written, a running browser doesn't get in the
 * way. */

int ctui_wm_moz_places_bookmarks(const char *dir, CTUI_WM_PLACES_MARK **out,
                                 int *count, char *err, size_t err_cap);
void ctui_wm_moz_places_marks_free(CTUI_WM_PLACES_MARK *mark, int count);
int ctui_wm_moz_places_history(const char *dir, long long since, int max,
                               CTUI_WM_PLACES_VISIT **out, int *count,
                               char *err, size_t err_cap);
void ctui_wm_moz_places_visits_free(CTUI_WM_PLACES_VISIT *visit, int count);

#endif
