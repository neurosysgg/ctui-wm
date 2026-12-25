#ifndef CTUI_WM_DEVVIEW_H
#define CTUI_WM_DEVVIEW_H

#include "base/hubconn.h"
#include "widgets/hover.h"
#include "widgets/scrollbar.h"
#include "json/json.h"

#include "ctui.h"

/* "widget": "devices" -- the removable drives' filesystems the supervisor
 * follows through UDisks2 (devices.h), fed by its hub. Plasma's device
 * notifier.
 *  - 1 row: "⏏ STICK, Photos" (a top bar); mounted ones in fg, the rest
 *    dimmed.
 *  - 2+ rows: a row per filesystem: 💾 (💿 for a disc), the name (green
 *    while mounted), its size -- or why the last action failed -- and ⏏.
 * Both show `empty` when there's nothing to list.
 * Mouse: a click on a row mounts it, or opens a mounted one in the file
 * manager (xdg-open); ⏏ safely removes the drive (unmounts all of it, then
 * powers it off), or on a fixed disk just unmounts it; a right click on a
 * mounted row unmounts it only; the wheel scrolls. */

typedef struct {
  char *id, *name, *size, *mount, *error;
  int removable, optical;
  int mounted;
  const char *busy; /* "mounting", ... (static), NULL if idle */
} CTUI_WM_DEVVIEW_VOL;

typedef enum {
  CTUI_WM_DEVVIEW_ROW,    /* mount, or open a mounted one */
  CTUI_WM_DEVVIEW_REMOVE, /* ⏏ */
} CTUI_WM_DEVVIEW_WHAT;

/* a clickable span (widget-relative, col1 exclusive) */
typedef struct {
  int row, col0, col1;
  CTUI_WM_DEVVIEW_WHAT what;
  int item;
} CTUI_WM_DEVVIEW_HIT;

#define CTUI_WM_DEVVIEW_MAX_HITS 96

typedef struct {
  unsigned char fg, bg, dim_fg, good_fg, warn_fg, bad_fg;
  const char *empty; /* shown when there's nothing to list */

  int loaded;
  CTUI_WM_DEVVIEW_VOL *volumes;
  int count;
  int first; /* the first volume shown (the wheel scrolls) */

  CTUI_WM_DEVVIEW_HIT hits[CTUI_WM_DEVVIEW_MAX_HITS];
  int hit_count;
  CTUI_WM_HOVER hover; /* what the pointer is on (hover.h) */
  /* the list's scrollbar when it doesn't fit: its rows from bar_row (0:
   * none shown), in the last column */
  CTUI_SCROLLBAR bar;
  int bar_row, bar_rows;
  CTUI_WM_HUBCONN conn;
} CTUI_WM_DEVVIEW;

CTUI_WM_DEVVIEW ctui_wm_devview_make(void);

/* replaces the state with a {"devices": {...}} snapshot; 1 if it was one */
int ctui_wm_devview_load(CTUI_WM_DEVVIEW *view, const CTUI_JSON *msg);
void ctui_wm_devview_clear(CTUI_WM_DEVVIEW *view);

void ctui_wm_devview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a click of button (0 left, 2 right) at widget-relative
 * (row, col) asks for, written into out; 0 if it asks for none. Uses the
 * last render's layout. */
int ctui_wm_devview_click(const CTUI_WM_DEVVIEW *view, int row, int col,
                          int button, char *out, size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_devview_setup(CTUI_WIDGET *self);

#endif
