#ifndef CTUI_WM_BATVIEW_H
#define CTUI_WM_BATVIEW_H

#include "base/hubconn.h"
#include "json/json.h"

#include "ctui.h"

/* "widget": "battery" -- the batteries and the power profile the
 * supervisor follows (battery.h), fed by its hub.
 *  - 1 row: every battery as "🖱 55%" (⚡ while charging; "high" etc. for
 *    devices that only report a level), the computer's own first; ☕ first
 *    while our sleep/lock block is on.
 *  - 2+ rows: the power profiles as buttons ("saver  balanced
 *    performance", the active one lit), the "block sleep & lock: on/off"
 *    switch (with powerdevil), a row per battery: its glyph and name, then
 *    the time left (the computer's own, when UPower knows it), ⚡ while
 *    charging, ▰▰▰▱▱ and the percentage; then, dimmed, whatever else blocks
 *    sleep ("zen: Playing video"). Between the switch and the batteries,
 *    a brightness row per monitor: ☀ name ━━━━━──── 80%, then one per
 *    smart light (the wiz plugin, "lights"): ● in the light's colour
 *    (○ off), its name, the same bar, "off" or "offline".
 * Colors: charging good_fg, a low warning warn_fg, critical bad_fg.
 * Mouse: a click on a profile switches to it, on the switch flips it; on
 * a brightness row the wheel steps it by "step" % (default 5) and a click
 * on the bar sets it (dragging from there keeps setting it); a light's ●
 * switches it on/off, its name opens the lights' popup ("widget": "wiz":
 * colour, white, scenes). A battery a plugin has an extra for (the
 * snapshot's "extras", by serial: plugins/hidpp's mice) shows its note
 * after the name ("🖱 PRO X 2  1600 dpi"), and a click there opens the
 * extra's popup ("widget": "hidpp": sensitivity, report rate, ...). */

typedef struct {
  char kind[24], level[16], state[24], warning[16];
  char *name;
  int percent;
  long long time; /* seconds, 0 = unknown */
  int supply;
  /* a plugin's extra for it (by serial; NULL = none): shown after the
   * name, and its name opens widget with arg as a popup */
  char *note, *widget, *arg;
} CTUI_WM_BATVIEW_DEV;

typedef struct {
  char *name, *label;
  int percent;
  /* a smart light ("kind": "light"): on, answering, its colour */
  int light, on, online;
  unsigned char rgb[3];
} CTUI_WM_BATVIEW_DISPLAY;

typedef enum {
  CTUI_WM_BATVIEW_PROFILE,
  CTUI_WM_BATVIEW_BLOCK,
  CTUI_WM_BATVIEW_DISPLAY_ROW,  /* the wheel */
  CTUI_WM_BATVIEW_DISPLAY_BAR,  /* a click sets */
  CTUI_WM_BATVIEW_LIGHT_SWITCH, /* a light's ●: on/off */
  CTUI_WM_BATVIEW_LIGHT_NAME,   /* a light's name: its popup */
  CTUI_WM_BATVIEW_DEVICE_NAME,  /* a battery with an extra: its popup */
} CTUI_WM_BATVIEW_WHAT;

/* a clickable span (widget-relative, col1 exclusive) */
typedef struct {
  int row, col0, col1;
  CTUI_WM_BATVIEW_WHAT what;
  int index; /* the profile or display */
} CTUI_WM_BATVIEW_HIT;

#define CTUI_WM_BATVIEW_MAX_PROFILES 8
#define CTUI_WM_BATVIEW_MAX_HITS 64

typedef struct {
  unsigned char fg, bg, dim_fg, good_fg, warn_fg, bad_fg;
  const char *empty; /* shown with nothing to show ("" = nothing) */

  int loaded;
  CTUI_WM_BATVIEW_DEV *devices;
  int count;
  char *profile;
  char *profiles[CTUI_WM_BATVIEW_MAX_PROFILES];
  int profile_count;
  int block_available, block;
  char **blockers; /* "app: reason" */
  int blocker_count;
  CTUI_WM_BATVIEW_DISPLAY *displays;
  int display_count;
  int step; /* brightness % per wheel step */

  CTUI_WM_BATVIEW_HIT hits[CTUI_WM_BATVIEW_MAX_HITS];
  int hit_count;
  /* a drag from a left press on a brightness bar: that bar's span, its
   * display (NULL: none going), the last value sent */
  CTUI_WM_BATVIEW_HIT drag;
  char *drag_display;
  int drag_value;
  /* "<screen>/<zone>" we run in, and our cell grid (TIOCGWINSZ): sent
   * with a click that opens the lights' popup, so it opens there */
  const char *zone;
  int x, y, cols, rows, xpixel, ypixel;

  CTUI_WM_HUBCONN conn;
} CTUI_WM_BATVIEW;

CTUI_WM_BATVIEW ctui_wm_batview_make(void);

/* replaces the state with a {"battery": {...}} snapshot; 1 if it was one */
int ctui_wm_batview_load(CTUI_WM_BATVIEW *view, const CTUI_JSON *msg);
void ctui_wm_batview_clear(CTUI_WM_BATVIEW *view);

void ctui_wm_batview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a click at widget-relative (row, col) asks for, written
 * into out; 0 if it asks for none. Uses the last render's layout. */
int ctui_wm_batview_click(const CTUI_WM_BATVIEW *view, int row, int col,
                          char *out, size_t cap);
/* ... or the wheel there (+1 up, -1 down; 0 = a click) */
int ctui_wm_batview_mouse(const CTUI_WM_BATVIEW *view, int row, int col,
                          int wheel, char *out, size_t cap);

/* a drag on a brightness bar: CTUI_MOUSE_PRESS starts one if (row, col)
 * is on a bar, CTUI_MOUSE_MOTION (the left button held) sets the level
 * under col, clamped to the bar, whatever the row; CTUI_MOUSE_RELEASE
 * ends it. 1 and the hub command in out when the level changed, else 0. */
int ctui_wm_batview_drag(CTUI_WM_BATVIEW *view, int action, int row, int col,
                         char *out, size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_batview_setup(CTUI_WIDGET *self);

#endif
