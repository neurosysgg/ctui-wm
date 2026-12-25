#ifndef CTUI_WM_VOLVIEW_H
#define CTUI_WM_VOLVIEW_H

#include "base/hubconn.h"
#include "json/json.h"

#include "ctui.h"

/* "widget": "volume" -- the audio state the supervisor follows
 * (volume.h), fed by its hub. Shows, in the order "show" lists them: the
 * default output ("output"), the default input ("input") and every
 * application playing ("streams").
 *  - 2+ rows: two rows each while they fit: the device's name (or
 *    "application · media"), then 🔊 ━━━━━━──── 45%.
 *  - 1 row: the devices only, as "🔊 45%  🎤 30%" (a top bar).
 * Mouse: the wheel changes the volume under it by "step" % (at most
 * "max" %), a click on the bar sets it (and dragging from there keeps
 * setting it, anywhere along the bar's columns), a click on the glyph or a
 * middle click anywhere mutes, and a click on a device's name opens the list of
 * that kind's devices to pick the default from (a menu popup by the
 * supervisor; with no zone known, the next device becomes the default). */

typedef struct {
  char *key;   /* device name, or the stream's index */
  char *label; /* description / application */
  char *detail;
  int percent, mute, is_default;
} CTUI_WM_VOLVIEW_ITEM;

typedef struct {
  CTUI_WM_VOLVIEW_ITEM *items;
  int count;
} CTUI_WM_VOLVIEW_LIST;

/* what a hit does */
typedef enum {
  CTUI_WM_VOLVIEW_ENTRY, /* the wheel; a middle click mutes */
  CTUI_WM_VOLVIEW_MUTE,
  CTUI_WM_VOLVIEW_BAR,
  CTUI_WM_VOLVIEW_CYCLE, /* the device list (or the next device) */
} CTUI_WM_VOLVIEW_WHAT;

/* a clickable span (widget-relative, col1 exclusive) */
typedef struct {
  int row, col0, col1;
  CTUI_WM_VOLVIEW_WHAT what;
  int list; /* 0 sinks, 1 sources, 2 streams */
  int item;
} CTUI_WM_VOLVIEW_HIT;

#define CTUI_WM_VOLVIEW_MAX_HITS 64
#define CTUI_WM_VOLVIEW_MAX_SHOW 3

typedef struct {
  unsigned char fg, bg, dim_fg, bar_fg, mute_fg;
  const char *empty; /* shown with no audio server ("" = nothing) */
  /* "output", "input", "streams", in the order to show them */
  const char *show[CTUI_WM_VOLVIEW_MAX_SHOW];
  int show_count;
  int step, max; /* % per wheel step, the most it goes */

  int loaded;
  CTUI_WM_VOLVIEW_LIST lists[3]; /* sinks, sources, streams */

  CTUI_WM_VOLVIEW_HIT hits[CTUI_WM_VOLVIEW_MAX_HITS];
  int hit_count;
  /* a drag from a left press on a bar: that bar's span, its item's key
   * (NULL: none going), the last value sent */
  CTUI_WM_VOLVIEW_HIT drag;
  char *drag_key;
  int drag_value;
  /* "<screen>/<zone>" we run in (NULL: none, a click on a name cycles),
   * where the widget sits and our cell grid (TIOCGWINSZ): sent with a
   * click on a name, so the device list opens there */
  const char *zone;
  int x, y, cols, lines, xpixel, ypixel;
  CTUI_WM_HUBCONN conn;
} CTUI_WM_VOLVIEW;

CTUI_WM_VOLVIEW ctui_wm_volview_make(void);

/* replaces the state with a {"volume": {...}} snapshot; 1 if it was one */
int ctui_wm_volview_load(CTUI_WM_VOLVIEW *view, const CTUI_JSON *msg);
void ctui_wm_volview_clear(CTUI_WM_VOLVIEW *view);

void ctui_wm_volview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a mouse action at widget-relative (row, col) asks for,
 * written into out; 0 if it asks for none. Uses the last render's layout.
 * button: 0 left, 1 middle; wheel: +1 up, -1 down (then button is
 * ignored), 0 for a click. */
int ctui_wm_volview_mouse(const CTUI_WM_VOLVIEW *view, int row, int col,
                          int button, int wheel, char *out, size_t cap);

/* a drag on a bar: CTUI_MOUSE_PRESS starts one if (row, col) is on a bar,
 * CTUI_MOUSE_MOTION (the left button held) sets the level under col,
 * clamped to the bar, whatever the row; CTUI_MOUSE_RELEASE ends it. 1 and
 * the hub command in out when the level changed, else 0. */
int ctui_wm_volview_drag(CTUI_WM_VOLVIEW *view, int action, int row, int col,
                         char *out, size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_volview_setup(CTUI_WIDGET *self);

#endif
