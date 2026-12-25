#ifndef CTUI_WM_HIDPP_HIDPPVIEW_H
#define CTUI_WM_HIDPP_HIDPPVIEW_H

#include "base/hubconn.h"
#include "json/json.h"

#include "ctui.h"

/* `"widget": "hidpp"`: a Logitech mouse's settings -- the popup its name
 * opens in the battery widget (batview), or a zone of its own. Fed the
 * battery snapshot's extras by the hub (the supervisor's "mouse" service,
 * hidpp.h):
 *
 *   PRO X 2                              host  onboard 1
 *   dpi   ‹ 1600 ›   400  800  1600  3200  6400
 *   rate  125  250  500  1k  2k  4k  8k
 *   lift  low  medium  high
 *   light mouse  off  accent
 *   leds  ██ ██ ▣▣ ██ ██ ██ ██ ██
 *   paint same off  ██ ██ ██ ██ ██ ██ ██ ██ ██ ██
 *
 * The mode lit is the one the mouse is in: "onboard N" = its profile N in
 * flash rules (what G HUB set); any change here goes to host mode, kept
 * and set again whenever the mouse wakes; "onboard" goes back.
 * Mouse: ‹ › (or the wheel on the value) step the DPI, a preset/rate/lift
 * sets it, host/onboard switch; "light": the mouse's own (its profile's),
 * off, or the look's accent (lit, and off while the mouse idles; taking
 * the lights means host mode); "leds" (a mouse with LEDs of its own, the
 * G502's 8): pick one, "paint" gives it a colour -- "same" as the light,
 * off, a swatch or the accent (the last one). Keys: up/down pick a row,
 * left/right step it, tab = the next mouse. "arg": the mouse to start on (its
 * serial); colours as the battery widget's. */

#define CTUI_WM_HIDPPVIEW_MAX 8
#define CTUI_WM_HIDPPVIEW_MAX_HITS 64

typedef struct {
  char *serial, *name;
  int online, onboard, profile;
  int dpi, dpi_min, dpi_max, rate, lod; /* lod -1: none */
  int rates[8], rate_n;
  int presets[8], preset_n;
  int lights;          /* it has them */
  int light;           /* -2 the mouse's own, -1 off, else 0xRRGGBB */
  int leds[16], led_n; /* each: -2 as the light, -1 off, else 0xRRGGBB */
} CTUI_WM_HIDPPVIEW_MOUSE;

typedef enum {
  CTUI_WM_HIDPPVIEW_HOST,
  CTUI_WM_HIDPPVIEW_ONBOARD,
  CTUI_WM_HIDPPVIEW_DPI_DOWN,
  CTUI_WM_HIDPPVIEW_DPI_UP,
  CTUI_WM_HIDPPVIEW_DPI,    /* the value: the wheel */
  CTUI_WM_HIDPPVIEW_PRESET, /* index: which */
  CTUI_WM_HIDPPVIEW_RATE,   /* index: into rates */
  CTUI_WM_HIDPPVIEW_LOD,    /* index: 0-2 */
  CTUI_WM_HIDPPVIEW_LIGHT,  /* index: into the light choices */
  CTUI_WM_HIDPPVIEW_LED,    /* index: which LED */
  CTUI_WM_HIDPPVIEW_PAINT,  /* index: into the paint choices */
} CTUI_WM_HIDPPVIEW_WHAT;

typedef struct {
  int row, col0, col1; /* widget-relative, col1 exclusive */
  CTUI_WM_HIDPPVIEW_WHAT what;
  int index;
} CTUI_WM_HIDPPVIEW_HIT;

/* the rows up/down move between */
enum {
  HIDPPVIEW_ROW_DPI,
  HIDPPVIEW_ROW_RATE,
  HIDPPVIEW_ROW_LOD,
  HIDPPVIEW_ROW_LIGHT,
  HIDPPVIEW_ROW_LEDS,
  HIDPPVIEW_ROW_PAINT,
  HIDPPVIEW_ROW_MODE,
  HIDPPVIEW_ROWS
};

typedef struct {
  unsigned char fg, bg, dim_fg, sel_fg;
  char *want; /* "arg": the mouse to show once it's there */

  CTUI_WM_HIDPPVIEW_MOUSE mice[CTUI_WM_HIDPPVIEW_MAX];
  int count;
  int at;     /* the mouse shown */
  int row;    /* the row the keys act on */
  int led;    /* the LED "paint" colours */
  int accent; /* the look's accent (0xRRGGBB), what "accent" sets */

  CTUI_WM_HIDPPVIEW_HIT hits[CTUI_WM_HIDPPVIEW_MAX_HITS];
  int hit_count;

  CTUI_WM_HUBCONN conn;
} CTUI_WM_HIDPPVIEW;

CTUI_WM_HIDPPVIEW ctui_wm_hidppview_make(void);
void ctui_wm_hidppview_clear(CTUI_WM_HIDPPVIEW *view);

/* the mice (extras with "widget": "hidpp") of a {"battery": {"extras":
 * [...]}} snapshot; 1 if it was one */
int ctui_wm_hidppview_load(CTUI_WM_HIDPPVIEW *view, const CTUI_JSON *msg);

void ctui_wm_hidppview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* a press (button 0) or the wheel (+1 up, -1 down) at widget-relative
 * (row, col): 1 and a hub command in out, 0 if none (the view may still
 * have changed: redraw). Uses the last render's layout. */
int ctui_wm_hidppview_mouse(CTUI_WM_HIDPPVIEW *view, int row, int col,
                            int wheel, char *out, size_t cap);
/* a key (CTUI_KEY_*, ch for a character): the same */
int ctui_wm_hidppview_key(CTUI_WM_HIDPPVIEW *view, int type, uint32_t ch,
                          char *out, size_t cap);

/* the widget, for the plugin's `widget` slot */
CTUI_WIDGET *ctui_wm_hidppview_build(const CTUI_JSON *section, char *err,
                                     size_t cap);

#endif
