#ifndef CTUI_WM_LAYOUT_H
#define CTUI_WM_LAYOUT_H

#include "base/config.h"

/* The zone layout editor's model (`ctui-wm layout`): a screen's zones as
 * rectangles in logical px, the handles that resize them, and writing
 * the result back into the config's text.
 *
 * A handle is a line you drag: one zone edge, or several that face each
 * other across a gap (the widget column's right edge and the main zone's
 * left one), which then move together so the gap stays. Edge strips
 * ("edge": "top", ...) only have their inner edge. */

typedef struct {
  char name[64];
  CTUI_WM_EDGE edge;
  int x, y, w, h;
} CTUI_WM_LZONE;

typedef enum {
  CTUI_WM_LSIDE_LEFT,
  CTUI_WM_LSIDE_RIGHT,
  CTUI_WM_LSIDE_TOP,
  CTUI_WM_LSIDE_BOTTOM,
} CTUI_WM_LSIDE;

#define CTUI_WM_LAYOUT_MAX_MEMBERS 16

typedef struct {
  int vertical; /* a vertical line: dragged along x */
  int pos;      /* where it's drawn: x (vertical) or y, the gap's middle */
  int lo, hi;   /* its extent along the line, [lo, hi) */
  int count;
  struct {
    int zone; /* index into the zones */
    CTUI_WM_LSIDE side;
  } m[CTUI_WM_LAYOUT_MAX_MEMBERS];
} CTUI_WM_LHANDLE;

/* where a side of z is: x for left/right, y for top/bottom */
int ctui_wm_layout_side_pos(const CTUI_WM_LZONE *z, CTUI_WM_LSIDE side);

/* the handles of `total` zones: every movable side, sides facing each other
 * across 0..gap px (and overlapping along it) joined into one. Returns
 * the count (<= max). */
int ctui_wm_layout_handles(const CTUI_WM_LZONE *zones, int total, int gap,
                           CTUI_WM_LHANDLE *out, int max);

/* moves handle h by delta px, as far as it can go: no zone smaller than
 * min px, none past the output's out_w x out_h. Returns the delta
 * applied. */
int ctui_wm_layout_move(CTUI_WM_LZONE *zones, int total,
                        const CTUI_WM_LHANDLE *h, int delta, int out_w,
                        int out_h, int min);

/* the zones of screen in `config` (the backdrop left out), resolved against
 * out_w x out_h, into out (at most max). Returns the count. */
int ctui_wm_layout_zones(const CTUI_WM_CONFIG *config, const char *screen,
                         int out_w, int out_h, CTUI_WM_LZONE *out, int max);

/* a screen's layout as the supervisor sends it to the editor and the
 * backdrop (hub roles "layout:SCREEN" and "backdrop:SCREEN"):
 * {"layout": {"screen", "w", "h", "scale", "unsaved", "zones": [{"name",
 * "edge", "x", "y", "w", "h"}]}} */
#define CTUI_WM_LAYOUT_MAX_ZONES 64
typedef struct {
  char screen[64];
  int w, h;     /* the output, logical px */
  double scale; /* device px per logical px */
  int unsaved;  /* the running layout isn't the file's */
  CTUI_WM_LZONE zones[CTUI_WM_LAYOUT_MAX_ZONES];
  int count;
} CTUI_WM_LAYOUT_STATE;

void ctui_wm_layout_state_write(CTUI_BUF *buf, const CTUI_WM_LAYOUT_STATE *st);
/* msg's "layout" into st: 0, or -1 if it has none */
int ctui_wm_layout_state_read(const CTUI_JSON *msg, CTUI_WM_LAYOUT_STATE *st);

/* text (the config) with the rects of screen's zones set to zones':
 * only the values that resolve differently are rewritten, each in the
 * form it was written in ("12.5%", "40px", "40", 40), so the comments and
 * everything else stay as they are. Returns a malloc'd text, or NULL
 * with err set (the text doesn't parse, a zone isn't in it). */
char *ctui_wm_layout_rewrite(const char *text, const char *screen,
                             const CTUI_WM_LZONE *zones, int zone_count,
                             int out_w, int out_h, char *err, size_t err_cap);

#endif
