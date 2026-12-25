#ifndef CTUI_WM_WEB_IMPORT_H
#define CTUI_WM_WEB_IMPORT_H

#include "bookmarks.h"
#include "recent.h"

#include "base/plugin.h"
#include "web/visited.h"

/* Another browser's bookmarks and history brought into ctui-web's own
 * (`ctui-web import zen|firefox`; the moz plugin reads them out of the
 * profile). Pure: the tests take it as is. */

/* how far back history comes: what ctui-web keeps itself */
#define CTUI_WM_WEB_IMPORT_DAYS 90

/* marks[0..count) as bm's top-level folder "From NAME" (name "Zen" ->
 * "From Zen"; what an import before put there replaced), the file
 * written: how many links, -1 if it can't be (no memory, not written) */
int ctui_wm_web_import_marks(CTUI_WM_BOOKMARKS *bookmarks, const char *name,
                             const CTUI_WM_PLACES_MARK *marks, int count);

/* visits[0..count) (newest first) as visited links in `visited` (those it
 * doesn't have; written as `visited` writes) and the newest of them among the
 * recent pages in `recent` (merged by time, written once): how many were new
 * to `visited`, -1 (no memory, `recent` not written) */
int ctui_wm_web_import_visits(CTUI_WM_VISITED *visited,
                              CTUI_WM_WEB_RECENT *recent,
                              const CTUI_WM_PLACES_VISIT *visits, int count);

#endif
