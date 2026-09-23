#ifndef CTUI_WM_BATVIEW_H
#define CTUI_WM_BATVIEW_H

#include "hubconn.h"
#include "json.h"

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
 *    sleep ("zen: Playing video").
 * Colors: charging good_fg, a low warning warn_fg, critical bad_fg.
 * Mouse: a click on a profile switches to it, on the switch flips it. */

typedef struct {
  char kind[24], level[16], state[24], warning[16];
  char *name;
  int percent;
  long long time; /* seconds, 0 = unknown */
  int supply;
} CTUI_WM_BATVIEW_DEV;

/* a clickable span (widget-relative, col1 exclusive): a profile, or the
 * block switch (profile -1) */
typedef struct {
  int row, col0, col1;
  int profile;
} CTUI_WM_BATVIEW_HIT;

#define CTUI_WM_BATVIEW_MAX_PROFILES 8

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

  CTUI_WM_BATVIEW_HIT hits[CTUI_WM_BATVIEW_MAX_PROFILES + 1];
  int hit_count;
  CTUI_WM_HUBCONN conn;
} CTUI_WM_BATVIEW;

CTUI_WM_BATVIEW ctui_wm_batview_make(void);

/* replaces the state with a {"battery": {...}} snapshot; 1 if it was one */
int ctui_wm_batview_load(CTUI_WM_BATVIEW *bv, const CTUI_WM_JSON *msg);
void ctui_wm_batview_clear(CTUI_WM_BATVIEW *bv);

void ctui_wm_batview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a click at widget-relative (row, col) asks for, written
 * into out; 0 if it asks for none. Uses the last render's layout. */
int ctui_wm_batview_click(const CTUI_WM_BATVIEW *bv, int row, int col,
                          char *out, size_t cap);

/* registers the hub connection and mouse handling; run after
 * ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_batview_setup(CTUI_WIDGET *self);

#endif
